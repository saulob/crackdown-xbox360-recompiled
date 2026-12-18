# Compares two CSV files of the SDK's rextest_benchmark_all target, a baseline run and a candidate run. Schema 1 (v0.14) and
# schema 2 (v0.15, which adds the outlier columns) share every column read here.

function Read-SdkBenchmarkCsv([string]$Path) {
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { throw "Benchmark CSV not found: $Path" }
    $rows = @(Import-Csv -LiteralPath $Path)
    if ($rows.Count -eq 0) { throw "Benchmark CSV $Path has no rows" }
    foreach ($column in 'schema', 'test_case', 'benchmark', 'mean_ns', 'mean_low_ns', 'mean_high_ns', 'config', 'cpu', 'logical_cores', 'os') {
        if ($rows[0].PSObject.Properties.Name -notcontains $column) { throw "Benchmark CSV $Path has no $column column" }
    }
    $byKey = [ordered]@{}
    foreach ($row in $rows) {
        if ($row.schema -notin '1', '2') { throw "Benchmark CSV $Path has schema $($row.schema); only schemas 1 and 2 are read" }
        $key = "$($row.test_case) | $($row.benchmark)"
        if ($byKey.Contains($key)) { throw "Benchmark CSV $Path lists $key twice" }
        $byKey[$key] = [pscustomobject]@{
            Key = $key
            Mean = [double]::Parse($row.mean_ns, [Globalization.CultureInfo]::InvariantCulture)
            Low = [double]::Parse($row.mean_low_ns, [Globalization.CultureInfo]::InvariantCulture)
            High = [double]::Parse($row.mean_high_ns, [Globalization.CultureInfo]::InvariantCulture)
            Config = $row.config
            Machine = "$($row.cpu) / $($row.logical_cores) cores / $($row.os)"
        }
    }
    return $byKey
}

$script:BenchmarkBusyLimit = 50
$script:BenchmarkShiftLimit = 1.25
$script:BenchmarkShiftShare = 0.5

function Get-SdkBenchmarkEnvironmentPath([string]$Csv) { return [IO.Path]::ChangeExtension($Csv, '.environment.json') }

# The environment sidecar the runner writes beside a CSV, or $null for a CSV of an older run or of another machine.
function Read-SdkBenchmarkEnvironment([string]$Csv) {
    $path = Get-SdkBenchmarkEnvironmentPath $Csv
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { return $null }
    try { return (Get-Content -LiteralPath $path -Raw -Encoding UTF8 | ConvertFrom-Json) } catch { return $null }
}

# Several runs of one side become one: the median of the means and the widest consistent interval, so a case is faster or
# slower only when every run of the candidate lies beyond every run of the baseline.
function Merge-SdkBenchmarkRuns([string[]]$Paths) {
    $runs = @($Paths | ForEach-Object { Read-SdkBenchmarkCsv $_ })
    if ($runs.Count -eq 1) { return $runs[0] }
    $merged = [ordered]@{}
    foreach ($key in $runs[0].Keys) {
        $entries = @($runs | Where-Object { $_.Contains($key) } | ForEach-Object { $_[$key] })
        if ($entries.Count -ne $runs.Count) { continue }
        $means = @($entries | ForEach-Object { $_.Mean } | Sort-Object)
        $middle = [Math]::Floor($means.Count / 2)
        $median = if ($means.Count % 2) { $means[$middle] } else { ($means[$middle - 1] + $means[$middle]) / 2 }
        $merged[$key] = [pscustomobject]@{
            Key = $key; Mean = $median; Low = ($entries | Measure-Object -Property Low -Minimum).Minimum
            High = ($entries | Measure-Object -Property High -Maximum).Maximum; Config = $entries[0].Config; Machine = $entries[0].Machine
        }
    }
    return $merged
}

function Get-SdkBenchmarkMedian([double[]]$Values) {
    $sorted = @($Values | Sort-Object)
    if (-not $sorted.Count) { return [double]::NaN }
    $middle = [Math]::Floor($sorted.Count / 2)
    if ($sorted.Count % 2) { return $sorted[$middle] }
    return ($sorted[$middle - 1] + $sorted[$middle]) / 2
}

# What differs between the two runs that makes their figures incomparable, from the environment sidecars. A run without a
# sidecar is a limit of the comparison, not a mismatch.
function Get-SdkBenchmarkEnvironmentFindings([string[]]$BaselinePaths, [string[]]$CandidatePaths) {
    $mismatches = [Collections.Generic.List[string]]::new()
    $limits = [Collections.Generic.List[string]]::new()
    $old = Read-SdkBenchmarkEnvironment $BaselinePaths[0]
    $new = Read-SdkBenchmarkEnvironment $CandidatePaths[0]
    if (-not $old) { $limits.Add('the baseline has no environment record: affinity, power plan, build flags and load cannot be compared') }
    if (-not $new) { $limits.Add('the candidate has no environment record: affinity, power plan, build flags and load cannot be compared') }
    if ($old -and $new) {
        foreach ($field in 'affinity', 'power_plan', 'priority', 'optimization', 'flags_hash', 'instrumentation', 'topology', 'cpu', 'samples') {
            if (-not $old.PSObject.Properties[$field] -or -not $new.PSObject.Properties[$field]) { continue }
            $a = "$($old.$field)"
            $b = "$($new.$field)"
            # An empty build record is unknown, except for the instrumentation, where empty is the good answer.
            if ($field -ne 'instrumentation' -and ($a -in '', 'unknown' -or $b -in '', 'unknown')) { continue }
            if ($a -ne $b) { $mismatches.Add("$field differs (baseline '$a', candidate '$b')") }
        }
        # The SDK and the patch series are what a comparison is about, so they may differ; they are said, not judged.
        foreach ($field in 'sdk_commit', 'patch_fingerprint') {
            if (-not $old.PSObject.Properties[$field] -or -not $new.PSObject.Properties[$field]) { continue }
            if ("$($old.$field)" -and "$($new.$field)" -and "$($old.$field)" -ne "$($new.$field)") { $limits.Add("$field differs ($("$($old.$field)".Substring(0, [Math]::Min(12, "$($old.$field)".Length))) and $("$($new.$field)".Substring(0, [Math]::Min(12, "$($new.$field)".Length)))): the change under test") }
        }
    }
    foreach ($side in @(@('baseline', $old), @('candidate', $new))) {
        $record = $side[1]
        if (-not $record) { continue }
        if ($record.PSObject.Properties['harness_equivalent'] -and $record.harness_equivalent -eq $false) {
            $mismatches.Add("the $($side[0]) harness is not equivalent to the shipped code: $(@($record.harness_problems)[0])")
        }
        if ($record.PSObject.Properties['load_percent_start'] -and [int]$record.load_percent_start -ge $script:BenchmarkBusyLimit) {
            $busy = if ($record.PSObject.Properties['busy_processes_start']) { @($record.busy_processes_start) -join ', ' } else { '' }
            $mismatches.Add("the machine was busy when the $($side[0]) run started ($($record.load_percent_start)% processor load$(if ($busy) { "; $busy" }))")
        }
    }
    return [pscustomobject]@{ Mismatches = $mismatches.ToArray(); Limits = $limits.ToArray(); Baseline = $old; Candidate = $new }
}

# Compares the runs of a baseline and a candidate. Faster or slower only when the confidence intervals do not overlap, and
# the comparison is flagged as compromised when the whole run moved together (the figures then describe the machine at
# the time, not the code) or when the environments differ.
function Compare-SdkBenchmarkCsv([string[]]$BaselinePaths, [string[]]$CandidatePaths) {
    $old = Merge-SdkBenchmarkRuns $BaselinePaths
    $new = Merge-SdkBenchmarkRuns $CandidatePaths
    $warnings = [Collections.Generic.List[string]]::new()
    foreach ($set in @(@('baseline', $old), @('candidate', $new))) {
        $configs = @($set[1].Values | ForEach-Object { $_.Config } | Sort-Object -Unique)
        if ($configs -ne 'Release' -or $configs.Count -ne 1) { $warnings.Add("the $($set[0]) run is $($configs -join ', '), not Release: its figures do not describe the SDK's speed") }
    }
    $oldMachines = @($old.Values | ForEach-Object { $_.Machine } | Sort-Object -Unique)
    $newMachines = @($new.Values | ForEach-Object { $_.Machine } | Sort-Object -Unique)
    $differentMachines = ($oldMachines -join ';') -ne ($newMachines -join ';')
    if ($differentMachines) {
        $warnings.Add("the runs come from different machines ($($oldMachines -join ';') and $($newMachines -join ';')): the figures cannot be compared")
    }
    $rows = [Collections.Generic.List[object]]::new()
    foreach ($key in $old.Keys) {
        if (-not $new.Contains($key)) { continue }
        $a = $old[$key]
        $b = $new[$key]
        $verdict = if ($b.High -lt $a.Low) { 'faster' } elseif ($b.Low -gt $a.High) { 'slower' } else { 'no difference' }
        $rows.Add([pscustomobject]@{
                Key = $key; BaselineNs = $a.Mean; CandidateNs = $b.Mean; Reference = ($key -match '\| baseline:')
                Ratio = $(if ($a.Mean -gt 0) { $b.Mean / $a.Mean } else { [double]::NaN }); Verdict = $verdict
                BaselineLow = $a.Low; BaselineHigh = $a.High; CandidateLow = $b.Low; CandidateHigh = $b.High; Beyond = ''
            })
    }

    $ratios = @($rows | Where-Object { -not [double]::IsNaN($_.Ratio) -and $_.Ratio -gt 0 } | ForEach-Object { $_.Ratio })
    $median = Get-SdkBenchmarkMedian $ratios
    $references = @($rows | Where-Object { $_.Reference -and $_.Ratio -gt 0 })
    $referenceMedian = if ($references.Count -ge 3) { Get-SdkBenchmarkMedian @($references | ForEach-Object { $_.Ratio }) } else { [double]::NaN }
    $limit = $script:BenchmarkShiftLimit
    $moved = if ($median -ge 1) { @($rows | Where-Object Verdict -eq 'slower').Count } else { @($rows | Where-Object Verdict -eq 'faster').Count }
    $share = if ($rows.Count) { $moved / $rows.Count } else { 0.0 }
    $outside = { param($value) -not [double]::IsNaN($value) -and ($value -ge $limit -or $value -le (1 / $limit)) }
    $shifted = (& $outside $median) -and $share -ge $script:BenchmarkShiftShare
    $referenceShifted = & $outside $referenceMedian
    $culture = [Globalization.CultureInfo]::InvariantCulture

    $reasons = [Collections.Generic.List[string]]::new()
    if ($shifted) {
        $reasons.Add(('the whole run moved together: the median ratio is x{0} and {1} of {2} benchmarks left their intervals in the same direction' -f $median.ToString('0.000', $culture), $moved, $rows.Count))
    }
    if ($referenceShifted) {
        $reasons.Add(('the empty reference benchmarks, which run no SDK code, moved by x{0} ({1} of them)' -f $referenceMedian.ToString('0.000', $culture), $references.Count))
    }
    $environment = Get-SdkBenchmarkEnvironmentFindings $BaselinePaths $CandidatePaths
    foreach ($mismatch in $environment.Mismatches) { $reasons.Add("the runs were not made under the same conditions: $mismatch") }
    if ($differentMachines) { $reasons.Add('the runs come from different machines') }
    $compromised = $reasons.Count -gt 0
    if ($compromised) {
        foreach ($row in $rows) {
            if ($row.Verdict -eq 'no difference' -or [double]::IsNaN($median) -or $median -le 0) { continue }
            $beyond = if ($row.CandidateLow / $median -gt $row.BaselineHigh) { 'slower' } elseif ($row.CandidateHigh / $median -lt $row.BaselineLow) { 'faster' } else { '' }
            $row.Beyond = $beyond
        }
    }

    $onlyBaseline = @($old.Keys | Where-Object { -not $new.Contains($_) })
    $onlyCandidate = @($new.Keys | Where-Object { -not $old.Contains($_) })
    $lines = [Collections.Generic.List[string]]::new()
    $lines.Add("Baseline: $($BaselinePaths -join '; ')")
    $lines.Add("Candidate: $($CandidatePaths -join '; ')")
    if ($BaselinePaths.Count -gt 1 -or $CandidatePaths.Count -gt 1) {
        $lines.Add("Runs: $($BaselinePaths.Count) baseline, $($CandidatePaths.Count) candidate; a case counts only when every candidate run is beyond every baseline run")
    }
    if ($compromised) {
        $lines.Add('COMPARISON POTENTIALLY COMPROMISED: the differences below are not proven changes of the SDK')
        foreach ($reason in $reasons) { $lines.Add("  - $reason") }
    }
    foreach ($note in $environment.Limits) { $lines.Add("NOTE: $note") }
    foreach ($warning in $warnings) { $lines.Add("WARNING: $warning") }
    $lines.Add('')
    $lines.Add('| Case and benchmark | Baseline mean ns | Candidate mean ns | Candidate / baseline | Verdict | Beyond the run shift |')
    $lines.Add('| :--- | ---: | ---: | ---: | :--- | :--- |')
    foreach ($row in $rows) {
        $lines.Add(('| {0} | {1} | {2} | {3} | {4} | {5} |' -f $row.Key.Replace('|', '/'), $row.BaselineNs.ToString('0.0', $culture),
                $row.CandidateNs.ToString('0.0', $culture), $row.Ratio.ToString('0.000', $culture), $row.Verdict, $row.Beyond))
    }
    $lines.Add('')
    $lines.Add("$($rows.Count) benchmarks in both runs: $(@($rows | Where-Object Verdict -eq 'faster').Count) faster, $(@($rows | Where-Object Verdict -eq 'slower').Count) slower, $(@($rows | Where-Object Verdict -eq 'no difference').Count) without a difference beyond the confidence intervals")
    if ($onlyBaseline.Count) { $lines.Add("Only in the baseline: $($onlyBaseline -join '; ')") }
    if ($onlyCandidate.Count) { $lines.Add("Only in the candidate: $($onlyCandidate -join '; ')") }
    return [pscustomobject]@{
        Rows = $rows.ToArray(); OnlyBaseline = $onlyBaseline; OnlyCandidate = $onlyCandidate
        Warnings = $warnings.ToArray(); Lines = $lines.ToArray(); Compromised = $compromised; Reasons = $reasons.ToArray()
        Limits = $environment.Limits; MedianRatio = $median; ReferenceMedianRatio = $referenceMedian; SameDirectionShare = $share
    }
}

function Test-SdkBenchmarkCsv([string]$Path, [string]$SdkVersion, [string]$Commit, [datetime]$NotBefore) {
    $problems = [Collections.Generic.List[string]]::new()
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { return @("the CSV $Path does not exist") }
    if ((Get-Item -LiteralPath $Path).Length -eq 0) { return @("the CSV $Path is empty") }
    try { $rows = @(Import-Csv -LiteralPath $Path) } catch { return @("the CSV $Path cannot be read: $($_.Exception.Message)") }
    if ($rows.Count -eq 0) { return @("the CSV $Path has no benchmark rows") }
    $columns = $rows[0].PSObject.Properties.Name
    foreach ($column in 'schema', 'test_case', 'benchmark', 'samples', 'iterations', 'mean_ns', 'mean_low_ns', 'mean_high_ns', 'config', 'commit', 'sdk_version', 'run_utc') {
        if ($columns -notcontains $column) { $problems.Add("the CSV has no $column column") }
    }
    if ($problems.Count) { return $problems.ToArray() }
    $culture = [Globalization.CultureInfo]::InvariantCulture
    $seen = @{}
    foreach ($row in $rows) {
        $name = "$($row.test_case) | $($row.benchmark)"
        if ($row.schema -notin '1', '2') { $problems.Add("$name has schema '$($row.schema)'"); continue }
        if ($seen.ContainsKey($name)) { $problems.Add("$name is listed twice") }
        $seen[$name] = $true
        $numbers = @()
        foreach ($column in 'mean_ns', 'mean_low_ns', 'mean_high_ns') {
            $value = 0.0
            if (-not [double]::TryParse($row.$column, [Globalization.NumberStyles]::Float, $culture, [ref]$value) -or [double]::IsNaN($value) -or [double]::IsInfinity($value) -or $value -le 0) {
                $problems.Add("$name has no positive number in $column ('$($row.$column)')")
            } else { $numbers += $value }
        }
        if ($numbers.Count -eq 3 -and ($numbers[1] -gt $numbers[0] -or $numbers[0] -gt $numbers[2])) { $problems.Add("$name has a mean outside its interval") }
        $samples = 0
        if (-not [int]::TryParse($row.samples, [ref]$samples) -or $samples -le 0) { $problems.Add("$name has no samples") }
        if ($row.config -ne 'Release') { $problems.Add("$name was measured as '$($row.config)', not Release") }
        if ($SdkVersion -and $row.sdk_version -ne $SdkVersion) { $problems.Add("$name is from SDK '$($row.sdk_version)', expected $SdkVersion") }
        if ($Commit -and $row.commit -and -not $Commit.StartsWith($row.commit, [StringComparison]::OrdinalIgnoreCase)) { $problems.Add("$name is from commit $($row.commit), expected $Commit") }
        $when = [datetime]::MinValue
        if (-not [datetime]::TryParse($row.run_utc, $culture, [Globalization.DateTimeStyles]::AdjustToUniversal -bor [Globalization.DateTimeStyles]::AssumeUniversal, [ref]$when)) { $problems.Add("$name has no run time") }
        elseif ($NotBefore -gt [datetime]::MinValue -and $when -lt $NotBefore.ToUniversalTime().AddMinutes(-1)) { $problems.Add("$name was written at $($when.ToString('s'))Z, before this run started") }
        if ($problems.Count -ge 10) { $problems.Add('more problems follow'); break }
    }
    foreach ($property in 'schema', 'config', 'sdk_version', 'commit') {
        $values = @($rows | ForEach-Object { $_.$property } | Sort-Object -Unique)
        if ($values.Count -gt 1) { $problems.Add("the rows mix $property values: $($values -join ', ')") }
    }
    return $problems.ToArray()
}

# What a reader of the comparison wants first: the cases that moved, the biggest ones first, and what exists in one run only.
# A compromised comparison states that first and lists only the cases that moved beyond the shift of the whole run.
function Get-SdkBenchmarkSummary($Report, [int]$Top = 5) {
    $lines = [Collections.Generic.List[string]]::new()
    $culture = [Globalization.CultureInfo]::InvariantCulture
    $faster = @($Report.Rows | Where-Object Verdict -eq 'faster' | Sort-Object Ratio)
    $slower = @($Report.Rows | Where-Object Verdict -eq 'slower' | Sort-Object Ratio -Descending)
    $same = @($Report.Rows | Where-Object Verdict -eq 'no difference').Count
    if ($Report.Compromised) {
        $lines.Add('COMPARISON POTENTIALLY COMPROMISED: the differences are not proven changes of the SDK')
        foreach ($reason in $Report.Reasons) { $lines.Add("  - $reason") }
        $lines.Add("Raw result: $($faster.Count) faster, $($slower.Count) slower, $same without a difference beyond the confidence intervals, median ratio x$($Report.MedianRatio.ToString('0.000', $culture))")
        $beyondSlower = @($Report.Rows | Where-Object Beyond -eq 'slower' | Sort-Object Ratio -Descending)
        $beyondFaster = @($Report.Rows | Where-Object Beyond -eq 'faster' | Sort-Object Ratio)
        $lines.Add("Beyond the shift of the whole run: $($beyondSlower.Count) slower, $($beyondFaster.Count) faster (candidates to repeat, not findings)")
        foreach ($row in @($beyondSlower | Select-Object -First $Top)) { $lines.Add(('  slower  {0,-70} x{1}' -f $row.Key, $row.Ratio.ToString('0.000', $culture))) }
        foreach ($row in @($beyondFaster | Select-Object -First $Top)) { $lines.Add(('  faster  {0,-70} x{1}' -f $row.Key, $row.Ratio.ToString('0.000', $culture))) }
        $lines.Add('Repeat both sides under one environment: .\tools\run-sdk-benchmarks.ps1 -Repeat 3 -Affinity PCores')
    } else {
        $lines.Add("Compared $($Report.Rows.Count) equivalent benchmarks: $($faster.Count) faster, $($slower.Count) slower, $same without a difference beyond the confidence intervals")
    }
    foreach ($note in $Report.Limits) { $lines.Add("NOTE: $note") }
    foreach ($warning in $Report.Warnings) { $lines.Add("WARNING: $warning") }
    if (-not $Report.Compromised) {
        if ($faster.Count) {
            $lines.Add('Faster in the candidate:')
            foreach ($row in @($faster | Select-Object -First $Top)) { $lines.Add(('  {0,-70} x{1}' -f $row.Key, $row.Ratio.ToString('0.000', $culture))) }
        }
        if ($slower.Count) {
            $lines.Add('Slower in the candidate:')
            foreach ($row in @($slower | Select-Object -First $Top)) { $lines.Add(('  {0,-70} x{1}' -f $row.Key, $row.Ratio.ToString('0.000', $culture))) }
        }
    }
    if ($Report.OnlyCandidate.Count) { $lines.Add("Only in the candidate ($($Report.OnlyCandidate.Count)), not compared: $(($Report.OnlyCandidate | Select-Object -First $Top) -join '; ')$(if ($Report.OnlyCandidate.Count -gt $Top) { '; ...' })") }
    if ($Report.OnlyBaseline.Count) { $lines.Add("Only in the baseline ($($Report.OnlyBaseline.Count)), not compared: $(($Report.OnlyBaseline | Select-Object -First $Top) -join '; ')$(if ($Report.OnlyBaseline.Count -gt $Top) { '; ...' })") }
    return $lines.ToArray()
}

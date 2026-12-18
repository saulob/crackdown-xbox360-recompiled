# The work of tools\run-sdk-benchmarks.ps1: the checks that the SDK workspace can be measured, the run and its validation.
# Dot-sourced after sdk-benchmark-compare.ps1, build-common.ps1 and rexruntime-patch.ps1; _benchmark_env.ps1 is loaded here.

$script:BenchmarkInclude = 'tests\sdk_internal\unit_tests_objects.cmake'
. (Join-Path $PSScriptRoot '_benchmark_env.ps1')

# Child-side output: a marker for the compact run, plain text everywhere else.
function Write-BenchmarkSetup([string]$Text) {
    if ($env:CRACKDOWN_VALIDATION_CHILD) { Write-Output "@@crackdown-meta|$Text" } else { Write-Output $Text }
}

function Write-BenchmarkFact([string]$Name, [string]$Value) {
    if ($env:CRACKDOWN_VALIDATION_CHILD) { Write-Output "@@crackdown-fact|$Name|$Value" }
}

# What a run needs, or why it cannot run (Blocked). Reads only: nothing is fetched, patched or configured.
function Get-BenchmarkInfo([string]$Root) {
    $layout = Get-RexglueLayout $Root 'Release'
    $baseline = $layout.Baseline
    $info = [pscustomobject]@{
        Blocked = ''; Source = ''; Tree = ''; SdkVersion = "$($baseline['SDK_VERSION'])"; Commit = "$($baseline['SDK_COMMIT'])"
        Series = ''; Root = $Root
    }
    $info.Source = Join-Path $Root (Join-Path 'out' (Get-SdkWorkspaceFolderName $baseline))
    Assert-SdkWorkspaceSafe $Root $info.Source
    if ((Get-SdkWorkspaceState $info.Source $baseline).State -ne 'ready') {
        $info.Blocked = "$($info.Source) is not a ReXGlue $($baseline['SDK_TAG']) checkout; tools\build.ps1 fetches it"
        return $info
    }
    $info.Series = Get-SdkPatchSeriesStamp $baseline @(Get-RexglueRuntimePatches $layout.PatchDir)
    if (-not (Test-SdkWorkspacePatched $info.Source $info.Series)) {
        $info.Blocked = "$($info.Source) does not hold the current patch series; tools\build.ps1 applies it"
        return $info
    }
    $info.Tree = Join-Path $info.Source "out\build\$RexglueRuntimePreset"
    if (-not (Test-Path -LiteralPath (Join-Path $info.Tree 'CMakeCache.txt') -PathType Leaf)) {
        $info.Blocked = "$($info.Tree) has no configured build; tools\build.ps1 builds the runtime there"
    }
    return $info
}

# Streams a tool's output line by line; the exit code is left in $script:BenchmarkToolCode.
function Invoke-BenchmarkTool([string]$File, [string[]]$Arguments) {
    $saved = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try { & $File @Arguments 2>&1 | ForEach-Object { Write-Output "$_" } } finally { $ErrorActionPreference = $saved }
    $script:BenchmarkToolCode = $LASTEXITCODE
}

# The number of benchmarks an unfiltered run lists, from the newest earlier CSV of this SDK: the plan of the progress area.
function Get-BenchmarkExpectedRows([string]$Destination, [string]$SdkVersion, [string]$Filter) {
    if ($Filter -or -not (Test-Path -LiteralPath $Destination -PathType Container)) { return 0 }
    $latest = @(Get-ChildItem -LiteralPath $Destination -Filter "rexglue-sdk-v$SdkVersion-*.csv" -File | Sort-Object LastWriteTime -Descending | Select-Object -First 1)
    if (-not $latest.Count) { return 0 }
    try { return @(Import-Csv -LiteralPath $latest[0].FullName).Count } catch { return 0 }
}

# The new CSV files a build of the benchmark target wrote, with their XML.
function Get-BenchmarkProduced([string]$Results, [string[]]$Before) {
    return @(if (Test-Path -LiteralPath $Results) { Get-ChildItem -LiteralPath $Results -Filter '*.csv' -File | Where-Object { $Before -notcontains $_.FullName } })
}

# Runs the benchmarks in the SDK workspace -Repeat times under one configuration and keeps each CSV with the record of the
# conditions it was made under. The outcome is left in $script:BenchmarkResult: Status passed, blocked or failed, the Csvs and
# the Detail. $Cmake, $Destination and $Topology exist for tests that replace the toolchain, the output and the machine.
function Invoke-SdkBenchmark($Info, [string]$Filter = '', [int]$Jobs = 0, [string]$Cmake = '', [string]$Destination = '',
    [int]$Repeat = 1, [string]$Affinity = 'Auto', $Topology = $null) {
    $script:BenchmarkResult = [pscustomobject]@{ Status = 'failed'; Csv = ''; Csvs = @(); Detail = ''; Rows = 0 }
    $result = $script:BenchmarkResult
    if ($Info.Blocked) { Write-Output "BLOCKED: $($Info.Blocked)"; $result.Status = 'blocked'; $result.Detail = $Info.Blocked; return }
    if ($Repeat -lt 1 -or $Repeat -gt 20) { Write-Output 'ERROR: -Repeat takes 1 to 20'; $result.Detail = '-Repeat takes 1 to 20'; return }
    $root = $Info.Root
    if (-not $Destination) { $Destination = Join-Path $root 'out\benchmarks' }
    $include = (Join-Path $root $script:BenchmarkInclude).Replace('\', '/')
    if (-not (Test-Path -LiteralPath $include -PathType Leaf)) { Write-Output "ERROR: $include is missing"; $result.Detail = 'the unit_tests object include is missing'; return }
    Write-BenchmarkSetup "ReXGlue $($Info.SdkVersion) at $($Info.Commit.Substring(0, 12)), Release"
    Write-BenchmarkSetup "Patch series: $($Info.Series.Substring(0, 12)); workspace $($Info.Source)"
    $saved = $null
    if (-not $Cmake) {
        $toolchain = Get-BuildToolchain
        $Cmake = $toolchain.CMake
        $saved = Save-BuildEnvironment
        Import-BuildEnvironment $toolchain
    }
    if ($null -eq $Topology) { $Topology = Get-BenchmarkTopology }
    $plan = Get-BenchmarkAffinityPlan $Affinity $Topology
    $results = Join-Path $Info.Tree 'rextest'
    $started = Get-Date
    $expected = Get-BenchmarkExpectedRows $Destination $Info.SdkVersion $Filter
    $filterArgs = @(if ($Filter) { "-DREXTEST_BENCHMARK_FILTER=$Filter" })
    $parallel = @(if ($Jobs -gt 0) { '--parallel', $Jobs } else { '--parallel' })
    $previousAffinity = $null
    $pinned = $false
    $identity = $null
    $kept = [Collections.Generic.List[string]]::new()
    try {
        Write-Output "==> Configuring the SDK tests (ReXGlue $($Info.SdkVersion))"
        Invoke-BenchmarkTool $Cmake (@('-S', $Info.Source, '-B', $Info.Tree, '-DREXGLUE_BUILD_TESTS=ON', "-DCMAKE_PROJECT_INCLUDE=$include") + $filterArgs)
        if ($script:BenchmarkToolCode) { $result.Detail = "configure failed ($script:BenchmarkToolCode)"; return }
        # The compile commands exist only while the tests are on, so they are read before the configuration is restored.
        $identity = Get-BenchmarkBuildIdentityOfTree $Info.Tree 'Release'
        if ($identity) {
            Write-BenchmarkSetup "Build: $($identity.Optimization); flags $($identity.FlagsHash); $($identity.Commands) objects in $($identity.Targets) targets"
            if ($identity.Specialized) { Write-BenchmarkSetup "LTO or PGO: $($identity.Specialized)" }
            if ($identity.Instrumentation) { Write-Output "NOTE: instrumentation is on in this build: $($identity.Instrumentation)" }
            if (-not $identity.Equivalent) { Write-Output "NOTE: the benchmark harness is not equivalent to the shipped code ($($identity.Problems[0])); a comparison with this run is marked compromised" }
        } else { Write-Output 'NOTE: the compile commands of the build were not found; the build flags are not recorded' }

        Write-Output "==> Building the benchmark executable (ReXGlue $($Info.SdkVersion))"
        Invoke-BenchmarkTool $Cmake (@('--build', $Info.Tree, '--config', 'Release', '--target', 'unit_tests') + $parallel)
        if ($script:BenchmarkToolCode) { $result.Detail = "unit_tests failed ($script:BenchmarkToolCode)"; return }

        # Only this process and the tools it starts are pinned, and only while the benchmarks run.
        if ($plan.Apply) {
            $previousAffinity = Set-BenchmarkAffinity $plan.Mask
            $pinned = $true
        }
        Write-BenchmarkSetup "Affinity: $(Format-BenchmarkAffinity $plan $pinned) ($($plan.Reason)); $($Topology.Description)"

        for ($run = 1; $run -le $Repeat; $run++) {
            $before = @(if (Test-Path -LiteralPath $results) { Get-ChildItem -LiteralPath $results -Filter '*.csv' -File | ForEach-Object { $_.FullName } })
            $environment = $null
            try { $environment = New-BenchmarkEnvironment $Info $Topology $plan $pinned $identity $Filter $Repeat } catch { Write-Output "NOTE: the environment of the run could not be recorded ($($_.Exception.Message))" }
            if ($Repeat -gt 1) { Write-Output "==> Benchmark run $run of $Repeat" }
            if ($expected -gt 0) { Write-Output "@@crackdown-bench|$expected" }
            Invoke-BenchmarkTool $Cmake (@('--build', $Info.Tree, '--config', 'Release', '--target', 'rextest_benchmark_all') + $parallel)
            if ($script:BenchmarkToolCode) { $result.Detail = "rextest_benchmark_all failed ($script:BenchmarkToolCode)"; return }

            $produced = @(Get-BenchmarkProduced $results $before)
            if ($produced.Count -ne 1) {
                $result.Detail = "expected one new benchmark CSV in $results, found $($produced.Count); an earlier CSV is never reused"
                Write-Output "ERROR: $($result.Detail)"
                return
            }
            $problems = @(Test-SdkBenchmarkCsv $produced[0].FullName $Info.SdkVersion $Info.Commit $started)
            if ($problems.Count) {
                foreach ($problem in $problems) { Write-Output "ERROR: $problem" }
                $result.Detail = "the benchmark CSV is not valid: $($problems[0])"
                return
            }
            New-Item -ItemType Directory -Force $Destination | Out-Null
            $dest = Join-Path $Destination "rexglue-sdk-v$($Info.SdkVersion)-$($produced[0].Name)"
            Copy-Item -LiteralPath $produced[0].FullName -Destination $dest
            if ((Get-FileHash -LiteralPath $dest).Hash -ne (Get-FileHash -LiteralPath $produced[0].FullName).Hash) {
                $result.Detail = "the copy $dest differs from the CSV that the benchmarks wrote"
                Write-Output "ERROR: $($result.Detail)"
                return
            }
            $xml = [IO.Path]::ChangeExtension($produced[0].FullName, 'xml')
            if (Test-Path -LiteralPath $xml -PathType Leaf) { Copy-Item -LiteralPath $xml -Destination ([IO.Path]::ChangeExtension($dest, 'xml')) }
            if ($environment) {
                Complete-BenchmarkEnvironment $environment $dest ([IO.Path]::ChangeExtension($dest, 'xml'))
                Write-BenchmarkEnvironment $environment (Get-SdkBenchmarkEnvironmentPath $dest)
            }
            $rows = @(Import-Csv -LiteralPath $dest).Count
            if ($kept.Count -and $rows -ne $result.Rows) {
                $result.Detail = "run $run lists $rows benchmarks, the first run listed $($result.Rows)"
                Write-Output "ERROR: $($result.Detail)"
                return
            }
            $kept.Add($dest)
            $result.Rows = $rows
            if ($Repeat -gt 1) { Write-Output "Run $run of ${Repeat}: $dest" }
            if ($expected -le 0) { $expected = $result.Rows }
        }
        $result.Status = 'passed'
    } finally {
        if ($pinned) { Restore-BenchmarkAffinity $previousAffinity }
        $restore = @('-DREXGLUE_BUILD_TESTS=OFF', '-UCMAKE_PROJECT_INCLUDE') + @(if ($Filter) { '-UREXTEST_BENCHMARK_FILTER' })
        $null = & $Cmake -S $Info.Source -B $Info.Tree @restore 2>&1
        if ($saved) { Restore-BuildEnvironment $saved }
        $result.Csvs = $kept.ToArray()
        if ($kept.Count) { $result.Csv = $kept[0] }
    }
    if ($result.Status -ne 'passed') { return }
    Write-BenchmarkFact 'csv' ($result.Csvs -join ';')
    Write-BenchmarkFact 'rows' "$($result.Rows)"
    foreach ($csv in $result.Csvs) { Write-Output "Benchmark CSV: $csv ($($result.Rows) benchmarks, validated)" }
}

# The Judge of the child run: its own exit code is not enough, the CSV files have to hold up. It reads the run's info from
# $script:BenchmarkJudged and its start from $script:BenchmarkJudgedAt, and leaves the files in $script:BenchmarkCsvs.
function Get-BenchmarkJudge {
    return {
        param($Step, [string]$Status)
        $info = $script:BenchmarkJudged
        if ($Step.Code -eq 78) {
            $line = @(Get-Content -LiteralPath $Step.Log -Encoding UTF8 | Where-Object { $_ -like 'BLOCKED:*' } | Select-Object -First 1)
            return @{ Status = 'blocked'; Detail = $(if ($line) { $line[0] -replace '^BLOCKED:\s*', '' } else { 'the SDK workspace cannot be measured' }) }
        }
        if ($Status -ne 'passed') { return }
        $csv = $script:Validation.Facts['csv']
        $script:Validation.Facts.Remove('csv')
        if (-not $csv) { return @{ Status = 'failed'; Detail = 'the run ended without reporting a benchmark CSV' } }
        $files = @($csv -split ';' | Where-Object { $_ })
        foreach ($file in $files) {
            $problems = @(Test-SdkBenchmarkCsv $file $info.SdkVersion $info.Commit $script:BenchmarkJudgedAt)
            if ($problems.Count) { return @{ Status = 'failed'; Detail = "the benchmark CSV is not valid: $($problems[0])" } }
        }
        foreach ($file in $files) { $script:Validation.Meta.Add("CSV: $file") }
        $script:BenchmarkCsvs = $files
        return @{ Status = 'passed'; Detail = '' }
    }
}

# Splits what -Baseline and -Compare take: one side is the files of one condition, joined by ; or ,
function ConvertTo-BenchmarkPaths([string[]]$Values) {
    return @($Values | ForEach-Object { $_ -split '[;,]' } | Where-Object { $_ } | ForEach-Object {
            [IO.Path]::GetFullPath($(if ([IO.Path]::IsPathRooted($_)) { $_ } else { Join-Path (Get-Location).Path $_ }))
        })
}

# Compares a baseline with a candidate and writes the report beside the candidate's CSV. Returns the summary and the report path.
function Write-BenchmarkComparison([string[]]$BaselineCsvs, [string[]]$CandidateCsvs, [string]$Directory, [string]$Stamp) {
    $report = Compare-SdkBenchmarkCsv $BaselineCsvs $CandidateCsvs
    New-Item -ItemType Directory -Force $Directory | Out-Null
    $path = Join-Path $Directory "comparison-$Stamp.md"
    $summary = @(Get-SdkBenchmarkSummary $report)
    $utf8 = New-Object Text.UTF8Encoding($false)
    [IO.File]::WriteAllLines($path, [string[]](@('# SDK benchmark comparison', '') + $summary + @('') + $report.Lines), $utf8)
    return [pscustomobject]@{ Path = $path; Summary = $summary; Report = $report }
}

# The lines of the final report of a compact run for a comparison: the verdict and where the report is.
function Get-BenchmarkComparisonNotes($Outcome) {
    $report = $Outcome.Report
    $culture = [Globalization.CultureInfo]::InvariantCulture
    $faster = @($report.Rows | Where-Object Verdict -eq 'faster').Count
    $slower = @($report.Rows | Where-Object Verdict -eq 'slower').Count
    $same = @($report.Rows | Where-Object Verdict -eq 'no difference').Count
    $lines = [Collections.Generic.List[string]]::new()
    if ($report.Compromised) {
        $lines.Add("COMPROMISED: the comparison cannot support conclusions - $($report.Reasons[0])")
        if ($report.Reasons.Count -gt 1) { $lines.Add("COMPROMISED: $($report.Reasons.Count - 1) more reason(s) in the report") }
        $lines.Add("Raw result: $faster faster, $slower slower, $same equal of $($report.Rows.Count); median ratio x$($report.MedianRatio.ToString('0.000', $culture))")
    } else {
        $lines.Add("Comparison: $($report.Rows.Count) benchmarks, $faster faster, $slower slower, $same equal")
    }
    $lines.Add("Comparison report: $($Outcome.Path)")
    return $lines.ToArray()
}

# What a compact run adds when its benchmarks are done: the comparison with the baseline, if any, as lines of the report, and
# the files of both sides for the share file.
function Complete-BenchmarkValidation([string[]]$Candidate, [string[]]$Baseline) {
    $comparison = ''
    if ($Candidate.Count -and $Baseline.Count) {
        $outcome = Write-BenchmarkComparison $Baseline $Candidate (Split-Path $Candidate[0] -Parent) (Get-Date -Format 'yyyyMMdd-HHmmss')
        foreach ($line in Get-BenchmarkComparisonNotes $outcome) { Add-ValidationNote $line }
        $comparison = $outcome.Path
    }
    Add-BenchmarkArtifacts $Candidate $Baseline $comparison
}

# Adds a run's files to the share file: its CSV, the XML of Catch2, the record of the conditions and, with a baseline, the
# baseline, its records and the comparison report.
function Add-BenchmarkArtifacts([string[]]$Candidate, [string[]]$Baseline, [string]$Comparison) {
    foreach ($csv in $Candidate) {
        Add-ValidationArtifact $csv
        Add-ValidationArtifact (Get-SdkBenchmarkEnvironmentPath $csv)
        Add-ValidationArtifact ([IO.Path]::ChangeExtension($csv, 'xml'))
    }
    foreach ($csv in $Baseline) {
        $name = Split-Path $csv -Leaf
        Add-ValidationArtifact $csv "baseline/$name"
        Add-ValidationArtifact (Get-SdkBenchmarkEnvironmentPath $csv) "baseline/$([IO.Path]::GetFileNameWithoutExtension($name)).environment.json"
        Add-ValidationArtifact ([IO.Path]::ChangeExtension($csv, 'xml')) "baseline/$([IO.Path]::GetFileNameWithoutExtension($name)).xml"
    }
    if ($Comparison) { Add-ValidationArtifact $Comparison }
}

# Process execution, memory-aware concurrency, group selection and run reporting for tools\test.ps1.
# Works in PowerShell 5.1 and 7.

# A captured child writes UTF-8, which is how its parent reads it.
if ($env:CRACKDOWN_VALIDATION_CHILD) { try { [Console]::OutputEncoding = New-Object Text.UTF8Encoding($false) } catch { $null = $_ } }

. (Join-Path $PSScriptRoot '_test_scheduler.ps1')
. (Join-Path $PSScriptRoot '_test_cache.ps1')

$script:MaxAutoBuildJobs = 8
$script:LowMemoryThresholdMB = 4096
$script:ReserveMemoryMB = 2048
$script:MemoryPerBuildJobMB = 1536

function Write-Step([string]$Text) { Write-Host "==> $Text" -ForegroundColor Cyan }
function Write-Ok([string]$Text)   { Write-Host "  [ok]   $Text" -ForegroundColor Green }
function Write-Warn([string]$Text) { Write-Host "  [warn] $Text" -ForegroundColor Yellow }

function Format-ExitCode([long]$Code) {
    'exit code {0}, 0x{1:X8}' -f $Code, [uint32]($Code -band 0xFFFFFFFFL)
}

function Skipped([string]$Reason) { [pscustomobject]@{ Code = 0; Skip = $Reason; Lines = @(); Hidden = @(); Shown = @() } }

# Set when tools\test.ps1 runs as the captured child of a compact run: every group gets its own log there and reports its
# result as a "@@crackdown-" line that the parent run collects.
$script:SuiteLogDir = ''

function Enable-ValidationMarkers([string]$Directory) {
    $script:SuiteLogDir = if ($Directory) { Join-Path $Directory 'windows' } else { '' }
    if ($script:SuiteLogDir) { New-Item -ItemType Directory -Force -Path $script:SuiteLogDir | Out-Null }
}

function Get-SuiteLogPath([string]$Name) {
    if (-not $script:SuiteLogDir -or -not $Name) { return '' }
    return Join-Path $script:SuiteLogDir ((($Name -replace '[^A-Za-z0-9._-]+', '_').Trim('_')) + '.log')
}

function Write-Marker([string]$Line) {
    if (-not $script:SuiteLogDir) { return }
    if ((Get-Variable Progress -Scope Script -ErrorAction SilentlyContinue) -and $script:Progress) { Clear-ProgressLine $script:Progress }
    Write-Host $Line
}

function Write-ResultMarker([string]$Status, $Seconds, [string]$Name, [string]$Detail = '') {
    Write-Marker ([string]::Format([Globalization.CultureInfo]::InvariantCulture, '@@crackdown-result|{0}|{1}|{2:0.#}|{3}|{4}|{5}',
            'windows', $Status, [double]$Seconds, $Name, (Get-SuiteLogPath $Name), ($Detail -replace '[\r\n|]+', ' ')))
}

# A group may take four times its expected duration, and never less than half an hour, before it is stopped.
function Get-TestLimit($Test) {
    $override = 0
    if ([int]::TryParse("$env:CRACKDOWN_TEST_TIMEOUT_SECONDS", [ref]$override) -and $override -gt 0) { return $override }
    return [Math]::Max(1800, 4 * [int]$Test.Nominal)
}
$script:NativeLimit = 0

function Test-Step(
    [string]$Title,
    [string]$Exe = '',
    [string]$Script = '',
    [string]$Target = '',
    [string]$Kind = 'pure',
    [string[]]$Groups = @(),
    [switch]$Capture,
    [switch]$Quiet,
    [switch]$Manual,
    [string]$ManualReason = '',
    [string]$SkipReason = '',
    [string]$BlockedReason = '',
    [scriptblock]$Block = $null,
    [scriptblock]$Command = $null,
    [string]$Key = '',
    [string[]]$Arguments = @(),
    $Nominal = $null
) {
    $resolvedTarget = if ($Target) { $Target } elseif ($Exe) { $Exe } else { '' }
    [pscustomobject]@{
        Title = $Title; Exe = $Exe; Script = $Script; Target = $resolvedTarget
        Kind = $Kind; Groups = @($Groups); Capture = [bool]$Capture; Quiet = [bool]$Quiet
        Manual = [bool]$Manual; ManualReason = $ManualReason; SkipReason = $SkipReason; BlockedReason = $BlockedReason
        Block = $Block; Command = $Command; Key = $Key; Arguments = @($Arguments)
        Nominal = $Nominal; Platform = 'windows'
    }
}

function Get-TestName($Test) {
    if ($Test.Key) { return $Test.Key }
    if ($Test.Exe) { return $Test.Exe }
    if ($Test.Script) { return $Test.Script }
    return $Test.Title
}

function Test-ValidRegex([string]$Pattern) {
    if ([string]::IsNullOrEmpty($Pattern)) { return $true }
    try { $null = [regex]::new($Pattern); return $true } catch { return $false }
}

# Words and comma lists are alternatives, so a filter never needs a pipe that a shell, wsl.exe or a script argument could
# take for a command separator: 'a b', 'a,b' and 'a|b' select the same tests. A filter with a repetition count is a regex.
function ConvertTo-TestFilter([string]$Filter) {
    if (-not $Filter -or $Filter -match '[{}]') { return $Filter }
    return (@($Filter -split '[,\s]+' | Where-Object { $_ }) -join '|')
}

function Select-TestSteps($Catalog, [string[]]$ValidGroups, [string]$Group = '', [string]$Filter = '', [switch]$IncludeManual) {
    $Filter = ConvertTo-TestFilter $Filter
    if (-not (Test-ValidRegex $Filter)) {
        throw "Invalid -Filter regex '$Filter'"
    }
    $selected = @($Catalog)
    if ($Group) {
        $g = $Group.Trim().ToLowerInvariant()
        if ($ValidGroups -notcontains $g) {
            throw "Unknown test group '$Group'. Valid groups: $($ValidGroups -join ', ')"
        }
        if ($g -ne 'all') {
            $selected = @($selected | Where-Object { $_.Groups -contains $g })
        }
    }
    if ($Filter) {
        $selected = @($selected | Where-Object {
            (Get-TestName $_) -match $Filter -or $_.Title -match $Filter
        })
    }
    if (-not $IncludeManual) {
        # Manual/graphical steps stay in the list so they are explicitly reported as SKIPPED, never silently dropped or auto-executed.
        foreach ($step in $selected) {
            if ($step.Manual -and -not $step.ManualReason) {
                $step.ManualReason = 'manual/graphical test: requires explicit manual execution'
            }
        }
    }
    return @($selected)
}

$script:QuietLines = '^(PASS|FAIL|OK |FAILED|SKIPPED|BLOCKED|GROUP\||\[[0-9]+\]|.*passed \(|.*checks, )'

function ConvertTo-ArgumentString([string[]]$Arguments) {
    ($Arguments | ForEach-Object {
        if ($_ -match '[\s"]' -or $_ -eq '') { '"' + ($_ -replace '(\\*)"', '$1$1\"' -replace '(\\+)$', '$1$1') + '"' } else { $_ }
    }) -join ' '
}

$script:LiveNative = New-Object System.Collections.Generic.List[object]

function Start-Native([string]$File, [string[]]$Arguments = @(), [bool]$Quiet = $false, [string]$WorkingDirectory = '', [string]$Group = '', [bool]$Buffered = $false, [int]$Seconds = 0, [scriptblock]$OnLine = $null) {
    $info = New-Object System.Diagnostics.ProcessStartInfo
    $info.FileName = $File
    if ($WorkingDirectory) { $info.WorkingDirectory = $WorkingDirectory }
    $info.Arguments = ConvertTo-ArgumentString $Arguments
    $info.UseShellExecute = $false
    $info.RedirectStandardInput = $true
    $info.RedirectStandardOutput = $true
    $info.RedirectStandardError = $true
    $info.CreateNoWindow = $true
    $info.EnvironmentVariables['CRACKDOWN_TEST_PROGRESS'] = '1'
    $job = [pscustomobject]@{
        Process = $null; Readers = @(); Pending = @($null, $null); Quiet = $Quiet
        Buffered = $Buffered; Group = $Group; VisiblePass = $false
        Lines = (New-Object System.Collections.Generic.List[string])
        Hidden = (New-Object System.Collections.Generic.List[string])
        Shown = (New-Object System.Collections.Generic.List[string])
        Log = $null; Limit = $Seconds; Clock = [Diagnostics.Stopwatch]::StartNew(); TimedOut = $false; StoppedAt = 0.0; OnLine = $OnLine
    }
    $logPath = Get-SuiteLogPath $Group
    if ($logPath) {
        $stream = New-Object IO.FileStream($logPath, [IO.FileMode]::Append, [IO.FileAccess]::Write, [IO.FileShare]::ReadWrite)
        $job.Log = New-Object IO.StreamWriter($stream, (New-Object Text.UTF8Encoding($false)))
        $job.Log.AutoFlush = $true
    }
    try {
        $job.Process = [System.Diagnostics.Process]::Start($info)
        $job.Process.StandardInput.Close()
    }
    catch {
        $job.Lines.Add("could not start ${File}: $($_.Exception.Message)")
        $job.Hidden.Add($job.Lines[0])
        if ($job.Log) { $job.Log.WriteLine($job.Lines[0]); $job.Log.Dispose(); $job.Log = $null }
        return $job
    }
    $job.Readers = @($job.Process.StandardOutput, $job.Process.StandardError)
    $job.Pending = @($job.Readers[0].ReadLineAsync(), $job.Readers[1].ReadLineAsync())
    $script:LiveNative.Add($job)
    return $job
}

function Add-NativeLine($Job, [string]$Line) {
    if ($Job.OnLine) { & $Job.OnLine $Line; return }
    $child = ConvertFrom-ChildProgress $Line
    if ($child) {
        $null = Set-ProgressChecks $script:Progress $script:Clock.Elapsed.TotalSeconds $child.Checks $child.Expected $child.Estimate $child.Detail $Job.Group
        return
    }
    # A suite's own output is never taken for a result line of this run.
    if ($script:SuiteLogDir -and $Line.StartsWith('@@crackdown-')) { $Line = " $Line" }
    if ($Job.Log) { $Job.Log.WriteLine($Line) }
    $Job.Lines.Add($Line)
    if ($Job.Quiet -and $Line -cnotmatch $script:QuietLines) { $Job.Hidden.Add($Line); return }
    if ($Line.Trim() -cmatch '^PASS(\b|:|$)') { $Job.VisiblePass = $true }
    if ($Job.Buffered) { $Job.Shown.Add($Line); return }
    Clear-ProgressLine $script:Progress
    Write-Host $Line
}

function Read-Native($Job) {
    foreach ($slot in 0, 1) {
        for ($count = 0; $count -lt 500 -and $Job.Pending[$slot] -and $Job.Pending[$slot].IsCompleted; $count++) {
            $line = $Job.Pending[$slot].Result
            if ($null -eq $line) { $Job.Pending[$slot] = $null; break }
            $Job.Pending[$slot] = $Job.Readers[$slot].ReadLineAsync()
            Add-NativeLine $Job $line
        }
    }
    if ($Job.TimedOut) { return $Job.Clock.Elapsed.TotalSeconds - $Job.StoppedAt -lt 10 -and [bool]($Job.Pending[0] -or $Job.Pending[1]) }
    if ($Job.Limit -gt 0 -and $Job.Process -and $Job.Clock.Elapsed.TotalSeconds -ge $Job.Limit -and ($Job.Pending[0] -or $Job.Pending[1])) {
        $Job.TimedOut = $true
        $Job.StoppedAt = $Job.Clock.Elapsed.TotalSeconds
        Add-NativeLine $Job "TIMEOUT: no result within $($Job.Limit) s; the process and what it started were stopped"
        Stop-NativeTree $Job.Process
    }
    return [bool]($Job.Pending[0] -or $Job.Pending[1])
}

# The process and everything it started, so a stopped group never leaves test processes behind.
function Stop-NativeTree($Process) {
    try { if (-not $Process.HasExited) { & taskkill.exe /PID $Process.Id /T /F *> $null } } catch { $null = $_ }
    try { if (-not $Process.HasExited) { $Process.Kill() } } catch { $null = $_ }
}

function Complete-Native($Job) {
    $code = -1
    if ($Job.Process) {
        $Job.Process.WaitForExit()
        $code = $Job.Process.ExitCode
        $Job.Process.Dispose()
        $null = $script:LiveNative.Remove($Job)
    }
    if ($Job.Log) { $Job.Log.Dispose(); $Job.Log = $null }
    if ($Job.TimedOut -and $code -eq 0) { $code = 1 }
    [pscustomobject]@{ Code = $code; Skip = ''; Lines = $Job.Lines.ToArray(); Hidden = $Job.Hidden.ToArray(); Shown = $Job.Shown.ToArray(); Streamed = $true; VisiblePass = [bool]$Job.VisiblePass; TimedOut = $Job.TimedOut }
}

function Stop-LiveNative {
    foreach ($job in $script:LiveNative.ToArray()) {
        try { Stop-NativeTree $job.Process } catch { $null = $_ }
        if ($job.Log) { $job.Log.Dispose(); $job.Log = $null }
    }
    $script:LiveNative.Clear()
}

function Invoke-Native([string]$File, [string[]]$Arguments = @(), [bool]$Quiet = $false, [string]$WorkingDirectory = '') {
    $job = Start-Native $File $Arguments $Quiet $WorkingDirectory $script:Progress.Foreground $false $script:NativeLimit
    while (Read-Native $job) {
        $active = @($job.Pending | Where-Object { $_ })
        $null = [System.Threading.Tasks.Task]::WaitAny([System.Threading.Tasks.Task[]]$active, 500)
        $null = Update-Progress $script:Progress $script:Clock.Elapsed.TotalSeconds
    }
    return Complete-Native $job
}

function Get-NativeCommand($Test) {
    if ($Test.Command) { return (& $Test.Command) }
    if ($Test.Script) {
        $shell = (Get-Process -Id $PID).Path
        return [pscustomobject]@{
            Skip = ''; File = $shell
            Arguments = @('-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $script:RepoRoot $Test.Script)) + $Test.Arguments
        }
    }
    $dir = if ($Test.Kind -eq 'runtime') { $script:RuntimeBuildDir } else { $script:PureBuildDir }
    $exePath = Join-Path $dir "$($Test.Exe).exe"
    return [pscustomobject]@{ Skip = ''; File = $exePath; Arguments = $Test.Arguments }
}

function Complete-Test($Test, $Run) {
    $name = Get-TestName $Test
    if ($Test.Block -or $Test.Command -or $Test.Capture) { $script:captured[$name] = $Run.Lines }
    $state = 'PASS'
    if ($Run.Code -eq 78) {
        $state = 'BLOCKED'
        $reasonLine = @($Run.Lines | Where-Object { $_ -match '^BLOCKED:' } | Select-Object -First 1)
        $reason = if ($reasonLine.Count -gt 0) { ($reasonLine[0] -replace '^BLOCKED:\s*', '') } else { 'blocked by host environment (exit code 78)' }
        if ($null -eq (Get-Variable -Name blocked -Scope Script -ErrorAction SilentlyContinue)) { $script:blocked = @{} }
        $script:blocked[$name] = $reason
        $script:exitCodes[$name] = $Run.Code
    } elseif ($Run.Code -ne 0) {
        $state = 'FAIL'
        $script:failed.Add($name)
        $script:exitCodes[$name] = $Run.Code
    }
    $checks = Get-FinalCheckCount @($Run.Lines)
    Complete-ProgressGroup $script:Progress $state $script:Clock.Elapsed.TotalSeconds $checks $name
    $seconds = (Get-ProgressGroup $script:Progress $name).Seconds
    $null = Add-TimingSample $script:History (Get-TimingKey $Test.Platform $script:mode $name) $state $seconds $checks
    if ($state -eq 'PASS') { $null = Save-GroupResult $Test $seconds $checks }
    if ($script:SuiteLogDir) {
        $logPath = Get-SuiteLogPath $name
        if (-not (Test-Path -LiteralPath $logPath)) { [IO.File]::WriteAllLines($logPath, [string[]]@($Run.Lines), (New-Object Text.UTF8Encoding($false))) }
        $status = 'passed'
        $detail = ''
        if ($state -eq 'BLOCKED') { $status = 'blocked'; $detail = $script:blocked[$name] }
        elseif ($Run.Code -ne 0) {
            $unsigned = [uint32]($Run.Code -band 0xFFFFFFFFL)
            $status = if ($Run.PSObject.Properties['TimedOut'] -and $Run.TimedOut) { 'timeout' }
                      elseif ($unsigned -ge [uint32]3221225472 -or $unsigned -eq [uint32]2147483651) { 'crashed' } else { 'failed' }
            $detail = Format-ExitCode $Run.Code
        }
        Write-ResultMarker $status $seconds $name $detail
    }
    if ($seconds -ge 30) { $null = Save-TestHistory $script:History }
}

function Write-TestResult($Test, $Run) {
    Clear-ProgressLine $script:Progress
    if ($Run.Skip) { Write-Host "    SKIPPED: $($Run.Skip)" -ForegroundColor Yellow; return }
    $name = Get-TestName $Test
    if ($Run.Code -eq 78) {
        $reason = if ($script:blocked -and $script:blocked.ContainsKey($name)) { $script:blocked[$name] } else { 'blocked by host environment' }
        Write-Host "    BLOCKED: $reason" -ForegroundColor Yellow
        return
    }
    if ($Run.Code -ne 0 -and $Run.PSObject.Properties['Hidden']) {
        foreach ($line in @($Run.Hidden)) { Write-Host $line }
    }
    if ($Run.Code -ne 0) { Write-Host "    FAIL: $name ($(Format-ExitCode $Run.Code))" -ForegroundColor Red }
    elseif (-not ($Run.PSObject.Properties['VisiblePass'] -and $Run.VisiblePass)) {
        Write-Host '    PASS' -ForegroundColor Green
    }
}

function Invoke-Test($Test) {
    $name = Get-TestName $Test
    Start-ProgressGroup $script:Progress $name $script:Clock.Elapsed.TotalSeconds
    Write-Marker "@@crackdown-running|$name"
    if ($Test.BlockedReason) {
        # A prerequisite the runner cannot prepare: the group is not run and the run cannot be a success.
        if ($null -eq (Get-Variable -Name blocked -Scope Script -ErrorAction SilentlyContinue)) { $script:blocked = @{} }
        $script:blocked[$name] = $Test.BlockedReason
        Complete-ProgressGroup $script:Progress 'BLOCKED' $script:Clock.Elapsed.TotalSeconds $null $name
        Write-ResultMarker 'blocked' 0 $name $Test.BlockedReason
        Write-TestResult $Test ([pscustomobject]@{ Code = 78; Skip = '' })
        return
    }
    if ($Test.Manual -or $Test.SkipReason) {
        $reason = if ($Test.Manual) {
            if ($Test.ManualReason) { $Test.ManualReason } else { 'manual/graphical test' }
        } else {
            $Test.SkipReason
        }
        $run = Skipped $reason
        $script:skipped[$name] = $reason
        Complete-ProgressGroup $script:Progress 'SKIPPED' $script:Clock.Elapsed.TotalSeconds $null $name
        Write-ResultMarker 'skipped' 0 $name $reason
        Write-TestResult $Test $run
        return
    }
    $decision = Resolve-GroupCache $Test (Get-GroupSchedule $Test $name)
    if ($decision.Cached) { Complete-CachedGroup $Test $decision; return }
    Write-Step "Running $($Test.Title)"
    Write-CacheReason $decision
    $script:NativeLimit = Get-TestLimit $Test
    try {
        if ($Test.Block) { $run = & $Test.Block }
        else {
            $command = Get-NativeCommand $Test
            $run = if ($command.Skip) { $command } else { Invoke-Native $command.File $command.Arguments $Test.Quiet }
        }
    } catch {
        $errMsg = "runner error: $($_.Exception.Message)"
        $run = [pscustomobject]@{ Code = 1; Skip = ''; Lines = @($errMsg); Hidden = @($errMsg); Shown = @(); VisiblePass = $false }
    } finally { $script:NativeLimit = 0 }
    if ($run -is [hashtable]) { $run = [pscustomobject]$run }
    if ($run.Skip) {
        $script:skipped[$name] = $run.Skip
        Complete-ProgressGroup $script:Progress 'SKIPPED' $script:Clock.Elapsed.TotalSeconds $null $name
        Write-ResultMarker 'skipped' 0 $name $run.Skip
    } else {
        Complete-Test $Test $run
    }
    Write-TestResult $Test $run
}

$script:TestWorkers = 1
$script:TestFreeMemoryMB = $null
$script:cached = @{}

function Test-GroupNotRun($Test) { return [bool]($Test.BlockedReason -or $Test.Manual -or $Test.SkipReason) }

function Start-GroupProcess($Test) {
    $name = Get-TestName $Test
    Start-ProgressGroup $script:Progress $name $script:Clock.Elapsed.TotalSeconds -Background
    Write-Marker "@@crackdown-running|$name"
    $command = Get-NativeCommand $Test
    if ($command.Skip) { return [pscustomobject]@{ Test = $Test; Name = $name; Job = $null; Run = $command } }
    $job = Start-Native $command.File $command.Arguments $Test.Quiet '' $name $true (Get-TestLimit $Test)
    return [pscustomobject]@{ Test = $Test; Name = $name; Job = $job; Run = $null }
}

# A group whose passing result of the same fingerprint is reused: reported as CACHED PASS, never as run now, and kept out of the timing history.
function Complete-CachedGroup($Test, $Decision) {
    $name = Get-TestName $Test
    $record = $Decision.Record
    $now = $script:Clock.Elapsed.TotalSeconds
    Start-ProgressGroup $script:Progress $name $now
    Write-Marker "@@crackdown-running|$name"
    Write-Step "Running $($Test.Title)"
    $script:cached[$name] = $record
    $checks = if ($null -ne $record.checks) { [int]$record.checks } else { $null }
    Complete-ProgressGroup $script:Progress 'CACHED' $now $checks $name
    $when = if ($record.createdText) { $record.createdText } else { 'an earlier run' }
    $note = "passed $when in $($record.seconds) s with the same program, tree and settings"
    if ($script:SuiteLogDir) {
        $logPath = Get-SuiteLogPath $name
        if (-not (Test-Path -LiteralPath $logPath)) { [IO.File]::WriteAllText($logPath, "CACHED PASS: $note (not run in this run)`r`n", (New-Object Text.UTF8Encoding($false))) }
        Write-ResultMarker 'cached' 0 $name $note
    }
    Clear-ProgressLine $script:Progress
    Write-Host "    CACHED PASS: $note" -ForegroundColor Cyan
}

# The same bookkeeping as Invoke-Test, for a group that ran beside others: its lines are written together, once it is over.
function Complete-GroupProcess($Slot) {
    $run = if ($Slot.Job) { Complete-Native $Slot.Job } else { $Slot.Run }
    Clear-ProgressLine $script:Progress
    Write-Step "Running $($Slot.Test.Title)"
    if ($script:CacheDecisions.ContainsKey($Slot.Name)) { Write-CacheReason $script:CacheDecisions[$Slot.Name] }
    if ($Slot.Job) { foreach ($line in @($run.Shown)) { Write-Host $line } }
    if ($run.Skip) {
        $script:skipped[$Slot.Name] = $run.Skip
        Complete-ProgressGroup $script:Progress 'SKIPPED' $script:Clock.Elapsed.TotalSeconds $null $Slot.Name
        Write-ResultMarker 'skipped' 0 $Slot.Name $run.Skip
    } else {
        Complete-Test $Slot.Test $run
    }
    Write-TestResult $Slot.Test $run
}

function Invoke-TestListInParallel($Tests) {
    $index = 0
    $queue = New-Object System.Collections.Generic.List[object]
    foreach ($test in $Tests) {
        $name = Get-TestName $test
        if (Test-GroupNotRun $test) { Invoke-Test $test; continue }
        $decision = Resolve-GroupCache $test (Get-GroupSchedule $test $name)
        if ($decision.Cached) { Complete-CachedGroup $test $decision; continue }
        $group = Get-ProgressGroup $script:Progress $name
        $estimate = if ($group -and $null -ne $group.Estimate) { [double]$group.Estimate } else { 30.0 }
        $queue.Add((New-QueuedGroup $name $index (Get-GroupSchedule $test $name) $estimate $test))
        $index++
    }
    $running = New-Object System.Collections.Generic.List[object]
    while ($queue.Count -or $running.Count) {
        while ($running.Count -lt $script:TestWorkers) {
            $next = Select-NextGroup $queue.ToArray() @($running | ForEach-Object { $_.Entry }) $script:TestFreeMemoryMB
            if (-not $next -and -not $running.Count -and $queue.Count) { $next = $queue[0] }
            if (-not $next) { break }
            $null = $queue.Remove($next)
            if ($next.Alone) { Invoke-Test $next.Test; continue }
            $slot = Start-GroupProcess $next.Test
            $slot | Add-Member -NotePropertyName Entry -NotePropertyValue $next
            $running.Add($slot)
        }
        foreach ($slot in $running.ToArray()) {
            $alive = if ($slot.Job) { Read-Native $slot.Job } else { $false }
            if ($alive) { continue }
            $null = $running.Remove($slot)
            Complete-GroupProcess $slot
        }
        if (-not $running.Count) { continue }
        $pending = @($running | ForEach-Object { if ($_.Job) { $_.Job.Pending } } | Where-Object { $_ })
        if ($pending.Count) { $null = [System.Threading.Tasks.Task]::WaitAny([System.Threading.Tasks.Task[]]$pending, 200) } else { Start-Sleep -Milliseconds 50 }
        $null = Update-Progress $script:Progress $script:Clock.Elapsed.TotalSeconds
    }
}

function Invoke-TestList($Tests) {
    Write-Marker "@@crackdown-plan|$(@($Tests).Count)"
    if ($script:TestWorkers -gt 1) { Invoke-TestListInParallel $Tests; return }
    foreach ($test in $Tests) { Invoke-Test $test }
}

# What the compact run reports besides the group results: warnings, times and the comparison with the last comparable run.
function Write-RunFacts([double]$Now, [double]$ExecSeconds, $Previous) {
    if (-not $script:SuiteLogDir) { return }
    $invariant = [cultureinfo]::InvariantCulture
    Write-Marker "@@crackdown-fact|warnings|$($script:BuildWarnings)"
    Write-Marker "@@crackdown-fact|linker_warnings|$($script:BuildLinkerWarnings)"
    Write-Marker ('@@crackdown-fact|build_seconds|{0}' -f ([double]$script:BuildSeconds).ToString('0.0', $invariant))
    Write-Marker ('@@crackdown-fact|exec_seconds|{0}' -f ([double]$ExecSeconds).ToString('0.0', $invariant))
    if ($null -ne $Previous -and $Previous.seconds -ge $script:ProgressMinBase) {
        Write-Marker ('@@crackdown-fact|previous|{0} on {1} ({2})' -f (Format-Elapsed $Previous.seconds), $Previous.at, (Format-Change $ExecSeconds $Previous.seconds))
    }
    $index = 0
    $regressions = Get-Regressions $script:Progress
    foreach ($group in @($regressions | Select-Object -First 3)) {
        $index++
        Write-Marker ('@@crackdown-fact|regression{0}|{1} took {2}, usually {3}; not a failure' -f $index, $group.Name, (Format-Elapsed $group.Seconds), (Format-Elapsed $group.Estimate))
    }
}

function Write-RunReport([bool]$Finished) {
    $now = $script:Clock.Elapsed.TotalSeconds
    $execSeconds = ConvertTo-SafeSeconds ($now - $script:Progress.RunStart)
    $runKey = $script:mode + $(if ($script:skipped.Count) { '|without ' + (@($script:skipped.Keys | Sort-Object) -join ', ') } else { '' })
    $previous = if ($Finished) { Get-PreviousRun $script:History $runKey } else { $null }
    foreach ($line in (Format-TimingReport $script:Progress $now 0 $previous)) {
        if ($line -like 'WARNING:*') { Write-Host $line -ForegroundColor Yellow } else { Write-Host $line }
    }
    Write-RunFacts $now $execSeconds $previous
    Write-Host "Configure and build time: $(Format-Elapsed $script:BuildSeconds)"
    Write-Host "Total wall-clock time:    $(Format-Elapsed $now)"
    if (-not $Finished) { Write-Host 'Run interrupted before the last group finished.' -ForegroundColor Yellow }
    $complete = $Finished -and $script:failed.Count -eq 0
    $null = Add-RunSample $script:History $runKey $complete $execSeconds ($script:Progress.Total - $script:skipped.Count)
    $null = Save-TestHistory $script:History
    if ($script:History.SaveProblem) { Write-Host "Timing history: not saved ($($script:History.SaveProblem))" -ForegroundColor Yellow }
    if ($script:History.Problem) { Write-Host "Timing history: the file was $($script:History.Problem), so this run started without it ($($script:History.Path))" -ForegroundColor Yellow }
}

# Runs a tool and passes its lines on as they arrive, merged stdout and stderr; returns the exit code.
function Invoke-StreamedTool([string]$File, [string[]]$Arguments, [scriptblock]$OnLine, [int]$Seconds = 0) {
    $job = Start-Native $File $Arguments $false '' '' $false $Seconds $OnLine
    while (Read-Native $job) {
        $active = @($job.Pending | Where-Object { $_ })
        if ($active.Count) { $null = [System.Threading.Tasks.Task]::WaitAny([System.Threading.Tasks.Task[]]$active, 200) }
    }
    return (Complete-Native $job).Code
}

# The Windows tar: a POSIX tar first on PATH (Git Bash) reads "E:" in the archive path as a remote host.
function Get-ArchiveTar {
    if ($env:SystemRoot) {
        $windowsTar = Join-Path $env:SystemRoot 'System32\tar.exe'
        if (Test-Path -LiteralPath $windowsTar) { return $windowsTar }
    }
    return 'tar'
}

# Validates Windows and Linux ReXGlue patch series and ensures Lote 1 (0105-0112) and Lote 2 (0113-0118) patches are present.
function Test-PatchSeriesApplication(
    [string]$SourceRepo,
    [string]$BaselineCommit,
    [object[]]$Patches,
    [string]$Platform,
    [string]$TempRoot,
    [string]$RepoRoot,
    [switch]$Strict,
    [scriptblock]$Verify = $null
) {
    $result = [pscustomobject]@{ Code = 0; Applied = 0; Total = $Patches.Count; Detail = '' }
    if (-not (Test-Path -LiteralPath (Join-Path $SourceRepo '.git'))) {
        $result.Code = 78
        $result.Detail = "BLOCKED: SDK source repository missing at '$SourceRepo'; cannot verify sequential $Platform patch application"
        return $result
    }
    $sourceArgs = @('-C', $SourceRepo)
    if ($Strict) {
        $gitDir = (Resolve-Path -LiteralPath (Join-Path $SourceRepo '.git')).ProviderPath
        $sourceArgs = @("--git-dir=$gitDir")
    }
    $head = "$(& git @sourceArgs rev-parse HEAD 2>&1)".Trim()
    if ($LASTEXITCODE -ne 0) {
        $result.Code = 1
        $result.Detail = "FAIL: git rev-parse HEAD failed in '$SourceRepo': $head"
        return $result
    }
    if ($BaselineCommit -and $head -ne $BaselineCommit) {
        $result.Code = 1
        $result.Detail = "FAIL: '$SourceRepo' is at $head, expected pinned commit $BaselineCommit"
        return $result
    }

    $stageId = "crackdown-patch-check-$Platform-$PID-$([Guid]::NewGuid().ToString('N').Substring(0, 8))"
    $stageDir = Assert-SafeIsolatedPath (Join-Path $TempRoot $stageId) $TempRoot $RepoRoot
    $tarFile = Assert-SafeIsolatedPath (Join-Path $TempRoot "$stageId.tar") $TempRoot $RepoRoot
    New-Item -ItemType Directory -Path $stageDir | Out-Null
    $applyArgs = @('-C', $stageDir, 'apply')
    if ($Strict) { $applyArgs += '--whitespace=error' }
    $oldCeiling = $env:GIT_CEILING_DIRECTORIES
    $oldEap = $ErrorActionPreference
    try {
        $ErrorActionPreference = 'Continue'
        $archiveOut = & git @sourceArgs archive --format=tar --output $tarFile $head 2>&1
        if ($LASTEXITCODE -ne 0) {
            $result.Code = 1
            $result.Detail = "FAIL: git archive failed for $Platform staging: $($archiveOut -join ' ')"
            return $result
        }
        $tar = Get-ArchiveTar
        $tarOut = & $tar -xf $tarFile -C $stageDir 2>&1
        if ($LASTEXITCODE -ne 0) {
            $result.Code = 1
            $result.Detail = "FAIL: tar extract failed for $Platform staging: $($tarOut -join ' ')"
            return $result
        }
        $env:GIT_CEILING_DIRECTORIES = (Resolve-Path -LiteralPath $TempRoot).Path
        # git archive leaves submodules empty; the ones a patch of the series touches are staged at their pinned commit.
        $patched = @($Patches | ForEach-Object { Select-String -LiteralPath $_.Path -Pattern '^diff --git a/\S+ b/(\S+)$' } |
            ForEach-Object { $_.Matches[0].Groups[1].Value })
        foreach ($entry in @(& git @sourceArgs ls-tree -r $head 2>&1)) {
            if ("$entry" -notmatch '^160000 commit ([0-9a-f]{40})\t(.+)$') { continue }
            $subSha = $Matches[1]
            $subPath = $Matches[2]
            if (-not @($patched | Where-Object { $_.StartsWith("$subPath/") })) { continue }
            $subRepo = Join-Path $SourceRepo $subPath
            $subTar = Assert-SafeIsolatedPath (Join-Path $TempRoot "$stageId-sub.tar") $TempRoot $RepoRoot
            $subDir = Assert-SafeIsolatedPath (Join-Path $stageDir $subPath) $stageDir $RepoRoot
            if (-not (Test-Path -LiteralPath (Join-Path $subRepo '.git'))) {
                $result.Code = 78
                $result.Detail = "BLOCKED: submodule $subPath is not checked out in '$SourceRepo'; cannot stage the $Platform series"
                return $result
            }
            New-Item -ItemType Directory -Force -Path $subDir | Out-Null
            $subOut = & git -C $subRepo archive --format=tar --output $subTar $subSha 2>&1
            if ($LASTEXITCODE -eq 0) { $subOut = & $tar -xf $subTar -C $subDir 2>&1 }
            $subExit = $LASTEXITCODE
            if (Test-Path -LiteralPath $subTar) { Remove-Item -LiteralPath $subTar -Force }
            if ($subExit -ne 0) {
                $result.Code = 1
                $result.Detail = "FAIL: staging submodule $subPath for $Platform failed: $($subOut -join ' ')"
                return $result
            }
        }
        foreach ($p in $Patches) {
            $checkOut = & git @applyArgs --check $p.Path 2>&1
            if ($LASTEXITCODE -ne 0) {
                $result.Code = 1
                $result.Detail = "FAIL: $Platform patch $($p.Name) failed git apply --check after $($result.Applied)/$($Patches.Count): $($checkOut -join ' ')"
                return $result
            }
            $applyOut = & git @applyArgs $p.Path 2>&1
            if ($LASTEXITCODE -ne 0) {
                $result.Code = 1
                $result.Detail = "FAIL: $Platform patch $($p.Name) failed git apply: $($applyOut -join ' ')"
                return $result
            }
            $result.Applied++
        }
        $result.Detail = "Sequential $Platform patch application: $($result.Applied)/$($Patches.Count) patches applied cleanly"
        if ($Verify) {
            $ErrorActionPreference = 'Stop'
            & $Verify $stageDir $Platform
        }
        return $result
    } finally {
        $ErrorActionPreference = $oldEap
        $env:GIT_CEILING_DIRECTORIES = $oldCeiling
        if (Test-Path -LiteralPath $tarFile) {
            $safeTar = Assert-SafeIsolatedPath $tarFile $TempRoot $RepoRoot
            if ($Strict) {
                Remove-Item -LiteralPath $safeTar -Force -ErrorAction Stop
            } else {
                Remove-Item -LiteralPath $safeTar -Force -ErrorAction SilentlyContinue
            }
        }
        if (Test-Path -LiteralPath $stageDir) {
            $safeDir = Assert-SafeIsolatedPath $stageDir $TempRoot $RepoRoot
            if ($Strict) {
                $pending = [Collections.Generic.Stack[string]]::new()
                $pending.Push($safeDir)
                while ($pending.Count) {
                    foreach ($entry in (Get-ChildItem -LiteralPath $pending.Pop() -Force)) {
                        if (($entry.Attributes -band [IO.FileAttributes]::ReparsePoint) -or
                            $entry.Name -in '.git', '.claude') {
                            throw "Unexpected protected entry in patch test workspace: $($entry.FullName)"
                        }
                        if ($entry.PSIsContainer) { $pending.Push($entry.FullName) }
                    }
                }
            }
            if ($Strict) {
                Remove-Item -LiteralPath $safeDir -Recurse -Force -ErrorAction Stop
            } else {
                Remove-Item -LiteralPath $safeDir -Recurse -Force -ErrorAction SilentlyContinue
            }
        }
    }
}

# The setting aliases the patches add: the stored name and the key it points at.
function Get-PatchSettingAliases($Patches) {
    foreach ($patch in $Patches) {
        $inAliases = $false
        foreach ($line in [IO.File]::ReadAllLines($patch.Path)) {
            if ($line.StartsWith('diff --git ')) { $inAliases = $line.EndsWith(' b/src/base/settings/aliases.cpp') }
            elseif ($inAliases -and $line -match '^\+\s*\{"([^"]+)",\s*"([^"]+)"\},?\s*$') { [pscustomobject]@{ Legacy = $Matches[1]; Key = $Matches[2] } }
        }
    }
}

# Replays the patch series on its pinned upstream commit for both platforms and checks the final trees. $SourceRepo must be
# the workspace baseline.env pins; a workspace at another commit fails instead of being used.
function Test-RexglueCandidate([string]$RepoRoot, [string]$SourceRepo) {
    $lines = [Collections.Generic.List[string]]::new()
    $code = 0
    if (-not $SourceRepo) {
        $code = 78
        $lines.Add('No SDK source workspace at the pinned commit was found; tools\build.ps1 fetches it.')
    } else {
        $layout = Get-RexglueLayout $RepoRoot 'Release'
        $patchDir = $layout.PatchDir
        $pinned = $layout.Baseline
        $baseline = $pinned['SDK_COMMIT']
        $version = $pinned['SDK_VERSION']
        $ledgerFile = Join-Path $RepoRoot ('docs\rexglue-v' + ($version -replace '^(\d+\.\d+).*$', '$1') + '-migration-ledger.md')
        $lines.Add("patches\rexglue-sdk pins ReXGlue $version at $baseline")
        $unpinned = $baseline -notmatch '^[0-9a-f]{40}$' -or $pinned['SDK_TAG'] -ne "v$version"
        if ($unpinned) {
            $code = 1
            $lines.Add("FAIL: patches\rexglue-sdk\baseline.env does not pin a full commit and the tag v$version")
        }
        foreach ($platform in 'windows', 'linux') {
            if ($unpinned) { break }
            try {
                $patches = @(Get-PlatformPatches $patchDir $platform)
                $touched = @{}
                foreach ($patch in $patches) {
                    foreach ($diff in (Select-String -LiteralPath $patch.Path -Pattern '^diff --git a/\S+ b/(\S+)$')) {
                        $path = $diff.Matches[0].Groups[1].Value
                        if (-not $touched.ContainsKey($path)) { $touched[$path] = 0 }
                        $touched[$path]++
                    }
                }
                $overlaps = @($touched.Values | Where-Object { $_ -gt 1 }).Count
                $lines.Add("$platform series has $overlaps source files touched by multiple patches")
                $final = [regex]::Match([IO.File]::ReadAllText($ledgerFile), '\*\*Final inventory\*\*: `(\d+)` patches \(`(\d+)` Windows, `(\d+)` Linux\)')
                if (-not $final.Success) { throw "$ledgerFile states no final inventory" }
                else {
                    $stated = [int]$final.Groups[$(if ($platform -eq 'windows') { 2 } else { 3 })].Value
                    if ($stated -ne $patches.Count) {
                        throw "The ledger states $stated $platform patches in the final inventory, the series has $($patches.Count)"
                    }
                }
                $aliases = @(Get-PatchSettingAliases $patches)  # the closure below cannot call script functions
                if (-not $aliases.Count) { throw "No setting alias was found in the $platform series" }
                $verify = {
                    param($Tree, $Platform)
                    $cmake = [IO.File]::ReadAllText((Join-Path $Tree 'CMakeLists.txt'))
                    if ($cmake -notmatch ('(?m)^\s*VERSION\s+' + [regex]::Escape($version) + '\s*$')) {
                        throw "The pinned tree is not ReXGlue $version"
                    }
                    $inventory = [IO.File]::ReadAllText((Join-Path $Tree 'cmake/rexglue_export_targets.cmake'))
                    $sdk = [IO.File]::ReadAllText((Join-Path $Tree 'cmake/rexglue_sdk.cmake'))
                    foreach ($target in 'rexbase', 'rexppc', 'rexkernel', 'rexapp', 'rexfilesystem',
                        'rexapu', 'rexhid', 'rexui', 'rexgpu', 'rexgpu-xenos-vulkan') {
                        if ($inventory -notmatch "\b$target\b") { throw "Missing SDK target $target" }
                    }
                    if (-not $sdk.Contains('add_library(rex::sdk ALIAS rexsdk)')) {
                        throw 'Missing SDK interface export'
                    }
                    $config = [IO.File]::ReadAllText((Join-Path $Tree 'src/codegen/config.h'))
                    foreach ($opcode in 'vmaddfp', 'vnmsubfp', 'vmsum3fp128', 'vmsum4fp128', 'vrsqrtefp') {
                        if (-not $config.Contains("VectorMath $opcode = VectorMath::kExact;")) {
                            throw "Missing exact codegen default for $opcode"
                        }
                    }
                    $builders = Join-Path $Tree 'src/codegen/builder'
                    $vector = [IO.File]::ReadAllText((Join-Path $builders 'vector.cpp'))
                    $logical = [IO.File]::ReadAllText((Join-Path $builders 'logical.cpp'))
                    $floatingPoint = [IO.File]::ReadAllText((Join-Path $builders 'floating_point.cpp'))
                    if ($vector -notmatch '(?s)Build<PPC_INST_VCMPBFP>.+?simde_mm_andnot_ps\(simde_mm_cmple_ps.+?simde_mm_andnot_ps\(simde_mm_cmpge_ps.+?\.lt = 0;') {
                        throw 'Upstream VCMPBFP bounds or record form changed'
                    }
                    if (-not $logical.Contains('{}.u8 & 0x40) {}.ca = {}.s64 < 0;') -or
                        -not $logical.Contains('{}.u8 & 0x20) {}.ca = {}.s32 < 0;')) {
                        throw 'Upstream SRAD or SRAW shift-all carry changed'
                    }
                    if ([regex]::Matches($floatingPoint, [regex]::Escape('>= 0x1p63) ? LLONG_MAX')).Count -ne 2) {
                        throw 'Upstream FCTID or FCTIDZ saturation changed'
                    }
                    $memory = [IO.File]::ReadAllText((Join-Path $Tree 'src/kernel/memory.cpp'))
                    if ($memory -notmatch '(?s)bool PhysicalHeap::Release\(.+?BaseHeap::ReleaseLocked\(base_address, nullptr\).+?parent_heap_->ReleaseLocked\(parent_base_address, out_region_size\)') {
                        throw 'Physical release order changed'
                    }
                    if ($memory -notmatch '(?s)if \(is_write && is_physical &&\s+static_cast<PhysicalHeap\*>\(heap\)->TriggerCallbacksLocked.+?ReapplyHostPageAccess\(host_address, is_write\)') {
                        throw 'Physical write fault dispatch order changed'
                    }
                    # Every stored setting name the series keeps is registered and points at a declared setting.
                    $aliasFile = [IO.File]::ReadAllText((Join-Path $Tree 'src/base/settings/aliases.cpp'))
                    $members = [Collections.Generic.HashSet[string]]::new()
                    foreach ($file in (Get-ChildItem -LiteralPath $Tree -Recurse -File |
                            Where-Object { $_.Extension -in '.h', '.cpp' -and $_.FullName -notmatch '[\\/]thirdparty[\\/]' })) {
                        foreach ($m in [regex]::Matches([IO.File]::ReadAllText($file.FullName), 'REX_SETTING\([^,]+,\s*(\w+)\s*,')) {
                            $null = $members.Add($m.Groups[1].Value)
                        }
                    }
                    foreach ($alias in $aliases) {
                        if (-not $aliasFile.Contains("{`"$($alias.Legacy)`", `"$($alias.Key)`"}")) {
                            throw "Missing setting alias $($alias.Legacy) -> $($alias.Key) in the $Platform final tree"
                        }
                        $member = $alias.Key.Substring($alias.Key.LastIndexOf('.') + 1)
                        if (-not $members.Contains($member)) {
                            throw "The alias $($alias.Legacy) points at $($alias.Key), but no setting named $member is declared in the $Platform final tree"
                        }
                    }
                    $textureCache = [IO.File]::ReadAllText((Join-Path $Tree 'src/gpu/xenos/pipeline/texture/cache.cpp'))
                    if ([regex]::Matches($textureCache, 'SetContentRedBlueSwapped\(').Count -ne 1 -or
                        $textureCache -notmatch '(?s)bool TextureCache::CommitPreparedTextureLoad\(.+?SetTextureRedBlueSwapped\(texture, false\);.+?void TextureCache::RequestTextures\(') {
                        throw 'A texture reload no longer refreshes the red/blue swizzle of its other bindings'
                    }
                    # Behavior the candidate series adds on top of the pinned tree.
                    $sharedMemory = [IO.File]::ReadAllText((Join-Path $Tree 'src/gpu/xenos/shared_memory.cpp'))
                    if ($sharedMemory -notmatch '(?s)bool SharedMemory::RequestRange\(.+?AreAllPagesValidUnlocked') {
                        throw 'Shared memory RequestRange lost its validity fast path (AreAllPagesValidUnlocked)'
                    }
                    if ($sharedMemory -notmatch 'GetInvalidationExpandPages\(\)' -or $sharedMemory -notmatch 'std::bit_floor') {
                        throw 'Shared memory invalidation lost the aligned expansion'
                    }
                    $vmx = [IO.File]::ReadAllText((Join-Path $Tree 'include/rex/ppc/vmx.h'))
                    if (-not $vmx.Contains('0x47FFE000')) { throw 'vpkd3d128 lost the Xenos float16 clamp threshold' }
                    # TU6 loads its update through xex_patch; a digest of the bare base XEX refuses the TU6 code.
                    $titleState = [IO.File]::ReadAllText((Join-Path $Tree 'src/kernel/title_state.cpp'))
                    if ($titleState -notmatch '(?s)ReadImageDigest\(\s*\*file_system_, path,\s*rex::kernel::GetRuntimeSettings\(\)\.xex_patch\.Get\(\)\)') {
                        throw 'The title section digest check no longer reads the xex_patch title update'
                    }
                    # A pipeline store written by the v0.14 runtime (D3D12 0x20261207, Vulkan 0x20260228) holds the
                    # old description layout: its version must differ so the store is reset, never parsed.
                    $stores = @()
                    if ($Platform -eq 'windows') {
                        $stores += , @('d3d12', 'dxbc_translator.h', 0x20261207,
                            'bool operator==\(const PipelineDescription&\) const = default;\s*static constexpr u32 kVersion = (0x[0-9A-Fa-f]+);',
                            '(?s)pipeline_storage_file_header\.version == pipeline_storage_version\).+?\} else \{\s*platform::ResetStorageFile\(storage_\.pipeline_file, storage_\.pipeline_file_path, 0\);')
                    }
                    $stores += , @('vulkan', 'spirv_translator.h', 0x20260228,
                        'static constexpr u32 kVersion = (0x[0-9A-Fa-f]+);\s*PipelineDescription\(\)',
                        '(?s)pipeline_storage_file_header\.version == pipeline_storage_version\).+?if \(pipeline_stored_descriptions\.empty\(\)\) \{\s*platform::ResetStorageFile\(storage_\.pipeline_file, storage_\.pipeline_file_path, 0\);')
                    foreach ($store in $stores) {
                        $cacheHeader = [IO.File]::ReadAllText((Join-Path $Tree "src/gpu/xenos/$($store[0])/pipeline_cache.h"))
                        $translator = [IO.File]::ReadAllText((Join-Path $Tree "src/gpu/xenos/pipeline/shader/$($store[1])"))
                        $description = [regex]::Match($cacheHeader, $store[3])
                        $modification = [regex]::Match($translator, '(?s)union Modification \{.{0,400}?static constexpr u32 kVersion = (0x[0-9A-Fa-f]+|\d+);')
                        if (-not $description.Success -or -not $modification.Success) {
                            throw "The $($store[0]) pipeline store version constants are not found"
                        }
                        $storeVersion = [Math]::Max([Convert]::ToUInt32($description.Groups[1].Value, 16),
                            [uint32]$(if ($modification.Groups[1].Value -like '0x*') { [Convert]::ToUInt32($modification.Groups[1].Value, 16) } else { $modification.Groups[1].Value }))
                        if ($storeVersion -eq [uint32]$store[2]) {
                            throw "The $($store[0]) pipeline store keeps the v0.14 version and would parse v0.14 descriptions"
                        }
                        $cacheSource = [IO.File]::ReadAllText((Join-Path $Tree "src/gpu/xenos/$($store[0])/pipeline_cache.cpp"))
                        if ($cacheSource -notmatch $store[4]) {
                            throw "The $($store[0]) pipeline store no longer resets a store of another version"
                        }
                    }
                    if ($Platform -eq 'windows') {
                        $d3d12 = [IO.File]::ReadAllText((Join-Path $Tree 'src/gpu/xenos/d3d12/command_processor.cpp'))
                        if ($d3d12 -notmatch '(?s)bool D3D12CommandProcessor::BeginGuestOcclusionQuery\(\).+?pending_occlusion_queries_\.front\(\)\.host_index == host_index.+?CheckSubmissionFence') {
                            throw 'D3D12 occlusion query index reuse no longer awaits the pending result'
                        }
                        if ($d3d12 -match 'vertex_buffers_in_sync_') { throw 'D3D12 draws use the cross draw vertex buffer residency cache again' }
                    }
                    $vulkan = [IO.File]::ReadAllText((Join-Path $Tree 'src/gpu/xenos/vulkan/command_processor.cpp'))
                    if ($vulkan -notmatch '(?s)bool VulkanCommandProcessor::BeginGuestOcclusionQuery\(.+?CompleteOcclusionQueries\(true\).+?AcquireOcclusionQueryIndex') {
                        throw 'Vulkan occlusion query index reuse no longer awaits results still in flight'
                    }
                    if ($vulkan -match 'vertex_buffers_in_sync_') { throw 'Vulkan draws use the cross draw vertex buffer residency cache again' }
                }.GetNewClosure()
                $replay = Test-PatchSeriesApplication -SourceRepo $SourceRepo -BaselineCommit $baseline `
                    -Patches $patches -Platform $platform -TempRoot ([IO.Path]::GetTempPath()) `
                    -RepoRoot $RepoRoot -Strict -Verify $verify
                $lines.Add($replay.Detail)
                if ($replay.Code -eq 0) {
                    $lines.Add("$platform final tree passed source checks for SDK targets, exact PPC defaults and physical memory ordering")
                } elseif ($replay.Code -eq 1 -or $code -eq 0) {
                    $code = $replay.Code
                }
            } catch {
                if ($_.Exception.Message -like 'Unexpected protected entry*') { throw }
                $code = 1
                $lines.Add("FAIL: $platform candidate validation: $($_.Exception.Message)")
            }
        }
        if (-not $unpinned) {
            $inputs = Get-RexglueRuntimeInputs $layout 'patched'
            $reference = Get-RexglueInputsSha256 $inputs
            $lastPatch = @($inputs.Keys | Where-Object { $_ -like 'patch.0*' })[-1]
            foreach ($changed in @('baseline.SDK_COMMIT', $lastPatch)) {
                $mutated = [ordered]@{}
                foreach ($k in $inputs.Keys) { $mutated[$k] = $inputs[$k] }
                $mutated[$changed] = '0' * 64
                if ((Get-RexglueInputsSha256 $mutated) -eq $reference) {
                    $code = 1
                    $lines.Add("FAIL: changing $changed did not change the runtime fingerprint")
                }
            }
            $lines.Add("Runtime fingerprint $($reference.Substring(0, 12)) follows the pinned commit and every patch hash")
        }
    }
    $hidden = if ($code -ne 0) { $lines.ToArray() } else { @() }
    return [pscustomobject]@{ Code = $code; Skip = ''; Lines = $lines.ToArray(); Hidden = $hidden; Shown = $lines.ToArray() }
}

# Copies the validated patched rexruntime DLL into a runtime test build directory when missing or stale.
function Sync-TestRuntimeDll($Layout, [string]$DestDir) {
    New-Item -ItemType Directory -Force -Path $DestDir | Out-Null
    foreach ($dllName in @(Get-RexglueStagedNames $Layout.Config $Layout)) {
        $src = Join-Path $Layout.SdkDir "bin\$dllName"
        if (-not (Test-Path -LiteralPath $src -PathType Leaf)) {
            throw "Installed patched runtime DLL missing: $src"
        }
        $dest = Join-Path $DestDir $dllName
        if ((Test-Path -LiteralPath $dest -PathType Leaf) -and (Get-FileSha256 $dest) -eq (Get-FileSha256 $src)) {
            continue
        }
        Copy-Item -LiteralPath $src -Destination $dest -Force
    }
}

# Rejects unsafe targets before any recursive delete in tests or cleanup helpers.
function Assert-SafeIsolatedPath([string]$TargetPath, [string]$AllowedRoot, [string]$RepoRoot = '') {
    if ([string]::IsNullOrWhiteSpace($TargetPath) -or $TargetPath.Trim() -in '.', '..') {
        throw "Refusing unsafe path: '$TargetPath'"
    }
    if ([string]::IsNullOrWhiteSpace($AllowedRoot)) {
        throw 'AllowedRoot must not be empty'
    }
    $fullTarget = [IO.Path]::GetFullPath($TargetPath).TrimEnd('\')
    $fullAllowed = [IO.Path]::GetFullPath($AllowedRoot).TrimEnd('\')
    if (-not $fullTarget.StartsWith($fullAllowed + '\', [StringComparison]::OrdinalIgnoreCase)) {
        throw "Refusing path outside isolated root: $fullTarget (root: $fullAllowed)"
    }
    foreach ($segment in $fullTarget.Split('\')) {
        if ($segment -in '.git', '.claude') {
            throw "Refusing protected path segment '$segment': $fullTarget"
        }
    }
    if ($RepoRoot) {
        $fullRepo = [IO.Path]::GetFullPath($RepoRoot).TrimEnd('\')
        if ($fullTarget -ieq $fullRepo -or
            $fullRepo.StartsWith($fullTarget + '\', [StringComparison]::OrdinalIgnoreCase) -or
            $fullTarget.StartsWith($fullRepo + '\', [StringComparison]::OrdinalIgnoreCase)) {
            throw "Refusing repository path or ancestor: $fullTarget"
        }
    }
    for ($dir = $fullTarget; $dir; $dir = [IO.Path]::GetDirectoryName($dir)) {
        if (Test-Path -LiteralPath $dir) {
            $item = Get-Item -LiteralPath $dir -Force
            if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) {
                throw "Refusing reparse point in isolated path: $dir"
            }
        }
    }
    return $fullTarget
}

# Regression tests for the parallel group scheduler of tools\test.ps1: the worker policy, what a group contends for, which
# queued group starts next, and a real parallel run of synthetic groups (overlap, exclusion, failure propagation, no deadlock).
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
. (Join-Path $PSScriptRoot '..\tools\build-common.ps1')
$script:BuildToolchain = $null
. (Join-Path $PSScriptRoot '..\tools\rexruntime-patch.ps1')
. (Join-Path $PSScriptRoot '..\tools\_test_history.ps1')
. (Join-Path $PSScriptRoot '..\tools\_progress.ps1')
. (Join-Path $PSScriptRoot '..\tools\_test_runner.ps1')

$failures = 0
$checks = 0
$output = New-Object System.Collections.Generic.List[string]

function Check([bool]$condition, [string]$what) {
    $script:checks++
    if (-not $condition) { $script:failures++; Write-Output "FAIL $what" }
}
function Equal($actual, $expected, [string]$what) {
    $script:checks++
    if ("$actual" -cne "$expected") { $script:failures++; Write-Output "FAIL $what (expected '$expected', got '$actual')" }
}

function Write-Host($Object = '', $ForegroundColor = $null, [switch]$NoNewline) { $script:output.Add("$Object") }
function Write-Step([string]$Text) { $script:output.Add("==> $Text") }

$tempRoot = [IO.Path]::GetTempPath()
$work = Assert-SafeIsolatedPath (Join-Path $tempRoot "crackdown-scheduler-tests-$PID") $tempRoot $repoRoot
New-Item -ItemType Directory -Force -Path $work | Out-Null
$shell = (Get-Process -Id $PID).Path
$script:RepoRoot = $repoRoot
$script:PureBuildDir = $work
$script:RuntimeBuildDir = $work

function New-TimedStep([string]$Key, [double]$Seconds, [int]$Exit = 0, [string[]]$Groups = @('pure'), [string]$Kind = 'pure') {
    $file = Join-Path $work "$Key.ps1"
    $span = Join-Path $work "$Key.span"
    $body = "`$ErrorActionPreference = 'Stop'`n`$start = [DateTime]::UtcNow.Ticks`nStart-Sleep -Milliseconds $([int]($Seconds * 1000))`n[IO.File]::WriteAllText('$span', `"`$start `$([DateTime]::UtcNow.Ticks)`")`nWrite-Output '$Key done'`nexit $Exit`n"
    [IO.File]::WriteAllText($file, $body)
    $command = { [pscustomobject]@{ Skip = ''; File = $shell; Arguments = @('-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File', $file) } }.GetNewClosure()
    Test-Step $Key -Command $command -Key $Key -Groups $Groups -Kind $Kind
}

function Get-Span([string]$Key) {
    $parts = ([IO.File]::ReadAllText((Join-Path $work "$Key.span"))).Split(' ')
    return [pscustomobject]@{ Start = [long]$parts[0]; End = [long]$parts[1] }
}
function Test-Overlap([string]$A, [string]$B) {
    $x = Get-Span $A; $y = Get-Span $B
    return ($x.Start -lt $y.End -and $y.Start -lt $x.End)
}

function Start-ParallelRun($Tests, [int]$Workers, $FreeMemoryMB = $null) {
    $script:output.Clear()
    $script:captured = @{}
    $script:skipped = @{}
    $script:blocked = @{}
    $script:exitCodes = @{}
    $script:failed = New-Object System.Collections.Generic.List[string]
    $script:mode = 'scheduler'
    $script:BuildSeconds = 0
    $script:Clock = [Diagnostics.Stopwatch]::StartNew()
    $script:History = New-TestHistory (Join-Path $work 'history\timings.json')
    $script:TestWorkers = $Workers
    $script:TestFreeMemoryMB = $FreeMemoryMB
    $groups = @($Tests | ForEach-Object { New-ProgressGroup (Get-TestName $_) $_.Platform 'main' 0 $_.Nominal })
    $script:Progress = New-ProgressReporter $groups 0 $false { param([string]$Text, [bool]$NoNewline) Write-Host $Text } 3600
    Invoke-TestList $Tests
    $script:TestWorkers = 1
}

function Queue-Entry([string]$Name, [int]$Index, [double]$Estimate = 30, [string[]]$Resources = @(), [bool]$Alone = $false, [int]$Memory = 192) {
    New-QueuedGroup $Name $Index ([pscustomobject]@{ Alone = $Alone; Resources = $Resources; MemoryMB = $Memory }) $Estimate
}

try {
    # 1. Worker policy
    Equal (Get-TestWorkerPolicy 0 '' $false 16 65536).Workers 4 '16 CPUs and plenty of memory use the four-worker cap'
    Equal (Get-TestWorkerPolicy 0 '' $false 8 65536).Workers 2 'eight CPUs give two workers'
    Equal (Get-TestWorkerPolicy 0 '' $false 2 65536).Workers 1 'two CPUs stay sequential'
    Check (-not (Get-TestWorkerPolicy 0 '' $false 4 65536).Parallel -or (Get-TestWorkerPolicy 0 '' $false 4 65536).Workers -eq 1) 'a single worker is not parallel'
    Equal (Get-TestWorkerPolicy 0 '' $true 16 65536).Workers 1 '-Sequential forces one worker'
    Equal (Get-TestWorkerPolicy 0 '' $true 16 65536).From '-Sequential' '-Sequential is reported as the source'
    Equal (Get-TestWorkerPolicy 2 '' $false 16 65536).Workers 2 '-Jobs caps the workers'
    Equal (Get-TestWorkerPolicy 9 '' $false 64 65536).Workers 4 '-Jobs never exceeds the cap'
    Equal (Get-TestWorkerPolicy 0 '3' $false 16 65536).Workers 3 'CRACKDOWN_TEST_WORKERS sets the workers'
    Equal (Get-TestWorkerPolicy 0 '99' $false 16 65536).Workers 4 'CRACKDOWN_TEST_WORKERS never exceeds the cap'
    Equal (Get-TestWorkerPolicy 0 'abc' $false 16 65536).Workers 4 'an invalid CRACKDOWN_TEST_WORKERS is ignored'
    Equal (Get-TestWorkerPolicy 0 '0' $false 16 65536).Workers 4 'CRACKDOWN_TEST_WORKERS below one is ignored'
    Equal (Get-TestWorkerPolicy 0 '' $false 16 4096).Workers 1 'little free memory leaves one worker'
    Equal (Get-TestWorkerPolicy 0 '' $false 16 4096).From 'memory' 'memory is reported as the source'
    Equal (Get-TestWorkerPolicy 0 '' $false 16 8000).Workers 3 'free memory limits the workers'
    Equal (Get-TestWorkerPolicy 0 '' $true 16 4096).From '-Sequential' '-Sequential wins over memory'

    # 2. What a group contends for
    function Schedule([string]$Name, [string]$Kind = 'pure', [string[]]$Groups = @('pure'), [bool]$IsScript = $false, $Block = $null) {
        $step = Test-Step $Name -Key $Name -Kind $Kind -Groups $Groups -Script $(if ($IsScript) { "tests\$Name.ps1" } else { '' }) -Block $Block
        Get-GroupSchedule $step $Name
    }
    Check ((Schedule 'online_connection_tests').Resources -contains 'net') 'online tests hold the net resource'
    Check ((Schedule 'netplay_lan_session_tests').Resources -contains 'net') 'netplay tests hold the net resource'
    Check ((Schedule 'worker_tests' 'script' @('online') $true).Resources -contains 'net') 'the Worker tests hold the net resource'
    Check ((Schedule 'something_else' 'pure' @('online')).Resources -contains 'net') 'the online group tag implies net'
    Check ((Schedule 'crackdown_session_base_runtime_tests' 'runtime' @('runtime')).Resources -contains 'session') 'session lifecycle tests share one folder'
    Check ((Schedule 'crackdown_session_tu6_runtime_tests' 'runtime' @('runtime')).Resources -contains 'runtime') 'a runtime test holds the runtime resource'
    Check ((Schedule 'sdk_workspace_tests' 'script' @('sdk') $true).Resources -contains 'repo') 'scripts that inspect the checkout hold repo'
    Equal (@((Schedule 'font_atlas_tests').Resources).Count) 0 'an isolated pure test holds nothing'
    Check (-not (Schedule 'font_atlas_tests').Alone) 'an isolated pure test may run beside others'
    foreach ($name in 'validation_tests', 'test_runner_tests', 'sdk_benchmark_runner_tests', 'crackdown_title_thread_shutdown_tests', 'crackdown_netwait_runtime_tests', 'crackdown_physical_heap_stress') {
        Check (Schedule $name 'script' @('runner') $true).Alone "$name runs alone"
    }
    Check (Schedule 'in_process_block' 'script' @('runner') $false { 1 }).Alone 'a group that runs inside the runner is alone'
    Check ((Schedule 'a_runtime_test' 'runtime' @('runtime')).MemoryMB -gt (Schedule 'font_atlas_tests').MemoryMB) 'a runtime test needs more memory than a pure one'

    # 3. Which queued group starts next
    $q = @((Queue-Entry 'short' 0 5), (Queue-Entry 'long' 1 60), (Queue-Entry 'mid' 2 20))
    Equal (Select-NextGroup $q @()).Name 'long' 'the group expected to take longest goes first'
    $q = @((Queue-Entry 'a' 0 10), (Queue-Entry 'b' 1 10))
    Equal (Select-NextGroup $q @()).Name 'a' 'equal estimates keep the catalog order'

    $q = @((Queue-Entry 'net1' 0 10 @('net')), (Queue-Entry 'free' 1 5))
    $running = @((Queue-Entry 'netRunning' 9 10 @('net')))
    Equal (Select-NextGroup $q $running).Name 'free' 'a group waits while its resource is held and another starts'
    Equal (Select-NextGroup @((Queue-Entry 'net1' 0 10 @('net'))) $running) $null 'nothing starts when only held-resource groups are queued'

    $q = @((Queue-Entry 'net1' 0 5 @('net')), (Queue-Entry 'net2' 1 50 @('net')))
    Equal (Select-NextGroup $q @()).Name 'net1' 'groups of one resource keep their order even when a later one is longer'

    $q = @((Queue-Entry 'alone' 0 100 @() $true), (Queue-Entry 'ordinary' 1 5))
    Equal (Select-NextGroup $q @()).Name 'ordinary' 'an alone group waits for the ordinary groups'
    Equal (Select-NextGroup @((Queue-Entry 'alone' 0 100 @() $true)) @((Queue-Entry 'busy' 5))) $null 'an alone group does not start while another runs'
    Equal (Select-NextGroup @((Queue-Entry 'alone' 0 100 @() $true)) @()).Name 'alone' 'an alone group starts on an idle runner'
    Equal (Select-NextGroup @((Queue-Entry 'ordinary' 0 5)) @((Queue-Entry 'aloneRunning' 5 10 @() $true))) $null 'nothing starts while an alone group runs'

    $q = @((Queue-Entry 'big' 0 50 @() $false 4000), (Queue-Entry 'small' 1 5 @() $false 100))
    Equal (Select-NextGroup $q @((Queue-Entry 'busy' 9 10 @() $false 1000)) 3000).Name 'small' 'a group that does not fit the free memory is passed over'
    Equal (Select-NextGroup @((Queue-Entry 'big' 0 50 @() $false 4000)) @() 1000).Name 'big' 'a group that never fits still runs when nothing else does'
    Equal (Select-NextGroup @((Queue-Entry 'big' 0 50 @() $false 4000)) @((Queue-Entry 'busy' 9 10 @() $false 100)) 1000) $null 'a group that does not fit waits for the running one'

    $waiting = @(Get-WaitingResources @((Queue-Entry 'n' 0 5 @('net')), (Queue-Entry 's' 1 5 @('session'))) @((Queue-Entry 'r' 2 5 @('net'))))
    Equal ($waiting -join ',') 'net' 'only a resource a running group holds is reported as waited for'

    # 4. A real parallel run
    $overlap = @((New-TimedStep 'par_a' 1.5), (New-TimedStep 'par_b' 1.5))
    $started = [Diagnostics.Stopwatch]::StartNew()
    Start-ParallelRun $overlap 2
    $parallelSeconds = $started.Elapsed.TotalSeconds
    Equal $script:failed.Count 0 'two independent groups pass in parallel'
    Check (Test-Overlap 'par_a' 'par_b') 'two independent groups overlap in time'
    Equal (Get-ProgressGroup $script:Progress 'par_a').State 'PASS' 'a parallel group is recorded as PASS'
    Equal (Get-ProgressGroup $script:Progress 'par_b').State 'PASS' 'the other parallel group is recorded as PASS'
    Check ($output -contains '==> Running par_a' -or @($output | Where-Object { $_ -like '==> Running*par_a*' }).Count -eq 1) 'each parallel group prints its own header once'
    Check (@($output | Where-Object { $_ -eq 'par_a done' }).Count -eq 1 -and @($output | Where-Object { $_ -eq 'par_b done' }).Count -eq 1) 'each group output is printed once'

    $sameResource = @((New-TimedStep 'netplay_x' 1.0), (New-TimedStep 'netplay_y' 1.0))
    Start-ParallelRun $sameResource 2
    Equal $script:failed.Count 0 'two groups of one resource pass'
    Check (-not (Test-Overlap 'netplay_x' 'netplay_y')) 'groups that share the net resource never overlap'

    $mixed = @((New-TimedStep 'netplay_p' 1.0), (New-TimedStep 'netplay_q' 1.0), (New-TimedStep 'free_one' 1.0))
    Start-ParallelRun $mixed 2
    Equal $script:failed.Count 0 'a mix of net and free groups passes'
    Check (-not (Test-Overlap 'netplay_p' 'netplay_q')) 'net groups of a mixed run do not overlap'
    Check ((Test-Overlap 'free_one' 'netplay_p') -or (Test-Overlap 'free_one' 'netplay_q')) 'a free group runs beside a net group'

    $aloneRun = @((New-TimedStep 'validation_tests' 0.8), (New-TimedStep 'plain_a' 0.8), (New-TimedStep 'plain_b' 0.8))
    Start-ParallelRun $aloneRun 3
    Equal $script:failed.Count 0 'an alone group among ordinary ones passes'
    Check (-not (Test-Overlap 'validation_tests' 'plain_a') -and -not (Test-Overlap 'validation_tests' 'plain_b')) 'an alone group never overlaps another'
    Check ((Get-Span 'validation_tests').Start -ge (Get-Span 'plain_a').End -and (Get-Span 'validation_tests').Start -ge (Get-Span 'plain_b').End) 'an alone group runs after the ordinary groups'

    # 5. Failure propagation and no deadlock
    $failing = @((New-TimedStep 'fail_a' 0.5 7), (New-TimedStep 'pass_a' 0.5), (New-TimedStep 'pass_b' 0.5))
    Start-ParallelRun $failing 3
    Equal $script:failed.Count 1 'one failing parallel group is recorded once'
    Check ($script:failed -contains 'fail_a') 'the failing group is the recorded one'
    Equal $script:exitCodes['fail_a'] 7 'the exact exit code of a parallel group is kept'
    Equal (Get-ProgressGroup $script:Progress 'pass_a').State 'PASS' 'a group beside a failing one still passes'
    Equal (Get-ProgressGroup $script:Progress 'fail_a').State 'FAIL' 'the failing group is marked FAIL'

    $tight = @((New-TimedStep 'tight_a' 0.4), (New-TimedStep 'tight_b' 0.4))
    $watch = [Diagnostics.Stopwatch]::StartNew()
    Start-ParallelRun $tight 3 1
    Equal $script:failed.Count 0 'groups pass when no group fits the free memory'
    Check ($watch.Elapsed.TotalSeconds -lt 30) 'a memory shortage does not deadlock the queue'
    Check (-not (Test-Overlap 'tight_a' 'tight_b')) 'a memory shortage runs the groups one after another'

    $unrunnable = @((New-TimedStep 'run_a' 0.3), (Test-Step 'blocked_g' -Key 'blocked_g' -Kind 'skip' -Groups @('pure') -BlockedReason 'needs a prerequisite'), (Test-Step 'skipped_g' -Key 'skipped_g' -Kind 'skip' -Groups @('pure') -SkipReason 'not here'), (New-TimedStep 'run_b' 0.3))
    Start-ParallelRun $unrunnable 2
    Equal (Get-ProgressGroup $script:Progress 'blocked_g').State 'BLOCKED' 'a blocked group stays BLOCKED in a parallel run'
    Equal (Get-ProgressGroup $script:Progress 'skipped_g').State 'SKIPPED' 'a skipped group stays SKIPPED in a parallel run'
    Equal (Get-ProgressGroup $script:Progress 'run_b').State 'PASS' 'groups after a blocked one still run'

    # 6. The sequential path is unchanged for one worker
    Start-ParallelRun @((New-TimedStep 'seq_a' 0.6), (New-TimedStep 'seq_b' 0.6)) 1
    Equal $script:failed.Count 0 'one worker runs the groups'
    Check (-not (Test-Overlap 'seq_a' 'seq_b')) 'one worker never overlaps groups'
    Check ($output.IndexOf('==> Running seq_a') -lt $output.IndexOf('==> Running seq_b')) 'one worker keeps the catalog order'
}
finally {
    Stop-LiveNative
    if (Test-Path -LiteralPath $work) { Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue }
}

if ($failures) { Write-Output "test_scheduler_tests: $failures of $checks checks failed"; exit 1 }
Write-Output "test_scheduler_tests: passed ($checks checks)"
exit 0

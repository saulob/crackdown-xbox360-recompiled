# Scheduling of the groups of tools\test.ps1 when several run at once: how many workers, what a group contends for and which
# queued group may start next. Pure functions; processes, output and the clock belong to the caller. The queue rules come
# from the Sons of Sparta scheduler. Works in Windows PowerShell 5.1 and PowerShell 7.

$script:MaxTestWorkers = 4

# Precedence: -Sequential, then -Jobs, then CRACKDOWN_TEST_WORKERS, then one worker per four logical CPUs. Never more than four
# groups at once: the machine is shared and every group may itself start several processes.
function Get-TestWorkerPolicy([int]$Jobs = 0, [string]$EnvWorkers = '', [bool]$Sequential = $false, [int]$Processors = [Environment]::ProcessorCount, $AvailableMemoryMB = $null) {
    $count = [Math]::Max(1, [Math]::Min($script:MaxTestWorkers, [int][Math]::Floor($Processors / 4)))
    $from = 'cpu'
    $fromEnv = 0
    if ($EnvWorkers -and [int]::TryParse($EnvWorkers.Trim(), [ref]$fromEnv) -and $fromEnv -ge 1) { $count = [Math]::Min($fromEnv, $script:MaxTestWorkers); $from = 'CRACKDOWN_TEST_WORKERS' }
    if ($Jobs -gt 0) { $count = [Math]::Min([Math]::Min($Jobs, $script:MaxTestWorkers), $count); $from = '-Jobs' }
    if ($null -ne $AvailableMemoryMB -and $from -eq 'cpu') {
        $byMemory = [Math]::Max(1, [int][Math]::Floor(([double]$AvailableMemoryMB - 2048) / 1536))
        if ($byMemory -lt $count) { $count = $byMemory; $from = 'memory' }
    }
    if ($Sequential) { $count = 1; $from = '-Sequential' }
    return [pscustomobject]@{ Workers = $count; From = $from; Parallel = ($count -gt 1) }
}

# net: fixed UDP/TCP ports and the local servers. runtime: one patched ReXGlue runtime and its guest memory at a time.
# session: the fixed user-data folder of the session lifecycle tests. repo: scripts that inspect the real checkout and the SDK
# workspace. Alone: groups that measure real time, stress threads or memory, or run inside the runner itself.
$script:AloneNames = '^(validation_tests|test_runner_tests|test_scheduler_tests|test_cache_tests|progress_script_tests|sdk_benchmark_.*|sdk_internal_runner_tests|crackdown_physical_heap_stress|crackdown_title_memory_budget_tests|crackdown_title_thread_shutdown_tests|crackdown_guest_memory_shutdown_tests|crackdown_shutdown_order_headless_tests|crackdown_netwait_runtime_tests)$'
$script:RepoScripts = '^(sdk_workspace_tests|rexglue_sdk_stack_tests|lote16_incremental_build_tests|build_staging_reconcile_tests|build_prereq_tests|lote16_release_hardening_tests|wsl_script_tests)$'

function Get-GroupSchedule($Test, [string]$Name) {
    $inProcess = [bool]$Test.Block
    $resources = New-Object System.Collections.Generic.List[string]
    if (@($Test.Groups) -contains 'online' -or $Name -match '^(online_|netplay_|worker_tests|connection_persistence|sync_checksum)') { $resources.Add('net') }
    if ($Test.Kind -eq 'runtime') { $resources.Add('runtime') }
    if ($Name -match '^crackdown_session_.*_runtime_tests$') { $resources.Add('session') }
    if ($Test.Script -and $Name -match $script:RepoScripts) { $resources.Add('repo') }
    $memory = if ($Test.Kind -eq 'runtime') { 1536 } elseif ($Test.Script) { 512 } else { 192 }
    return [pscustomobject]@{
        Alone = ($inProcess -or $Name -match $script:AloneNames)
        InProcess = $inProcess
        Resources = $resources.ToArray()
        MemoryMB = $memory
    }
}

function New-QueuedGroup([string]$Name, [int]$Index, $Schedule, [double]$Estimate = 30, $Test = $null) {
    return [pscustomobject]@{
        Name = $Name; Index = $Index; Resources = $(if ($Schedule.Alone) { @() } else { @($Schedule.Resources) }); Alone = [bool]$Schedule.Alone
        MemoryMB = [int]$Schedule.MemoryMB; Estimate = $Estimate; Test = $Test
    }
}

# The group that may start now, or $null.
#  - a group needing a resource waits while a running group holds it and while a group queued before it needs the same one,
#    so the groups of one resource keep their order;
#  - an Alone group starts only when nothing runs and no other kind of group is queued, and nothing starts while it runs;
#  - a group does not start when the running groups plus it would need more memory than is free;
#  - of the groups that may start, the one expected to take longest goes first.
function Select-NextGroup($Queue, $Running, $FreeMemoryMB = $null) {
    $queued = @($Queue)
    $active = @($Running)
    if (@($active | Where-Object { $_.Alone }).Count) { return $null }
    $held = @($active | ForEach-Object { $_.Resources } | Where-Object { $_ })
    $inUse = 0
    foreach ($entry in $active) { $inUse += [int]$entry.MemoryMB }
    $ordinary = @($queued | Where-Object { -not $_.Alone })
    $best = $null
    foreach ($entry in $queued) {
        if ($entry.Alone) {
            if ($ordinary.Count -or $active.Count) { continue }
        }
        if ($null -ne $FreeMemoryMB -and $active.Count -and ($inUse + $entry.MemoryMB) -gt $FreeMemoryMB) { continue }
        $blocked = $false
        foreach ($resource in $entry.Resources) {
            if ($held -contains $resource) { $blocked = $true; break }
            foreach ($earlier in $queued) {
                if ($earlier.Index -lt $entry.Index -and $earlier.Resources -contains $resource) { $blocked = $true; break }
            }
            if ($blocked) { break }
        }
        if ($blocked) { continue }
        if ($null -eq $best -or $entry.Estimate -gt $best.Estimate -or ($entry.Estimate -eq $best.Estimate -and $entry.Index -lt $best.Index)) { $best = $entry }
    }
    return $best
}

# The groups waiting only for a resource a running group holds, for the progress line.
function Get-WaitingResources($Queue, $Running) {
    $held = @(@($Running) | ForEach-Object { $_.Resources } | Where-Object { $_ })
    return @(@($Queue) | ForEach-Object { $_.Resources } | Where-Object { $_ -and $held -contains $_ } | Select-Object -Unique)
}

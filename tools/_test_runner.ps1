# Process execution, memory-aware concurrency, group selection and run reporting for tools\test.ps1.
# Works in PowerShell 5.1 and 7.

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

# Queries available physical RAM in MiB via Win32 GlobalMemoryStatusEx; returns $null if unavailable.
function Get-AvailableMemoryMB {
    try {
        if (-not ('CrackdownNativeMemory' -as [type])) {
            Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class CrackdownNativeMemory {
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Auto)]
    public class MEMORYSTATUSEX {
        public uint dwLength = (uint)Marshal.SizeOf(typeof(MEMORYSTATUSEX));
        public uint dwMemoryLoad;
        public ulong ullTotalPhys;
        public ulong ullAvailPhys;
        public ulong ullTotalPageFile;
        public ulong ullAvailPageFile;
        public ulong ullTotalVirtual;
        public ulong ullAvailVirtual;
        public ulong ullAvailExtendedVirtual;
    }
    [DllImport("kernel32.dll", CharSet = CharSet.Auto, SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    public static extern bool GlobalMemoryStatusEx([In, Out] MEMORYSTATUSEX lpBuffer);
    public static long GetAvailableMB() {
        var status = new MEMORYSTATUSEX();
        if (!GlobalMemoryStatusEx(status)) return -1;
        return (long)(status.ullAvailPhys / (1024UL * 1024UL));
    }
}
'@ -ErrorAction Stop
        }
        $mb = [CrackdownNativeMemory]::GetAvailableMB()
        if ($mb -gt 0) { return [long]$mb }
    } catch { $null = $_ }
    try {
        $os = Get-CimInstance -ClassName Win32_OperatingSystem -ErrorAction Stop
        if ($os -and $os.FreePhysicalMemory -gt 0) { return [long][Math]::Floor($os.FreePhysicalMemory / 1024.0) }
    } catch { $null = $_ }
    return $null
}

function Get-BuildJobLimit(
    [int]$RequestedJobs = 0,
    $AvailableMemoryMB = $null,
    [int]$CpuCount = 0,
    [string]$EnvOverride = '',
    [switch]$Sequential
) {
    if ($CpuCount -le 0) { $CpuCount = [Math]::Max(1, [Environment]::ProcessorCount) }
    if ($Sequential) {
        return [pscustomobject]@{ Jobs = 1; Source = 'sequential'; AvailableMemoryMB = $AvailableMemoryMB; CpuCount = $CpuCount }
    }
    if ($RequestedJobs -gt 0) {
        return [pscustomobject]@{ Jobs = $RequestedJobs; Source = 'cli'; AvailableMemoryMB = $AvailableMemoryMB; CpuCount = $CpuCount }
    }
    if (-not [string]::IsNullOrWhiteSpace($EnvOverride)) {
        $parsed = 0
        if ([int]::TryParse($EnvOverride.Trim(), [ref]$parsed) -and $parsed -gt 0) {
            return [pscustomobject]@{ Jobs = $parsed; Source = 'env'; AvailableMemoryMB = $AvailableMemoryMB; CpuCount = $CpuCount }
        }
    }
    if ($null -eq $AvailableMemoryMB -or [double]$AvailableMemoryMB -le 0) {
        $fallback = [Math]::Max(1, [Math]::Min(2, $CpuCount))
        return [pscustomobject]@{ Jobs = $fallback; Source = 'fallback'; AvailableMemoryMB = $null; CpuCount = $CpuCount }
    }
    $avail = [double]$AvailableMemoryMB
    if ($avail -lt $script:LowMemoryThresholdMB) {
        return [pscustomobject]@{ Jobs = 1; Source = 'low-memory'; AvailableMemoryMB = [long]$avail; CpuCount = $CpuCount }
    }
    $cpuCap = [Math]::Max(1, [Math]::Min($script:MaxAutoBuildJobs, [int][Math]::Floor($CpuCount / 2)))
    $memJobs = [Math]::Max(1, [int][Math]::Floor(($avail - $script:ReserveMemoryMB) / $script:MemoryPerBuildJobMB))
    $jobs = [Math]::Max(1, [Math]::Min($cpuCap, $memJobs))
    return [pscustomobject]@{ Jobs = $jobs; Source = 'memory-aware'; AvailableMemoryMB = [long]$avail; CpuCount = $CpuCount }
}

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
        Manual = [bool]$Manual; ManualReason = $ManualReason; SkipReason = $SkipReason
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

function Select-TestSteps($Catalog, [string[]]$ValidGroups, [string]$Group = '', [string]$Filter = '', [switch]$IncludeManual) {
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

function Start-Native([string]$File, [string[]]$Arguments = @(), [bool]$Quiet = $false, [string]$WorkingDirectory = '', [string]$Group = '', [bool]$Buffered = $false) {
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
    }
    try {
        $job.Process = [System.Diagnostics.Process]::Start($info)
        $job.Process.StandardInput.Close()
    }
    catch {
        $job.Lines.Add("could not start ${File}: $($_.Exception.Message)")
        $job.Hidden.Add($job.Lines[0])
        return $job
    }
    $job.Readers = @($job.Process.StandardOutput, $job.Process.StandardError)
    $job.Pending = @($job.Readers[0].ReadLineAsync(), $job.Readers[1].ReadLineAsync())
    $script:LiveNative.Add($job)
    return $job
}

function Add-NativeLine($Job, [string]$Line) {
    $child = ConvertFrom-ChildProgress $Line
    if ($child) {
        $null = Set-ProgressChecks $script:Progress $script:Clock.Elapsed.TotalSeconds $child.Checks $child.Expected $child.Estimate $child.Detail $Job.Group
        return
    }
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
    return [bool]($Job.Pending[0] -or $Job.Pending[1])
}

function Complete-Native($Job) {
    $code = -1
    if ($Job.Process) {
        $Job.Process.WaitForExit()
        $code = $Job.Process.ExitCode
        $Job.Process.Dispose()
        $null = $script:LiveNative.Remove($Job)
    }
    [pscustomobject]@{ Code = $code; Skip = ''; Lines = $Job.Lines.ToArray(); Hidden = $Job.Hidden.ToArray(); Shown = $Job.Shown.ToArray(); Streamed = $true; VisiblePass = [bool]$Job.VisiblePass }
}

function Stop-LiveNative {
    foreach ($job in $script:LiveNative.ToArray()) {
        try {
            if ($job.Process -and -not $job.Process.HasExited) {
                $job.Process.Kill()
            }
        } catch { $null = $_ }
    }
    $script:LiveNative.Clear()
}

function Invoke-Native([string]$File, [string[]]$Arguments = @(), [bool]$Quiet = $false, [string]$WorkingDirectory = '') {
    $job = Start-Native $File $Arguments $Quiet $WorkingDirectory $script:Progress.Foreground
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
    if ($Test.Manual -or $Test.SkipReason) {
        $reason = if ($Test.Manual) {
            if ($Test.ManualReason) { $Test.ManualReason } else { 'manual/graphical test' }
        } else {
            $Test.SkipReason
        }
        $run = Skipped $reason
        $script:skipped[$name] = $reason
        Complete-ProgressGroup $script:Progress 'SKIPPED' $script:Clock.Elapsed.TotalSeconds $null $name
        Write-TestResult $Test $run
        return
    }
    Write-Step "Running $($Test.Title)"
    try {
        if ($Test.Block) { $run = & $Test.Block }
        else {
            $command = Get-NativeCommand $Test
            $run = if ($command.Skip) { $command } else { Invoke-Native $command.File $command.Arguments $Test.Quiet }
        }
    } catch {
        $errMsg = "runner error: $($_.Exception.Message)"
        $run = [pscustomobject]@{ Code = 1; Skip = ''; Lines = @($errMsg); Hidden = @($errMsg); Shown = @(); VisiblePass = $false }
    }
    if ($run -is [hashtable]) { $run = [pscustomobject]$run }
    if ($run.Skip) {
        $script:skipped[$name] = $run.Skip
        Complete-ProgressGroup $script:Progress 'SKIPPED' $script:Clock.Elapsed.TotalSeconds $null $name
    } else {
        Complete-Test $Test $run
    }
    Write-TestResult $Test $run
}

function Invoke-TestList($Tests) {
    foreach ($test in $Tests) { Invoke-Test $test }
}

function Write-RunReport([bool]$Finished) {
    $now = $script:Clock.Elapsed.TotalSeconds
    $execSeconds = ConvertTo-SafeSeconds ($now - $script:Progress.RunStart)
    $runKey = $script:mode + $(if ($script:skipped.Count) { '|without ' + (@($script:skipped.Keys | Sort-Object) -join ', ') } else { '' })
    $previous = if ($Finished) { Get-PreviousRun $script:History $runKey } else { $null }
    foreach ($line in (Format-TimingReport $script:Progress $now 0 $previous)) {
        if ($line -like 'WARNING:*') { Write-Host $line -ForegroundColor Yellow } else { Write-Host $line }
    }
    Write-Host "Configure and build time: $(Format-Elapsed $script:BuildSeconds)"
    Write-Host "Total wall-clock time:    $(Format-Elapsed $now)"
    if (-not $Finished) { Write-Host 'Run interrupted before the last group finished.' -ForegroundColor Yellow }
    $complete = $Finished -and $script:failed.Count -eq 0
    $null = Add-RunSample $script:History $runKey $complete $execSeconds ($script:Progress.Total - $script:skipped.Count)
    $null = Save-TestHistory $script:History
    if ($script:History.SaveProblem) { Write-Host "Timing history: not saved ($($script:History.SaveProblem))" -ForegroundColor Yellow }
    if ($script:History.Problem) { Write-Host "Timing history: the file was $($script:History.Problem), so this run started without it ($($script:History.Path))" -ForegroundColor Yellow }
}

# Validates Windows and Linux ReXGlue patch series and ensures Lote 1 (0105-0112) and Lote 2 (0113-0118) patches are present.
function Test-PatchSeriesApplication(
    [string]$SourceRepo,
    [string]$BaselineCommit,
    [object[]]$Patches,
    [string]$Platform,
    [string]$TempRoot,
    [string]$RepoRoot
) {
    $result = [pscustomobject]@{ Code = 0; Applied = 0; Total = $Patches.Count; Detail = '' }
    if (-not (Test-Path -LiteralPath (Join-Path $SourceRepo '.git'))) {
        $result.Code = 78
        $result.Detail = "BLOCKED: SDK source repository missing at '$SourceRepo'; cannot verify sequential $Platform patch application"
        return $result
    }
    $head = "$(& git -C $SourceRepo rev-parse HEAD 2>&1)".Trim()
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
    New-Item -ItemType Directory -Force -Path $stageDir | Out-Null
    $oldCeiling = $env:GIT_CEILING_DIRECTORIES
    $oldEap = $ErrorActionPreference
    try {
        $ErrorActionPreference = 'Continue'
        $archiveOut = & git -C $SourceRepo archive --format=tar --output $tarFile $head 2>&1
        if ($LASTEXITCODE -ne 0) {
            $result.Code = 1
            $result.Detail = "FAIL: git archive failed for $Platform staging: $($archiveOut -join ' ')"
            return $result
        }
        $tarOut = & tar -xf $tarFile -C $stageDir 2>&1
        if ($LASTEXITCODE -ne 0) {
            $result.Code = 1
            $result.Detail = "FAIL: tar extract failed for $Platform staging: $($tarOut -join ' ')"
            return $result
        }
        $env:GIT_CEILING_DIRECTORIES = (Resolve-Path -LiteralPath $TempRoot).Path
        foreach ($p in $Patches) {
            $checkOut = & git -C $stageDir apply --check $p.Path 2>&1
            if ($LASTEXITCODE -ne 0) {
                $result.Code = 1
                $result.Detail = "FAIL: $Platform patch $($p.Name) failed git apply --check after $($result.Applied)/$($Patches.Count): $($checkOut -join ' ')"
                return $result
            }
            $applyOut = & git -C $stageDir apply $p.Path 2>&1
            if ($LASTEXITCODE -ne 0) {
                $result.Code = 1
                $result.Detail = "FAIL: $Platform patch $($p.Name) failed git apply: $($applyOut -join ' ')"
                return $result
            }
            $result.Applied++
        }
        $result.Detail = "Sequential $Platform patch application: $($result.Applied)/$($Patches.Count) patches applied cleanly"
        return $result
    } finally {
        $ErrorActionPreference = $oldEap
        $env:GIT_CEILING_DIRECTORIES = $oldCeiling
        if (Test-Path -LiteralPath $tarFile) {
            $safeTar = Assert-SafeIsolatedPath $tarFile $TempRoot $RepoRoot
            Remove-Item -LiteralPath $safeTar -Force -ErrorAction SilentlyContinue
        }
        if (Test-Path -LiteralPath $stageDir) {
            $safeDir = Assert-SafeIsolatedPath $stageDir $TempRoot $RepoRoot
            Remove-Item -LiteralPath $safeDir -Recurse -Force -ErrorAction SilentlyContinue
        }
    }
}

function Test-RexgluePatchSeries([string]$RepoRoot, [string]$RuntimeConfig = 'Release') {
    $lines = New-Object System.Collections.Generic.List[string]
    $patchDir = Join-Path $RepoRoot 'patches\rexglue-sdk'
    $requiredCommon = @(
        '0105-self-suspend-guest-wait.patch',
        '0106-guest-spinlock-title-termination.patch',
        '0107-recompiled-module-unload-key.patch',
        '0108-heap-release-failure-address.patch',
        '0109-xex-load-keeps-heap-regions.patch',
        '0110-host-fp-exception-mask.patch',
        '0111-physical-heap-protect-and-watches.patch',
        '0112-kernel-object-leaks-and-ob-ref.patch',
        '0113-gpu-device-loss-monitor.patch',
        '0114-pipeline-storage-pending-flush.patch',
        '0117-vulkan-vram-fallback-and-device-fault.patch',
        '0118-vulkan-device-lost-and-crash-guards.patch',
        '0135-gpu-streamed-dynamic-pages.patch'
    )
    $requiredWindows = @(
        '0115-d3d12-device-lost-and-dred.windows.patch',
        '0116-d3d12-vertex-fetch-and-3d-wrapper-safety.windows.patch',
        '0133-d3d12-index-buffer-view-memo.windows.patch',
        '0134-d3d12-per-draw-vertex-buffer-residency.windows.patch',
        '0136-d3d12-streamed-dynamic-pages.windows.patch'
    )
    $requiredLinux = @(
        '0124-posix-wait-multiple-event-driven.linux.patch',
        '0128-posix-private-guest-memory-unlink.linux.patch',
        '0137-vulkan-per-draw-vertex-buffer-residency.linux.patch',
        '0138-vulkan-streamed-dynamic-pages.linux.patch',
        '0139-vulkan-unchanged-constant-writes.linux.patch',
        '0140-vulkan-float-constant-runs.linux.patch',
        '0141-vulkan-index-buffer-binding-memo.linux.patch',
        '0142-gpu-plugin-thinlto.linux.patch',
        '0153-inline-bit-scan-forward.linux.patch',
        '0154-texture-cache-resolve-target-index.linux.patch',
        '0155-vulkan-draw-state-memo.linux.patch'
    )
    $checks = 0
    $failures = 0
    try {
        $winPatches = @(Get-PlatformPatches $patchDir 'windows')
        $linPatches = @(Get-PlatformPatches $patchDir 'linux')
        $checks += 2
        $lines.Add("Windows patch series: $($winPatches.Count) patches")
        $lines.Add("Linux patch series: $($linPatches.Count) patches")
        $winNames = @($winPatches | ForEach-Object { $_.Name })
        $linNames = @($linPatches | ForEach-Object { $_.Name })
        foreach ($name in $requiredCommon) {
            $checks += 2
            if ($winNames -notcontains $name) { $failures++; $lines.Add("FAIL: missing Windows patch $name") }
            if ($linNames -notcontains $name) { $failures++; $lines.Add("FAIL: missing Linux patch $name") }
        }
        foreach ($name in $requiredWindows) {
            $checks += 2
            if ($winNames -notcontains $name) { $failures++; $lines.Add("FAIL: missing Windows patch $name") }
            if ($linNames -contains $name) { $failures++; $lines.Add("FAIL: Windows-only patch leaked into Linux series: $name") }
        }
        foreach ($name in $requiredLinux) {
            $checks += 2
            if ($linNames -notcontains $name) { $failures++; $lines.Add("FAIL: missing Linux patch $name") }
            if ($winNames -contains $name) { $failures++; $lines.Add("FAIL: Linux-only patch leaked into Windows series: $name") }
        }
        $layout = Get-RexglueLayout $RepoRoot $RuntimeConfig
        $checks++
        if ($layout.Baseline['SDK_VERSION'] -ne '0.10.0' -or $layout.Baseline['SDK_TAG'] -ne 'v0.10.0') {
            $failures++
            $lines.Add("FAIL: expected pinned ReXGlue 0.10.0 (tag v0.10.0), found $($layout.Baseline['SDK_VERSION']) ($($layout.Baseline['SDK_TAG']))")
        }
        $inputs = Get-RexglueRuntimeInputs $layout 'patched'
        $fp1 = Get-RexglueInputsSha256 $inputs
        $mutated = [ordered]@{}
        foreach ($k in $inputs.Keys) { $mutated[$k] = $inputs[$k] }
        $mutated['patch.0113-gpu-device-loss-monitor.patch'] = '0' * 64
        $fp2 = Get-RexglueInputsSha256 $mutated
        $checks++
        if ($fp1 -eq $fp2) {
            $failures++
            $lines.Add('FAIL: changing an SDK patch hash did not invalidate runtime fingerprint')
        } else {
            $lines.Add("Runtime fingerprint ($RuntimeConfig): $($fp1.Substring(0, 12)) (invalidation verified)")
        }

        $sdkSrc = Join-Path $RepoRoot 'out\rexglue-sdk-src'
        $tempRoot = [IO.Path]::GetTempPath()
        $blocked = $false
        foreach ($pair in @(@('windows', $winPatches), @('linux', $linPatches))) {
            $plat = $pair[0]
            $plist = $pair[1]
            $checks++
            $app = Test-PatchSeriesApplication -SourceRepo $sdkSrc -BaselineCommit $layout.Baseline['SDK_COMMIT'] `
                -Patches $plist -Platform $plat -TempRoot $tempRoot -RepoRoot $RepoRoot
            $lines.Add($app.Detail)
            if ($app.Code -eq 78) { $blocked = $true }
            elseif ($app.Code -ne 0) { $failures++ }
        }
        if ($blocked -and $failures -eq 0) {
            $lines.Add("rexglue-patch-series: $checks checks, 0 failed (BLOCKED: SDK source missing)")
            return [pscustomobject]@{ Code = 78; Skip = ''; Lines = $lines.ToArray(); Hidden = @(); Shown = $lines.ToArray() }
        }
    } catch {
        $failures++
        $lines.Add("FAIL: $($_.Exception.Message)")
    }
    $lines.Add("rexglue-patch-series: $checks checks, $failures failed")
    return [pscustomobject]@{ Code = $(if ($failures -gt 0) { 1 } else { 0 }); Skip = ''; Lines = $lines.ToArray(); Hidden = @(); Shown = $lines.ToArray() }
}

# Copies the validated patched rexruntime DLL into a runtime test build directory when missing or stale.
function Sync-TestRuntimeDll($Layout, [string]$DestDir) {
    $suffix = Get-RexglueConfigSuffix $Layout.Config
    $dllName = "rexruntime$suffix.dll"
    $src = Join-Path $Layout.SdkDir "bin\$dllName"
    if (-not (Test-Path -LiteralPath $src -PathType Leaf)) {
        throw "Installed patched runtime DLL missing: $src"
    }
    $dest = Join-Path $DestDir $dllName
    if ((Test-Path -LiteralPath $dest -PathType Leaf) -and (Get-FileSha256 $dest) -eq (Get-FileSha256 $src)) {
        return
    }
    New-Item -ItemType Directory -Force -Path $DestDir | Out-Null
    Copy-Item -LiteralPath $src -Destination $dest -Force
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
        if ($fullTarget -ieq $fullRepo -or $fullRepo.StartsWith($fullTarget + '\', [StringComparison]::OrdinalIgnoreCase)) {
            throw "Refusing repository root or ancestor: $fullTarget"
        }
    }
    return $fullTarget
}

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

function Test-RexgluePatchSeries([string]$RepoRoot, [string]$RuntimeConfig = 'Release') {
    $lines = New-Object System.Collections.Generic.List[string]
    $patchDir = Join-Path $RepoRoot 'patches\rexglue-sdk'  # the v0.10.0 rollback stack, whatever the selector says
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
        $layout = Get-RexglueLayout $RepoRoot $RuntimeConfig 'rexglue-sdk'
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

        $sdkWorkspace = Get-ReadySdkWorkspace $RepoRoot $layout.Baseline
        $sdkSrc = if ($sdkWorkspace) { $sdkWorkspace.Path } else { Join-Path $RepoRoot ('out\' + (Get-SdkWorkspaceFolderName $layout.Baseline)) }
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

# The source workspace a stack is pinned to, whatever stack is active: the default folder under out\ named by the stack's
# own baseline, ready at its commit, or an empty string. Overrides of the active workspace never apply to it.
function Get-RexglueStackWorkspace([string]$RepoRoot, [string]$Stack) {
    $pinned = (Get-RexglueLayout $RepoRoot 'Release' $Stack).Baseline
    $path = Join-Path $RepoRoot (Join-Path 'out' (Get-SdkWorkspaceFolderName $pinned))
    Assert-SdkWorkspaceSafe $RepoRoot $path
    if ((Get-SdkWorkspaceState $path $pinned).State -eq 'ready') { return $path }
    return ''
}

# The stacks up to v0.13 build the Vulkan backend on Linux only, so their Windows tree has none of its fixes. Every
# later stack builds it on both platforms and must carry them in both trees.
function Test-VulkanFixesExpected([string]$Stack, [string]$Platform) {
    if ($Platform -eq 'linux') { return $true }
    return $Stack -notin 'rexglue-sdk', 'rexglue-sdk-v0.12', 'rexglue-sdk-v0.13'
}

# Replays one patch stack on its pinned upstream commit for both platforms and checks the final trees. $SourceRepo must be
# the workspace pinned by that stack's baseline.env; a workspace at another commit fails instead of being used.
function Test-RexglueCandidate([string]$RepoRoot, [string]$Stack, [string]$SourceRepo) {
    $lines = [Collections.Generic.List[string]]::new()
    $code = 0
    if (-not (Get-RexglueLayout $RepoRoot 'Release' $Stack).Modular) {
        return [pscustomobject]@{ Code = 0; Skip = "$Stack is the two-library rollback stack; Test-RexgluePatchSeries covers it"; Lines = @(); Hidden = @(); Shown = @() }
    }
    if (-not $SourceRepo) {
        $code = 78
        $lines.Add("No SDK source workspace for $Stack at its pinned commit was found; tools\build.ps1 fetches the active one.")
    } else {
        $patchDir = Join-Path $RepoRoot "patches\$Stack"
        $pinned = (Get-RexglueLayout $RepoRoot 'Release' $Stack).Baseline
        $baseline = $pinned['SDK_COMMIT']
        $version = $pinned['SDK_VERSION']
        $ledgerFile = Join-Path $RepoRoot ('docs\rexglue-' + ($Stack -replace '^rexglue-sdk-', '') + '-migration-ledger.md')
        $lines.Add("$Stack pins ReXGlue $version at $baseline")
        $unpinned = $baseline -notmatch '^[0-9a-f]{40}$' -or $pinned['SDK_TAG'] -ne "v$version"
        if ($unpinned) {
            $code = 1
            $lines.Add("FAIL: $Stack baseline.env does not pin a full commit and the tag v$version")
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
                $ledger = Read-RexgluePatchLedger $ledgerFile
                $final = [regex]::Match([IO.File]::ReadAllText($ledgerFile), '\*\*Final inventory\*\*: `(\d+)` patches \(`(\d+)` Windows, `(\d+)` Linux\)')
                if ($final.Success) {
                    $stated = [int]$final.Groups[$(if ($platform -eq 'windows') { 2 } else { 3 })].Value
                    if ($stated -ne $patches.Count) {
                        throw "The ledger states $stated $platform patches in the final inventory, the series has $($patches.Count)"
                    }
                }
                $vulkanExpected = Test-VulkanFixesExpected $Stack $platform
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
                    # Data-driven checks against the ledger: every cited file exists in the final tree, every
                    # legacy setting alias is registered and points at a declared setting.
                    foreach ($decision in $ledger.Decisions) {
                        # The closure cannot see the script functions, so the platform comes from the name here.
                        $decisionPlatform = if ($decision.Name -match '\.(windows|linux)\.patch$') { $Matches[1] } else { 'shared' }
                        if ($decisionPlatform -ne 'shared' -and $decisionPlatform -ne $Platform) { continue }
                        foreach ($cited in $decision.Paths) {
                            if (-not (Test-Path -LiteralPath (Join-Path $Tree $cited) -PathType Leaf)) {
                                throw "$($decision.Name) ($($decision.Status)) cites $cited, which is not in the $Platform final tree"
                            }
                        }
                    }
                    $aliasFile = [IO.File]::ReadAllText((Join-Path $Tree 'src/base/settings/aliases.cpp'))
                    $declared = $null
                    foreach ($alias in $ledger.Aliases) {
                        $scope = if ($alias.Source -match '^(shared|windows|linux)\b') { $Matches[1] } else { 'shared' }
                        if ($scope -ne 'shared' -and $scope -ne $Platform) { continue }
                        $pair = '\{"' + [regex]::Escape($alias.Legacy) + '",\s*"' + [regex]::Escape($alias.Key) + '"\}'
                        if ($aliasFile -notmatch $pair) { throw "Missing setting alias $($alias.Legacy) -> $($alias.Key) in the $Platform final tree" }
                        if ($null -eq $declared) {
                            $declared = [Collections.Generic.List[string]]::new()
                            foreach ($file in (Get-ChildItem -LiteralPath $Tree -Recurse -File -Include '*.h', '*.cpp' |
                                    Where-Object { $_.FullName -notmatch '[\\/]thirdparty[\\/]' })) {
                                $declared.Add([IO.File]::ReadAllText($file.FullName))
                            }
                        }
                        $member = $alias.Key.Substring($alias.Key.LastIndexOf('.') + 1)
                        $found = $false
                        foreach ($text in $declared) {
                            if ($text -match ('REX_SETTING\([^,]+,\s*' + [regex]::Escape($member) + '\s*,')) { $found = $true; break }
                        }
                        if (-not $found) { throw "The alias $($alias.Legacy) points at $($alias.Key), but no setting named $member is declared in the $Platform final tree" }
                    }
                    # Behavior the candidate series adds on top of the pinned tree.
                    $sharedMemory = [IO.File]::ReadAllText((Join-Path $Tree 'src/gpu/xenos/shared_memory.cpp'))
                    if ($sharedMemory -notmatch '(?s)bool SharedMemory::RequestRange\(.+?AreRangesValidLockFree') {
                        throw 'Shared memory RequestRange lost its lock free validity fast path'
                    }
                    if ($sharedMemory -notmatch 'GetInvalidationExpandPages\(\)' -or $sharedMemory -notmatch 'std::bit_floor') {
                        throw 'Shared memory invalidation lost the aligned expansion'
                    }
                    $vmx = [IO.File]::ReadAllText((Join-Path $Tree 'include/rex/ppc/vmx.h'))
                    if (-not $vmx.Contains('0x47FFE000')) { throw 'vpkd3d128 lost the Xenos float16 clamp threshold' }
                    if ($Platform -eq 'windows') {
                        $d3d12 = [IO.File]::ReadAllText((Join-Path $Tree 'src/gpu/xenos/d3d12/command_processor.cpp'))
                        if ($d3d12 -notmatch '(?s)bool D3D12CommandProcessor::BeginGuestOcclusionQuery\(\).+?pending_occlusion_queries_\.front\(\)\.host_index == host_index.+?CheckSubmissionFence') {
                            throw 'D3D12 occlusion query index reuse no longer awaits the pending result'
                        }
                        if ($d3d12 -match 'vertex_buffers_in_sync_') { throw 'D3D12 draws use the cross draw vertex buffer residency cache again' }
                    }
                    if ($vulkanExpected) {
                        $vulkan = [IO.File]::ReadAllText((Join-Path $Tree 'src/gpu/xenos/vulkan/command_processor.cpp'))
                        if ($vulkan -notmatch '(?s)bool VulkanCommandProcessor::BeginGuestOcclusionQuery\(.+?CompleteOcclusionQueries\(true\).+?AcquireOcclusionQueryIndex') {
                            throw 'Vulkan occlusion query index reuse no longer awaits results still in flight'
                        }
                        if ($vulkan -match 'vertex_buffers_in_sync_') { throw 'Vulkan draws use the cross draw vertex buffer residency cache again' }
                    }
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
            $inputs = Get-RexglueRuntimeInputs (Get-RexglueLayout $RepoRoot 'Release' $Stack) 'patched'
            $reference = Get-RexglueInputsSha256 $inputs
            $lastPatch = @($inputs.Keys | Where-Object { $_ -like 'patch.0*' })[-1]
            foreach ($changed in @('baseline.SDK_COMMIT', $lastPatch)) {
                $mutated = [ordered]@{}
                foreach ($k in $inputs.Keys) { $mutated[$k] = $inputs[$k] }
                $mutated[$changed] = '0' * 64
                if ((Get-RexglueInputsSha256 $mutated) -eq $reference) {
                    $code = 1
                    $lines.Add("FAIL: changing $changed did not change the $Stack runtime fingerprint")
                }
            }
            $lines.Add("$Stack runtime fingerprint $($reference.Substring(0, 12)) follows the pinned commit and every patch hash")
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

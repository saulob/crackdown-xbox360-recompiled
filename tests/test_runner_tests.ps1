# Regression tests for Crackdown's modernized test runner infrastructure:
# group discovery, filtering, exit codes, skipped/manual reporting, memory-aware concurrency,
# incremental configure detection, runtime registration, patch fingerprint invalidation and path safety.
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
    if (-not $condition) {
        $script:failures++
        Write-Output "FAIL $what"
    }
}

function Equal($actual, $expected, [string]$what) {
    $script:checks++
    if ("$actual" -cne "$expected") {
        $script:failures++
        Write-Output "FAIL $what (expected '$expected', got '$actual')"
    }
}

function Write-Host($Object = '', $ForegroundColor = $null, [switch]$NoNewline) { $script:output.Add("$Object") }
function Write-Step([string]$Text) { $script:output.Add("==> $Text") }

$tempRoot = [IO.Path]::GetTempPath()
$work = Assert-SafeIsolatedPath (Join-Path $tempRoot "crackdown-test-runner-$PID") $tempRoot $repoRoot
New-Item -ItemType Directory -Force -Path $work | Out-Null
$shell = (Get-Process -Id $PID).Path
$script:RepoRoot = $repoRoot
$script:PureBuildDir = $work
$script:RuntimeBuildDir = $work

function New-SyntheticStep([string]$Key, [string]$Code, [string[]]$Groups = @('pure'), [switch]$Manual, [string]$ManualReason = '') {
    $file = Join-Path $work ((($Key -replace '[^A-Za-z0-9_-]', '_') + '.ps1'))
    [IO.File]::WriteAllText($file, "`$ErrorActionPreference = 'Stop'`n$Code`n")
    $command = { [pscustomobject]@{ Skip = ''; File = $shell; Arguments = @('-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File', $file) } }.GetNewClosure()
    Test-Step "synthetic $Key" -Command $command -Key $Key -Groups $Groups -Manual:$Manual -ManualReason $ManualReason
}

function Start-SyntheticRun($Tests) {
    $script:output.Clear()
    $script:captured = @{}
    $script:skipped = @{}
    $script:blocked = @{}
    $script:exitCodes = @{}
    $script:failed = New-Object System.Collections.Generic.List[string]
    $script:mode = 'synthetic'
    $script:BuildSeconds = 0
    $script:Clock = [Diagnostics.Stopwatch]::StartNew()
    $script:History = New-TestHistory (Join-Path $work 'history\timings.json')
    $groups = @($Tests | ForEach-Object { New-ProgressGroup (Get-TestName $_) $_.Platform 'main' 0 $_.Nominal })
    $script:Progress = New-ProgressReporter $groups 0 $false { param([string]$Text, [bool]$NoNewline) Write-Host $Text } 3600
    Invoke-TestList $Tests
}

try {
    # 0. The Vulkan backend is built on both platforms, so its fixes apply on Windows too.
$patchDir = Join-Path $repoRoot 'patches\rexglue-sdk'
foreach ($name in '0053-vulkan-occlusion-query-results.patch', '0137-vulkan-per-draw-vertex-buffer-residency.patch') {
    Check (@(Get-PlatformPatches $patchDir 'windows' | Where-Object { $_.Name -eq $name }).Count -eq 1) "the series applies $name on Windows"
}

# 1. Path safety guards
    foreach ($unsafe in @('', '   ', '.', '..', $repoRoot, (Split-Path $repoRoot -Parent), (Join-Path $work '.git\foo'), (Join-Path $work '.claude\bar'))) {
        $threw = $false
        try { $null = Assert-SafeIsolatedPath $unsafe $tempRoot $repoRoot } catch { $threw = $true }
        Check $threw "Assert-SafeIsolatedPath rejects unsafe path '$unsafe'"
    }

    # 2. Memory detection and memory-aware concurrency limits
    $mem = Get-AvailableMemoryMB
    Check ($null -eq $mem -or $mem -gt 0) 'Get-AvailableMemoryMB returns positive MiB or safe null'

    $planAuto = Get-BuildJobLimit -RequestedJobs 0 -AvailableMemoryMB 16384 -CpuCount 16
    Equal $planAuto.Jobs 8 '16 GiB + 16 CPUs capped at 8 auto jobs'
    Equal $planAuto.Source 'memory-aware' '16 GiB uses memory-aware policy'

    $planMid = Get-BuildJobLimit -RequestedJobs 0 -AvailableMemoryMB 6144 -CpuCount 16
    Equal $planMid.Jobs 2 '6 GiB free limits compile concurrency to 2 jobs'

    $planLow = Get-BuildJobLimit -RequestedJobs 0 -AvailableMemoryMB 3072 -CpuCount 16
    Equal $planLow.Jobs 1 'low available memory (<4 GiB) drops to 1 job'
    Equal $planLow.Source 'low-memory' 'low-memory source reported'

    $planFallback = Get-BuildJobLimit -RequestedJobs 0 -AvailableMemoryMB $null -CpuCount 16
    Equal $planFallback.Jobs 2 'unavailable memory uses conservative fallback (max 2)'
    Equal $planFallback.Source 'fallback' 'fallback source reported'

    $planCli = Get-BuildJobLimit -RequestedJobs 5 -AvailableMemoryMB 2048 -CpuCount 16
    Equal $planCli.Jobs 5 'explicit -Jobs overrides memory-aware limit'
    Equal $planCli.Source 'cli' 'cli override source reported'

    $planEnv = Get-BuildJobLimit -RequestedJobs 0 -AvailableMemoryMB 2048 -CpuCount 16 -EnvOverride '3'
    Equal $planEnv.Jobs 3 'CRACKDOWN_TEST_JOBS env override honored'
    Equal $planEnv.Source 'env' 'env override source reported'

    $planSeq = Get-BuildJobLimit -RequestedJobs 5 -AvailableMemoryMB 16384 -CpuCount 16 -Sequential
    Equal $planSeq.Jobs 1 '-Sequential forces 1 job'
    Equal $planSeq.Source 'sequential' 'sequential source reported'

    # 3. Group discovery, filtering, invalid filters, and manual/graphical protection
    $validGroups = @('all', 'pure', 'runtime', 'lote1', 'manual')
    $cat = @(
        (New-SyntheticStep 'alpha_tests' "Write-Output 'alpha_tests: passed (5 checks)'; exit 0" @('pure', 'lote1')),
        (New-SyntheticStep 'beta_tests' "Write-Output 'beta failure detail'; exit 7" @('pure')),
        (New-SyntheticStep 'gui_window_test' "throw 'MUST NEVER EXECUTE'" @('runtime', 'lote1', 'manual') -Manual -ManualReason 'creates an SDL window')
    )
    Equal (@(Select-TestSteps $cat $validGroups 'pure' '').Count) 2 'group filtering selects only group members'
    Equal (@(Select-TestSteps $cat $validGroups 'lote1' '').Count) 2 'lote1 includes pure and manual marker'
    Equal (@(Select-TestSteps $cat $validGroups 'all' 'alpha').Count) 1 'regex filter narrows selection'
    Equal (@(Select-TestSteps $cat $validGroups 'all' 'no_such_match').Count) 0 'non-matching filter yields empty list'

    # Words and commas are alternatives, so a filter never needs a pipe (wsl.exe and shells take it for a command separator).
    Equal (ConvertTo-TestFilter 'alpha beta') 'alpha|beta' 'words are alternatives'
    Equal (ConvertTo-TestFilter 'alpha,beta') 'alpha|beta' 'commas are alternatives'
    Equal (ConvertTo-TestFilter 'alpha|beta') 'alpha|beta' 'a pipe filter is kept'
    Equal (ConvertTo-TestFilter '^a{1,2}$') '^a{1,2}$' 'a filter with a repetition count is a regex'
    Equal (ConvertTo-TestFilter '') '' 'an empty filter stays empty'
    Equal (@(Select-TestSteps $cat $validGroups 'all' 'alpha,beta').Count) 2 'comma filter selects both tests'
    Equal (@(Select-TestSteps $cat $validGroups 'all' 'alpha beta').Count) 2 'word filter selects both tests'
    Equal (@(Select-TestSteps $cat $validGroups 'all' 'alpha|beta').Count) 2 'pipe filter selects both tests'

    $badGroupThrew = $false
    try { $null = Select-TestSteps $cat $validGroups 'nonexistent_group' '' } catch { $badGroupThrew = $true }
    Check $badGroupThrew 'invalid group name throws clear error'

    $badRegexThrew = $false
    try { $null = Select-TestSteps $cat $validGroups 'all' '[unclosed' } catch { $badRegexThrew = $true }
    Check $badRegexThrew 'invalid filter regex throws clear error'

    # 4. Execution: pass, fail followed by pass, SkipReason followed by pass, block exception, duplicate PASS suppression
    $execSuite = @(
        (New-SyntheticStep 'alpha_tests' "Write-Output 'alpha_tests: passed (5 checks)'; exit 0" @('pure', 'lote1')),
        (New-SyntheticStep 'beta_tests' "Write-Output 'beta failure detail'; exit 7" @('pure')),
        (Test-Step 'expected_miss_skipped' -Key 'expected_miss_skipped' -Kind 'skip' -Groups @('pure') -SkipReason 'requires patched SDK source tree'),
        (Test-Step 'prerequisite_blocked' -Key 'prerequisite_blocked' -Kind 'skip' -Groups @('pure') -BlockedReason 'requires the local codegen output'),
        (New-SyntheticStep 'gamma_native_pass' "Write-Output 'PASS: 0 failure(s)'; exit 0" @('pure')),
        (Test-Step 'throwing_block' -Key 'throwing_block' -Kind 'script' -Groups @('pure') -Block { throw 'simulated infrastructure error' }),
        (New-SyntheticStep 'delta_after_error' "Write-Output 'delta ok'; exit 0" @('pure')),
        (New-SyntheticStep 'blocked_sandbox_test' "Write-Output 'BLOCKED: sandbox denied canonical path'; exit 78" @('pure')),
        (New-SyntheticStep 'gui_window_test' "throw 'MUST NEVER EXECUTE'" @('runtime', 'lote1', 'manual') -Manual -ManualReason 'creates an SDL window')
    )
    Start-SyntheticRun $execSuite
    Equal $script:failed.Count 2 'beta_tests and throwing_block both recorded as failures'
    Equal $script:blocked.Count 2 'exit code 78 and a missing prerequisite are both recorded as BLOCKED (not PASS or FAIL)'
    Check ($script:blocked.ContainsKey('blocked_sandbox_test')) 'blocked test key recorded'
    Check ($script:blocked.ContainsKey('prerequisite_blocked') -and -not $script:skipped.ContainsKey('prerequisite_blocked')) 'a missing prerequisite is BLOCKED, not SKIPPED'
    Equal (Get-ProgressGroup $script:Progress 'prerequisite_blocked').State 'BLOCKED' 'blocked prerequisite state recorded'
    Equal (Get-ProgressGroup $script:Progress 'blocked_sandbox_test').State 'BLOCKED' 'blocked test state recorded'
    Equal $script:exitCodes['beta_tests'] 7 'exact non-zero exit code preserved'
    Equal $script:exitCodes['throwing_block'] 1 'thrown block records exit code 1 without aborting suite'
    Check ($script:skipped.ContainsKey('expected_miss_skipped')) 'SkipReason test reported as skipped without crashing'
    Check ($script:skipped.ContainsKey('gui_window_test')) 'manual/graphical test reported as skipped'
    Equal (Get-ProgressGroup $script:Progress 'alpha_tests').State 'PASS' 'passing test state recorded'
    Equal (Get-ProgressGroup $script:Progress 'alpha_tests').Checks 5 'check count extracted from output'
    Equal (Get-ProgressGroup $script:Progress 'beta_tests').State 'FAIL' 'failing test state recorded'
    Equal (Get-ProgressGroup $script:Progress 'expected_miss_skipped').State 'SKIPPED' 'SkipReason test marked SKIPPED'
    Equal (Get-ProgressGroup $script:Progress 'gamma_native_pass').State 'PASS' 'test after failure and skip still executes and passes'
    Equal (Get-ProgressGroup $script:Progress 'delta_after_error').State 'PASS' 'test after infrastructure exception still executes and passes'
    Equal (Get-ProgressGroup $script:Progress 'gui_window_test').State 'SKIPPED' 'manual test never executed'

    # Duplicate PASS suppression: gamma_native_pass already printed 'PASS: 0 failure(s)', so no redundant '    PASS'
    $gammaIdx = $output.IndexOf('==> Running synthetic gamma_native_pass')
    $nextIdx = $output.IndexOf('==> Running throwing_block')
    $gammaSlice = $output.GetRange($gammaIdx, $nextIdx - $gammaIdx)
    Check (($gammaSlice -contains 'PASS: 0 failure(s)') -and -not ($gammaSlice -contains '    PASS')) 'duplicate PASS line suppressed when native test prints PASS'
    $deltaIdx = $output.IndexOf('==> Running synthetic delta_after_error')
    $deltaSlice = $output.GetRange($deltaIdx, [Math]::Min(5, $output.Count - $deltaIdx))
    Check ($deltaSlice -contains '    PASS') 'PASS line still printed when native test does not print PASS'

    # 4b. Comparable run timing separates configure/build time from test execution time
    $script:output.Clear()
    $script:failed.Clear()
    $script:skipped.Clear()
    $script:BuildSeconds = 20.0
    $script:mode = 'timing-check'
    $script:History = New-TestHistory (Join-Path $work 'history\comparable.json')
    $timingGroup = New-ProgressGroup 'only_step' 'windows' 'main' 0 1.0 $true $null
    $script:Progress = New-ProgressReporter @($timingGroup) 20.0 $false { param([string]$Text, [bool]$NoNewline) Write-Host $Text } 3600
    Start-ProgressGroup $script:Progress 'only_step' 20.0
    Complete-ProgressGroup $script:Progress 'PASS' 23.0
    $script:Clock = [pscustomobject]@{ Elapsed = [TimeSpan]::FromSeconds(23.0) }
    Write-RunReport $true
    $reportText = $output -join "`n"
    Check ($reportText.Contains('Configure and build time: 20s') -and $reportText.Contains('Total wall-clock time:    23s')) 'report separates configure/build and wall-clock time'
    $savedRun = Get-PreviousRun (New-TestHistory (Join-Path $work 'history\comparable.json')) 'timing-check'
    Check ($null -ne $savedRun -and $savedRun.seconds -eq 3.0) "comparable run history stores execution-only time (expected 3, got $($savedRun.seconds))"

    # 4c. Conditional header paths in tools/test.ps1 match tests/cmake/*.cmake
    $testPs1Text = [IO.File]::ReadAllText((Join-Path $repoRoot 'tools\test.ps1'))
    Check ($testPs1Text.Contains('rex\filesystem\expected_miss.h')) 'expected_miss_tests conditional header path matches CMake'

    # 5. Live process cleanup on interruption
    $hung = Start-Native $shell @('-NoProfile', '-NonInteractive', '-Command', '[Threading.Thread]::Sleep(30000)') $true '' '' $true
    Stop-LiveNative
    Check ($script:LiveNative.Count -eq 0 -and $hung.Process.WaitForExit(10000)) 'interrupted child process terminated cleanly'

    # 6. Runtime test registration and graphical test exclusion in tests/CMakeLists.txt
    $testsCmake = [IO.File]::ReadAllText((Join-Path $repoRoot 'tests\CMakeLists.txt'))
    foreach ($rt in @('crackdown_physical_heap_stress', 'crackdown_title_thread_shutdown_tests')) {
        Check ($testsCmake.Contains($rt)) "headless runtime test '$rt' is registered in tests/CMakeLists.txt"
    }
    $internalCmake = [IO.File]::ReadAllText((Join-Path $repoRoot 'tests\sdk_internal\include.cmake'))
    foreach ($rt in @('crackdown_lote1_runtime_tests', 'crackdown_lote3_audio_runtime_tests')) {
        Check ($internalCmake.Contains($rt)) "SDK-internal runtime test '$rt' is defined in tests/sdk_internal/include.cmake"
    }
    Check (-not $testsCmake.Contains('crackdown_shutdown_order_tests')) 'graphical shutdown_order_tests is excluded from headless tests/CMakeLists.txt'

    # 7. The series replay needs the pinned SDK source; without it the step is blocked, never passed.
    $noSource = Test-RexglueCandidate $repoRoot ''
    Equal $noSource.Code 78 "the series replay reports BLOCKED without an SDK source workspace ($($noSource.Lines -join ' | '))"

    # 7b. Sequential patch application regression tests (isolated synthetic git repo in $work)
    $synRepo = Assert-SafeIsolatedPath (Join-Path $work 'syn-sdk-repo') $tempRoot $repoRoot
    $synPatches = Assert-SafeIsolatedPath (Join-Path $work 'syn-patches') $tempRoot $repoRoot
    New-Item -ItemType Directory -Force -Path $synRepo, $synPatches | Out-Null
    $oldGitEap = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    $null = & git -C $synRepo init -q 2>&1
    $null = & git -C $synRepo config core.autocrlf false 2>&1
    $null = & git -C $synRepo config user.email "test@example.com" 2>&1
    $null = & git -C $synRepo config user.name "Test" 2>&1
    [IO.File]::WriteAllText((Join-Path $synRepo 'a.txt'), "line1`nline2`nline3`n", (New-Object Text.UTF8Encoding $false))
    $null = & git -C $synRepo add a.txt 2>&1
    $null = & git -C $synRepo commit -q -m "base" 2>&1
    $synHead = "$(& git -C $synRepo rev-parse HEAD 2>&1)".Trim()
    $ErrorActionPreference = $oldGitEap

    $p1Path = Join-Path $synPatches '0001-base.patch'
    $p2Path = Join-Path $synPatches '0002-dependent.patch'
    $pBadCtxPath = Join-Path $synPatches '0003-bad-context.linux.patch'
    [IO.File]::WriteAllText($p1Path, "diff --git a/a.txt b/a.txt`n--- a/a.txt`n+++ b/a.txt`n@@ -1,3 +1,3 @@`n line1`n-line2`n+line2-p1`n line3`n", (New-Object Text.UTF8Encoding $false))
    [IO.File]::WriteAllText($p2Path, "diff --git a/a.txt b/a.txt`n--- a/a.txt`n+++ b/a.txt`n@@ -1,3 +1,3 @@`n line1`n-line2-p1`n+line2-p2`n line3`n", (New-Object Text.UTF8Encoding $false))
    [IO.File]::WriteAllText($pBadCtxPath, "diff --git a/a.txt b/a.txt`n--- a/a.txt`n+++ b/a.txt`n@@ -1,3 +1,3 @@`n line1`n-nonexistent`n+broken`n line3`n", (New-Object Text.UTF8Encoding $false))

    $p1Obj = [pscustomobject]@{ Name = '0001-base.patch'; Path = $p1Path }
    $p2Obj = [pscustomobject]@{ Name = '0002-dependent.patch'; Path = $p2Path }
    $pBadObj = [pscustomobject]@{ Name = '0003-bad-context.linux.patch'; Path = $pBadCtxPath }

    $okApp = Test-PatchSeriesApplication $synRepo $synHead @($p1Obj, $p2Obj) 'windows' $tempRoot $repoRoot
    Equal $okApp.Code 0 "valid sequential patch series applies cleanly ($($okApp.Detail))"
    Equal $okApp.Applied 2 'valid sequential series applied both patches'

    $badOrder = Test-PatchSeriesApplication $synRepo $synHead @($p2Obj, $p1Obj) 'windows' $tempRoot $repoRoot
    Equal $badOrder.Code 1 'incorrect patch ordering fails sequential application'

    $missingPrereq = Test-PatchSeriesApplication $synRepo $synHead @($p2Obj) 'windows' $tempRoot $repoRoot
    Equal $missingPrereq.Code 1 'missing prerequisite patch fails sequential application'

    $badLinux = Test-PatchSeriesApplication $synRepo $synHead @($p1Obj, $pBadObj) 'linux' $tempRoot $repoRoot
    Equal $badLinux.Code 1 'failed Linux patch application reports failure (never false positive)'
    Check ($badLinux.Detail.Contains('linux') -and $badLinux.Detail.Contains('0003-bad-context.linux.patch')) 'failed Linux patch detail names platform and patch'

    $gitCmd = Get-Command git -ErrorAction SilentlyContinue
    $posixTar = if ($gitCmd) { Join-Path (Split-Path (Split-Path $gitCmd.Source)) 'usr\bin\tar.exe' } else { '' }
    if ($env:SystemRoot -and $posixTar -and (Test-Path -LiteralPath $posixTar)) {
        $oldPath = $env:PATH
        try {
            $env:PATH = "$(Split-Path $posixTar);$oldPath"
            $posixFirst = Test-PatchSeriesApplication $synRepo $synHead @($p1Obj, $p2Obj) 'windows' $tempRoot $repoRoot
        } finally { $env:PATH = $oldPath }
        Equal $posixFirst.Code 0 "patch series staging extracts with Git's POSIX tar first on PATH ($($posixFirst.Detail))"
    }

    $pTrailPath = Join-Path $synPatches '0004-trailing-space.patch'
    [IO.File]::WriteAllText($pTrailPath, "diff --git a/a.txt b/a.txt`n--- a/a.txt`n+++ b/a.txt`n@@ -1,3 +1,3 @@`n line1`n-line2`n+line2-ws  `n line3`n", (New-Object Text.UTF8Encoding $false))
    $trailing = Test-PatchSeriesApplication $synRepo $synHead @([pscustomobject]@{ Name = '0004-trailing-space.patch'; Path = $pTrailPath }) 'windows' $tempRoot $repoRoot -Strict
    Equal $trailing.Code 1 'strict series replay rejects a patch whose added line ends in whitespace'

    $stackDir = 'patches/rexglue-sdk'
    $oldAttrEap = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    $stackFiles = @(& git -C $repoRoot ls-files --cached --others --exclude-standard -- $stackDir 2>&1)
    $notLf = @(& git -C $repoRoot check-attr eol -- @stackFiles 2>&1 | Where-Object { "$_" -notmatch ': eol: lf$' })
    $ErrorActionPreference = $oldAttrEap
    Check ($stackFiles.Count -gt 0 -and $notLf.Count -eq 0) "every file of patches/rexglue-sdk checks out with LF, so its hashes match on every clone ($($notLf -join '; '))"

    $missingSrc = Test-PatchSeriesApplication (Join-Path $work 'does-not-exist') $synHead @($p1Obj) 'linux' $tempRoot $repoRoot
    Equal $missingSrc.Code 78 'missing SDK source reports BLOCKED (exit code 78)'

    # 8. CLI integration checks via tools\test.ps1 (-ListGroups, invalid -Group, invalid -Filter); a standalone run must not write
    #    a compact run folder into the repository, so these ones print plainly.
    $savedChildEnv = $env:CRACKDOWN_VALIDATION_CHILD
    $env:CRACKDOWN_VALIDATION_CHILD = '1'
    $listRun = Invoke-Native $shell @('-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $repoRoot 'tools\test.ps1'), '-ListGroups') $true $repoRoot
    Equal $listRun.Code 0 'tools\test.ps1 -ListGroups exits 0'
    $listText = $listRun.Lines -join "`n"
    Check ($listText.Contains('lote1') -and $listText.Contains('crackdown_shutdown_order_tests [MANUAL]')) '-ListGroups shows lote1 and marks shutdown_order_tests [MANUAL]'

    $badGrpRun = Invoke-Native $shell @('-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $repoRoot 'tools\test.ps1'), '-Group', 'definitely_invalid_group') $true $repoRoot
    Check ($badGrpRun.Code -ne 0) 'tools\test.ps1 rejects invalid -Group with non-zero exit code'

    $badFltRun = Invoke-Native $shell @('-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $repoRoot 'tools\test.ps1'), '-Filter', '[bad_regex') $true $repoRoot
    Check ($badFltRun.Code -ne 0) 'tools\test.ps1 rejects invalid -Filter with non-zero exit code'
    [Environment]::SetEnvironmentVariable('CRACKDOWN_VALIDATION_CHILD', $savedChildEnv)

    # 9. The compact run: its own numbered folder in the folder it is told to use, never the repository's, and -Verbose, -ListGroups
    #    and a child of a compact run print plain lines instead.
    $compactRoot = Join-Path $work 'compact-logs'
    $savedRoot, $savedChild = $env:CRACKDOWN_VALIDATION_ROOT, $env:CRACKDOWN_VALIDATION_CHILD
    try {
        $env:CRACKDOWN_VALIDATION_ROOT = $compactRoot
        $env:CRACKDOWN_VALIDATION_CHILD = ''
        $env:CRACKDOWN_PROGRESS = '0'
        $testScript = Join-Path $repoRoot 'tools\test.ps1'
        $compactRun = Invoke-Native $shell @('-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File', $testScript, '-Group', 'definitely_invalid_group') $true $repoRoot
        $compactText = @($compactRun.Lines) -join "`n"
        $runs = @(if (Test-Path -LiteralPath $compactRoot) { Get-ChildItem -LiteralPath $compactRoot -Directory -Filter 'run_*' })
        Check ($compactRun.Code -eq 1 -and $runs.Count -eq 1 -and $compactText.Contains('CRACKDOWN TESTS FAILED')) 'an invalid -Group fails the compact run with exit code 1'
        Check ($compactText.Contains("Unknown test group 'definitely_invalid_group'") -and $compactText.Contains('Log: ')) 'the compact report shows the reason and the log path'
        Check ((Test-Path -LiteralPath (Join-Path $compactRoot 'latest\summary.txt')) -and (Test-Path -LiteralPath (Join-Path $runs[0].FullName 'tests.log'))) 'the compact run keeps its summary and the full script log'
        Check (-not $compactText.Contains([string][char]27)) 'a redirected compact run prints no ANSI codes'

        $verboseRun = Invoke-Native $shell @('-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File', $testScript, '-Group', 'definitely_invalid_group', '-Verbose') $true $repoRoot
        $verboseRuns = @(Get-ChildItem -LiteralPath $compactRoot -Directory -Filter 'run_*' | Sort-Object Name)
        Check ($verboseRun.Code -eq 1 -and $verboseRuns.Count -eq 2 -and (@($verboseRun.Lines) + @($verboseRun.Hidden) -join "`n").Contains('Unknown test group')) '-Verbose prints every line and still keeps a run folder'
        Check ($verboseRuns.Count -eq 2 -and (Test-Path -LiteralPath (Join-Path $verboseRuns[1].FullName 'crackdown-validation.zip') -PathType Leaf) -and (@($verboseRun.Lines) + @($verboseRun.Hidden) -join "`n").Contains('Share this file:')) '-Verbose writes the share file and says where it is'

        $listCompact = Invoke-Native $shell @('-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File', $testScript, '-ListGroups') $true $repoRoot
        Check ($listCompact.Code -eq 0 -and @(Get-ChildItem -LiteralPath $compactRoot -Directory -Filter 'run_*').Count -eq 2) '-ListGroups prints plainly and creates no run folder'

        $env:CRACKDOWN_VALIDATION_CHILD = '1'
        $childRun = Invoke-Native $shell @('-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File', $testScript, '-Group', 'definitely_invalid_group') $true $repoRoot
        Check ($childRun.Code -eq 1 -and @(Get-ChildItem -LiteralPath $compactRoot -Directory -Filter 'run_*').Count -eq 2) 'a test runner started by a compact run does not start another one'
    } finally {
        [Environment]::SetEnvironmentVariable('CRACKDOWN_VALIDATION_ROOT', $savedRoot)
        [Environment]::SetEnvironmentVariable('CRACKDOWN_VALIDATION_CHILD', $savedChild)
        [Environment]::SetEnvironmentVariable('CRACKDOWN_PROGRESS', $null)
    }
} finally {
    Stop-LiveNative
    $verified = Assert-SafeIsolatedPath $work $tempRoot $repoRoot
    Remove-Item -LiteralPath $verified -Recurse -Force -ErrorAction SilentlyContinue
}

if ($failures) { Write-Output "$failures of $checks test runner checks failed"; exit 1 }
Write-Output "test_runner_tests: passed ($checks checks)"
exit 0

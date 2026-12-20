<#
.SYNOPSIS
  Builds build\crackdown.exe (Release by default) with Visual Studio's clang++, lld-link, CMake and Ninja. -Run launches the game.
  It prepares what the build needs: the pinned ReXGlue SDK in tools\rexglue, the patched runtime and GPU plugin (rebuilt or
  restored when they are not current) and the guest code, which tools\codegen.ps1 and tools\codegen-tu6.ps1 regenerate
  only when it is stale and their inputs (game\assets\Default.xex, out\tu6\game\Default.xexp) are in place.

  The terminal shows one progress area and a report; the whole output is under out\logs\validation\run_NNN with one ZIP to
  share, also after a failure. -Verbose and CI=1 print every line instead. -Run keeps the plain output.

.EXAMPLE
  .\tools\build.ps1              # incremental Release build
  .\tools\build.ps1 -ValidateAll # the build, then every automated test (tools\test.ps1), in one run and one ZIP
  .\tools\build.ps1 -Clean       # clean configure and build
  .\tools\build.ps1 -Run         # build, then launch the game (the launcher shows unless disabled in its settings)
  .\tools\build.ps1 -Run -SkipLauncher  # build, then start the game directly, without the launcher
  .\tools\build.ps1 -Target crackdown_physical_heap_stress   # build another target
  .\tools\build.ps1 -Run -NoIntro  # launch without the startup logo movies
  .\tools\build.ps1 -Clean -Run
  .\tools\build.ps1 -Config Release -BuildDir build-release   # separate tree

Exit codes: 0 success, 1 configure, build or runtime check failed, 2 a prerequisite is missing or stale.
#>
[CmdletBinding()]
param(
    [switch]$Clean,
    [switch]$ValidateAll,  # builds and tests Windows and Linux (tools\test.ps1), as one compact run
    [switch]$Linux,  # the Linux build (tools/build.sh in a compatible WSL distribution); with -ValidateAll, Linux only
    [switch]$Run,
    [switch]$SkipLauncher,  # with -Run: start the game directly instead of showing the launcher
    [string[]]$Target,  # CMake targets to build; default: all
    [switch]$NoIntro,  # launches with --crackdown_skip_intro=true (the launcher's Gameplay > Skip intro toggle)
    [ValidateSet('Debug', 'RelWithDebInfo', 'Release')]
    [string]$Config = 'Release',
    [int]$Jobs = 0,
    [string]$BuildDir  # relative to the repository root; default: build
)
$ErrorActionPreference = 'Stop'

$showVerbose = [bool]($PSBoundParameters.ContainsKey('Verbose') -and $PSBoundParameters['Verbose'])
$VerbosePreference = 'SilentlyContinue'
if ($Linux) {
    $unsupported = @('Run', 'Clean', 'Target', 'NoIntro', 'SkipLauncher', 'BuildDir') | Where-Object { $PSBoundParameters.ContainsKey($_) }
    if ($unsupported) { Write-Host "ERROR: -Linux does not take -$($unsupported -join ', -')." -ForegroundColor Red; exit 1 }
}
if ($Run -and $ValidateAll) { Write-Host 'ERROR: -ValidateAll does not take -Run.' -ForegroundColor Red; exit 1 }
if (-not ($env:CRACKDOWN_VALIDATION_CHILD -or $Run)) {
    . (Join-Path $PSScriptRoot '_validation.ps1')
    $plain = $showVerbose -or [bool]$env:CI
    $buildBound = @{} + $PSBoundParameters
    $null = $buildBound.Remove('ValidateAll')
    if (-not $ValidateAll) {
        $label = if ($Linux) { @("Linux build ($Config)", 'Linux build', 'LINUX', 'linux-build.log') } else { @("Windows build ($Config)", 'Windows build', 'WINDOWS', 'windows-build.log') }
        exit (Invoke-CompactScript $PSCommandPath $buildBound $label[0] $label[1] $label[2] $label[3] $plain (Get-BlockedValidationJudge))
    }
    $null = $buildBound.Remove('Linux')
    $shell = (Get-Process -Id $PID).Path
    $psArgs = @('-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File')
    $buildScript = @($psArgs + $PSCommandPath)
    $testScript = @($psArgs + (Join-Path $PSScriptRoot 'test.ps1'))
    $steps = @()
    if (-not $Linux) {
        $steps += , @('Windows build', 'WINDOWS', ($buildScript + @(ConvertTo-ScriptArguments $buildBound)), 'windows-build.log', (Get-BlockedValidationJudge))
        $steps += , @('Windows tests', 'WINDOWS', ($testScript + @('-RuntimeConfig', $Config)), 'windows-tests.log', (Get-TestsValidationJudge))
    }
    foreach ($name in 'Clean', 'Target', 'NoIntro', 'SkipLauncher', 'BuildDir', 'Jobs') { $null = $buildBound.Remove($name) }
    $steps += , @('Linux build', 'LINUX', ($buildScript + @(ConvertTo-ScriptArguments $buildBound) + '-Linux'), 'linux-build.log', (Get-BlockedValidationJudge))
    $steps += , @('Linux tests', 'LINUX', ($testScript + '-Linux'), 'linux-tests.log', (Get-TestsValidationJudge))
    Start-Validation 'Crackdown validation' "build.ps1 -ValidateAll$(if ($Linux) { ' -Linux' })$(if ($Config -ne 'Release') { " -Config $Config" })" @($steps | ForEach-Object { $_[0] }) $plain
    try {
        foreach ($step in $steps) { $null = Invoke-ValidationStep $step[0] $step[1] $shell $step[2] 28800 $step[3] $step[4] }
        exit (Complete-Validation)
    } finally {
        if (-not $script:Validation.Closed) { $null = Complete-Validation -Interrupted }
    }
}

if ($Linux) {
    . (Join-Path $PSScriptRoot '_wsl.ps1')
    $linuxConfig = @{ Release = 'release'; RelWithDebInfo = 'relwithdebinfo'; Debug = 'debug' }[$Config]
    exit (Invoke-WslScript (Split-Path $PSScriptRoot -Parent) 'build.sh' (@($linuxConfig) + @(if ($showVerbose) { '--verbose' })))
}

$Root = Split-Path $PSScriptRoot -Parent
. (Join-Path $PSScriptRoot 'build-common.ps1')
. (Join-Path $PSScriptRoot 'codegen-inputs.ps1')
. (Join-Path $PSScriptRoot 'rexruntime-patch.ps1')
$BuildDir = if (-not $BuildDir) { Join-Path $Root 'build' } elseif ([IO.Path]::IsPathRooted($BuildDir)) { $BuildDir } else { Join-Path $Root $BuildDir }
$GameData = Join-Path $Root 'game\assets'
# generated\tu6 is made by tools\codegen-tu6.ps1; crackdown.exe carries the Title Update 6 guest only once it exists.
$Tu6Built = Test-Path -LiteralPath (Join-Path $Root 'generated\tu6\sources.cmake')
$UserData = Join-Path $BuildDir 'user_data'
$Exe = Join-Path $BuildDir 'crackdown.exe'
$Layout = Get-RexglueLayout $Root $Config
$SdkVersion = $Layout.Baseline['SDK_VERSION']

function Stop-Build([int]$Code, [string]$Message) {
    Write-Host ''
    Write-Host "ERROR: $Message" -ForegroundColor Red
    exit $Code
}

function Stop-GuestCodeStale([string[]]$Reasons, [string]$Script = 'codegen.ps1') {
    Write-Host 'Guest code: stale'
    Write-Host "Reason: $($Reasons -join '; ')"
    Write-Host 'Run:'
    Write-Host "  .\tools\$Script"
    Write-Host "  .\tools\build.ps1$(if ($Run) { ' -Run' })"
    exit 2
}

function Get-CrackdownOutputProblems {
    $problems = @()
    foreach ($name in @('crackdown.exe', 'crackdown.toml') + (Get-RexglueStagedNames $Config $Layout)) {
        $path = Join-Path $BuildDir $name
        if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { $problems += "missing: $path" }
    }
    return $problems
}

function Get-PreRunProblems {
    $problems = @()
    $guest = Get-CodegenFreshness $Root $SdkVersion
    if (-not $guest.Current) { $problems += "guest code is stale: $($guest.Reasons -join '; ')" }
    if ($Tu6Built) {
        $tu6 = Get-CodegenFreshness $Root $SdkVersion 'tu6'
        if (-not $tu6.Current) { $problems += "Title Update 6 guest code is stale: $($tu6.Reasons -join '; ')" }
    }
    $problems += @(Get-RexglueInstallProblems $Layout | ForEach-Object { "ReXGlue runtime: $_" })
    $problems += @(Get-RexglueStagingProblems $Layout $BuildDir $Config)
    $problems += @(Get-CrackdownOutputProblems)
    if (Test-BuildGraphRunsCodegen $BuildDir) { $problems += 'the build graph runs ReXGlue codegen' }
    return $problems
}

# The SDK first: codegen, the runtime build and the tests all start from the pinned release.
try { Write-Host "==> Preparing the ReXGlue SDK $SdkVersion"; $null = Initialize-RexglueSdk $Root $Layout.Baseline }
catch { Stop-Build 1 $_.Exception.Message }

# Stale guest code is regenerated here, once per guest, and only when the codegen inputs are in place; otherwise the
# message names the missing file and where it goes.
$prereq = Test-BuildPrerequisites $Root $SdkVersion -RequireGameAssets:$Run
for ($pass = 0; -not $prereq.Ok -and $prereq.StaleScript -and $pass -lt 2; $pass++) {
    $guestScript = $prereq.StaleScript
    $missing = if ($guestScript -eq 'codegen-tu6.ps1') { 'out\tu6\game\Default.xexp' } else { 'game\assets\Default.xex' }
    if (-not (Test-Path -LiteralPath (Join-Path $Root $missing) -PathType Leaf)) {
        $where = if ($guestScript -eq 'codegen-tu6.ps1') { 'run .\tools\codegen-tu6.ps1 -UpdatePackage <Title Update 6 package> once' } else { 'copy the disc contents into game\assets' }
        Stop-Build 2 "Guest code is stale ($($prereq.Reasons -join '; ')) and $missing is missing: $where, then build again."
    }
    Write-Host "==> Generating guest code with tools\$guestScript ($($prereq.Reasons -join '; '))"
    & (Get-Process -Id $PID).Path -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot $guestScript)
    if ($LASTEXITCODE) { Stop-Build 1 "tools\$guestScript failed ($LASTEXITCODE); its log is in generated\" }
    $prereq = Test-BuildPrerequisites $Root $SdkVersion -RequireGameAssets:$Run
}
if (-not $prereq.Ok) {
    if ($prereq.StaleScript) { Stop-GuestCodeStale $prereq.Reasons $prereq.StaleScript }
    Stop-Build $prereq.Code $prereq.Message
}
if ($prereq.ReusedWithoutXex) {
    Write-Host 'Guest code: current (reusing verified generated sources; game\assets\Default.xex not present)'
} else {
    Write-Host 'Guest code: current'
}
if ($Tu6Built) {
    Write-Host 'Title Update 6 guest code: current'
}

try { $Toolchain = Get-BuildToolchain } catch { Stop-Build 2 $_.Exception.Message }
try { Update-RexglueRuntime $Layout $Jobs } catch { Stop-Build 1 $_.Exception.Message }

$SavedEnv = Save-BuildEnvironment
$Failure = $null
try {
    Import-BuildEnvironment $Toolchain
    if ($Clean -and (Test-Path -LiteralPath $BuildDir)) {
        Write-Host 'Cleaning build (keeping build\user_data)...'
        $cleanDir = Assert-CleanableBuildDir $BuildDir $Root
        Get-ChildItem -LiteralPath $cleanDir -Force | Where-Object { $_.Name -ne 'user_data' } | Remove-Item -Recurse -Force
    }

    $cacheFile = Join-Path $BuildDir 'CMakeCache.txt'
    $cache = Read-CMakeCache $BuildDir
    $problems = @(Get-CMakeCacheProblems $cache $Config $Toolchain $Layout.SdkDir)
    if ($problems.Count -and (Test-Path -LiteralPath $cacheFile)) {
        Write-Host "Reconfiguring: $($problems -join '; ')"
        Remove-Item -LiteralPath $cacheFile -Force
    }
    # Every build configures: the revision compiled into the program is read then, and no file dependency covers it.
    Write-Host "==> Configuring Crackdown $Config"
    & $Toolchain.CMake -S $Root -B $BuildDir -G Ninja "-DCMAKE_BUILD_TYPE=$Config" `
        "-DCMAKE_CXX_COMPILER:FILEPATH=$($Toolchain.ClangXX)" "-DCMAKE_LINKER:FILEPATH=$($Toolchain.LldLink)" `
        "-DCMAKE_MAKE_PROGRAM:FILEPATH=$($Toolchain.Ninja)" "-Drexglue_DIR:PATH=$($Layout.SdkConfigDir)"
    if ($LASTEXITCODE) { throw "CMake configure failed ($LASTEXITCODE)" }
    $problems = @(Get-CMakeCacheProblems (Read-CMakeCache $BuildDir) $Config $Toolchain $Layout.SdkDir)
    if ($problems.Count) { throw "CMake is not configured for this build: $($problems -join '; ')" }
    if (Test-BuildGraphRunsCodegen $BuildDir) { throw 'The build graph runs ReXGlue codegen. Only tools\codegen.ps1 may run it.' }

    $jobPlan = Get-BuildJobLimit -RequestedJobs $Jobs -AvailableMemoryMB (Get-AvailableMemoryMB) -EnvOverride "$($env:CRACKDOWN_BUILD_JOBS)"
    Write-Host "==> Building Crackdown $Config ($($jobPlan.Jobs) compile job(s), $($jobPlan.Source))"
    $parallel = @('--parallel', "$($jobPlan.Jobs)")
    $targets = @(if ($Target) { '--target'; @($Target | ForEach-Object { $_ -split ',' }) })
    & $Toolchain.CMake --build $BuildDir @targets @parallel
    if ($LASTEXITCODE) { throw "Build failed ($LASTEXITCODE)" }

    Update-RexglueStaging $Layout $BuildDir $Config
    $problems = @(Get-CrackdownOutputProblems) + @(Get-RexglueStagingProblems $Layout $BuildDir $Config)
    if ($problems.Count) { throw "Build output is not usable: $($problems -join '; ')" }
    Write-Host 'Runtime staging: current'
} catch {
    $Failure = $_.Exception.Message
} finally {
    Restore-BuildEnvironment $SavedEnv
}
if ($Failure) { Stop-Build 1 $Failure }

Write-Host ''
Write-Host '===================================================='
Write-Host ' BUILD SUCCESSFUL'
Write-Host '===================================================='
Write-Host "  $Exe"
Write-Host ''
if ($env:CRACKDOWN_VALIDATION_CHILD) { Write-Host "@@crackdown-note|Executable: $Exe" }
if (-not $Run) { exit 0 }

$problems = @(Get-PreRunProblems)
if ($problems.Count) {
    Write-Host 'PRE-RUN CHECK FAILED: crackdown.exe was not launched.' -ForegroundColor Red
    foreach ($problem in $problems) { Write-Host "  $problem" -ForegroundColor Red }
    exit 1
}
$running = Get-Process -Name 'crackdown' -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $Exe }
if ($running -and $NoIntro) { Stop-Build 1 "crackdown.exe is already running (PID $($running.Id -join ', ')). Close it so -NoIntro starts a new process." }
if ($running) {
    Write-Warning "crackdown.exe is already running (PID $($running.Id -join ', ')); not launching another copy."
    exit 0
}

$gameArgs = @("--game_data_root=`"$GameData`"", "--user_data_root=`"$UserData`"")
if ($SkipLauncher) { $gameArgs += '--crackdown_skip_launcher=true' }
if ($NoIntro) { $gameArgs += '--crackdown_skip_intro=true' }
Write-Host 'Launching:'
Write-Host "  $Exe $($gameArgs -join ' ')"
Write-Host "  working directory: $BuildDir"
Write-Host "  logs: $(Join-Path $BuildDir 'logs')"
Start-Process -FilePath $Exe -ArgumentList $gameArgs -WorkingDirectory $BuildDir
exit 0

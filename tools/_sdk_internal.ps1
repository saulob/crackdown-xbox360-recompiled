# The configure, build and run of one SDK-internal test, sourced by tools\run-sdk-internal-test.ps1 and
# tests\sdk_internal_runner_tests.ps1. $Cmake and $Exe are a command with its leading arguments, so a test can stand in for them.

$script:SdkInternalWarning = '(?i)\bwarning\b'
$script:SdkInternalError = '(?i)\b(error|fatal error)\b|^ninja: (error|build stopped)|^CMake Error'

# Runs a command, passing each output line to $OnLine. Its exit code is left in $script:SdkInternalExit: a function's output
# is its lines, so the code cannot also be returned.
function Invoke-SdkInternalCommand([string[]]$Command, [string[]]$Arguments, [scriptblock]$OnLine, [string]$WorkingDirectory = '') {
    $file = $Command[0]
    $all = @($Command | Select-Object -Skip 1) + @($Arguments)
    if ($WorkingDirectory) { Push-Location -LiteralPath $WorkingDirectory }
    # Windows PowerShell 5.1 raises redirected stderr (a CMake warning) as an error under 'Stop'; the exit code decides.
    $ErrorActionPreference = 'Continue'
    try {
        & $file @all 2>&1 | ForEach-Object { & $OnLine "$_" }
        $script:SdkInternalExit = $LASTEXITCODE
    } finally { if ($WorkingDirectory) { Pop-Location } }
}

function Complete-SdkInternalRun([string]$Name, [Diagnostics.Stopwatch]$Clock, [int]$Code, [string]$Detail, [bool]$Reported, [string]$Checks) {
    if ($Reported) {
        if ($Checks) { Write-Output "@@crackdown-meta|${Name}: $Checks" }
        Write-Output ([string]::Format([Globalization.CultureInfo]::InvariantCulture, '@@crackdown-result|windows|{0}|{1:0.#}|{2}||{3}',
            $(if ($Code) { 'failed' } else { 'passed' }), $Clock.Elapsed.TotalSeconds, $Name, $Detail))
    }
    $script:SdkInternalExit = $Code
}

# $Reported: the run belongs to a compact run, which files every line in its log and shows only the progress; the lines are
# printed whole and the markers tell it the phase. Otherwise only errors, warnings and the test's own output are printed.
# Leaves the exit code in $script:SdkInternalExit: 1 for a configure or build failure or any compiler or linker warning, the test's own otherwise.
function Invoke-SdkInternalTest {
    param(
        [Parameter(Mandatory)][string]$Name,
        [Parameter(Mandatory)][string]$Config,
        [Parameter(Mandatory)][string[]]$Cmake,
        [Parameter(Mandatory)][string]$Source,
        [Parameter(Mandatory)][string]$Tree,
        [Parameter(Mandatory)][string]$Include,
        [Parameter(Mandatory)][string[]]$Exe,
        [string]$WorkingDirectory = '',
        [int]$Parallel = 1,
        [bool]$Reported = $false,
        [switch]$NoRun
    )
    $clock = [Diagnostics.Stopwatch]::StartNew()
    $warnings = [Collections.Generic.List[string]]::new()
    $state = @{ Checks = '' }
    $warningPattern = $script:SdkInternalWarning
    $errorPattern = $script:SdkInternalError

    # CMake's own warnings, such as a newer CMake's deprecation of a third-party minimum version, are not compiler warnings.
    $onConfigure = {
        param([string]$Line)
        if ($Reported -or ($Line -notmatch $warningPattern -and $Line -match $errorPattern)) { Write-Output $Line }
    }
    $onBuild = {
        param([string]$Line)
        $isWarning = $Line -match $warningPattern
        if ($isWarning) { $warnings.Add($Line) }
        if ($Reported -or (-not $isWarning -and $Line -match $errorPattern)) { Write-Output $Line }
    }
    $onRun = {
        param([string]$Line)
        if ($Line -match '(\d+) checks?, (\d+) fail') { $state.Checks = "$($Matches[1]) checks, $($Matches[2]) failures" }
        Write-Output $Line
    }

    $detail = ''
    try {
        if ($Reported) { Write-Output "==> Configuring $Name against the patched SDK objects" }
        Invoke-SdkInternalCommand $Cmake @('-S', $Source, '-B', $Tree, "-DCMAKE_PROJECT_INCLUDE=$Include") $onConfigure
        $code = $script:SdkInternalExit
        if ($code) { $detail = "ReXGlue configure failed ($code)" }
        else {
            if ($Reported) { Write-Output "==> Building $Name ($Config, -j $Parallel)" }
            Invoke-SdkInternalCommand $Cmake @('--build', $Tree, '--config', $Config, '--target', $Name, '--parallel', "$Parallel") $onBuild
            $code = $script:SdkInternalExit
            if ($code) { $detail = "Build of $Name failed ($code)" }
        }
    } finally {
        Invoke-SdkInternalCommand $Cmake @('-S', $Source, '-B', $Tree, '-UCMAKE_PROJECT_INCLUDE') { param([string]$Line) }
    }

    if (-not $detail -and $warnings.Count -gt 0) {
        if (-not $Reported) { $warnings | Select-Object -First 20 | ForEach-Object { Write-Output $_ } }
        $detail = "$($warnings.Count) compiler or linker warning(s) building $Name"
    }
    if ($detail) {
        Write-Output "FAIL: $detail"
        Complete-SdkInternalRun $Name $clock 1 $detail $Reported ''
        return
    }
    Write-Output "Built $Name ($Config) against the patched SDK objects, without warnings"
    if ($NoRun) { Complete-SdkInternalRun $Name $clock 0 '' $Reported ''; return }
    if (-not (Get-Command $Exe[0] -ErrorAction SilentlyContinue)) {
        Write-Output "FAIL: $($Exe[0]) was not produced"
        Complete-SdkInternalRun $Name $clock 1 "$($Exe[0]) was not produced" $Reported ''
        return
    }

    if ($Reported) { Write-Output '@@crackdown-plan|1'; Write-Output "==> Running $Name"; Write-Output "@@crackdown-running|$Name" }
    Invoke-SdkInternalCommand $Exe @() $onRun $WorkingDirectory
    $code = $script:SdkInternalExit
    Complete-SdkInternalRun $Name $clock $code $(if ($code) { "exit code $code" } else { '' }) $Reported $state.Checks
}

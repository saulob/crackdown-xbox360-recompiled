<#
.SYNOPSIS
  Builds one Crackdown runtime test that needs classes the ReXGlue modules do not export, and runs it.

.DESCRIPTION
  APU, XMADecoder, TitleState and SocketObject are hidden in the shipped modules, so crackdown_lote1_runtime_tests and
  crackdown_lote3_audio_runtime_tests link the module object files of the patched SDK build instead, the way the SDK's own
  unit tests do; the object files that import from another linked module come from test-only copies
  (tests\sdk_internal\monolithic_objects.cmake), so the link has no LNK4217 warning and one stb_image.
  tests\sdk_internal\include.cmake adds them to that build's configure; the option is removed again afterwards, so
  tools\build-patched-rexruntime.ps1 never sees it. Any compiler or linker warning fails the build. The test runs headless from the SDK output folder, beside the
  libraries it was built with. tools\test.ps1 runs this for the two tests.
  Run directly, the terminal shows one progress area and the whole output is in out\logs\validation\run_NNN, with the
  share file; -Verbose prints every line as well. Exit codes: 0 passed, 1 failed, 2 blocked (the workspace cannot build it).

.EXAMPLE
  .\tools\run-sdk-internal-test.ps1 -Name crackdown_lote3_audio_runtime_tests -Config Release
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [ValidateSet('crackdown_lote1_runtime_tests', 'crackdown_lote3_audio_runtime_tests')]
    [string]$Name,
    [ValidateSet('Release', 'RelWithDebInfo')]
    [string]$Config = 'Release',
    [switch]$NoRun
)
$ErrorActionPreference = 'Stop'

$Root = Split-Path $PSScriptRoot -Parent
$showVerbose = [bool]($PSBoundParameters.ContainsKey('Verbose') -and $PSBoundParameters['Verbose'])
$VerbosePreference = 'SilentlyContinue'
if (-not $env:CRACKDOWN_VALIDATION_CHILD) {
    . (Join-Path $PSScriptRoot '_validation.ps1')
    $bound = [ordered]@{ Name = $Name; Config = $Config }
    if ($NoRun) { $bound['NoRun'] = $NoRun }
    exit (Invoke-CompactScript $PSCommandPath $bound 'SDK internal test' $Name 'WINDOWS' 'sdk-internal.log' $showVerbose (Get-BlockedValidationJudge))
}

. (Join-Path $PSScriptRoot 'build-common.ps1')
. (Join-Path $PSScriptRoot 'rexruntime-patch.ps1')
. (Join-Path $PSScriptRoot '_sdk_internal.ps1')

$Layout = Get-RexglueLayout $Root $Config
$workspace = Get-ReadySdkWorkspace $Root $Layout.Baseline
if (-not $workspace) {
    Write-Output "BLOCKED: no patched ReXGlue $($Layout.Baseline['SDK_VERSION']) source workspace; tools\build.ps1 fetches and builds it"
    exit 78
}
$problems = @(Get-RexglueInstallProblems $Layout)
if ($problems.Count -gt 0) {
    Write-Output "Installed ReXGlue runtime ($Config) is not current with patches\rexglue-sdk: $($problems -join '; ')"
    exit 1
}

$Src = $workspace.Path
$Tree = Join-Path $Src "out\build\$RexglueRuntimePreset"
if (-not (Test-Path -LiteralPath (Join-Path $Tree 'CMakeCache.txt') -PathType Leaf)) {
    Write-Output "BLOCKED: $Tree has no configured build; tools\build.ps1 builds the runtime there"
    exit 78
}
$toolchain = Get-BuildToolchain
$include = (Join-Path $Root 'tests\sdk_internal\include.cmake').Replace('\', '/')

$parallel = [Math]::Max(1, [Math]::Min(8, [Environment]::ProcessorCount / 2))
$exe = Join-Path $Src "out\$RexglueRuntimePreset\$Config\$Name.exe"
Invoke-SdkInternalTest -Name $Name -Config $Config -Cmake @($toolchain.CMake) -Source $Src -Tree $Tree -Include $include `
    -Exe @($exe) -WorkingDirectory (Split-Path $exe) -Parallel $parallel -Reported ([bool]$env:CRACKDOWN_VALIDATION_SUITES) -NoRun:$NoRun
exit $script:SdkInternalExit

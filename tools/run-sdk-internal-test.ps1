<#
.SYNOPSIS
  Builds one Crackdown runtime test that needs classes the ReXGlue modules do not export, and runs it.

.DESCRIPTION
  APU, XMADecoder, TitleState and SocketObject are hidden in the shipped modules, so crackdown_lote1_runtime_tests and
  crackdown_lote3_audio_runtime_tests link the module object files of the patched SDK build instead, the way the SDK's own
  unit tests do. tests\sdk_internal\include.cmake adds them to that build's configure; the option is removed again afterwards,
  so tools\build-patched-rexruntime.ps1 never sees it. The test runs headless from the SDK output folder, beside the
  libraries it was built with. tools\test.ps1 runs this for the two tests.

.EXAMPLE
  .\tools\run-sdk-internal-test.ps1 -Name crackdown_lote3_audio_runtime_tests -Config Release
#>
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
. (Join-Path $PSScriptRoot 'build-common.ps1')
. (Join-Path $PSScriptRoot 'rexruntime-patch.ps1')

$Layout = Get-RexglueLayout $Root $Config
$workspace = Get-ReadySdkWorkspace $Root $Layout.Baseline
if (-not $workspace) {
    Write-Output "BLOCKED: no patched ReXGlue $($Layout.Baseline['SDK_VERSION']) source workspace; tools\build.ps1 fetches and builds it"
    exit 78
}
$problems = @(Get-RexglueInstallProblems $Layout)
if ($problems.Count -gt 0) {
    Write-Output "Installed ReXGlue runtime ($Config) is not current with patches\$($Layout.StackName): $($problems -join '; ')"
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

# The duplicate stb_image definitions of rexxam and rexui are the same upstream code, each built into its own library.
$duplicateNotice = '^lld-link: warning: duplicate symbol: stbi_'
$warnings = [Collections.Generic.List[string]]::new()
$ignored = 0
function Add-BuildLine([string]$Line) {
    if ($Line -match $duplicateNotice) { $script:ignored++ }
    elseif ($Line -match '(?i)\bwarning:') { $script:warnings.Add($Line) }
    elseif ($Line -match '(?i)\berror\b') { Write-Output $Line }
}

try {
    $configure = & $toolchain.CMake -S $Src -B $Tree "-DCMAKE_PROJECT_INCLUDE=$include" 2>&1
    if ($LASTEXITCODE) { $configure | ForEach-Object { Write-Output "$_" }; throw "ReXGlue configure failed ($LASTEXITCODE)" }
    $parallel = [Math]::Max(1, [Math]::Min(8, [Environment]::ProcessorCount / 2))
    $built = & $toolchain.CMake --build $Tree --config $Config --target $Name --parallel $parallel 2>&1
    $code = $LASTEXITCODE
    foreach ($line in $built) { Add-BuildLine "$line" }
    if ($code) { $built | ForEach-Object { Write-Output "$_" }; throw "Build of $Name failed ($code)" }
} finally {
    $null = & $toolchain.CMake -S $Src -B $Tree -UCMAKE_PROJECT_INCLUDE 2>&1
}
if ($warnings.Count -gt 0) {
    $warnings | ForEach-Object { Write-Output $_ }
    Write-Output "FAIL: $($warnings.Count) compiler or linker warning(s) building $Name"
    exit 1
}
Write-Output "Built $Name ($Config) against the patched SDK objects; $ignored known stb_image duplicate notices"
if ($NoRun) { exit 0 }

$exe = Join-Path $Src "out\$RexglueRuntimePreset\$Config\$Name.exe"
if (-not (Test-Path -LiteralPath $exe -PathType Leaf)) { Write-Output "FAIL: $exe was not produced"; exit 1 }
Push-Location (Split-Path $exe)
try {
    & $exe
    exit $LASTEXITCODE
} finally { Pop-Location }

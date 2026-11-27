<#
.SYNOPSIS
  Builds and runs the pure-logic tests in tests\ (no game files, no ReXGlue runtime) with Visual Studio's clang++.
  The updater helper test also runs against the release CLANG64 trg-updater.exe when build-updater.ps1 has made one.

.EXAMPLE
  .\tools\test.ps1                      # build and run every test
  .\tools\test.ps1 -Filter user_data    # only tests whose name matches
#>
param(
    [string]$Filter = '',
    [string]$BuildDir,  # relative to the repository root; default: out\tests
    [switch]$RuntimeTests,
    [ValidateSet('Debug', 'RelWithDebInfo', 'Release')]
    [string]$RuntimeConfig = 'Release'
)
$ErrorActionPreference = 'Stop'

$Root = Split-Path $PSScriptRoot -Parent
. (Join-Path $PSScriptRoot 'build-common.ps1')
$BuildDir = if (-not $BuildDir) { Join-Path $Root 'out\tests' } elseif ([IO.Path]::IsPathRooted($BuildDir)) { $BuildDir } else { Join-Path $Root $BuildDir }

$Toolchain = Get-BuildToolchain
$SavedEnv = Save-BuildEnvironment
$Failure = $null
try {
    Import-BuildEnvironment $Toolchain
    $cmakeArgs = @(
        '-S', (Join-Path $Root 'tests'),
        '-B', $BuildDir,
        '-G', 'Ninja',
        "-DCMAKE_BUILD_TYPE=$(if ($RuntimeTests) { $RuntimeConfig } else { 'RelWithDebInfo' })",
        "-DCMAKE_CXX_COMPILER:FILEPATH=$($Toolchain.ClangXX)",
        "-DCMAKE_LINKER:FILEPATH=$($Toolchain.LldLink)",
        "-DCMAKE_MAKE_PROGRAM:FILEPATH=$($Toolchain.Ninja)"
    )
    if ($RuntimeTests) { $cmakeArgs += '-DCRACKDOWN_BUILD_RUNTIME_TESTS=ON' }
    & $Toolchain.CMake @cmakeArgs | Out-Host
    if ($LASTEXITCODE) { throw "CMake configure failed ($LASTEXITCODE)" }
    if ($RuntimeTests) {
        & $Toolchain.CMake --build $BuildDir --target crackdown_runtime_tests | Out-Host
        if ($LASTEXITCODE) { throw "Headless runtime test build failed ($LASTEXITCODE)" }
        $targets = @('crackdown_physical_heap_stress', 'crackdown_title_thread_shutdown_tests', 'crackdown_lote1_runtime_tests')
        foreach ($t in $targets) {
            if ($Filter -and $t -notmatch $Filter) { continue }
            Write-Host "Running $t..."
            & (Join-Path $BuildDir "$t.exe") | Out-Host
            if ($LASTEXITCODE) { throw "$t failed ($LASTEXITCODE)" }
        }
    } else {
        & $Toolchain.CMake --build $BuildDir --target crackdown_tests | Out-Host
        if ($LASTEXITCODE) { throw "Test build failed ($LASTEXITCODE)" }
        $ctest = Join-Path (Split-Path $Toolchain.CMake) 'ctest.exe'
        $ctestArgs = @('--test-dir', $BuildDir, '--output-on-failure')
        if ($Filter) { $ctestArgs += @('-R', $Filter) }
        & $ctest @ctestArgs | Out-Host
        if ($LASTEXITCODE) { throw "Tests failed ($LASTEXITCODE)" }
        $releaseUpdater = Join-Path $Root 'build-release\trg-updater-clang64\trg-updater.exe'
        if ((Test-Path -LiteralPath $releaseUpdater) -and 'update_helper_tests' -match $Filter) {
            Write-Host "update_helper_tests (release CLANG64 build: $releaseUpdater)"
            & (Join-Path $BuildDir 'update_helper_tests.exe') $releaseUpdater | Out-Host
            if ($LASTEXITCODE) { throw "Updater helper tests failed against the release CLANG64 build ($LASTEXITCODE)" }
        }
    }
} catch {
    $Failure = $_.Exception.Message
} finally {
    Restore-BuildEnvironment $SavedEnv
}
if ($Failure) {
    Write-Host "ERROR: $Failure" -ForegroundColor Red
    exit 1
}

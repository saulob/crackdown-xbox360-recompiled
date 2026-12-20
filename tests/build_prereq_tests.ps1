# Regression tests for incremental build prerequisites, verified generated guest reuse
# (Base + TU6), missing/unsupported game assets, stale stamps, and runtime fingerprint checks.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
. (Join-Path $PSScriptRoot '..\tools\build-common.ps1')
$script:BuildToolchain = $null
. (Join-Path $PSScriptRoot '..\tools\codegen-inputs.ps1')
. (Join-Path $PSScriptRoot '..\tools\rexruntime-patch.ps1')
. (Join-Path $PSScriptRoot '..\tools\_test_runner.ps1')

$failures = 0
$checks = 0

function Check([bool]$condition, [string]$what) {
    $script:checks++
    if (-not $condition) {
        $script:failures++
        Write-Output "FAIL $what"
    }
}

function Write-Utf8File([string]$Path, [string]$Text) {
    $parent = Split-Path -Parent $Path
    if (-not (Test-Path -LiteralPath $parent -PathType Container)) {
        New-Item -ItemType Directory -Force -Path $parent | Out-Null
    }
    [IO.File]::WriteAllText($Path, $Text, (New-Object Text.UTF8Encoding $false))
}

$tempRoot = [IO.Path]::GetTempPath()
$work = Assert-SafeIsolatedPath (Join-Path $tempRoot "crackdown-build-prereq-$PID") $tempRoot $repoRoot
New-Item -ItemType Directory -Force -Path $work | Out-Null

function New-FixtureTree([string]$Name, [switch]$IncludeTu6) {
    $dir = Assert-SafeIsolatedPath (Join-Path $work $Name) $work $repoRoot
    New-Item -ItemType Directory -Force -Path $dir | Out-Null

    Write-Utf8File (Join-Path $dir 'tools\rexglue\win-amd64\lib\cmake\rexglue\rexglueConfigVersion.cmake') 'set(PACKAGE_VERSION "0.10.0")'
    New-Item -ItemType Directory -Force -Path (Join-Path $dir 'patches\rexglue-sdk') | Out-Null

    $manifest = "includes = [`"config/overrides.toml`"]`n"
    $overrides = "# base overrides`n"
    Write-Utf8File (Join-Path $dir 'crackdown_manifest.toml') $manifest
    Write-Utf8File (Join-Path $dir 'config\overrides.toml') $overrides
    Write-Utf8File (Join-Path $dir 'generated\default\sources.cmake') "set(GENERATED_SOURCES)`n"

    $mHash = Get-FileSha256 (Join-Path $dir 'crackdown_manifest.toml')
    $oHash = Get-FileSha256 (Join-Path $dir 'config\overrides.toml')
    $stamp = @(
        'rexglue  0.10.0',
        "$mHash  crackdown_manifest.toml",
        "$CrackdownXexSha256  game/assets/Default.xex",
        "$oHash  config/overrides.toml"
    ) -join "`n"
    Write-Utf8File (Join-Path $dir 'generated\codegen-inputs.stamp') $stamp

    if ($IncludeTu6) {
        $tu6Manifest = "includes = [`"config/tu6/overrides.toml`"]`n"
        $tu6Overrides = "# tu6 overrides`n"
        Write-Utf8File (Join-Path $dir 'crackdown_tu6_manifest.toml') $tu6Manifest
        Write-Utf8File (Join-Path $dir 'config\tu6\overrides.toml') $tu6Overrides
        Write-Utf8File (Join-Path $dir 'generated\tu6\sources.cmake') "set(GENERATED_SOURCES)`n"

        $tmHash = Get-FileSha256 (Join-Path $dir 'crackdown_tu6_manifest.toml')
        $toHash = Get-FileSha256 (Join-Path $dir 'config\tu6\overrides.toml')
        $tu6Stamp = @(
            'rexglue  0.10.0',
            "$tmHash  crackdown_tu6_manifest.toml",
            "$CrackdownXexSha256  out/tu6/game/default.xex",
            "$CrackdownUpdateXexpSha256  out/tu6/game/Default.xexp",
            "$toHash  config/tu6/overrides.toml"
        ) -join "`n"
        Write-Utf8File (Join-Path $dir 'generated\codegen-inputs-tu6.stamp') $tu6Stamp
    }
    return $dir
}

try {
    # 1. Incremental build-only succeeds when verified generated sources exist and Default.xex is absent.
    $f1 = New-FixtureTree 'reuse-base-and-tu6' -IncludeTu6
    $r1 = Test-BuildPrerequisites $f1 '0.10.0'
    Check $r1.Ok 'build-only reuses verified Base + TU6 generated sources without Default.xex'
    Check $r1.ReusedWithoutXex 'reports ReusedWithoutXex when Default.xex is absent'
    Check $r1.Tu6Built 'detects TU6 guest presence'

    # 2. -Run mode still strictly requires game\assets\Default.xex.
    $rRun = Test-BuildPrerequisites $f1 '0.10.0' -RequireGameAssets
    Check (-not $rRun.Ok) '-Run rejects missing Default.xex'
    Check ($rRun.Code -eq 2) '-Run missing Default.xex exits with code 2'
    Check ($rRun.Message -like '*Missing *game\assets\Default.xex*') '-Run reports expected Default.xex path'

    # 3. Missing both Default.xex and generated\default fails with clear message.
    $f2 = New-FixtureTree 'missing-both'
    Remove-Item -LiteralPath (Join-Path $f2 'generated\default\sources.cmake') -Force
    $r2 = Test-BuildPrerequisites $f2 '0.10.0'
    Check (-not $r2.Ok) 'missing both Default.xex and generated\default fails'
    Check ($r2.Message -like '*Missing *Default.xex*generated\default*') 'reports both missing XEX and generated\default'

    # 4. Present Default.xex with wrong hash is rejected.
    $f3 = New-FixtureTree 'wrong-xex'
    Write-Utf8File (Join-Path $f3 'game\assets\Default.xex') 'not a valid xex'
    $r3 = Test-BuildPrerequisites $f3 '0.10.0'
    Check (-not $r3.Ok) 'present Default.xex with unsupported SHA-256 is rejected'
    Check ($r3.Message -like "*Unsupported*expected SHA-256 $CrackdownXexSha256*") 'reports expected XEX SHA-256'

    # 5. Stale generated sources (modified overrides.toml) fail even when Default.xex is absent.
    $f4 = New-FixtureTree 'stale-overrides'
    Write-Utf8File (Join-Path $f4 'config\overrides.toml') "# modified override`n"
    $r4 = Test-BuildPrerequisites $f4 '0.10.0'
    Check (-not $r4.Ok) 'stale overrides.toml fails build prerequisite check'
    Check ($r4.StaleScript -eq 'codegen.ps1') 'stale base directs to codegen.ps1'

    # 6. Tampered XEX hash in stamp fails when Default.xex is absent.
    $f5 = New-FixtureTree 'tampered-stamp'
    $badStamp = [IO.File]::ReadAllText((Join-Path $f5 'generated\codegen-inputs.stamp')).Replace($CrackdownXexSha256, ('0' * 64))
    Write-Utf8File (Join-Path $f5 'generated\codegen-inputs.stamp') $badStamp
    $r5 = Test-BuildPrerequisites $f5 '0.10.0'
    Check (-not $r5.Ok) 'tampered XEX hash in stamp is rejected when Default.xex is absent'

    # 7. Stale TU6 overrides fail while base is current.
    $f6 = New-FixtureTree 'stale-tu6' -IncludeTu6
    Write-Utf8File (Join-Path $f6 'config\tu6\overrides.toml') "# modified tu6 override`n"
    $r6 = Test-BuildPrerequisites $f6 '0.10.0'
    Check (-not $r6.Ok) 'stale TU6 overrides fail prerequisite check'
    Check ($r6.StaleScript -eq 'codegen-tu6.ps1') 'stale TU6 directs to codegen-tu6.ps1'

    # 8. Real workspace Base + TU6 generated sources pass build-only prerequisite check and runtime fingerprint is current.
    # Guest code generated and a runtime installed for another SDK version must be reported as stale, never as current.
    $realLayout = Get-RexglueLayout $repoRoot 'Release'
    $rReal = Test-BuildPrerequisites $repoRoot $realLayout.Baseline['SDK_VERSION']
    $stampVersion = ([IO.File]::ReadAllLines((Join-Path $repoRoot 'generated\codegen-inputs.stamp'))[0] -split '\s+')[1]
    if ($stampVersion -eq $realLayout.Baseline['SDK_VERSION']) {
        Check $rReal.Ok 'real workspace passes build-only prerequisite check (Base + TU6)'
    } else {
        Check (-not $rReal.Ok) "guest code generated by ReXGlue $stampVersion is stale for the $($realLayout.Baseline['SDK_VERSION']) baseline"
    }
    $rtProblems = @(Get-RexglueInstallProblems $realLayout 'patched')
    $installedVersion = Read-RexglueSdkValue (Join-Path $realLayout.SdkDir 'lib\cmake\rexglue\rexglueConfigVersion.cmake') 'set\(PACKAGE_VERSION "([^"]+)"\)'
    if ($installedVersion -eq $realLayout.Baseline['SDK_VERSION']) {
        if (Test-Path -LiteralPath $realLayout.StampFile) {
            Check ($rtProblems.Count -eq 0) 'real workspace Release runtime fingerprint is current'
        } else {
            Check (@($rtProblems | Where-Object { $_ -match 'not built yet' }).Count -eq 1) 'a stock runtime of the baseline version without a patched build is reported as not built yet'
        }
    } else {
        Check ($rtProblems.Count -gt 0) "a ReXGlue $installedVersion runtime is rejected for the $($realLayout.Baseline['SDK_VERSION']) baseline"
    }
    # -Clean empties only a CMake build folder inside the repository.
    $cleanRoot = Assert-SafeIsolatedPath (Join-Path $work 'clean-root') $work $repoRoot
    foreach ($file in '.git\HEAD', '.claude\x', 'src\a.cpp', 'build\CMakeCache.txt', 'build\user_data\save', 'keep.txt') { Write-Utf8File (Join-Path $cleanRoot $file) 'x' }
    New-Item -ItemType Directory -Force -Path (Join-Path $cleanRoot 'empty') | Out-Null
    foreach ($bad in '', '   ', $cleanRoot, "$cleanRoot\.", "$cleanRoot\build\..", $work, "$cleanRoot\..\other", "$cleanRoot\.git", "$cleanRoot\.claude", "$cleanRoot\src", [IO.Path]::GetPathRoot($cleanRoot)) {
        $refused = $false
        try { $null = Assert-CleanableBuildDir $bad $cleanRoot } catch { $refused = $_.Exception.Message -match 'Refusing to clean' }
        Check $refused "-Clean refuses '$bad'"
    }
    foreach ($good in 'build', 'empty') { Check ((Assert-CleanableBuildDir (Join-Path $cleanRoot $good) $cleanRoot) -eq (Join-Path $cleanRoot $good)) "-Clean accepts $good" }
    Check ([IO.File]::ReadAllText((Join-Path $repoRoot 'tools\build.ps1')).Contains('Assert-CleanableBuildDir $BuildDir $Root')) 'build.ps1 checks the folder before it cleans'

    # The pinned SDK is prepared without the user's help: an absent, older, incomplete or current tools\rexglue.
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    function New-SdkFixture([string]$Name, [string]$ToolText = 'stock rexglue') {
        $dir = Assert-SafeIsolatedPath (Join-Path $work $Name) $work $repoRoot
        $package = Join-Path $dir 'package'
        Write-Utf8File (Join-Path $package 'win-amd64\bin\rexglue.exe') $ToolText
        Write-Utf8File (Join-Path $package 'win-amd64\lib\cmake\rexglue\rexglueConfigVersion.cmake') 'set(PACKAGE_VERSION "9.9.9")'
        $root = Join-Path $dir 'root'
        New-Item -ItemType Directory -Force -Path (Join-Path $root 'tools\rexglue') | Out-Null
        $zip = Join-Path $root 'tools\rexglue\rexglue-sdk-9.9.9-win-amd64.zip'
        [IO.Compression.ZipFile]::CreateFromDirectory($package, $zip)
        $baseline = @{ SDK_VERSION = '9.9.9'; SDK_ZIP_SHA256 = (Get-FileSha256 $zip); 'SHA256_bin/rexglue.exe' = (Get-FileSha256 (Join-Path $package 'win-amd64\bin\rexglue.exe')) }
        return [pscustomobject]@{ Root = $root; Baseline = $baseline; Zip = $zip; Sdk = (Join-Path $root 'tools\rexglue\win-amd64') }
    }
    $readFixtureVersion = { param($Tool) '9.9.9' }

    $absent = New-SdkFixture 'sdk-absent'
    $null = Initialize-RexglueSdk $absent.Root $absent.Baseline $readFixtureVersion 6>$null
    Check (Test-Path -LiteralPath (Join-Path $absent.Sdk 'bin\rexglue.exe')) 'an absent SDK is extracted from the archive'
    Check ((Get-InstalledRexglueVersion $absent.Root) -eq '9.9.9') 'the extracted SDK states the pinned version'
    $marker = Join-Path $absent.Sdk 'USER-MARKER'
    Write-Utf8File $marker 'kept'
    $null = Initialize-RexglueSdk $absent.Root $absent.Baseline $readFixtureVersion 6>$null
    Check ((Test-Path -LiteralPath $marker) -and @(Get-ChildItem -LiteralPath (Join-Path $absent.Root 'tools\rexglue') -Directory).Count -eq 1) 'a current SDK is reused and nothing is moved'

    $older = New-SdkFixture 'sdk-older'
    Write-Utf8File (Join-Path $older.Sdk 'lib\cmake\rexglue\rexglueConfigVersion.cmake') 'set(PACKAGE_VERSION "0.14.0")'
    Write-Utf8File (Join-Path $older.Sdk 'MARKER-OLD') 'old'
    $null = Initialize-RexglueSdk $older.Root $older.Baseline $readFixtureVersion 6>$null
    Check ((Test-Path -LiteralPath (Join-Path $older.Root 'tools\rexglue\win-amd64-0.14.0\MARKER-OLD')) -and -not (Test-Path -LiteralPath (Join-Path $older.Sdk 'MARKER-OLD'))) 'an older SDK is kept as win-amd64-<version> and the pinned one installed'
    Check ((Get-InstalledRexglueVersion $older.Root) -eq '9.9.9') 'the pinned SDK replaces the older one'

    $incomplete = New-SdkFixture 'sdk-incomplete'
    Write-Utf8File (Join-Path $incomplete.Sdk 'lib\cmake\rexglue\rexglueConfigVersion.cmake') 'set(PACKAGE_VERSION "9.9.9")'
    $null = Initialize-RexglueSdk $incomplete.Root $incomplete.Baseline $readFixtureVersion 6>$null
    Check (Test-Path -LiteralPath (Join-Path $incomplete.Sdk 'bin\rexglue.exe')) 'an SDK without its codegen tool is completed from the archive'

    $tampered = New-SdkFixture 'sdk-tampered'
    [IO.File]::AppendAllText($tampered.Zip, 'tampered')
    $refused = $false
    try { $null = Initialize-RexglueSdk $tampered.Root $tampered.Baseline $readFixtureVersion 6>$null } catch { $refused = $_.Exception.Message -match 'not the official' }
    Check ($refused -and -not (Test-Path -LiteralPath $tampered.Sdk)) 'an archive with another hash is refused and nothing is installed'

    $wrongTool = New-SdkFixture 'sdk-wrong-tool'
    $wrongTool.Baseline['SHA256_bin/rexglue.exe'] = ('0' * 64)
    $toolRefused = $false
    try { $null = Initialize-RexglueSdk $wrongTool.Root $wrongTool.Baseline $readFixtureVersion 6>$null } catch { $toolRefused = $_.Exception.Message -match 'not the stock' }
    Check $toolRefused 'a codegen tool that is not the stock one is refused'
} finally {
    $safeClean = Assert-SafeIsolatedPath $work $tempRoot $repoRoot
    if (Test-Path -LiteralPath $safeClean) {
        Remove-Item -LiteralPath $safeClean -Recurse -Force
    }
}

if ($failures -gt 0) {
    Write-Output "build_prereq_tests: FAILED ($checks checks, $failures failed)"
    exit 1
}
Write-Output "build_prereq_tests: passed ($checks checks)"
exit 0

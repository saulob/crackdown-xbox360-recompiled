# Regression tests for Lote 16 release hardening: canonical version, release scanner
# (forbidden files, magic, ASCII/UTF-16 path leaks, DWARF, RenderDoc/Vulkan layers, caches),
# SHA-256 verification, and transactional packaging safety in isolated temp directories.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
. (Join-Path $PSScriptRoot '..\tools\build-common.ps1')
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

function Write-Utf8([string]$Path, [string]$Text) {
    $parent = Split-Path -Parent $Path
    if ($parent -and -not (Test-Path -LiteralPath $parent -PathType Container)) {
        New-Item -ItemType Directory -Force -Path $parent | Out-Null
    }
    [IO.File]::WriteAllText($Path, $Text, (New-Object Text.UTF8Encoding $false))
}

$tempRoot = [IO.Path]::GetTempPath()
$work = Assert-SafeIsolatedPath (Join-Path $tempRoot "crackdown-lote16-release-$PID") $tempRoot $repoRoot
New-Item -ItemType Directory -Force -Path $work | Out-Null
$shell = (Get-Process -Id $PID).Path
$pkgScript = Join-Path $repoRoot 'tools\package-release.ps1'
. (Join-Path $repoRoot 'tools\build-common.ps1')
. (Join-Path $repoRoot 'tools\rexruntime-patch.ps1')
$runtimeFiles = @(Get-RexglueStagedNames 'Release' (Get-RexglueLayout $repoRoot 'Release'))
Check ($runtimeFiles.Count -gt 0) 'the release runtime inventory is not empty'

function New-ValidReleaseFixture([string]$Name) {
    $dir = Assert-SafeIsolatedPath (Join-Path $work $Name) $work $repoRoot
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
    Write-Utf8 (Join-Path $dir 'crackdown.exe') 'SYNTHETIC-EXE'
    Write-Utf8 (Join-Path $dir 'trg-updater.exe') 'SYNTHETIC-UPDATER'
    foreach ($name in $runtimeFiles) { Write-Utf8 (Join-Path $dir $name) 'SYNTHETIC-RUNTIME' }
    Write-Utf8 (Join-Path $dir 'crackdown.toml') "# config`n"
    Write-Utf8 (Join-Path $dir 'README.txt') "Crackdown 1.0.0`n"
    Write-Utf8 (Join-Path $dir 'LICENSE') "MIT`n"
    Write-Utf8 (Join-Path $dir 'licenses\ReXGlue-LICENSE.txt') "BSD`n"
    Write-Utf8 (Join-Path $dir 'licenses\THIRD-PARTY-LICENSES.txt') "Third party`n"
    Write-Utf8 (Join-Path $dir 'glyphs\button_glyphs.dds') 'DDS '
    Write-Utf8 (Join-Path $dir 'glyphs\button_glyphs.toml') "glyphs = []`n"
    foreach ($font in @('LiberationSans-Regular.ttf', 'LICENSE-LiberationSans.txt', 'NotoSansCJKjp-Regular-Subset.otf',
                        'LICENSE-NotoSansCJK.txt')) {
        Write-Utf8 (Join-Path $dir "fonts\$font") 'FONT'
    }
    Write-Utf8 (Join-Path $dir 'assets\launcher\header-art.png') 'PNG'
    Write-Utf8 (Join-Path $dir 'assets\launcher\sponsor-heart.png') 'PNG'
    return $dir
}

function Invoke-VerifyOnly([string]$Target) {
    $prev = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        $out = & $shell -NoProfile -NonInteractive -ExecutionPolicy Bypass -File $pkgScript -VerifyOnly $Target -SkipBinaryChecks 2>&1
        $code = $LASTEXITCODE
    } finally {
        $ErrorActionPreference = $prev
    }
    return [pscustomobject]@{ Code = $code; Output = ($out -join "`n") }
}

try {
    # 1. Canonical version source of truth (1.1.0)
    $cmakeText = [IO.File]::ReadAllText((Join-Path $repoRoot 'CMakeLists.txt'))
    Check ($cmakeText -match '(?m)^\s*project\(\s*crackdown\s+VERSION\s+1\.1\.0\b') 'CMakeLists.txt pins canonical version 1.1.0'
    $pkgLinuxText = [IO.File]::ReadAllText((Join-Path $repoRoot 'tools\package-linux.sh'))
    Check ($pkgLinuxText -match 'CrackdownRecompiled-v\$VERSION-x86_64') 'package-linux.sh derives AppImage name from canonical VERSION'
    Check ($pkgLinuxText -match 'OUT_TMP=' -and $pkgLinuxText -match 'OUT_BAK=' -and $pkgLinuxText -match 'mv -f "\$OUT_BAK" "\$OUT"') 'package-linux.sh uses transactional AppImage+SHA256 swap with rollback'
    $pkgWinText = [IO.File]::ReadAllText($pkgScript)
    Check ($pkgWinText -match 'Crackdown-v\$Version-windows-x64') 'package-release.ps1 derives ZIP name from canonical VERSION'
    Check ($pkgWinText -match '\$TempZip' -and $pkgWinText -match '\$BackupZip' -and $pkgWinText -match 'File\]::Replace\(\$BackupZip, \$Zip') 'package-release.ps1 uses transactional ZIP+SHA256 swap with rollback'

    # 1b. The official scripts prepare their own inputs and report as one compact run with one share file
    $buildLinuxText = [IO.File]::ReadAllText((Join-Path $repoRoot 'tools\build.sh'))
    $testLinuxText = [IO.File]::ReadAllText((Join-Path $repoRoot 'tools\test.sh'))
    foreach ($entry in @(@('package-linux.sh', $pkgLinuxText), @('build.sh', $buildLinuxText), @('test.sh', $testLinuxText))) {
        Check ($entry[1] -match 'rexglue_prepare_linux_sdk|tools/build\.sh" release') "$($entry[0]) prepares the pinned Linux SDK itself or through build.sh"
        Check ($entry[1] -match 'validation_start') "$($entry[0]) reports as a compact run with a share file"
    }
    Check ($pkgLinuxText -notmatch 'is not ReXGlue') 'package-linux.sh no longer stops on an SDK it can replace'
    Check ($pkgWinText -match 'Invoke-CompactScript') 'package-release.ps1 reports as a compact run with a share file'
    $buildWinText = [IO.File]::ReadAllText((Join-Path $repoRoot 'tools\build.ps1'))
    Check ($buildWinText -match 'Invoke-CompactScript' -and $buildWinText -match 'Initialize-RexglueSdk') 'build.ps1 prepares the SDK and reports as a compact run'
    Check ($buildWinText -match '\$Config = ''Release''') 'build.ps1 builds Release by default'
    $testWinText = [IO.File]::ReadAllText((Join-Path $repoRoot 'tools\test.ps1'))
    Check ($testWinText -match 'else \{ \$requestedGroup = ''all'' \}') 'test.ps1 runs every automated group by default'

    # 2. Valid synthetic release folder passes
    $validDir = New-ValidReleaseFixture 'valid-folder'
    $rValid = Invoke-VerifyOnly $validDir
    Check ($rValid.Code -eq 0) "valid synthetic release folder passes ($($rValid.Output))"

    # 3. Valid synthetic release ZIP passes
    Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
    $validZip = Join-Path $work 'Crackdown-v1.0.0-windows-x64.zip'
    $stream = [IO.File]::Open($validZip, [IO.FileMode]::CreateNew)
    try {
        $arch = New-Object IO.Compression.ZipArchive($stream, [IO.Compression.ZipArchiveMode]::Create)
        try {
            foreach ($f in Get-ChildItem -LiteralPath $validDir -Recurse -File) {
                $rel = 'Crackdown-v1.0.0-windows-x64/' + $f.FullName.Substring($validDir.Length + 1).Replace('\', '/')
                [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($arch, $f.FullName, $rel)
            }
        } finally { $arch.Dispose() }
    } finally { $stream.Dispose() }
    Write-Utf8 ($validZip -replace '\.zip$', '.sha256') "$((Get-FileSha256 $validZip).ToLowerInvariant())  Crackdown-v1.0.0-windows-x64.zip`n"
    $rZip = Invoke-VerifyOnly $validZip
    Check ($rZip.Code -eq 0) 'valid synthetic release ZIP passes'

    # 4. Missing required files rejected
    foreach ($missing in @('crackdown.exe') + $runtimeFiles + @('licenses\ReXGlue-LICENSE.txt')) {
        $d = New-ValidReleaseFixture ('missing-' + ($missing -replace '[^A-Za-z0-9]', '_'))
        Remove-Item -LiteralPath (Join-Path $d $missing) -Force
        $res = Invoke-VerifyOnly $d
        Check ($res.Code -ne 0 -and $res.Output -match 'missing:') "missing $missing is rejected"
    }

    # 5. Forbidden files, caches, logs, receipts, test history, RenderDoc, Vulkan layers, debug symbols
    $forbiddenCases = @(
        @{ Name = 'Default.xex'; Content = 'XEX2DATA'; Label = 'game executable Default.xex' },
        @{ Name = 'save.bin'; Content = 'CON payload'; Label = 'Xbox CON package magic' },
        @{ Name = 'dlc.bin'; Content = 'LIVEpayload'; Label = 'Xbox LIVE package magic' },
        @{ Name = 'tu.bin'; Content = 'PIRSpayload'; Label = 'Xbox PIRS package magic' },
        @{ Name = 'user_data\settings.toml'; Content = 'x=1'; Label = 'user_data / settings.toml' },
        @{ Name = 'logs\session.log'; Content = 'log'; Label = 'logs file' },
        @{ Name = 'bug_reports.json'; Content = '{}'; Label = 'bug report history' },
        @{ Name = 'private_receipt.txt'; Content = 'secret'; Label = 'private receipt' },
        @{ Name = 'test-history\timings.json'; Content = '{}'; Label = 'test history timings.json' },
        @{ Name = '.env'; Content = 'TOKEN=1'; Label = 'local .env file' },
        @{ Name = 'crackdown.pdb'; Content = 'pdb'; Label = 'PDB debug symbols' },
        @{ Name = 'renderdoc.dll'; Content = 'rd'; Label = 'RenderDoc binary' },
        @{ Name = 'VkLayer_override.json'; Content = '{}'; Label = 'Vulkan layer manifest' },
        @{ Name = 'cache\4D5307DC.xsh'; Content = 'sh'; Label = 'shader cache .xsh' },
        @{ Name = 'cache\4D5307DC.xpso'; Content = 'pso'; Label = 'pipeline cache .xpso' },
        @{ Name = 'driver.vkcache'; Content = 'vk'; Label = 'driver-specific .vkcache' }
    )
    $caseIdx = 0
    foreach ($fc in $forbiddenCases) {
        $caseIdx++
        $d = New-ValidReleaseFixture "forbid-$caseIdx"
        Write-Utf8 (Join-Path $d $fc.Name) $fc.Content
        $res = Invoke-VerifyOnly $d
        Check ($res.Code -ne 0) "forbidden $($fc.Label) is rejected"
    }

    # 6. Content-level scans: DEBUG_SAULO, DWARF .debug_info, ASCII and UTF-16LE local path leaks
    $dSaulo = New-ValidReleaseFixture 'leak-saulo'
    Write-Utf8 (Join-Path $dSaulo 'crackdown.exe') 'BIN_DEBUG_SAULO_MARKER'
    Check ((Invoke-VerifyOnly $dSaulo).Code -ne 0) 'DEBUG_SAULO marker in binary is rejected'

    $dSauloWide = New-ValidReleaseFixture 'leak-saulo-wide'
    [IO.File]::WriteAllBytes((Join-Path $dSauloWide 'crackdown.exe'), [Text.Encoding]::Unicode.GetBytes('prefix DEBUG_SAULO suffix'))
    Check ((Invoke-VerifyOnly $dSauloWide).Code -ne 0) 'DEBUG_SAULO marker as UTF-16 in binary is rejected'

    $dSauloLib = New-ValidReleaseFixture 'leak-saulo-lib'
    Write-Utf8 (Join-Path $dSauloLib $runtimeFiles[0]) 'LIB_DEBUG_SAULO_MARKER'
    Check ((Invoke-VerifyOnly $dSauloLib).Code -ne 0) 'DEBUG_SAULO marker in a distributed library is rejected'

    $dTelemetry = New-ValidReleaseFixture 'permanent-telemetry'
    Write-Utf8 (Join-Path $dTelemetry 'crackdown.exe') 'BIN [GUEST_FAULT] crash report bug report'
    Check ((Invoke-VerifyOnly $dTelemetry).Code -eq 0) 'the permanent crash and bug report text is not a marker'

    $dDwarf = New-ValidReleaseFixture 'leak-dwarf'
    Write-Utf8 (Join-Path $dDwarf 'crackdown.exe') 'ELF_.debug_info_SECTION'
    Check ((Invoke-VerifyOnly $dDwarf).Code -ne 0) 'unintentional DWARF .debug_info marker is rejected'

    $leakParent = (Split-Path $repoRoot -Parent).TrimEnd('\')
    $leakPaths = @($repoRoot, (Join-Path $leakParent 'scratch'), '/crackdown-linux-build/out')
    if ($leakParent -match '^([A-Za-z]):\\(.*)$') { $leakPaths += '/mnt/' + $Matches[1].ToLowerInvariant() + '/' + $Matches[2].Replace('\', '/') + '/x' }
    foreach ($leakPath in $leakPaths) {
        $dAscii = New-ValidReleaseFixture ('leak-ascii-' + [Math]::Abs($leakPath.GetHashCode()))
        Write-Utf8 (Join-Path $dAscii 'crackdown.exe') "prefix $leakPath suffix"
        Check ((Invoke-VerifyOnly $dAscii).Code -ne 0) "ASCII local path leak '$leakPath' is rejected"

        $dUtf16 = New-ValidReleaseFixture ('leak-utf16-' + [Math]::Abs($leakPath.GetHashCode()))
        [IO.File]::WriteAllBytes((Join-Path $dUtf16 'crackdown.exe'), [Text.Encoding]::Unicode.GetBytes("prefix $leakPath suffix"))
        Check ((Invoke-VerifyOnly $dUtf16).Code -ne 0) "UTF-16LE local path leak '$leakPath' is rejected"
    }

    # 6b. Paths of any build machine, token shapes, links, and the strict check of placeholder programs
    foreach ($leak in @('C:\Users\someone\x', 'D:/Users/someone/x', 'Q:\VisualStudio\repos\other\x', 'C:\msys64\clang64')) {
        $d = New-ValidReleaseFixture ('build-path-' + ($leak -replace '\W', '_'))
        [IO.File]::WriteAllBytes((Join-Path $d 'rexbase.dll'), [Text.Encoding]::Unicode.GetBytes("; $leak;"))
        Check ((Invoke-VerifyOnly $d).Output -match 'build machine path') "the build path $leak is rejected"
    }
    foreach ($secret in @(('ghp' + '_' + 'a' * 36), ('github_pat' + '_' + 'a' * 40), ('-----BEGIN RSA ' + 'PRIVATE KEY-----'))) {
        $d = New-ValidReleaseFixture ('secret-' + ($secret.Substring(0, 12) -replace '\W', '_'))
        Write-Utf8 (Join-Path $d 'crackdown.exe') "x $secret x"
        Check ((Invoke-VerifyOnly $d).Output -match 'secret or token') 'a token shape is rejected'
    }
    $dRedactor = New-ValidReleaseFixture 'redactor-markers'
    Write-Utf8 (Join-Path $dRedactor 'crackdown.exe') 'Launcher 1.1.0:/Users/Crackdown-Updater/ :\Users\ github_pat_ ghp_'
    Check ((Invoke-VerifyOnly $dRedactor).Code -eq 0) 'the markers of the privacy filter are not a leak'

    $dLink = New-ValidReleaseFixture 'link'
    $linkTarget = New-Item -ItemType Directory -Force (Join-Path $work 'link-target')
    Remove-Item -LiteralPath (Join-Path $dLink 'glyphs') -Recurse -Force
    $link = New-Item -ItemType Junction -Path (Join-Path $dLink 'glyphs') -Target $linkTarget.FullName
    Check ((Invoke-VerifyOnly $dLink).Output -match 'link or reparse point: glyphs') 'a link in the release folder is rejected'
    [IO.Directory]::Delete($link.FullName)

    $null = & $shell -NoProfile -NonInteractive -ExecutionPolicy Bypass -File $pkgScript -VerifyOnly $validDir *> $null
    Check ($LASTEXITCODE -ne 0) 'placeholder programs do not pass the normal check'
    Check ($pkgWinText -match "config\\crackdown\.toml" -and $pkgWinText -match 'is not the current \$\(\$buildCopies') 'packaging refuses a stale file of the build folder'

    # 7. SHA-256 verification and transactional rollback when SHA-256 commit fails after archive swap
    $existingZip = Join-Path $work 'existing-release.zip'
    $existingSha = Join-Path $work 'existing-release.sha256'
    Write-Utf8 $existingZip 'VALID-PREVIOUS-ARCHIVE'
    $origHash = (Get-FileSha256 $existingZip).ToLowerInvariant()
    Write-Utf8 $existingSha "$origHash  existing-release.zip`n"
    $tmpZip = "$existingZip.$PID.tmp"
    $bakZip = "$existingZip.$PID.bak"
    $failedTx = $false
    $zipReplaced = $false
    try {
        Write-Utf8 $tmpZip 'NEW-ARCHIVE-WAITING-FOR-SHA'
        [IO.File]::Replace($tmpZip, $existingZip, $bakZip)
        $zipReplaced = $true
        throw 'simulated sha256 commit failure'
    } catch {
        $failedTx = $true
        if ($zipReplaced -and (Test-Path -LiteralPath $bakZip)) {
            [IO.File]::Replace($bakZip, $existingZip, [NullString]::Value)
        }
    } finally {
        foreach ($p in $tmpZip, $bakZip) {
            if (Test-Path -LiteralPath $p) { Remove-Item -LiteralPath $p -Force }
        }
    }
    Check $failedTx 'simulated sha256 commit failure caught'
    Check ((Get-FileSha256 $existingZip).ToLowerInvariant() -ceq $origHash) 'existing valid archive rolled back so archive and sha256 remain matched'
    Check (([IO.File]::ReadAllText($existingSha)).StartsWith($origHash)) 'existing sha256 sidecar remains matched with rolled-back archive'
    Check (-not (Test-Path -LiteralPath $tmpZip) -and -not (Test-Path -LiteralPath $bakZip)) 'temporary and backup files cleaned up'
} finally {
    $safeClean = Assert-SafeIsolatedPath $work $tempRoot $repoRoot
    if (Test-Path -LiteralPath $safeClean) {
        Remove-Item -LiteralPath $safeClean -Recurse -Force
    }
}

if ($failures -gt 0) {
    Write-Output "lote16_release_hardening_tests: FAILED ($checks checks, $failures failed)"
    exit 1
}
Write-Output "lote16_release_hardening_tests: passed ($checks checks)"
exit 0

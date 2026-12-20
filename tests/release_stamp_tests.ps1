# Regression tests for tools\stamp-release-hashes.ps1: the hashes of the released files, the audit report and the VirusTotal gate.
# Runs a copy of the script on a synthetic release in a temporary folder.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$failures = 0
$checks = 0

function Check([bool]$Condition, [string]$What) {
    $script:checks++
    if (-not $Condition) { $script:failures++; Write-Output "FAIL $What" }
}

$utf8 = New-Object Text.UTF8Encoding $false
$shell = (Get-Process -Id $PID).Path
$tempRoot = [IO.Path]::GetFullPath([IO.Path]::GetTempPath()).TrimEnd('\') + '\'
$work = [IO.Path]::GetFullPath((Join-Path $tempRoot ('crackdown_release_stamp_' + [Guid]::NewGuid().ToString('N'))))
if (-not $work.StartsWith($tempRoot, [StringComparison]::OrdinalIgnoreCase)) { throw "Unexpected test folder: $work" }
$dist = Join-Path $work 'dist'
$zip = Join-Path $dist 'Crackdown-v9.8.7-windows-x64.zip'
$appImage = Join-Path $dist 'CrackdownRecompiled-v9.8.7-x86_64.AppImage'
$scanFile = Join-Path $dist 'Crackdown-v9.8.7-virustotal.json'
$notes = Join-Path $work '.github\release-notes-v9.8.7.md'
$reportFile = Join-Path $dist 'Crackdown-v9.8.7-release-audit.md'
$tools = Join-Path $PSScriptRoot '..\tools'
foreach ($script in 'build-common.ps1', 'rexruntime-patch.ps1') { . (Join-Path $tools $script) }

function Get-Sha([string]$Path) { return (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant() }
function Write-Zip([string]$Program, [string]$Library = 'library', [string[]]$Extra = @()) {
    Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
    if (Test-Path -LiteralPath $zip) { Remove-Item -LiteralPath $zip }
    $archive = [IO.Compression.ZipFile]::Open($zip, [IO.Compression.ZipArchiveMode]::Create)
    $items = @(@('crackdown.exe', $Program), @('trg-updater.exe', 'helper'), @('LICENSE', 'license')) + @(if ($Library) { , @('rexbase.dll', $Library) }) +
        @($Extra | ForEach-Object { , @($_, 'extra') })
    try {
        foreach ($item in $items) {
            $stream = $archive.CreateEntry("Crackdown-v9.8.7-windows-x64/$($item[0])").Open()
            $bytes = $utf8.GetBytes($item[1])
            try { $stream.Write($bytes, 0, $bytes.Length) } finally { $stream.Dispose() }
        }
    } finally { $archive.Dispose() }
    [IO.File]::WriteAllText(($zip -replace '\.zip$', '.sha256'), "$(Get-Sha $zip)  $(Split-Path $zip -Leaf)`n", $utf8)
}
function Invoke-Stamp([string[]]$Extra = @()) {
    $ErrorActionPreference = 'Continue'
    $script:output = (& $shell -NoProfile -NonInteractive -ExecutionPolicy Bypass -File (Join-Path $work 'tools\stamp-release-hashes.ps1') -AllowOtherChanges @Extra 2>&1 | Out-String) -replace '\s+', ' '
    return $LASTEXITCODE
}
function Get-Scans { return @(Get-Content -LiteralPath $scanFile -Raw | ConvertFrom-Json | ForEach-Object { $_ }) }
function Set-Scans($Scans) { [IO.File]::WriteAllText($scanFile, (ConvertTo-Json -InputObject @($Scans) -Depth 3), $utf8) }
function Get-Row([string]$Name) { return [string](Get-Content -LiteralPath $notes | Where-Object { $_.StartsWith("| ``$Name``") }) }
function Get-Result([string]$Name) { $line = [string](Get-Content -LiteralPath $reportFile | Where-Object { $_.StartsWith("| ``$Name`` |") } | Select-Object -First 1); return @($line -split ' \| ')[6] }

try {
    New-Item -ItemType Directory -Force $dist, (Join-Path $work '.github'), (Join-Path $work 'tools') | Out-Null
    foreach ($script in 'stamp-release-hashes.ps1', 'release-audit.ps1', 'build-common.ps1', 'rexruntime-patch.ps1', 'sdk-workspace.ps1') { Copy-Item -LiteralPath (Join-Path $tools $script) (Join-Path $work 'tools') }
    $sdk = Join-Path $work 'tools\rexglue\win-amd64'
    New-Item -ItemType Directory -Force (Join-Path $sdk 'bin'), (Join-Path $sdk 'lib\cmake\rexglue'), (Join-Path $sdk 'include\rex'), (Join-Path $work 'patches\rexglue-sdk'), (Join-Path $work 'build-release\trg-updater-clang64') | Out-Null
    [IO.File]::WriteAllText((Join-Path $work 'patches\rexglue-sdk\baseline.env'), "SDK_VERSION=0.15.0`nSDK_COMMIT=$('a' * 40)`nSDK_WINDOWS_MODULES=rexbase`nSHA256_bin/rexbase.dll=$(Get-TextSha256 'library')`n", $utf8)
    [IO.File]::WriteAllText((Join-Path $sdk 'bin\rexbase.dll'), 'library', $utf8)
    [IO.File]::WriteAllText((Join-Path $sdk 'lib\cmake\rexglue\rexglueConfigVersion.cmake'), "set(PACKAGE_VERSION `"0.15.0`")", $utf8)
    [IO.File]::WriteAllText((Join-Path $sdk 'lib\cmake\rexglue\rexglueConfig.cmake'), "set(REXGLUE_VERSION_STRING `"0.15.0`")", $utf8)
    [IO.File]::WriteAllText((Join-Path $sdk 'include\rex\version.h'), "#define REXGLUE_VERSION_STRING `"0.15.0`"", $utf8)
    $fixtureLayout = Get-RexglueLayout $work 'Release'
    Write-RexglueStamp $fixtureLayout (Get-RexglueRuntimeInputs $fixtureLayout 'stock')
    [IO.File]::WriteAllText((Join-Path $work 'LICENSE'), 'license', $utf8)
    [IO.File]::WriteAllText((Join-Path $work 'build-release\crackdown.exe'), 'game', $utf8)
    [IO.File]::WriteAllText((Join-Path $work 'build-release\trg-updater-clang64\trg-updater.exe'), 'helper', $utf8)
    $env:VT_API_KEY = $null
    [IO.File]::WriteAllText((Join-Path $work 'CMakeLists.txt'), "project(crackdown VERSION 9.8.7)`n", $utf8)
    [IO.File]::WriteAllText($appImage, 'appimage', $utf8)
    [IO.File]::WriteAllText(($appImage -replace '\.AppImage$', '.sha256'), "$(Get-Sha $appImage)  $(Split-Path $appImage -Leaf)`n", $utf8)
    Write-Zip 'game'
    $names = @((Split-Path $zip -Leaf), (Split-Path $appImage -Leaf), 'crackdown.exe', 'trg-updater.exe')
    $rows = @($names[0..1] | ForEach-Object { "| ``$_`` | ``pending`` | pending |" }) -join "`r`n"
    foreach ($leaf in 'release-notes-v9.8.7.md', 'release-notes.md') {
        [IO.File]::WriteAllText((Join-Path $work ".github\$leaf"), "| File | SHA-256 | VirusTotal |`r`n| --- | --- | --- |`r`n$rows`r`n", $utf8)
    }

    Check ((Invoke-Stamp) -eq 0) 'a first run succeeds'
    $gameSha = [BitConverter]::ToString([Security.Cryptography.SHA256]::Create().ComputeHash($utf8.GetBytes('game'))).Replace('-', '').ToLowerInvariant()
    Check (@(Get-Scans | Where-Object { $_.file -eq 'crackdown.exe' -and $_.sha256 -ceq $gameSha }).Count -eq 1 -and -not (Get-Row 'crackdown.exe')) 'the program hash is that of the file inside the ZIP and the notes list only the packages'
    Check (@(Get-Scans | Where-Object { $_.virustotal -eq 'PENDING' }).Count -eq 5) 'the record starts with every package, program and DLL pending'
    Check ((Invoke-Stamp '-RequireScans') -ne 0) 'pending scans do not pass the gate'

    $scans = Get-Scans
    foreach ($scan in $scans) { $scan.virustotal = "https://www.virustotal.com/gui/file/$($scan.sha256)"; $scan.detections = 0; $scan.engines = 60 }
    Set-Scans $scans
    Check ((Invoke-Stamp '-RequireScans') -eq 0) 'clean scans of every file pass the gate'
    $report = [IO.File]::ReadAllText($reportFile)
    Check ($report -match '\| `rexbase\.dll` \| `[0-9a-f]{64}` \| [^|]*\| ReXGlue 0\.15\.0 a{12}, stock release files[^|]*\| [^|]+\| match \| \[0/60\]\(https://www\.virustotal\.com/gui/file/[0-9a-f]{64}\) \| not recorded \|' -and $report -match '`LICENSE` \| `[0-9a-f]{64}` \|  \| LICENSE \|  \| match \| not a program' -and $report -match 'Nothing\.') "the report lists every file with its origin and result ($report)"
    $scans = Get-Scans; $scans[4].detections = 1; $scans[4].names = 'Engine: Bad'; Set-Scans $scans
    Check ((Invoke-Stamp '-RequireScans') -ne 0 -and $output -match 'rexbase\.dll: unresolved detection: Engine: Bad' -and [IO.File]::ReadAllText($reportFile) -match '- rexbase\.dll: unresolved detection') 'an unexplained detection in a DLL does not pass the gate'
    $scans = Get-Scans; $scans[4].detections = 0; $scans[4].names = ''; $scans[4].engines = $null; Set-Scans $scans
    Check ((Invoke-Stamp '-RequireScans') -ne 0 -and $output -match 'rexbase\.dll: the recorded result is incomplete') 'a DLL result without the number of engines does not pass the gate'
    $scans = Get-Scans; $scans[4].engines = 60; Set-Scans $scans
    $before = [IO.File]::ReadAllText($scanFile)
    Check ((Invoke-Stamp '-Lookup') -ne 0 -and $output -match 'VT_API_KEY' -and [IO.File]::ReadAllText($scanFile) -ceq $before) 'a lookup without an API key stops before anything is written'
    Check ((Get-Result 'trg-updater.exe') -match '^\[0/60\]\(https://[^)]+\)$') 'a clean scan is linked with its count'

    $scans = Get-Scans; $scans[2].detections = $null; Set-Scans $scans
    Check ((Invoke-Stamp '-RequireScans') -ne 0 -and (Get-Result 'crackdown.exe') -match 'no result recorded') 'a link without a count stays pending'

    $scans = Get-Scans; $scans[2].detections = 0; $scans[2].engines = $null; Set-Scans $scans
    Check ((Invoke-Stamp '-RequireScans') -ne 0 -and (Get-Result 'crackdown.exe') -match 'no result recorded|number of engines not recorded') 'a count without the number of engines stays pending'

    $scans = Get-Scans; $scans[2].engines = 60; $scans[2].detections = 1; $scans[2].names = 'Engine: Name'; Set-Scans $scans
    Check ((Invoke-Stamp '-RequireScans') -ne 0 -and $output -match 'crackdown\.exe: unresolved detection: Engine: Name') 'an unexplained detection does not pass the gate'
    $scans = Get-Scans; $scans[2].conclusion = 'Vendor answer'; Set-Scans $scans
    Check ((Invoke-Stamp '-RequireScans') -eq 0 -and (Get-Result 'crackdown.exe') -match 'Conclusion: Vendor answer') 'a settled detection passes and stays visible'

    $scans = Get-Scans; $scans[3].virustotal = 'https://www.virustotal.com/gui/file/' + ('0' * 64); Set-Scans $scans
    Check ((Invoke-Stamp '-RequireScans') -ne 0 -and (Get-Result 'trg-updater.exe') -match 'engines not recorded') 'a scan of another file is refused'

    $scans = Get-Scans; $scans[3].virustotal = "https://www.virustotal.com/gui/file/$($scans[3].sha256)"; Set-Scans $scans
    Check ((Invoke-Stamp '-RequireScans') -eq 0) 'the corrected record passes again'
    foreach ($case in @(@('other library', @(), 'rexbase\.dll is not the file of its source'), @('', @(), 'rexbase\.dll is missing'), @('library', @('rogue.dll'), 'rogue\.dll is not part of the release'))) {
        Write-Zip 'game' $case[0] $case[1]
        Check ((Invoke-Stamp '-RequireScans') -ne 0 -and $output -match $case[2]) "the gate reports: $($case[2])"
    }
    Write-Zip 'game'
    [IO.File]::WriteAllText((Join-Path $work 'patches\rexglue-sdk\baseline.env'), "SDK_VERSION=0.15.0`nSDK_COMMIT=$('b' * 40)`nSDK_WINDOWS_MODULES=rexbase`nSHA256_bin/rexbase.dll=$(Get-TextSha256 'library')`n", $utf8)
    Check ((Invoke-Stamp '-RequireScans') -ne 0 -and $output -match 'ReXGlue runtime: built from other inputs') 'a runtime built from another baseline does not pass the gate'

    Write-Zip 'rebuilt game'
    Check ((Invoke-Stamp) -eq 0 -and (Get-Result 'crackdown.exe') -match 'no result recorded' -and (Get-Row $names[0]) -match '\| pending \|$') 'a rebuilt package loses its old results'
    Check ((Get-Row $names[1]) -match '\[0/60\]\([^)]+\) \|$') 'the unchanged AppImage keeps its result'
    $scans = Get-Scans; $scans[1].history = @([pscustomobject]@{ detections = 1; engines = 64; names = 'Engine: Old' }); Set-Scans $scans
    Check ((Invoke-Stamp) -eq 0 -and @((Get-Scans)[1].history).Count -eq 1 -and [IO.File]::ReadAllText($reportFile) -match 'Earlier results[\s\S]*1/64 \(Engine: Old\) for the same SHA-256' -and (Get-Row $names[1]) -match '\[0/60\]\([^)]+\) \|$') 'an earlier result stays in the record and the report without reaching the notes'

    [IO.File]::WriteAllText(($zip -replace '\.zip$', '.sha256'), "$('0' * 64)  x`n", $utf8)
    Check ((Invoke-Stamp) -ne 0) 'a checksum file that does not match stops the run'
} finally {
    if (Test-Path -LiteralPath $work) { Remove-Item -LiteralPath $work -Recurse -Force }
}

if ($failures) { Write-Output "release_stamp_tests: FAILED ($checks checks, $failures failed)"; exit 1 }
Write-Output "release_stamp_tests: passed ($checks checks)"
exit 0

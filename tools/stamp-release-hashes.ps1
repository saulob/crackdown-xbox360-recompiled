<#
.SYNOPSIS
  Audits the released files: writes their SHA-256 and VirusTotal results into the release notes and one report of every file.
  Local only: nothing is uploaded, committed, tagged or published.

.DESCRIPTION
  Run it after tools\package-release.ps1 and tools/package-linux.sh have built the artifacts of the committed release
  source. It hashes the ZIP, the AppImage and every file inside the ZIP, checks the two artifacts against their .sha256
  files and each packaged file against its source or the runtime stamp, and writes:

    dist\Crackdown-v<version>-release-audit.md    every file, its origin, version, signature, VirusTotal result and what is pending
    dist\Crackdown-v<version>-virustotal.json     the scans, by hand or with -Lookup; see docs\release-security.md
    .github\release-notes-v<version>.md and .github\release-notes.md    the Security table

  The notes are not an input of either build, so committing them afterwards does not change the artifacts. It stops when
  any other file has uncommitted changes: the artifacts would then not match the commit they are published for.
  A scan is kept only while its SHA-256 is the file's own. The version is the project VERSION in CMakeLists.txt.

.EXAMPLE
  .\tools\stamp-release-hashes.ps1
  .\tools\stamp-release-hashes.ps1 -Lookup         # also reads the existing VirusTotal reports; needs an API key in VT_API_KEY
  .\tools\stamp-release-hashes.ps1 -RequireScans   # also fails unless every program and package is cleared for publication
#>
param(
    [switch]$AllowOtherChanges,  # fill the table although other files have uncommitted changes
    [switch]$Lookup,
    [switch]$RequireScans
)
$ErrorActionPreference = 'Stop'

if ($Lookup -and -not $env:VT_API_KEY) { throw '-Lookup needs a VirusTotal API key in the VT_API_KEY environment variable. Nothing was changed.' }

$Root = Split-Path $PSScriptRoot -Parent
foreach ($script in 'build-common.ps1', 'rexruntime-patch.ps1', 'release-audit.ps1') { . (Join-Path $PSScriptRoot $script) }
$cmake = Get-Content (Join-Path $Root 'CMakeLists.txt') -Raw
if ($cmake -notmatch '(?m)^\s*project\(\s*crackdown\s+VERSION\s+(\d+\.\d+\.\d+)') { throw 'Project VERSION not found in CMakeLists.txt' }
$Version = $Matches[1]
$Dist = Join-Path $Root 'dist'
$Artifacts = @("Crackdown-v$Version-windows-x64.zip", "CrackdownRecompiled-v$Version-x86_64.AppImage")
$Programs = @('crackdown.exe', 'trg-updater.exe')
$ScanFile = Join-Path $Dist "Crackdown-v$Version-virustotal.json"
$ReportFile = Join-Path $Dist "Crackdown-v$Version-release-audit.md"
$Notes = @(".github\release-notes-v$Version.md", ".github\release-notes.md") | ForEach-Object { Join-Path $Root $_ }
$Utf8NoBom = New-Object System.Text.UTF8Encoding $false

if (-not $AllowOtherChanges) {
    $status = @(git -C $Root status --porcelain)
    if ($LASTEXITCODE -ne 0) { throw 'git status failed' }
    $other = @($status | Where-Object { $_ -notmatch '^.. "?\.github/release-notes(-v\d+\.\d+\.\d+)?\.md"?$' })
    if ($other.Count) {
        $other | ForEach-Object { Write-Host "  $_" -ForegroundColor Red }
        throw 'Other files have uncommitted changes. Commit the release source and build the artifacts from that commit first.'
    }
}

$hashes = @{}
foreach ($name in $Artifacts) {
    $file = Join-Path $Dist $name
    $shaFile = Join-Path $Dist ($name -replace '\.(zip|AppImage)$', '.sha256')
    foreach ($path in @($file, $shaFile)) {
        if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { throw "Missing $path (build the artifacts first)" }
    }
    $hash = (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash.ToLowerInvariant()
    $listed = ((Get-Content -LiteralPath $shaFile -Raw).Trim() -split '\s+')[0].ToLowerInvariant()
    if ($listed -ne $hash) { throw "$shaFile does not match $name" }
    $hashes[$name] = $hash
}

$layout = Get-RexglueLayout $Root 'Release'
$runtimeProblems = @(Get-RexglueInstallProblems $layout | ForEach-Object { "ReXGlue runtime: $_" })
$stamp = Read-RexglueStamp $layout.StampFile
if (-not $stamp) { throw 'tools\rexglue has no runtime stamp to check the DLLs against' }
$runtime = @{ Hashes = @{}
    Description = "ReXGlue $($layout.Baseline['SDK_VERSION']) $(([string]$layout.Baseline['SDK_COMMIT']).Substring(0, 12)), $(Get-RexglueSummary $layout)" }
foreach ($leaf in @(Get-RexglueStagedNames 'Release' $layout)) { $runtime.Hashes[$leaf] = $stamp.Files["bin/$leaf"] }

Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$zipProblems = @(Get-ReleaseArchiveProblems (Join-Path $Dist $Artifacts[0]))
if ($zipProblems.Count) { throw "$($Artifacts[0]): $($zipProblems -join '; ')" }
$extracted = Join-Path ([IO.Path]::GetTempPath()) ('crackdown_release_stamp_zip_' + [Guid]::NewGuid().ToString('N'))
try {
    [IO.Compression.ZipFile]::ExtractToDirectory((Join-Path $Dist $Artifacts[0]), $extracted)
    $records = @(Get-ReleaseFileRecords (Join-Path $extracted "Crackdown-v$Version-windows-x64") $Root $Version $runtime)
} finally { if (Test-Path -LiteralPath $extracted) { Remove-Item -LiteralPath $extracted -Recurse -Force } }
foreach ($record in $records | Where-Object { $_.IsBinary }) { $hashes[$record.File] = $record.Sha256 }
foreach ($name in $Programs) { if (-not $hashes[$name]) { throw "$($Artifacts[0]) has no $name" } }
$Libraries = @($records | Where-Object { $_.IsBinary -and $Programs -notcontains $_.File } | ForEach-Object { $_.File })
$fileProblems = $runtimeProblems + @(Get-ReleaseRecordProblems $records $runtime)

$recorded = @{}
if (Test-Path -LiteralPath $ScanFile -PathType Leaf) {
    foreach ($entry in @(Get-Content -LiteralPath $ScanFile -Raw | ConvertFrom-Json | ForEach-Object { $_ })) {
        $recorded["$($entry.file)|$($entry.sha256)"] = $entry
    }
}

function Get-ScanCell($Scan) {
    if (-not (Test-ScanComplete $Scan)) { return 'pending' }
    $cell = "[$($Scan.detections)/$($Scan.engines)]($($Scan.virustotal))"
    if (Get-ScanProblem $Scan) { $cell += ', under investigation' }
    return $cell
}

$scans = @(foreach ($name in $Artifacts + $Programs + $Libraries) {
    $old = $recorded["$name|$($hashes[$name])"]
    $scan = [ordered]@{ file = $name; sha256 = $hashes[$name]; virustotal = 'PENDING'; detections = $null; engines = $null; names = ''; analyzed = ''; conclusion = ''; history = @() }
    foreach ($field in 'virustotal', 'detections', 'engines', 'names', 'analyzed', 'conclusion', 'history') {
        if ($old -and $old.PSObject.Properties[$field]) { $scan[$field] = $old.$field }
    }
    [pscustomobject]$scan
})
$lookupProblems = @(if ($Lookup) { Update-VirusTotalScans $scans $env:VT_API_KEY })
$cells = @{}
foreach ($scan in $scans) { $cells[$scan.file] = Get-ScanCell $scan }

$stamped = [ordered]@{}
foreach ($path in $Notes) {
    $text = [IO.File]::ReadAllText($path)
    foreach ($name in $Artifacts) {
        $pattern = '(?m)^\| `' + [regex]::Escape($name) + '` \| `[^`\r\n]*` \| [^|\r\n]* \|'
        if ([regex]::Matches($text, $pattern).Count -ne 1) { throw "$path needs one Security row for $name" }
        $text = [regex]::Replace($text, $pattern, "| ``$name`` | ``$($hashes[$name])`` | $($cells[$name]) |")
    }
    $stamped[$path] = $text
}
foreach ($path in $stamped.Keys) { [IO.File]::WriteAllText($path, $stamped[$path], $Utf8NoBom) }
[IO.File]::WriteAllText($ScanFile, (ConvertTo-Json -InputObject $scans -Depth 3) + "`n", $Utf8NoBom)

$blocked = $fileProblems + @(foreach ($scan in $scans) { $problem = Get-ScanProblem $scan; if ($problem) { "$($scan.file): $problem" } })
$report = @(Format-ReleaseReport $Version $scans $records $blocked)
[IO.File]::WriteAllText($ReportFile, ($report -join "`n") + "`n", $Utf8NoBom)

Write-Host ''
Write-Host "Release ${Version}: $($records.Count) files in the ZIP, $($scans.Count) programs, libraries and packages to scan"
foreach ($scan in $scans) { Write-Host "  $($scan.sha256)  $($scan.file)  $(Get-ScanResultText $scan)" }
Write-Host "Report: $ReportFile"
Write-Host "Scan record: $ScanFile"
Write-Host "Commit .github\release-notes-v$Version.md and .github\release-notes.md on their own; the artifacts do not change."
if ($blocked.Count) {
    Write-Host 'NOT CLEARED FOR PUBLICATION (docs\release-security.md):' -ForegroundColor Yellow
    foreach ($problem in $blocked) { Write-Host "  $problem" -ForegroundColor Yellow }
}
if ($lookupProblems.Count) { throw "The VirusTotal lookup is incomplete: $($lookupProblems -join '; ')" }
if ($blocked.Count -and $RequireScans) { throw 'Not every released file is cleared for publication' }

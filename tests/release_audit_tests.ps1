# Regression tests for tools\release-audit.ps1 on synthetic PE images and ZIP files in a temporary folder.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. (Join-Path $PSScriptRoot '..\tools\release-audit.ps1')
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$failures = 0
$checks = 0

function Check([bool]$Condition, [string]$What) {
    $script:checks++
    if (-not $Condition) { $script:failures++; Write-Output "FAIL $What" }
}

$utf8 = New-Object Text.UTF8Encoding $false
$tempRoot = [IO.Path]::GetFullPath([IO.Path]::GetTempPath()).TrimEnd('\') + '\'
$work = [IO.Path]::GetFullPath((Join-Path $tempRoot ('crackdown_release_audit_' + [Guid]::NewGuid().ToString('N'))))
if (-not $work.StartsWith($tempRoot, [StringComparison]::OrdinalIgnoreCase)) { throw "Unexpected test folder: $work" }
$programs = Join-Path $work 'programs'
$name = 'Crackdown-v9.8.7-windows-x64'
$zip = Join-Path $work "$name.zip"
$shaFile = Join-Path $work "$name.sha256"

# One section at file offset 0x200 and address 0x1000, holding the import table, its names and $Text.
function New-Pe([string[]]$Imports, [int]$Machine = 0x8664, [int]$Characteristics = 0x160, [int]$Subsystem = 2, [uint32]$Flags = 0x60000020, [string]$Text = '', [switch]$DelayLoad) {
    $bytes = New-Object byte[] 0x800
    $put = { param([int]$At, $Value) $raw = [BitConverter]::GetBytes($Value); [Array]::Copy($raw, 0, $bytes, $At, $raw.Length) }
    & $put 0 ([uint16]0x5A4D); & $put 0x3C 0x40; & $put 0x40 0x4550
    & $put 0x44 ([uint16]$Machine); & $put 0x46 ([uint16]1); & $put 0x54 ([uint16]0xF0)
    & $put 0x58 ([uint16]0x20B); & $put (0x58 + 36) 0x200; & $put (0x58 + 68) ([uint16]$Subsystem); & $put (0x58 + 70) ([uint16]$Characteristics); & $put (0x58 + 108) 16
    $section = 0x58 + 0xF0
    [Array]::Copy($utf8.GetBytes('.text'), 0, $bytes, $section, 5)
    & $put ($section + 8) 0x600; & $put ($section + 12) 0x1000; & $put ($section + 16) 0x600; & $put ($section + 20) 0x200; & $put ($section + 36) $Flags
    $index, $size, $field = if ($DelayLoad) { 13, 32, 4 } else { 1, 20, 12 }
    & $put (0x58 + 112 + 8 * $index) 0x1000
    $at = 0x400
    for ($i = 0; $i -lt $Imports.Count; $i++) {
        & $put (0x200 + $size * $i + $field) ($at - 0x200 + 0x1000)
        $raw = $utf8.GetBytes($Imports[$i]); [Array]::Copy($raw, 0, $bytes, $at, $raw.Length); $at += $raw.Length + 1
    }
    $raw = $utf8.GetBytes($Text); [Array]::Copy($raw, 0, $bytes, 0x600, $raw.Length)
    return , $bytes
}
$asInvoker = 'requestedExecutionLevel level="asInvoker"'

# The problems of a valid set of programs in which one file is replaced.
function Get-Problems([string]$File = '', [byte[]]$Content = $null, [string]$Version = '', [hashtable]$Hashes = @{}) {
    $set = @{ 'crackdown.exe' = New-Pe @('rexbase.dll', 'KERNEL32.dll', 'VCRUNTIME140.dll', 'api-ms-win-crt-heap-l1-1-0.dll') -Text $asInvoker
        'trg-updater.exe' = New-Pe @('KERNEL32.dll', 'SHELL32.dll'); 'rexbase.dll' = New-Pe @('KERNEL32.dll') }
    if ($File) { $set[$File] = $Content }
    if (Test-Path -LiteralPath $programs) { Remove-Item -LiteralPath $programs -Recurse -Force }
    New-Item -ItemType Directory $programs | Out-Null
    foreach ($key in $set.Keys) { [IO.File]::WriteAllBytes((Join-Path $programs $key), $set[$key]) }
    return @(Get-ReleaseBinaryProblems $programs $Version $Hashes) -join '; '
}

function Write-Zip([string[]]$Entries) {
    if (Test-Path -LiteralPath $zip) { Remove-Item -LiteralPath $zip }
    $archive = [IO.Compression.ZipFile]::Open($zip, [IO.Compression.ZipArchiveMode]::Create)
    try {
        foreach ($entry in $Entries) {
            $stream = $archive.CreateEntry($entry).Open()
            try { $stream.Write($utf8.GetBytes('content'), 0, 7) } finally { $stream.Dispose() }
        }
    } finally { $archive.Dispose() }
    Write-Sha
}
function Write-Sha([string]$Hash = '', [string]$File = "$name.zip") {
    if (-not $Hash) { $Hash = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash.ToLowerInvariant() }
    [IO.File]::WriteAllText($shaFile, "$Hash  $File`n", $utf8)
}
function Get-ZipProblems { return @(Get-ReleaseArchiveProblems $zip) -join '; ' }
function Edit-Zip([scriptblock]$Edit) {
    Write-Zip @("$name/a.txt", "$name/b.txt")
    [IO.File]::WriteAllBytes($zip, [byte[]](& $Edit ([IO.File]::ReadAllBytes($zip))))
    Write-Sha
}

try {
    New-Item -ItemType Directory $work | Out-Null

    Check (-not (Get-Problems)) "a valid set of programs passes ($(Get-Problems))"
    Check ((Get-Problems 'rexbase.dll' $utf8.GetBytes('text')) -match 'rexbase.dll is not a 64-bit') 'a DLL that is not a PE image is refused'
    Check ((Get-Problems 'rexbase.dll' (New-Pe @('KERNEL32.dll') -Machine 0x14C)) -match 'is not a 64-bit') 'another architecture is refused'
    foreach ($case in @(@(0x120, 'ASLR'), @(0x60, 'NX'), @(0x140, 'high-entropy'))) {
        Check ((Get-Problems 'rexbase.dll' (New-Pe @('KERNEL32.dll') -Characteristics $case[0])) -match "lacks $($case[1])") "a DLL without $($case[1]) is refused"
    }
    Check ((Get-Problems 'rexbase.dll' (New-Pe @('KERNEL32.dll') -Flags 0xE0000020L)) -match 'writable and executable') 'a writable and executable section is refused'
    Check ((Get-Problems 'rexbase.dll' ((New-Pe @('KERNEL32.dll')) + [byte[]](1, 2, 3))) -match 'has 3 bytes after') 'data appended to a DLL is refused'
    Check (-not (Get-Problems 'rexbase.dll' ((New-Pe @('KERNEL32.dll')) + (New-Object byte[] 229)))) 'zero padding below the file alignment is accepted'
    Check ((Get-Problems 'rexbase.dll' ((New-Pe @('KERNEL32.dll')) + (New-Object byte[] 512))) -match 'has 512 bytes after') 'more zeros than the alignment needs are refused'
    Check ((Get-Problems 'rexbase.dll' (New-Pe @('rexmissing.dll'))) -match 'imports rexmissing.dll') 'a DLL that is not packaged is reported'
    Check ((Get-Problems 'rexbase.dll' (New-Pe @('rexlate.dll') -DelayLoad)) -match 'imports rexlate.dll') 'a delay-loaded DLL that is not packaged is reported'
    Check ((Get-Problems 'trg-updater.exe' (New-Pe @('KERNEL32.dll', 'rexbase.dll'))) -match 'trg-updater.exe imports rexbase.dll') 'the updater may not use a packaged DLL'
    Check ((Get-Problems 'trg-updater.exe' (New-Pe @('KERNEL32.dll') -Subsystem 3)) -match 'Windows-subsystem') 'a console program is refused'
    Check ((Get-Problems 'crackdown.exe' (New-Pe @('KERNEL32.dll') -Text 'requestedExecutionLevel level="requireAdministrator"')) -match 'current user') 'a program that asks for elevation is refused'
    Check ((Get-Problems -Version '9.8.7') -match 'the package is 9.8.7') 'a program of another version is refused'
    $null = Get-Problems
    $good = (Get-FileHash -LiteralPath (Join-Path $programs 'rexbase.dll') -Algorithm SHA256).Hash
    Check (-not (Get-Problems -Hashes @{ 'rexbase.dll' = $good })) 'the recorded runtime passes'
    Check ((Get-Problems -Hashes @{ 'rexbase.dll' = '0' * 64 }) -match 'not the patched runtime') 'a DLL that is not the recorded runtime is refused'

    Write-Zip @("$name/a.txt", "$name/b/c.txt")
    Check (-not (Get-ZipProblems)) "a valid ZIP passes ($(Get-ZipProblems))"
    Write-Sha ('0' * 64)
    Check ((Get-ZipProblems) -match 'does not match the ZIP') 'a wrong checksum is refused'
    Write-Sha '' 'other.zip'
    Check ((Get-ZipProblems) -match 'names other.zip') 'a checksum of another file is refused'
    Remove-Item -LiteralPath $shaFile
    Check ((Get-ZipProblems) -match 'missing: .*sha256') 'a missing checksum file is refused'
    foreach ($case in @(@("$name/A.txt", 'duplicate'), @('loose.txt', 'outside'), @("$name/../x.txt", 'unsafe'), @("$name/folder/", 'unsafe'))) {
        Write-Zip @("$name/a.txt", $case[0])
        Check ((Get-ZipProblems) -match $case[1]) "the ZIP entry $($case[0]) is refused"
    }
    Edit-Zip { param($b) [byte[]](1, 2, 3, 4) + $b }
    Check ([bool](Get-ZipLayoutProblems $zip)) 'data before the first ZIP entry is refused'
    Edit-Zip { param($b) $b + [byte[]](1, 2, 3, 4) }
    Check ([bool](Get-ZipLayoutProblems $zip)) 'data after the end of the ZIP is refused'
    Edit-Zip { param($b) $b[30 + $name.Length + 1] = [byte][char]'z'; $b }
    Check ((Get-ZipLayoutProblems $zip) -match 'disagree') 'a ZIP entry with two different names is refused'

    $left = Join-Path $work 'left'; $right = Join-Path $work 'right'
    New-Item -ItemType Directory $left, $right | Out-Null
    foreach ($folder in $left, $right) { [IO.File]::WriteAllText((Join-Path $folder 'same.txt'), 'x', $utf8) }
    Check (-not @(Get-FolderDifferences $left $right 'staging').Count) 'equal folders do not differ'
    [IO.File]::WriteAllText((Join-Path $right 'extra.txt'), 'x', $utf8)
    [IO.File]::WriteAllText((Join-Path $right 'same.txt'), 'y', $utf8)
    Check (@(Get-FolderDifferences $left $right 'staging').Count -eq 2) 'a changed and an extra file are both reported'

    $sha = 'ab' * 32
    function New-Report([string]$Id = $sha, [int]$Malicious = 0, [int]$Undetected = 60, [string]$Results = '{}') {
        return '{"data":{"id":"' + $Id + '","attributes":{"sha256":"' + $Id + '","last_analysis_date":1797724800,"last_analysis_stats":{"malicious":' + $Malicious +
            ',"suspicious":0,"undetected":' + $Undetected + ',"harmless":0,"timeout":3,"type-unsupported":9},"last_analysis_results":' + $Results + '}}}'
    }
    function New-Scan([string]$Conclusion = '') {
        return [pscustomobject]@{ file = 'a.dll'; sha256 = $sha; virustotal = 'PENDING'; detections = $null; engines = $null; names = ''; analyzed = ''; conclusion = $Conclusion }
    }
    function Get-Lookup($Scan, [int]$Status, [string]$Content = '') {
        $answer = [pscustomobject]@{ Status = $Status; Content = $Content }
        return @(Update-VirusTotalScans @($Scan) 'SECRET-KEY' { param($Hash, $Key) $answer }.GetNewClosure() 0 6>$null) -join '; '
    }
    $flagged = New-Report -Malicious 1 -Undetected 68 -Results '{"Good":{"category":"undetected","result":null},"SecureAge":{"category":"malicious","result":"Malicious"}}'
    $scan = New-Scan
    Check (-not (Get-Lookup $scan 200 (New-Report)) -and $scan.detections -eq 0 -and $scan.engines -eq 60 -and $scan.analyzed -eq '2026-12-20' -and -not (Get-ScanProblem $scan)) "a clean report counts only the engines that gave a verdict ($($scan | ConvertTo-Json -Compress))"
    $scan = New-Scan 'settled before'
    Check (-not (Get-Lookup $scan 200 $flagged) -and (Get-ScanResultText $scan) -eq '1/69 (SecureAge: Malicious)' -and (Get-ScanProblem $scan) -match 'unresolved') 'a new detection is named and an older conclusion does not settle it'
    $scan.conclusion = 'vendor answer'
    Check (-not (Get-Lookup $scan 200 $flagged) -and $scan.conclusion -eq 'vendor answer' -and -not (Get-ScanProblem $scan)) 'the same detection keeps its conclusion'
    foreach ($case in @(@(404, '', ''), @(200, (New-Report ('cd' * 32)), 'another file'), @(200, (New-Report -Undetected 0), 'no finished analysis'), @(200, (New-Report -Malicious 1), 'its own count'),
            @(200, '<html>', 'a\.dll: '), @(401, '', 'refused the API key'), @(429, '', 'limit'), @(0, '', 'did not answer'), @(500, '', 'did not answer'))) {
        $scan = New-Scan
        $problem = Get-Lookup $scan $case[0] $case[1]
        Check ($(if ($case[2]) { $problem -match $case[2] } else { -not $problem }) -and $null -eq $scan.detections -and (Get-ScanProblem $scan) -match '^no VirusTotal result' -and $problem -notmatch 'SECRET') "an answer with status $($case[0]) is never a clean result ($problem)"
    }
    $calls = New-Object System.Collections.Generic.List[string]
    $done = New-Scan; $done.virustotal = "https://www.virustotal.com/gui/file/$sha"; $done.detections = 0; $done.engines = 60; $done.analyzed = '2026-12-20'
    $null = Update-VirusTotalScans @($done, (New-Scan), (New-Scan)) 'k' { param($Hash, $Key) $calls.Add($Hash); [pscustomobject]@{ Status = 429; Content = '' } }.GetNewClosure() 0
    Check ($calls.Count -eq 1) 'a complete clean result is not asked for again, and the lookup stops at the API limit'
} finally {
    if (Test-Path -LiteralPath $work) { Remove-Item -LiteralPath $work -Recurse -Force }
}

if ($failures) { Write-Output "release_audit_tests: FAILED ($checks checks, $failures failed)"; exit 1 }
Write-Output "release_audit_tests: passed ($checks checks)"
exit 0

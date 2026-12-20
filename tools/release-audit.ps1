# Checks of the Windows release binaries and of the ZIP as a file. Dot-sourced by package-release.ps1; reads only.

# Windows libraries the programs may import. Anything else must ship in the package or be in $VisualCppDlls.
$WindowsDlls = @('advapi32.dll', 'bcrypt.dll', 'dbghelp.dll', 'dxgi.dll', 'gdi32.dll', 'imm32.dll', 'kernel32.dll', 'ole32.dll',
    'oleaut32.dll', 'setupapi.dll', 'shell32.dll', 'shlwapi.dll', 'user32.dll', 'version.dll', 'winhttp.dll', 'winmm.dll', 'ws2_32.dll')
# The Visual C++ Redistributable, which README.txt asks players to install.
$VisualCppDlls = @('vcruntime140.dll', 'vcruntime140_1.dll', 'msvcp140.dll', 'msvcp140_atomic_wait.dll')
# trg-updater.exe runs alone from a temporary folder: it may load nothing but Windows itself.
$HelperSystemDlls = @('kernel32.dll', 'shell32.dll', 'user32.dll', 'advapi32.dll', 'ntdll.dll', 'shlwapi.dll', 'ole32.dll', 'bcrypt.dll')

# $null for a file that is not a 64-bit PE image.
function Read-PeImage([byte[]]$Bytes) {
    if ($Bytes.Length -lt 0x40 -or $Bytes[0] -ne 0x4D -or $Bytes[1] -ne 0x5A) { return $null }
    $pe = [BitConverter]::ToInt32($Bytes, 0x3C)
    if ($pe -lt 0 -or $pe + 264 -gt $Bytes.Length -or [BitConverter]::ToUInt32($Bytes, $pe) -ne 0x00004550) { return $null }
    $coff = $pe + 4
    $optional = $coff + 20
    if ([BitConverter]::ToUInt16($Bytes, $optional) -ne 0x20B) { return $null }
    $readName = {
        param([long]$At)
        if ($At -lt 0 -or $At -ge $Bytes.Length) { return '' }
        $end = [Array]::IndexOf($Bytes, [byte]0, [int]$At)
        if ($end -lt 0) { return '' }
        return [Text.Encoding]::ASCII.GetString($Bytes, [int]$At, $end - [int]$At)
    }
    $table = $optional + [BitConverter]::ToUInt16($Bytes, $coff + 16)
    $sections = @(for ($i = 0; $i -lt [BitConverter]::ToUInt16($Bytes, $coff + 2); $i++) {
        $at = $table + 40 * $i
        [pscustomobject]@{ Name = [Text.Encoding]::ASCII.GetString($Bytes, $at, 8).TrimEnd([char]0)
            VirtualSize = [long][BitConverter]::ToUInt32($Bytes, $at + 8); VirtualAddress = [long][BitConverter]::ToUInt32($Bytes, $at + 12)
            RawSize = [long][BitConverter]::ToUInt32($Bytes, $at + 16); RawPointer = [long][BitConverter]::ToUInt32($Bytes, $at + 20)
            Flags = [long][BitConverter]::ToUInt32($Bytes, $at + 36) }
    })
    $offsetOf = {
        param([long]$Rva)
        foreach ($section in $sections) {
            if ($Rva -ge $section.VirtualAddress -and $Rva -lt $section.VirtualAddress + [Math]::Max($section.RawSize, $section.VirtualSize)) {
                return $section.RawPointer + ($Rva - $section.VirtualAddress)
            }
        }
        return -1
    }
    $directory = { param([int]$Index, [int]$Field) [long][BitConverter]::ToUInt32($Bytes, $optional + 112 + 8 * $Index + $Field) }

    $imports = New-Object System.Collections.Generic.List[string]
    # The import and the delay-load tables: directory index, entry size, offset of the DLL name.
    foreach ($kind in @(@(1, 20, 12), @(13, 32, 4))) {
        $rva = & $directory $kind[0] 0
        if (-not $rva) { continue }
        for ($at = & $offsetOf $rva; $at -ge 0 -and $at + $kind[1] -le $Bytes.Length; $at += $kind[1]) {
            $nameRva = [long][BitConverter]::ToUInt32($Bytes, $at + $kind[2])
            if (-not $nameRva) { break }
            $imports.Add((& $readName (& $offsetOf $nameRva)).ToLowerInvariant())
        }
    }

    $pdb = ''
    $debug = & $directory 6 0
    if ($debug) {
        $at = & $offsetOf $debug
        for ($i = 0; $at -ge 0 -and $i -lt [Math]::Floor((& $directory 6 4) / 28); $i++) {
            if ([BitConverter]::ToUInt32($Bytes, $at + 28 * $i + 12) -eq 2) { $pdb = & $readName ([BitConverter]::ToUInt32($Bytes, $at + 28 * $i + 24) + 24) }
        }
    }

    $end = [long]0
    foreach ($section in $sections) { $end = [Math]::Max($end, $section.RawPointer + $section.RawSize) }
    $symbols = [long][BitConverter]::ToUInt32($Bytes, $coff + 8)
    if ($symbols) {
        $strings = $symbols + 18 * [long][BitConverter]::ToUInt32($Bytes, $coff + 12)
        if ($strings + 4 -le $Bytes.Length) { $end = [Math]::Max($end, $strings + [BitConverter]::ToUInt32($Bytes, $strings)) }
    }
    $signature = & $directory 4 0
    if ($signature) { $end = [Math]::Max($end, $signature + (& $directory 4 4)) }

    # llvm-objcopy pads the file with zeros to the file alignment.
    $trailing = $Bytes.Length - $end
    if ($trailing -gt 0 -and $trailing -lt [BitConverter]::ToUInt32($Bytes, $optional + 36)) {
        $padding = $true
        for ($i = $end; $i -lt $Bytes.Length; $i++) { if ($Bytes[$i]) { $padding = $false; break } }
        if ($padding) { $trailing = 0 }
    }

    return [pscustomobject]@{ Machine = [BitConverter]::ToUInt16($Bytes, $coff); Subsystem = [BitConverter]::ToUInt16($Bytes, $optional + 68)
        DllCharacteristics = [BitConverter]::ToUInt16($Bytes, $optional + 70); Sections = $sections; Imports = $imports; Pdb = $pdb
        Trailing = $trailing }
}

# $RuntimeHashes maps a DLL name to the SHA-256 the runtime stamp records; empty skips that check.
function Get-ReleaseBinaryProblems([string]$Dir, [string]$Version, [hashtable]$RuntimeHashes = @{}) {
    $binaries = @(Get-ChildItem -LiteralPath $Dir -File -Force | Where-Object { $_.Extension -in '.exe', '.dll' })
    $shipped = @($binaries | ForEach-Object { $_.Name.ToLowerInvariant() })
    foreach ($file in $binaries) {
        $name = $file.Name
        $bytes = [IO.File]::ReadAllBytes($file.FullName)
        $image = Read-PeImage $bytes
        if (-not $image -or $image.Machine -ne 0x8664) { "$name is not a 64-bit Windows binary"; continue }
        foreach ($flag in @(@(0x40, 'ASLR'), @(0x100, 'NX (DEP)'), @(0x20, 'high-entropy ASLR'))) {
            if (-not ($image.DllCharacteristics -band $flag[0])) { "$name lacks $($flag[1])" }
        }
        foreach ($section in $image.Sections) {
            if (($section.Flags -band 0x20000000) -and ($section.Flags -band 0x80000000L)) { "$name has a writable and executable section: $($section.Name)" }
        }
        if ($image.Pdb) { "$name names a PDB: $($image.Pdb)" }
        if ($image.Trailing -ne 0) { "$name has $($image.Trailing) bytes after its last section" }
        foreach ($import in $image.Imports) {
            if ($import -match '^api-ms-win-') { continue }
            if ($name -eq 'trg-updater.exe') {
                if ($HelperSystemDlls -notcontains $import) { "$name imports $import, which is not part of Windows" }
            } elseif ($shipped -notcontains $import -and $WindowsDlls -notcontains $import -and $VisualCppDlls -notcontains $import) {
                "$name imports $import, which is neither packaged nor a declared dependency"
            }
        }
        if ($file.Extension -eq '.exe' -and $image.Subsystem -ne 2) { "$name is not a Windows-subsystem program" }
        if ($name -eq 'crackdown.exe') {
            if ([Text.Encoding]::ASCII.GetString($bytes) -notmatch 'requestedExecutionLevel level="asInvoker"') { "$name does not ask to run as the current user" }
            if ($Version -and $file.VersionInfo.ProductVersion -ne $Version) { "$name is version $($file.VersionInfo.ProductVersion), the package is $Version" }
        }
        if ($RuntimeHashes.ContainsKey($name) -and (Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash -ne $RuntimeHashes[$name]) {
            "$name is not the patched runtime recorded in tools\rexglue"
        }
    }
}

# The version in the name of a release ZIP or folder, or ''.
function Get-ReleaseNameVersion([string]$Leaf) {
    if ($Leaf -match '^Crackdown-v(\d+\.\d+\.\d+)-windows-x64(\.zip)?$') { return $Matches[1] }
    return ''
}

# The ZIP holds its entries one after the other and nothing else, and both headers of an entry agree.
function Get-ZipLayoutProblems([string]$Zip) {
    $bytes = [IO.File]::ReadAllBytes($Zip)
    $end = $bytes.Length - 22
    if ($end -lt 0 -or [BitConverter]::ToUInt32($bytes, $end) -ne 0x06054B50) { return 'the ZIP has a comment, data after its end, or is not a ZIP' }
    $count = [BitConverter]::ToUInt16($bytes, $end + 10)
    $at = [long][BitConverter]::ToUInt32($bytes, $end + 16)
    $directory = $at
    if ($at + [BitConverter]::ToUInt32($bytes, $end + 12) -ne $end) { return 'the ZIP has data between its directory and its end' }
    $entries = @(for ($i = 0; $i -lt $count; $i++) {
        if ($at + 46 -gt $end -or [BitConverter]::ToUInt32($bytes, $at) -ne 0x02014B50) { return 'the ZIP directory is damaged' }
        $nameLength = [BitConverter]::ToUInt16($bytes, $at + 28)
        [pscustomobject]@{ Name = [Text.Encoding]::UTF8.GetString($bytes, $at + 46, $nameLength); Central = $at
            Size = [long][BitConverter]::ToUInt32($bytes, $at + 20); Offset = [long][BitConverter]::ToUInt32($bytes, $at + 42) }
        $at += 46 + $nameLength + [BitConverter]::ToUInt16($bytes, $at + 30) + [BitConverter]::ToUInt16($bytes, $at + 32)
    })
    if ($at -ne $end) { return 'the ZIP directory holds more than its entries' }
    $next = [long]0
    foreach ($entry in $entries | Sort-Object Offset) {
        $at = $entry.Offset
        if ($at -ne $next) { return "the ZIP has unlisted data before $($entry.Name)" }
        if ($at + 30 -gt $directory -or [BitConverter]::ToUInt32($bytes, $at) -ne 0x04034B50) { return "the ZIP entry $($entry.Name) has no header" }
        $nameLength = [BitConverter]::ToUInt16($bytes, $at + 26)
        # Version, flags, method, time, CRC and sizes are the same 24 bytes in both headers.
        $same = [BitConverter]::ToString($bytes, $at + 4, 24) -eq [BitConverter]::ToString($bytes, $entry.Central + 6, 24)
        if (-not $same -or [Text.Encoding]::UTF8.GetString($bytes, $at + 30, $nameLength) -cne $entry.Name) { return "the ZIP headers of $($entry.Name) disagree" }
        $next = $at + 30 + $nameLength + [BitConverter]::ToUInt16($bytes, $at + 28) + $entry.Size
    }
    if ($next -ne $directory) { return 'the ZIP has unlisted data before its directory' }
}

# The name of the ZIP, the .sha256 beside it, its layout and its entry names.
function Get-ReleaseArchiveProblems([string]$Zip) {
    $leaf = Split-Path $Zip -Leaf
    if (-not (Get-ReleaseNameVersion $leaf)) { return "unexpected ZIP name: $leaf" }
    $wrapper = $leaf -replace '\.zip$', ''
    $checksum = $Zip -replace '\.zip$', '.sha256'
    if (-not (Test-Path -LiteralPath $checksum -PathType Leaf)) {
        "missing: $wrapper.sha256"
    } elseif ([IO.File]::ReadAllText($checksum) -cnotmatch '^([0-9a-f]{64})  (\S+)\r?\n?$') {
        "$wrapper.sha256 is not '<sha256>  <file name>'"
    } else {
        $listed = $Matches[1]
        if ($Matches[2] -cne $leaf) { "$wrapper.sha256 names $($Matches[2])" }
        if ((Get-FileHash -LiteralPath $Zip -Algorithm SHA256).Hash.ToLowerInvariant() -ne $listed) { "$wrapper.sha256 does not match the ZIP" }
    }
    Get-ZipLayoutProblems $Zip
    Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
    $archive = [IO.Compression.ZipFile]::OpenRead($Zip)
    try { $entries = @($archive.Entries | ForEach-Object { $_.FullName }) } finally { $archive.Dispose() }
    $seen = New-Object 'System.Collections.Generic.HashSet[string]' ([StringComparer]::OrdinalIgnoreCase)
    foreach ($entry in $entries) {
        if (-not $seen.Add($entry)) { "duplicate ZIP entry: $entry" }
        if ($entry -match '^[\\/]|\.\.|:|\\|/$') { "unsafe ZIP entry: $entry" }
        elseif (-not $entry.StartsWith("$wrapper/", [StringComparison]::Ordinal)) { "ZIP entry outside ${wrapper}/: $entry" }
    }
}

function Get-FolderDifferences([string]$Expected, [string]$Actual, [string]$Label) {
    $hashes = foreach ($folder in $Expected, $Actual) {
        $map = @{}
        $base = (Resolve-Path -LiteralPath $folder).Path.TrimEnd('\')
        foreach ($file in Get-ChildItem -LiteralPath $base -Recurse -File -Force) {
            $map[$file.FullName.Substring($base.Length + 1)] = (Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash
        }
        $map
    }
    foreach ($name in @($hashes[0].Keys) + @($hashes[1].Keys) | Sort-Object -Unique) {
        if ($hashes[0][$name] -ne $hashes[1][$name]) { "$name differs from $Label" }
    }
}

# Where a file of the Windows package comes from, and the SHA-256 it must have ('' when there is nothing to compare with).
# $Runtime holds Description and Hashes (DLL name -> SHA-256 of the runtime stamp).
function Get-ReleaseFileSource([string]$Relative, [string]$Root, [string]$Version, $Runtime) {
    $source = ''
    if ($Runtime.Hashes.ContainsKey($Relative)) {
        $origin = if ($Relative -eq 'SDL3.dll') { "SDL3, $($Runtime.Description)" } else { $Runtime.Description }
        return [pscustomobject]@{ Origin = $origin; Expected = [string]$Runtime.Hashes[$Relative] }
    }
    switch -Regex ($Relative) {
        '^crackdown\.exe$' { $source = 'build-release\crackdown.exe' }
        '^trg-updater\.exe$' { $source = 'build-release\trg-updater-clang64\trg-updater.exe' }
        '^crackdown\.toml$' { $source = 'config\crackdown.toml' }
        '^LICENSE$' { $source = 'LICENSE' }
        '^README\.txt$' { $source = 'packaging\README.txt' }
        '^(licenses|glyphs|fonts)/[^/]+$' { $source = 'packaging\' + $Relative.Replace('/', '\') }
        '^assets/launcher/[^/]+$' { $source = $Relative.Replace('/', '\') }
    }
    if (-not $source) { return $null }
    $path = Join-Path $Root $source
    $expected = ''
    if (Test-Path -LiteralPath $path -PathType Leaf) {
        if ($Relative -eq 'README.txt') {
            $text = [IO.File]::ReadAllText($path).Replace('@VERSION@', $Version) -replace "\r?\n", "`r`n"
            $expected = Get-TextSha256 $text
        } else { $expected = (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash }
    }
    return [pscustomobject]@{ Origin = $source; Expected = $expected }
}

# One record for each file of an extracted package. Manifest: match, differs, unlisted, or 'no source' when the build output is gone.
function Get-ReleaseFileRecords([string]$Dir, [string]$Root, [string]$Version, $Runtime) {
    $base = (Resolve-Path -LiteralPath $Dir).Path.TrimEnd('\')
    foreach ($file in Get-ChildItem -LiteralPath $base -Recurse -File -Force | Sort-Object FullName) {
        $relative = $file.FullName.Substring($base.Length + 1).Replace('\', '/')
        $hash = (Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash
        $source = Get-ReleaseFileSource $relative $Root $Version $Runtime
        $manifest = if (-not $source) { 'unlisted' } elseif (-not $source.Expected) { 'no source' } elseif ($source.Expected -eq $hash) { 'match' } else { 'differs' }
        $isBinary = $file.Extension -in '.exe', '.dll'
        [pscustomobject]@{ File = $relative; Sha256 = $hash.ToLowerInvariant(); IsBinary = $isBinary; Manifest = $manifest
            Origin = $(if ($source) { $source.Origin } else { 'unknown' })
            Version = $(if ($isBinary) { ([string]$file.VersionInfo.ProductVersion).Replace(', ', '.') } else { '' })
            Signature = $(if ($isBinary) { [string](Get-AuthenticodeSignature -LiteralPath $file.FullName).Status } else { '' }) }
    }
}

function Get-ReleaseRecordProblems($Records, $Runtime) {
    foreach ($record in $Records) {
        switch ($record.Manifest) {
            'unlisted' { "$($record.File) is not part of the release" }
            'differs' { "$($record.File) is not the file of its source, $($record.Origin)" }
            'no source' { "$($record.File) cannot be compared: $($record.Origin) is missing" }
        }
    }
    foreach ($name in @('crackdown.exe', 'trg-updater.exe') + @($Runtime.Hashes.Keys | Sort-Object)) {
        if (@($Records | ForEach-Object { $_.File }) -notcontains $name) { "$name is missing from the ZIP" }
    }
}

# The last analysis in a VirusTotal API v3 file report. Throws unless it is the report of $Sha256 and holds verdicts.
function ConvertFrom-VirusTotalReport([string]$Json, [string]$Sha256) {
    $data = ($Json | ConvertFrom-Json).data
    if ([string]$data.id -ne $Sha256 -or [string]$data.attributes.sha256 -ne $Sha256) { throw 'the report is of another file' }
    $stats = $data.attributes.last_analysis_stats
    # Engines that timed out, failed or do not support the file type gave no verdict and are not counted.
    $flagged = [int]$stats.malicious + [int]$stats.suspicious
    $engines = $flagged + [int]$stats.undetected + [int]$stats.harmless
    if ($engines -lt 1 -or -not $data.attributes.last_analysis_date) { throw 'the report has no finished analysis' }
    $names = @($data.attributes.last_analysis_results.PSObject.Properties | Where-Object { $_.Value.category -in 'malicious', 'suspicious' } |
        Sort-Object Name | ForEach-Object { "$($_.Name): $($_.Value.result)" })
    if ($names.Count -ne $flagged) { throw 'the report disagrees with its own count' }
    return [pscustomobject]@{ Detections = $flagged; Engines = $engines; Names = $names -join '; '
        Analyzed = ([DateTime]'1970-01-01').AddSeconds([long]$data.attributes.last_analysis_date).ToString('yyyy-MM-dd') }
}

# Reads one existing report; it never uploads. The key goes only into the request header.
function Invoke-VirusTotalRequest([string]$Sha256, [string]$ApiKey) {
    [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12
    try {
        $response = Invoke-WebRequest -Uri "https://www.virustotal.com/api/v3/files/$Sha256" -Headers @{ 'x-apikey' = $ApiKey } -UseBasicParsing -MaximumRedirection 0 -TimeoutSec 60
        return [pscustomobject]@{ Status = [int]$response.StatusCode; Content = [string]$response.Content }
    } catch {
        $answer = if ($_.Exception.PSObject.Properties['Response']) { $_.Exception.Response } else { $null }
        return [pscustomobject]@{ Status = $(if ($answer) { [int]$answer.StatusCode } else { 0 }); Content = '' }
    }
}

# Fills the scans that have no complete result, or that have a detection, from existing reports. Returns what went wrong.
# The public API allows 4 requests a minute, hence the delay.
function Update-VirusTotalScans($Scans, [string]$ApiKey, [scriptblock]$Request = ${function:Invoke-VirusTotalRequest}, [int]$DelaySeconds = 16) {
    $first = $true
    foreach ($scan in $Scans) {
        if ($scan.analyzed -and [string]$scan.detections -eq '0' -and (Test-ScanComplete $scan)) { continue }
        if (-not $first) { Start-Sleep -Seconds $DelaySeconds }
        $first = $false
        $answer = & $Request $scan.sha256 $ApiKey
        if ($answer.Status -eq 404) { Write-Host "  $($scan.file): VirusTotal has no report"; continue }
        if ($answer.Status -in 401, 403) { return 'VirusTotal refused the API key' }
        if ($answer.Status -eq 429) { return 'the VirusTotal API limit is reached; run the lookup again later' }
        if ($answer.Status -ne 200) { return "VirusTotal did not answer (status $($answer.Status))" }
        try { $report = ConvertFrom-VirusTotalReport $answer.Content $scan.sha256 }
        catch { "$($scan.file): $($_.Exception.Message)"; continue }
        # A conclusion settles the detections it was written for, not new ones.
        if ([string]$scan.names -ne $report.Names) { $scan.conclusion = '' }
        $scan.virustotal = "https://www.virustotal.com/gui/file/$($scan.sha256)"
        $scan.detections = $report.Detections
        $scan.engines = $report.Engines
        $scan.names = $report.Names
        $scan.analyzed = $report.Analyzed
    }
}

function Test-ScanComplete($Scan) {
    $url = 'https://www.virustotal.com/gui/file/' + $Scan.sha256
    if ([string]$Scan.virustotal -cnotmatch ('^' + [regex]::Escape($url) + '(\?nocache=1)?$')) { return $false }
    if ([string]$Scan.detections -notmatch '^\d+$' -or [string]$Scan.engines -notmatch '^\d+$') { return $false }
    return [int]$Scan.engines -ge 1 -and [int]$Scan.detections -le [int]$Scan.engines
}

# '' when a scan clears its file for publication.
function Get-ScanProblem($Scan) {
    if (-not (Test-ScanComplete $Scan)) {
        if ([string]$Scan.detections -match '^\d+$') { return 'the recorded result is incomplete' }
        return 'no VirusTotal result is recorded'
    }
    if ([int]$Scan.detections -and -not ([string]$Scan.conclusion).Trim()) { return "unresolved detection: $($Scan.names)" }
    return ''
}

function Get-ScanResultText($Scan) {
    if (Test-ScanComplete $Scan) { $text = "$($Scan.detections)/$($Scan.engines)" }
    elseif ([string]$Scan.detections -match '^\d+$') { $text = "$($Scan.detections) detections, number of engines not recorded" }
    else { return 'no result recorded' }
    if ($Scan.names) { $text += " ($($Scan.names))" }
    if (([string]$Scan.conclusion).Trim()) { $text += ". Conclusion: $($Scan.conclusion)" }
    return $text.Replace('|', '/')
}

# The audit report: the two published files first, then every file of the ZIP.
function Format-ReleaseReport([string]$Version, $Scans, $Records, [string[]]$Problems) {
    $row = {
        param($File, $Sha256, $FileVersion, $Origin, $Signature, $Manifest, $Scan)
        $link = if ($Scan) { "[$(Get-ScanResultText $Scan)](https://www.virustotal.com/gui/file/$Sha256)" } else { 'not a program' }
        $date = if (-not $Scan) { '' } elseif ($Scan.analyzed) { $Scan.analyzed } else { 'not recorded' }
        "| ``$File`` | ``$Sha256`` | $FileVersion | $Origin | $Signature | $Manifest | $link | $date |"
    }
    $byName = @{}
    foreach ($scan in $Scans) { $byName[$scan.file] = $scan }
    "# Crackdown Recompiled v$Version release audit"
    ''
    "Written by tools\stamp-release-hashes.ps1 on $((Get-Date).ToString('yyyy-MM-dd')). A missing VirusTotal result is not a clean result, and a clean result is not a guarantee of safety."
    ''
    '| File | SHA-256 | Version | Origin | Signature | Manifest | VirusTotal | Analyzed |'
    '| --- | --- | --- | --- | --- | --- | --- | --- |'
    foreach ($name in @($Scans | Where-Object { $_.file -match '\.(zip|AppImage)$' } | ForEach-Object { $_.file })) {
        & $row $name $byName[$name].sha256 $Version 'release package' '' '.sha256 match' $byName[$name]
    }
    foreach ($record in $Records) { & $row $record.File $record.Sha256 $record.Version $record.Origin $record.Signature $record.Manifest $(if ($record.IsBinary) { $byName[$record.File] }) }
    $earlier = @(foreach ($scan in $Scans) { foreach ($item in @($scan.history)) { if ($item) { "- $($scan.file): $($item.detections)/$($item.engines)$(if ($item.names) { " ($($item.names))" }) for the same SHA-256, replaced by $(Get-ScanResultText $scan)" } } })
    if ($earlier.Count) { ''; '## Earlier results'; ''; $earlier }
    ''
    '## Pending'
    ''
    if ($Problems.Count) { foreach ($problem in $Problems) { "- $problem" } } else { 'Nothing.' }
}

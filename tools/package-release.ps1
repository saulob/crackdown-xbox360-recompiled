<#
.SYNOPSIS
  Builds the Release configuration and packages the Windows release ZIP into dist\.
  Local only: nothing is published, tagged or uploaded.

.DESCRIPTION
  The terminal shows one progress area and a report; the whole output is under out\logs\validation\run_NNN with one ZIP to
  share, also after a failure. -Verbose and CI=1 print every line instead.
  Builds into build-release\ (the normal build\ folder is not touched), stages the files the program needs, refuses
  to continue if the staging folder holds game or user files, then writes dist\Crackdown-v<version>-windows-x64.zip
  and its .sha256 file. The version is the project VERSION in CMakeLists.txt. The build rebuilds the patched ReXGlue
  runtime and GPU plugin first when they do not match patches\rexglue-sdk; the packaging stops unless they do.
  The update helper, trg-updater.exe, is built with MSYS2 CLANG64 by build-updater.ps1; its debug information,
  trg-updater.debug, goes to dist\Crackdown-v<version>-windows-x64-symbols\, which is not packaged.
  The ZIP holds one top-level folder named after it; it is extracted again and checked.

.EXAMPLE
  .\tools\package-release.ps1              # incremental Release build, then package
  .\tools\package-release.ps1 -Clean       # clean Release build first
  .\tools\package-release.ps1 -SkipBuild   # package the existing build-release\ output
  .\tools\package-release.ps1 -VerifyOnly dist\Crackdown-v1.0.0-windows-x64.zip   # check a staged folder, or a ZIP and its .sha256
#>
[CmdletBinding()]
param(
    [switch]$Clean,
    [switch]$SkipBuild,
    [string]$VerifyOnly,  # only check a staged folder or a release ZIP for game or user files, then exit
    [switch]$SkipBinaryChecks  # with -VerifyOnly: the programs and DLLs are placeholders (tests)
)
$ErrorActionPreference = 'Stop'

$showVerbose = [bool]($PSBoundParameters.ContainsKey('Verbose') -and $PSBoundParameters['Verbose'])
$VerbosePreference = 'SilentlyContinue'
if (-not ($env:CRACKDOWN_VALIDATION_CHILD -or $VerifyOnly)) {
    . (Join-Path $PSScriptRoot '_validation.ps1')
    exit (Invoke-CompactScript $PSCommandPath $PSBoundParameters 'Windows package' 'Windows release package' 'WINDOWS' 'windows-package.log' ($showVerbose -or [bool]$env:CI) (Get-BlockedValidationJudge))
}

$Root = Split-Path $PSScriptRoot -Parent
$ReleaseBuild = Join-Path $Root 'build-release'
$UpdaterBuild = Join-Path $ReleaseBuild 'trg-updater-clang64'
$Packaging = Join-Path $Root 'packaging'
. (Join-Path $PSScriptRoot 'build-common.ps1')
. (Join-Path $PSScriptRoot 'rexruntime-patch.ps1')
. (Join-Path $PSScriptRoot 'release-audit.ps1')

$Utf8NoBom = New-Object System.Text.UTF8Encoding $false
# The Release runtime of the active ReXGlue stack: every library crackdown.exe loads, next to it.
$RuntimeFiles = @(Get-RexglueStagedNames 'Release' (Get-RexglueLayout $Root 'Release'))
$RequiredRootFiles = @('crackdown.exe', 'trg-updater.exe') + $RuntimeFiles + @('crackdown.toml', 'README.txt', 'LICENSE')
$LicenseFiles = @('ReXGlue-LICENSE.txt', 'THIRD-PARTY-LICENSES.txt')
$GlyphFiles = @('button_glyphs.dds', 'button_glyphs.toml')
$FontFiles = @('LiberationSans-Regular.ttf', 'LICENSE-LiberationSans.txt', 'NotoSansCJKjp-Regular-Subset.otf', 'LICENSE-NotoSansCJK.txt')
$AssetFiles = @('assets\launcher\header-art.png', 'assets\launcher\sponsor-heart.png')
# Names that mean game data, saves, settings, caches or logs, and the retired second executable (both guests are in crackdown.exe).
$ForbiddenNames = @('crackdown_tu6.exe', 'save-versions', 'default.xex', 'Default.xexp', 'GameStrings_DLC.str', 'game', 'game-install-temp', 'game-install-backup',
    'user_data', 'title_update', 'dlc-install-temp', 'cache', 'logs', 'settings.toml', '4D5307DC', '$SystemUpdate', 'vulkan-1.dll',
    'test-history', 'timings.json', '.env')
$ForbiddenPatterns = @('*.xex', '*.xexp', '*.str', '*.header', '*.iso', '*.dvd', '*.dff', '*.xwb', '*.xzp', '*.bik', '*.tpk', '*.spk', '*.log', '*.dmp',
    '*.pdb', '*.debug', '*.dSYM', '*.xsh', '*.xpso', '*.vkcache', '*.dxilcache', '*.foz', '*.bak', '*.tmp', '*.sav', '*.invalid',
    'settings.toml.*', 'trg-update-*', '.switch-*', 'VkLayer_*', 'renderdoc*', 'bug_reports*', '*receipt*', '*private_receipt*',
    '*debug_saulo*', '*pipeline_cache*', '*shader_cache*', '.env.*', '*.profraw', '*.profdata')
# First bytes of an Xbox 360 package or executable.
$ForbiddenMagic = @('LIVE', 'PIRS', 'CON ', 'XEX2')
# Shapes of values that must never ship; matched, never printed. Each is looked for by its literal start first, which is much faster.
$SecretPatterns = [ordered]@{ 'ADMIN_TOKEN' = ''; 'CLOUDFLARE_API_TOKEN' = ''; 'CF_API_TOKEN' = ''
    'ghp_' = '[A-Za-z0-9]{30,}'; 'gho_' = '[A-Za-z0-9]{30,}'; 'ghu_' = '[A-Za-z0-9]{30,}'; 'ghs_' = '[A-Za-z0-9]{30,}'; 'ghr_' = '[A-Za-z0-9]{30,}'
    'github_pat_' = '[A-Za-z0-9_]{30,}'; '-----BEGIN ' = '[A-Z ]*PRIVATE KEY-----'; 'AKIA' = '[0-9A-Z]{16}'
    'xoxb-' = '[A-Za-z0-9-]{10,}'; 'xoxp-' = '[A-Za-z0-9-]{10,}' }
# Any build machine path; matched with the NUL bytes removed, so UTF-16 text is found too.
$BuildPathPatterns = [ordered]@{ ':\Users\' = '\b[A-Za-z]:\\Users\\[^\\/\x00-\x1f"<>|*?]+'; ':/Users/' = '\b[A-Za-z]:/Users/[^\\/\x00-\x1f"<>|*?]+'
    'VisualStudio\repos\' = ''; 'VisualStudio/repos/' = ''; ':\msys64' = '\b[A-Za-z]:\\msys64'; ':/msys64' = '\b[A-Za-z]:/msys64' }

function Test-BuildPath([string]$Text) {
    foreach ($literal in $BuildPathPatterns.Keys) {
        if ($Text.IndexOf($literal, [StringComparison]::OrdinalIgnoreCase) -ge 0 -and $Text -match $BuildPathPatterns[$literal]) { return $true }
    }
    return $false
}

function Test-SecretShape([string]$Text) {
    foreach ($literal in $SecretPatterns.Keys) {
        if ($Text.IndexOf($literal, [StringComparison]::Ordinal) -ge 0 -and $Text -cmatch ([regex]::Escape($literal) + $SecretPatterns[$literal])) { return $true }
    }
    return $false
}

# The folders of this checkout and this user, and the Linux work folder, as ASCII or UTF-16LE, in either slash style.
$Latin1 = [Text.Encoding]::GetEncoding(28591)
$RootParent = (Split-Path $Root -Parent).TrimEnd('\') + '\'
$WslRootParent = if ($RootParent -match '^([A-Za-z]):\\(.*)$') { '/mnt/' + $Matches[1].ToLowerInvariant() + '/' + $Matches[2].Replace('\', '/') } else { '' }
$DebugMarkers = @('DEBUG_SAULO', $Latin1.GetString([Text.Encoding]::Unicode.GetBytes('DEBUG_SAULO')))
$KnownLeakPaths = @(
    $Root,
    $env:USERPROFILE,
    $RootParent,
    $WslRootParent,
    [IO.Path]::GetTempPath(),
    '/crackdown-linux-build/'
)
$LocalPaths = @(foreach ($path in ($KnownLeakPaths | Where-Object { $_ } | Select-Object -Unique)) {
    foreach ($style in @($path, $path.Replace('\', '/')) | Select-Object -Unique) {
        $style
        $Latin1.GetString([Text.Encoding]::Unicode.GetBytes($style))
    }
})

function Test-ReleaseFolder([string]$Dir, [string]$PackageVersion = '') {
    $problems = New-Object System.Collections.Generic.List[string]
    if (-not (Test-Path -LiteralPath $Dir -PathType Container)) { throw "Not a folder: $Dir" }
    $base = (Resolve-Path -LiteralPath $Dir).Path.TrimEnd('\')
    foreach ($item in Get-ChildItem -LiteralPath $base -Recurse -Force) {
        $relative = $item.FullName.Substring($base.Length + 1)
        if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) { $problems.Add("link or reparse point: $relative"); continue }
        if (-not $item.PSIsContainer) {
            $text = $Latin1.GetString([IO.File]::ReadAllBytes($item.FullName))
            foreach ($path in $LocalPaths) {
                if ($text.IndexOf($path, [StringComparison]::OrdinalIgnoreCase) -ge 0) { $problems.Add("local path in file: $relative"); break }
            }
            if (Test-BuildPath $text.Replace([string][char]0, '')) { $problems.Add("build machine path in file: $relative") }
            if (Test-SecretShape $text) { $problems.Add("secret or token in file: $relative") }
            if ($DebugMarkers | Where-Object { $text.IndexOf($_, [StringComparison]::Ordinal) -ge 0 }) { $problems.Add("DEBUG_SAULO marker in file: $relative") }
            if ($text.IndexOf('.debug_info', [StringComparison]::Ordinal) -ge 0) { $problems.Add("unintentional DWARF debug section in file: $relative") }
            if ($item.Length -ge 4 -and ($ForbiddenMagic -contains $text.Substring(0, 4))) { $problems.Add("Xbox 360 package or executable: $relative") }
        }
        if ($ForbiddenNames -contains $item.Name) { $problems.Add("forbidden name: $relative") }
        foreach ($pattern in $ForbiddenPatterns) {
            if ($item.Name -like $pattern) { $problems.Add("forbidden file type: $relative") }
        }
        $parts = $relative -split '\\'
        if ($parts.Count -eq 1) {
            if ($item.PSIsContainer) {
                if (@('licenses', 'glyphs', 'fonts', 'assets') -notcontains $item.Name) { $problems.Add("unexpected folder: $relative") }
            }
            elseif ($RequiredRootFiles -notcontains $item.Name) { $problems.Add("unexpected file: $relative") }
        } elseif ($parts[0] -eq 'assets') {
            if ($item.PSIsContainer) {
                if ($relative -ne 'assets\launcher') { $problems.Add("unexpected folder: $relative") }
            } elseif ($AssetFiles -notcontains $relative) {
                $problems.Add("unexpected item: $relative")
            }
        } elseif ($parts.Count -gt 2 -or $item.PSIsContainer -or
                  -not (($parts[0] -eq 'licenses' -and $LicenseFiles -contains $item.Name) -or
                        ($parts[0] -eq 'glyphs' -and $GlyphFiles -contains $item.Name) -or
                        ($parts[0] -eq 'fonts' -and $FontFiles -contains $item.Name))) {
            $problems.Add("unexpected item: $relative")
        }
    }
    foreach ($leaf in $RequiredRootFiles) {
        if (-not (Test-Path -LiteralPath (Join-Path $base $leaf) -PathType Leaf)) { $problems.Add("missing: $leaf") }
    }
    foreach ($leaf in $LicenseFiles) {
        if (-not (Test-Path -LiteralPath (Join-Path $base "licenses\$leaf") -PathType Leaf)) { $problems.Add("missing: licenses\$leaf") }
    }
    foreach ($leaf in $GlyphFiles) {
        if (-not (Test-Path -LiteralPath (Join-Path $base "glyphs\$leaf") -PathType Leaf)) { $problems.Add("missing: glyphs\$leaf") }
    }
    foreach ($leaf in $FontFiles) {
        if (-not (Test-Path -LiteralPath (Join-Path $base "fonts\$leaf") -PathType Leaf)) { $problems.Add("missing: fonts\$leaf") }
    }
    foreach ($asset in $AssetFiles) {
        if (-not (Test-Path -LiteralPath (Join-Path $base $asset) -PathType Leaf)) { $problems.Add("missing: $asset") }
    }
    if (-not $SkipBinaryChecks) {
        # The stamp describes the runtime of the current version only.
        $runtimeHashes = @{}
        if ($PackageVersion -eq $Version) {
            $stamp = Read-RexglueStamp (Get-RexglueLayout $Root 'Release').StampFile
            if (-not $stamp) { throw 'tools\rexglue has no runtime stamp to check the DLLs against' }
            foreach ($leaf in $RuntimeFiles) { $runtimeHashes[$leaf] = $stamp.Files["bin/$leaf"] }
        }
        foreach ($problem in Get-ReleaseBinaryProblems $base $PackageVersion $runtimeHashes) { $problems.Add($problem) }
    }
    return $problems
}

function Write-Problems($problems) {
    Write-Host ''
    Write-Host 'RELEASE CHECK FAILED' -ForegroundColor Red
    foreach ($problem in $problems) { Write-Host "  $problem" -ForegroundColor Red }
}

function Expand-ReleaseZip([string]$Zip) {
    Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
    $target = Join-Path ([IO.Path]::GetTempPath()) ('crackdown_release_zip_' + [Guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory $target | Out-Null
    $archive = [IO.Compression.ZipFile]::OpenRead($Zip)
    try {
        foreach ($entry in $archive.Entries) {
            if ($entry.FullName -match '^[\\/]|\.\.|:|\\') { throw "The ZIP holds an unsafe entry name: $($entry.FullName)" }
            if (-not $entry.Name) { throw "The ZIP holds a folder entry: $($entry.FullName)" }
            $path = Join-Path $target $entry.FullName
            New-Item -ItemType Directory -Force (Split-Path $path) | Out-Null
            [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $path)
        }
    } finally { $archive.Dispose() }
    return $target
}

$cmake = Get-Content (Join-Path $Root 'CMakeLists.txt') -Raw
if ($cmake -notmatch '(?m)^\s*project\(\s*crackdown\s+VERSION\s+(\d+\.\d+\.\d+)') { throw 'Project VERSION not found in CMakeLists.txt' }
$Version = $Matches[1]

if ($VerifyOnly) {
    $path = (Resolve-Path -LiteralPath $VerifyOnly).Path
    $packageVersion = Get-ReleaseNameVersion (Split-Path $path -Leaf)
    if (Test-Path -LiteralPath $path -PathType Leaf) {
        $problems = @(Get-ReleaseArchiveProblems $path)
        if (-not $problems.Count) {
            $folder = Expand-ReleaseZip $path
            try {
                $wrapper = $path -replace '\.zip$', ''
                $content = Join-Path $folder (Split-Path $wrapper -Leaf)
                $problems = @(Test-ReleaseFolder $content $packageVersion)
                if (Test-Path -LiteralPath $wrapper -PathType Container) { $problems += @(Get-FolderDifferences $wrapper $content 'the staging folder beside the ZIP') }
            } finally { Remove-Item -LiteralPath $folder -Recurse -Force -ErrorAction SilentlyContinue }
        }
    } else {
        $problems = @(Test-ReleaseFolder $path $packageVersion)
    }
    if ($problems.Count) { Write-Problems $problems; exit 1 }
    Write-Host "Release folder is clean: $VerifyOnly"
    return
}

$Name = "Crackdown-v$Version-windows-x64"
$Dist = Join-Path $Root 'dist'
$Stage = Join-Path $Dist $Name
$Symbols = Join-Path $Dist "$Name-symbols"
$Zip = Join-Path $Dist "$Name.zip"
$ShaFile = Join-Path $Dist "$Name.sha256"

Write-Host ''
Write-Host "Crackdown $Version - Windows release package (local only)"

if (-not $SkipBuild) {
    $build = @{ Config = 'Release'; BuildDir = $ReleaseBuild }
    if ($Clean) { $build.Clean = $true }
    # Part of this run: the build reports into it instead of starting a run of its own.
    $outerChild = $env:CRACKDOWN_VALIDATION_CHILD
    $env:CRACKDOWN_VALIDATION_CHILD = '1'
    try { & (Join-Path $PSScriptRoot 'build.ps1') @build }
    finally { if ($null -eq $outerChild) { Remove-Item Env:\CRACKDOWN_VALIDATION_CHILD } else { $env:CRACKDOWN_VALIDATION_CHILD = $outerChild } }
    if ($LASTEXITCODE) { throw "The Release build failed ($LASTEXITCODE)" }
    & (Join-Path $PSScriptRoot 'build-updater.ps1') -OutDir $UpdaterBuild
}

# The runtime libraries must be the project's patched builds of the current patches.
$layout = Get-RexglueLayout $Root 'Release'
$runtimeProblems = @(Get-RexglueInstallProblems $layout)
if ($runtimeProblems.Count) { Write-Problems $runtimeProblems; throw 'tools\rexglue does not hold the current patched Release runtime (build without -SkipBuild to update it)' }

# crackdown.exe carries the Title Update 6 guest only when generated\tu6 existed at build time.
if (-not (Test-Path -LiteralPath (Join-Path $Root 'generated\tu6\sources.cmake'))) {
    throw 'generated\tu6 is missing, so crackdown.exe would carry no Title Update 6 guest: run tools\codegen-tu6.ps1'
}
foreach ($leaf in @('crackdown.exe', 'crackdown.toml') + $RuntimeFiles) {
    if (-not (Test-Path (Join-Path $ReleaseBuild $leaf))) {
        throw "Release build output is missing $leaf (run without -SkipBuild)"
    }
}
if ($SkipBuild) {
    $exeTime = (Get-Item -LiteralPath (Join-Path $ReleaseBuild 'crackdown.exe')).LastWriteTimeUtc
    $exeInputs = @(foreach ($folder in 'src', 'cmake', 'generated') { Get-ChildItem -LiteralPath (Join-Path $Root $folder) -Recurse -File | Where-Object { $_.Extension -in '.h', '.cpp', '.inc', '.cmake' } }) +
        @(Get-Item -LiteralPath (Join-Path $Root 'CMakeLists.txt'))
    $newer = @($exeInputs | Where-Object { $_.LastWriteTimeUtc -gt $exeTime })
    if ($newer.Count) { throw "build-release\crackdown.exe is older than $($newer[0].FullName) (run without -SkipBuild)" }
}
$Updater = Join-Path $UpdaterBuild 'trg-updater.exe'
$UpdaterDebug = Join-Path $UpdaterBuild 'trg-updater.debug'
foreach ($file in $Updater, $UpdaterDebug) {
    if (-not (Test-Path -LiteralPath $file -PathType Leaf)) { throw "Missing $file (run without -SkipBuild)" }
}
$updaterTime = (Get-Item -LiteralPath $Updater).LastWriteTimeUtc
$updaterInputs = @(Get-ChildItem -LiteralPath (Join-Path $Root 'src\updater') -Recurse -File) + @(Get-Item -LiteralPath (Join-Path $PSScriptRoot 'build-updater.ps1'))
$newer = @($updaterInputs | Where-Object { $_.LastWriteTimeUtc -gt $updaterTime })
if ($newer.Count) { throw "$Updater is older than $($newer[0].FullName) (run without -SkipBuild)" }

New-Item -ItemType Directory -Force $Dist | Out-Null
foreach ($old in $Stage, $Symbols) { if (Test-Path -LiteralPath $old) { Remove-Item -LiteralPath $old -Recurse -Force } }
New-Item -ItemType Directory $Stage, (Join-Path $Stage 'licenses'), (Join-Path $Stage 'glyphs'), (Join-Path $Stage 'fonts'), $Symbols |
    Out-Null
Copy-Item -LiteralPath $UpdaterDebug $Symbols

foreach ($leaf in @('crackdown.exe', 'crackdown.toml') + $RuntimeFiles) {
    Copy-Item (Join-Path $ReleaseBuild $leaf) $Stage
}
Copy-Item -LiteralPath $Updater $Stage
foreach ($leaf in $GlyphFiles) {
    Copy-Item (Join-Path $ReleaseBuild "glyphs\$leaf") (Join-Path $Stage 'glyphs')
}
foreach ($leaf in $FontFiles) {
    Copy-Item -LiteralPath (Join-Path $Root "packaging\fonts\$leaf") (Join-Path $Stage 'fonts')
}
$AssetDir = Join-Path $Stage 'assets\launcher'
New-Item -ItemType Directory -Force $AssetDir | Out-Null
foreach ($asset in $AssetFiles) {
    Copy-Item -LiteralPath (Join-Path $Root $asset) $AssetDir
}
foreach ($leaf in $RuntimeFiles) {
    if ((Get-FileSha256 (Join-Path $Stage $leaf)) -ne (Get-FileSha256 (Join-Path $layout.SdkDir "bin\$leaf"))) {
        throw "$leaf is not the file installed in tools\rexglue"
    }
}
# The build folder keeps its own copies of these, which an older build may have left.
$buildCopies = [ordered]@{ 'crackdown.toml' = 'config\crackdown.toml' }
foreach ($leaf in $GlyphFiles) { $buildCopies["glyphs\$leaf"] = "packaging\glyphs\$leaf" }
foreach ($leaf in $buildCopies.Keys) {
    if ((Get-FileSha256 (Join-Path $Stage $leaf)) -ne (Get-FileSha256 (Join-Path $Root $buildCopies[$leaf]))) {
        throw "build-release\$leaf is not the current $($buildCopies[$leaf]) (run without -SkipBuild)"
    }
}
$RootLicense = Join-Path $Root 'LICENSE'
if (-not (Test-Path -LiteralPath $RootLicense -PathType Leaf)) { throw "Missing project license: $RootLicense" }
Copy-Item -LiteralPath $RootLicense $Stage
foreach ($leaf in $LicenseFiles) {
    $source = Join-Path $Packaging "licenses\$leaf"
    if (-not (Test-Path -LiteralPath $source -PathType Leaf)) { throw "Missing license file: $source" }
    Copy-Item -LiteralPath $source (Join-Path $Stage 'licenses')
}
$readme = (Get-Content (Join-Path $Packaging 'README.txt') -Raw).Replace('@VERSION@', $Version) -replace "\r?\n", "`r`n"
[IO.File]::WriteAllText((Join-Path $Stage 'README.txt'), $readme, $Utf8NoBom)

# The update helper runs alone from a temporary folder, so it must not need any runtime library from the installation.
$helperText = $Latin1.GetString([IO.File]::ReadAllBytes((Join-Path $Stage 'trg-updater.exe')))
$helper = @()
foreach ($dependency in @('vcruntime140.dll', 'vcruntime140_1.dll', 'msvcp140.dll', 'ucrtbase.dll', 'libc++.dll', 'crackdown.exe') + $RuntimeFiles) {
    if ($helperText.IndexOf($dependency, [StringComparison]::OrdinalIgnoreCase) -ge 0) { $helper += "trg-updater.exe refers to $dependency" }
}
if ($helper.Count) { Write-Problems $helper; throw 'trg-updater.exe is not self-contained' }
if ($helperText.IndexOf('.debug_', [StringComparison]::Ordinal) -ge 0 -or $helperText.IndexOf('trg-updater.debug', [StringComparison]::Ordinal) -lt 0) {
    throw 'trg-updater.exe is not the build-updater.ps1 build without debug information (run without -SkipBuild)'
}

$problems = @(Test-ReleaseFolder $Stage $Version)
if ($problems.Count) { Write-Problems $problems; throw 'The staging folder holds files that must not be released' }

Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$TempZip = "$Zip.$PID.tmp"
$TempSha = "$ShaFile.$PID.tmp"
if (Test-Path -LiteralPath $TempZip) { Remove-Item -LiteralPath $TempZip -Force }
if (Test-Path -LiteralPath $TempSha) { Remove-Item -LiteralPath $TempSha -Force }
$files = Get-ChildItem -LiteralPath $Stage -Recurse -File | Sort-Object { $_.FullName.Substring($Stage.Length + 1).Replace('\', '/') }
$entries = @($files | ForEach-Object { $_.FullName.Substring($Stage.Length + 1).Replace('\', '/') })
try {
    $stream = [IO.File]::Open($TempZip, [IO.FileMode]::CreateNew)
    try {
        $archive = New-Object IO.Compression.ZipArchive($stream, [IO.Compression.ZipArchiveMode]::Create)
        try {
            foreach ($file in $files) {
                $entry = "$Name/" + $file.FullName.Substring($Stage.Length + 1).Replace('\', '/')
                [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $file.FullName, $entry, [IO.Compression.CompressionLevel]::Optimal)
            }
        } finally { $archive.Dispose() }
    } finally { $stream.Dispose() }

    $extracted = Expand-ReleaseZip $TempZip
    try {
        $listed = @(Get-ChildItem -LiteralPath $extracted -Recurse -File | ForEach-Object { $_.FullName.Substring($extracted.Length + 1).Replace('\', '/') } | Sort-Object)
        if (Compare-Object @($entries | ForEach-Object { "$Name/$_" }) $listed) { throw "The ZIP does not hold exactly the staged files inside $Name/" }
        $content = Join-Path $extracted $Name
        foreach ($entry in $entries) {
            $relative = $entry.Replace('/', '\')
            if ((Get-FileSha256 (Join-Path $Stage $relative)) -ne (Get-FileSha256 (Join-Path $content $relative))) { throw "$entry in the ZIP differs from the staged file" }
        }
        $problems = @(Test-ReleaseFolder $content $Version) + @(Get-ZipLayoutProblems $TempZip)
        if ($problems.Count) { Write-Problems $problems; throw 'The ZIP holds files that must not be released' }
    } finally { Remove-Item -LiteralPath $extracted -Recurse -Force -ErrorAction SilentlyContinue }

    # Replace any previous verified release ZIP and SHA-256 together; roll back the ZIP if updating the SHA-256 fails.
    $hash = (Get-FileSha256 $TempZip).ToLowerInvariant()
    [IO.File]::WriteAllText($TempSha, "$hash  $Name.zip`n", $Utf8NoBom)
    $BackupZip = "$Zip.$PID.bak"
    if (Test-Path -LiteralPath $BackupZip) { Remove-Item -LiteralPath $BackupZip -Force }
    $hadExistingZip = Test-Path -LiteralPath $Zip
    $zipReplaced = $false
    try {
        if ($hadExistingZip) {
            [IO.File]::Replace($TempZip, $Zip, $BackupZip)
        } else {
            [IO.File]::Move($TempZip, $Zip)
        }
        $zipReplaced = $true
        if (Test-Path -LiteralPath $ShaFile) {
            [IO.File]::Replace($TempSha, $ShaFile, [NullString]::Value)
        } else {
            [IO.File]::Move($TempSha, $ShaFile)
        }
        if (Test-Path -LiteralPath $BackupZip) { Remove-Item -LiteralPath $BackupZip -Force -ErrorAction SilentlyContinue }
    } catch {
        if ($zipReplaced) {
            if ($hadExistingZip -and (Test-Path -LiteralPath $BackupZip)) {
                try { [IO.File]::Replace($BackupZip, $Zip, [NullString]::Value) } catch { $null = $_ }
            } elseif (-not $hadExistingZip -and (Test-Path -LiteralPath $Zip)) {
                Remove-Item -LiteralPath $Zip -Force -ErrorAction SilentlyContinue
            }
        }
        throw
    }
} finally {
    foreach ($tmp in $TempZip, $TempSha, "$Zip.$PID.bak") {
        if (Test-Path -LiteralPath $tmp) { Remove-Item -LiteralPath $tmp -Force -ErrorAction SilentlyContinue }
    }
}

Write-Host ''
Write-Host '===================================================='
Write-Host ' RELEASE PACKAGE READY (nothing was published)'
Write-Host '===================================================='
Write-Host "  ZIP:     $Zip ($([math]::Round((Get-Item $Zip).Length / 1MB, 1)) MB)"
Write-Host "  SHA-256: $hash"
Write-Host "  Hash file: $ShaFile"
if ($env:CRACKDOWN_VALIDATION_CHILD) {
    Write-Host "@@crackdown-note|Package: $Zip"
    Write-Host "@@crackdown-note|SHA-256: $hash ($ShaFile)"
}
Write-Host "  Symbols: $Symbols (not in the package)"
Write-Host "  Contents (inside $Name/):"
foreach ($entry in $entries) { Write-Host "    $entry" }
Write-Host ''

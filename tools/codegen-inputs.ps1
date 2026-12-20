# Guest code freshness. codegen.ps1 writes the stamp after a successful run; build.ps1 only compares.

$CodegenStampPath = 'generated\codegen-inputs.stamp'
$CrackdownXexPath = 'game\assets\Default.xex'
$CrackdownXexSha256 = '7AAA7A8920D1C3C737E58CF583DEBAFE6013BE0A96BEC3EC136E5DE7E3377E5A'
$CrackdownUpdateXexpSha256 = 'A0D4FE06D6A4A2FD96D18F5DE426F761FE1B8CCE5D5BC7F981D738C3519C819E'

# The recompiled guests. tu6 is Default.xex with Default.xexp applied, from a private folder so the patch never sits next
# to the XEX in game\assets.
$CodegenBuilds = @{
    default = @{
        Manifest = 'crackdown_manifest.toml'; Xex = 'game\assets\Default.xex'; Update = ''
        Stamp = 'generated\codegen-inputs.stamp'; Log = 'generated\codegen.log'; Output = 'generated\default'
    }
    tu6 = @{
        Manifest = 'crackdown_tu6_manifest.toml'; Xex = 'out\tu6\game\default.xex'; Update = 'out\tu6\game\Default.xexp'
        Stamp = 'generated\codegen-inputs-tu6.stamp'; Log = 'generated\codegen-tu6.log'; Output = 'generated\tu6'
    }
}

function Get-InstalledRexglueVersion([string]$Root) {
    $file = Join-Path $Root 'tools\rexglue\win-amd64\lib\cmake\rexglue\rexglueConfigVersion.cmake'
    if (-not (Test-Path $file)) { return '' }
    [regex]::Match([IO.File]::ReadAllText($file), 'set\(PACKAGE_VERSION "([^"]+)"\)').Groups[1].Value
}

# Makes tools\rexglue\win-amd64 the pinned SDK release and returns its codegen tool. Another release is set aside as
# win-amd64-<version> (never deleted, so a rollback can reuse it); a missing or incomplete one is extracted from the
# official archive, which is downloaded once and checked against the baseline's hash. Nothing else is touched.
function Initialize-RexglueSdk([string]$Root, $Baseline,
    [scriptblock]$ReadVersion = { param($Tool) ("$(& $Tool --version)".Trim() -split '\s+')[0] }) {
    $sdkVersion = $Baseline['SDK_VERSION']
    $sdkDir = Join-Path $Root 'tools\rexglue'
    $installDir = Join-Path $sdkDir 'win-amd64'
    $rexglue = Join-Path $installDir 'bin\rexglue.exe'
    $installedSdk = Get-InstalledRexglueVersion $Root
    if ((Test-Path -LiteralPath $installDir) -and $installedSdk -ne $sdkVersion) {
        $label = if ($installedSdk) { $installedSdk } else { 'unknown' }
        $aside = Join-Path $sdkDir "win-amd64-$label"
        for ($n = 2; Test-Path -LiteralPath $aside; $n++) { $aside = Join-Path $sdkDir "win-amd64-$label-$n" }
        Write-Host "tools\rexglue holds ReXGlue $label; moving it to $aside before installing $sdkVersion..."
        try { Move-Item -LiteralPath $installDir -Destination $aside }
        catch { throw "Could not move $installDir aside (is crackdown.exe or rexglue.exe still running?): $($_.Exception.Message)" }
    }
    if (-not (Test-Path -LiteralPath $rexglue)) {
        $zip = Join-Path $sdkDir "rexglue-sdk-$sdkVersion-win-amd64.zip"
        if (-not (Test-Path -LiteralPath $zip)) {
            New-Item -ItemType Directory -Force $sdkDir | Out-Null
            $url = "https://github.com/rexglue/rexglue-sdk/releases/download/v$sdkVersion/rexglue-sdk-$sdkVersion-win-amd64.zip"
            Write-Host "Downloading ReXGlue SDK $sdkVersion..."
            Invoke-WebRequest -Uri $url -OutFile $zip
        }
        if ((Get-FileSha256 $zip) -ne $Baseline['SDK_ZIP_SHA256']) { throw "$zip is not the official ReXGlue $sdkVersion release" }
        Expand-Archive -Path $zip -DestinationPath $sdkDir -Force
    }
    $installed = & $ReadVersion $rexglue
    if ($installed -ne $sdkVersion) { throw "tools\rexglue has ReXGlue $installed; expected $sdkVersion" }
    if ((Get-FileSha256 $rexglue) -ne $Baseline['SHA256_bin/rexglue.exe']) {
        throw "$rexglue is not the stock ReXGlue $sdkVersion codegen"
    }
    return $rexglue
}

# Quoted paths in the includes arrays of a TOML file. ReXGlue resolves them from that file's folder.
function Get-TomlIncludes([string]$Text) {
    $paths = @()
    foreach ($list in [regex]::Matches($Text, '(?m)^\s*includes\s*=\s*\[([^\]]*)\]')) {
        foreach ($item in [regex]::Matches($list.Groups[1].Value, '["'']([^"'']+)["'']')) { $paths += $item.Groups[1].Value }
    }
    return $paths
}

function Get-CodegenInputKey([string]$Root, [string]$Path) {
    $rootPath = Get-NormalizedPath $Root
    if ($Path.StartsWith("$rootPath\", [StringComparison]::OrdinalIgnoreCase)) {
        return $Path.Substring($rootPath.Length + 1).Replace('\', '/')
    }
    return $Path
}

# Adds the includes of a TOML file depth first, each file once.
function Add-CodegenIncludes([string]$Root, [string]$TomlPath, [hashtable]$Seen, [System.Collections.Generic.List[object]]$Items) {
    if (-not (Test-Path -LiteralPath $TomlPath -PathType Leaf)) { return }
    $folder = Split-Path -Parent $TomlPath
    foreach ($include in Get-TomlIncludes ([IO.File]::ReadAllText($TomlPath))) {
        $path = Get-NormalizedPath ([IO.Path]::Combine($folder, $include))
        if ($Seen.ContainsKey($path)) { continue }
        $Seen[$path] = $true
        $Items.Add([pscustomobject]@{ Key = Get-CodegenInputKey $Root $path; Path = $path })
        Add-CodegenIncludes $Root $path $Seen $Items
    }
}

# The files codegen reads, in stamp order: the manifest, the XEX, the update patch when there is one, then the manifest's
# includes.
function Get-CodegenInputItems([string]$Root, [string]$Build = 'default') {
    $spec = $CodegenBuilds[$Build]
    $manifest = Get-NormalizedPath (Join-Path $Root $spec.Manifest)
    $xex = Get-NormalizedPath (Join-Path $Root $spec.Xex)
    $items = New-Object System.Collections.Generic.List[object]
    $items.Add([pscustomobject]@{ Key = Get-CodegenInputKey $Root $manifest; Path = $manifest })
    $items.Add([pscustomobject]@{ Key = Get-CodegenInputKey $Root $xex; Path = $xex })
    $seen = @{}
    $seen[$manifest] = $true
    $seen[$xex] = $true
    if ($spec.Update) {
        $update = Get-NormalizedPath (Join-Path $Root $spec.Update)
        $items.Add([pscustomobject]@{ Key = Get-CodegenInputKey $Root $update; Path = $update })
        $seen[$update] = $true
    }
    Add-CodegenIncludes $Root $manifest $seen $items
    return $items
}

# The patches in patches\rexglue-sdk that change the codegen tool, in ordinal name order.
function Get-CodegenPatches([string]$Root) {
    return @(Get-PlatformPatches (Join-Path $Root 'patches\rexglue-sdk') 'windows' |
        Where-Object { Select-String -LiteralPath $_.Path -Pattern '^diff --git a/(src/codegen/|resources/templates/codegen/)' -Quiet })
}

# The SDK commit baseline.env pins, or '' in a tree without one.
function Get-CodegenSdkCommit([string]$Root) {
    $file = Join-Path $Root 'patches\rexglue-sdk\baseline.env'
    if (-not (Test-Path -LiteralPath $file -PathType Leaf)) { return '' }
    return "$((Read-KeyValueFile $file)['SDK_COMMIT'])"
}

# 'stock', or a name for the codegen tool built from the codegen patches. The tool is built from the pinned source, so
# the commit is part of the name: byte-identical patches on another SDK never reuse a tool built for the previous one.
function Get-CodegenToolIdentity([string]$Root) {
    $patches = @(Get-CodegenPatches $Root)
    if (-not $patches.Count) { return 'stock' }
    $lines = @($patches | ForEach-Object { "$($_.Name)=$(Get-FileSha256 $_.Path)" })
    $commit = Get-CodegenSdkCommit $Root
    if ($commit) { $lines = @("sdk=$commit") + $lines }
    return 'patched-' + (Get-TextSha256 ($lines -join "`n")).Substring(0, 12).ToLowerInvariant()
}

function Get-PatchedCodegenPath([string]$Root, [string]$Identity) {
    return Join-Path $Root "out\rexglue-codegen\$Identity\rexglue.exe"
}

# The first line names the SDK version, its pinned commit and the codegen tool, so guest code generated by another SDK
# build is stale even when the version string is the same.
function Get-CodegenInputStamp([string]$Root, [string]$SdkVersion, [string]$Build = 'default') {
    $tool = Get-CodegenToolIdentity $Root
    $commit = Get-CodegenSdkCommit $Root
    $sdk = @($SdkVersion; if ($commit) { $commit.Substring(0, [Math]::Min(12, $commit.Length)) }; if ($tool -ne 'stock') { $tool }) -join ' '
    $lines = @("rexglue  $sdk")
    foreach ($item in @(Get-CodegenInputItems $Root $Build)) {
        $hash = if (Test-Path -LiteralPath $item.Path -PathType Leaf) { Get-FileSha256 $item.Path } else { 'missing' }
        $lines += "$hash  $($item.Key)"
    }
    return $lines -join "`n"
}

function Read-CodegenStamp([string]$Text) {
    $values = [ordered]@{}
    foreach ($line in $Text -split "`n") {
        $parts = $line -split '  ', 2
        if ($parts.Count -ne 2) { continue }
        if ($parts[0] -eq 'rexglue') { $values['rexglue'] = $parts[1] } else { $values[$parts[1]] = $parts[0] }
    }
    return $values
}

# Whether the guest code matches its inputs, and which inputs changed when it does not.
# With -AllowMissingXex, build-only invocations may reuse generated code whose stamp records the
# verified XEX/XEXP SHA-256 and matches every remaining codegen input (SDK, tool, manifest, includes).
function Get-CodegenFreshness([string]$Root, [string]$SdkVersion, [string]$Build = 'default', [switch]$AllowMissingXex) {
    $spec = $CodegenBuilds[$Build]
    $sourcesFile = Join-Path $Root "$($spec.Output)\sources.cmake"
    if (-not (Test-Path -LiteralPath $sourcesFile -PathType Leaf)) {
        return [pscustomobject]@{ Current = $false; Reasons = @("$($spec.Output) is missing"); ReusedWithoutXex = $false }
    }
    $stampFile = Join-Path $Root $spec.Stamp
    if (-not (Test-Path -LiteralPath $stampFile -PathType Leaf)) {
        return [pscustomobject]@{ Current = $false; Reasons = @('no successful codegen record'); ReusedWithoutXex = $false }
    }
    $current = Get-CodegenInputStamp $Root $SdkVersion $Build
    $stored = [IO.File]::ReadAllText($stampFile)
    if ($stored -ceq $current) {
        return [pscustomobject]@{ Current = $true; Reasons = @(); ReusedWithoutXex = $false }
    }

    $storedMap = Read-CodegenStamp $stored
    $currentMap = Read-CodegenStamp $current
    $reusedWithoutXex = $false
    if ($AllowMissingXex) {
        $xexKey = $spec.Xex.Replace('\', '/')
        $updateKey = if ($spec.Update) { $spec.Update.Replace('\', '/') } else { '' }
        if ($currentMap.Contains($xexKey) -and $currentMap[$xexKey] -eq 'missing' -and
            $storedMap.Contains($xexKey) -and $storedMap[$xexKey] -ceq $CrackdownXexSha256) {
            $currentMap[$xexKey] = $CrackdownXexSha256
            $reusedWithoutXex = $true
        }
        if ($updateKey -and $currentMap.Contains($updateKey) -and $currentMap[$updateKey] -eq 'missing' -and
            $storedMap.Contains($updateKey) -and $storedMap[$updateKey] -ceq $CrackdownUpdateXexpSha256) {
            $currentMap[$updateKey] = $CrackdownUpdateXexpSha256
            $reusedWithoutXex = $true
        }
    }

    $reasons = @(Get-ValueChanges $storedMap $currentMap)
    if ($reasons.Count -eq 0) {
        return [pscustomobject]@{ Current = $true; Reasons = @(); ReusedWithoutXex = $reusedWithoutXex }
    }
    return [pscustomobject]@{ Current = $false; Reasons = @($reasons | ForEach-Object { $_.Replace('/', '\') }); ReusedWithoutXex = $false }
}

# Validates build prerequisites before compiling. Build-only invocations may reuse verified generated
# guest code when game\assets\Default.xex is absent; -Run always requires the verified XEX on disk.
function Test-BuildPrerequisites([string]$Root, [string]$SdkVersion, [switch]$RequireGameAssets) {
    $xex = Join-Path $Root $CrackdownXexPath
    $xexExists = Test-Path -LiteralPath $xex -PathType Leaf
    $defaultSources = Join-Path $Root 'generated\default\sources.cmake'
    $tu6Built = Test-Path -LiteralPath (Join-Path $Root 'generated\tu6\sources.cmake') -PathType Leaf

    if ($xexExists) {
        if ((Get-FileSha256 $xex) -ne $CrackdownXexSha256) {
            return [pscustomobject]@{ Ok = $false; Code = 2; Message = "Unsupported $xex (expected SHA-256 $CrackdownXexSha256)."; StaleScript = ''; Reasons = @(); ReusedWithoutXex = $false; Tu6Built = $tu6Built }
        }
    } elseif ($RequireGameAssets) {
        return [pscustomobject]@{ Ok = $false; Code = 2; Message = "Missing $xex. Copy the disc contents into game\assets."; StaleScript = ''; Reasons = @(); ReusedWithoutXex = $false; Tu6Built = $tu6Built }
    } elseif (-not (Test-Path -LiteralPath $defaultSources -PathType Leaf)) {
        return [pscustomobject]@{ Ok = $false; Code = 2; Message = "Missing $xex and generated\default. Copy the disc contents into game\assets, then run tools\codegen.ps1."; StaleScript = ''; Reasons = @(); ReusedWithoutXex = $false; Tu6Built = $tu6Built }
    }

    $installedSdk = Get-InstalledRexglueVersion $Root
    if (-not $installedSdk) {
        return [pscustomobject]@{ Ok = $false; Code = 2; Message = 'Missing tools\rexglue. Run tools\codegen.ps1 first.'; StaleScript = ''; Reasons = @(); ReusedWithoutXex = $false; Tu6Built = $tu6Built }
    }
    if ($installedSdk -ne $SdkVersion) {
        # codegen.ps1 sets the other SDK aside, installs the pinned one and regenerates.
        return [pscustomobject]@{ Ok = $false; Code = 2; Message = ''; StaleScript = 'codegen.ps1'; Reasons = @("tools\rexglue is ReXGlue $installedSdk; the baseline is $SdkVersion"); ReusedWithoutXex = $false; Tu6Built = $tu6Built }
    }
    if (-not (Test-Path -LiteralPath $defaultSources -PathType Leaf)) {
        return [pscustomobject]@{ Ok = $false; Code = 2; Message = 'Missing generated\default. Run tools\codegen.ps1 first.'; StaleScript = ''; Reasons = @(); ReusedWithoutXex = $false; Tu6Built = $tu6Built }
    }

    $allowMissingXex = -not $RequireGameAssets
    $guest = Get-CodegenFreshness $Root $SdkVersion 'default' -AllowMissingXex:$allowMissingXex
    if (-not $guest.Current) {
        return [pscustomobject]@{ Ok = $false; Code = 2; Message = ''; StaleScript = 'codegen.ps1'; Reasons = $guest.Reasons; ReusedWithoutXex = $false; Tu6Built = $tu6Built }
    }

    $tu6Reused = $false
    if ($tu6Built) {
        $tu6 = Get-CodegenFreshness $Root $SdkVersion 'tu6' -AllowMissingXex:$allowMissingXex
        if (-not $tu6.Current) {
            return [pscustomobject]@{ Ok = $false; Code = 2; Message = ''; StaleScript = 'codegen-tu6.ps1'; Reasons = $tu6.Reasons; ReusedWithoutXex = $false; Tu6Built = $tu6Built }
        }
        $tu6Reused = $tu6.ReusedWithoutXex
    }

    return [pscustomobject]@{ Ok = $true; Code = 0; Message = ''; StaleScript = ''; Reasons = @(); ReusedWithoutXex = ($guest.ReusedWithoutXex -or $tu6Reused); Tu6Built = $tu6Built }
}

# ReXGlue runtime freshness. Without patches the installed files are the stock release; with patches they are the files
# built from the baseline, the build settings and the active patch stack (patches\rexglue-sdk-stack.env).
#
# v0.12.0 and later stacks declare a modular runtime in their baseline.env (SDK_RUNTIME_LAYOUT=modular): the provider
# modules, the SDK libraries and SDL3. The v0.10.0 stack has no such key and keeps the two-library layout (rexruntime,
# rexgpu-xenos), which is what the rollback path needs.

$RexglueRuntimePlatform = 'windows'
$RexglueRuntimePreset = 'win-amd64'
$RexglueRuntimeBuildFlags = '-march=x86-64-v2'
$RexglueLegacyTargets = @('rexruntime', 'rexgpu-xenos')
$RexglueRuntimeStampName = 'rexruntime-patch.txt'

# Profile-guided optimization of the GPU plugin in Release (patch 0102): the profile in patches\rexglue-sdk-pgo is used
# when it exists (see docs\build-workflow.md).
function Get-RexglueRuntimePgo([string]$Root) {
    $profileFile = Join-Path $Root 'patches\rexglue-sdk-pgo\rexgpu-xenos.profdata'
    if (Test-Path -LiteralPath $profileFile -PathType Leaf) {
        return @{ Mode = "use $(Get-FileSha256 $profileFile)"; Profile = $profileFile }
    }
    return @{ Mode = 'off'; Profile = '' }
}

function Get-RexglueConfigSuffix([string]$Config) {
    return @{ Debug = 'd'; RelWithDebInfo = 'rd'; Release = '' }[$Config]
}

function Get-RexglueLayout([string]$Root, [string]$Config = 'RelWithDebInfo', [string]$Stack = '') {
    if (-not $Stack) { $Stack = Get-RexglueStackName $Root }
    $sdkDir = Join-Path $Root 'tools\rexglue\win-amd64'
    $patchDir = Join-Path $Root "patches\$Stack"
    $baseline = Read-KeyValueFile (Join-Path $patchDir 'baseline.env')
    $stampName = if ($Config -eq 'RelWithDebInfo') { $RexglueRuntimeStampName } else { "rexruntime-patch-$Config.txt" }
    return @{
        Root         = $Root
        Config       = $Config
        StackName    = $Stack
        PatchDir     = $patchDir
        Baseline     = $baseline
        Modular      = ($baseline['SDK_RUNTIME_LAYOUT'] -eq 'modular')
        SdkDir       = $sdkDir
        SdkConfigDir = Join-Path $sdkDir 'lib\cmake\rexglue'
        SdkZip       = Join-Path $Root "tools\rexglue\rexglue-sdk-$($baseline['SDK_VERSION'])-win-amd64.zip"
        StampFile    = Join-Path $sdkDir $stampName
    }
}

# The patches that apply on Windows, in ordinal name order. The Linux ones belong to build-patched-rexruntime.ps1's
# Linux counterpart, build-patched-rexruntime.sh.
function Get-RexglueRuntimePatches([string]$PatchDir) {
    return Get-PlatformPatches $PatchDir $RexglueRuntimePlatform
}

# A comma separated baseline.env entry as a list.
function Get-RexglueBaselineList($Layout, [string]$Key) {
    $value = $Layout.Baseline[$Key]
    if (-not $value) { return @() }
    return @($value -split ',' | ForEach-Object { $_.Trim() } | Where-Object { $_ })
}

# The CMake targets that produce the managed files. SDL3 is built as SDL3-shared.
function Get-RexglueBuildTargets($Layout) {
    if (-not $Layout.Modular) { return $RexglueLegacyTargets }
    $targets = @(Get-RexglueBaselineList $Layout 'SDK_WINDOWS_MODULES' | ForEach-Object { if ($_ -eq 'SDL3') { 'SDL3-shared' } else { $_ } })
    return $targets + @(Get-RexglueBaselineList $Layout 'SDK_WINDOWS_STATIC_LIBS')
}

# The files a patched codegen tool is installed with, rexglue.exe last (it marks the install): the libraries it loads.
function Get-RexglueCodegenFiles($Layout) {
    if (-not $Layout.Modular) { return @('rexruntime.dll', 'rexglue.exe') }
    return @(Get-RexglueBaselineList $Layout 'SDK_WINDOWS_CODEGEN_MODULES' | ForEach-Object { "$_.dll" }) + @('rexglue.exe')
}

# The files the runtime consists of for the layout's configuration: Leaf is the path in the SDK folder and IsRuntime is
# set where a patched install must differ from the stock release file.
function Get-RexglueManagedFiles($Layout, [switch]$Stock) {
    $config = $Layout.Config
    $suffix = Get-RexglueConfigSuffix $config
    if (-not $Layout.Modular) {
        [pscustomobject]@{ Config = $config; Leaf = "bin/rexruntime$suffix.dll"; IsRuntime = $true; StockAbsent = $false }
        [pscustomobject]@{ Config = $config; Leaf = "lib/rexruntime$suffix.lib"; IsRuntime = $true; StockAbsent = $false }
        [pscustomobject]@{ Config = $config; Leaf = "bin/rexgpu-xenos$suffix.dll"; IsRuntime = $false; StockAbsent = $false }
        return
    }
    $omits = @(if ($config -eq 'Release') { Get-RexglueBaselineList $Layout 'SDK_RELEASE_OMITS' })
    $patched = @(Get-RexglueBaselineList $Layout 'SDK_WINDOWS_PATCHED_MODULES')
    foreach ($module in @(Get-RexglueBaselineList $Layout 'SDK_WINDOWS_MODULES')) {
        if ($omits -contains $module) { continue }
        [pscustomobject]@{ Config = $config; Leaf = "bin/$module$suffix.dll"; IsRuntime = ($patched -contains $module); StockAbsent = $false }
    }
    foreach ($module in @(Get-RexglueBaselineList $Layout 'SDK_WINDOWS_IMPORT_LIBS')) {
        if ($omits -contains $module) { continue }
        [pscustomobject]@{ Config = $config; Leaf = "lib/$module$suffix.lib"; IsRuntime = $false; StockAbsent = $false }
    }
    if (-not $Stock) {
        foreach ($module in @(Get-RexglueBaselineList $Layout 'SDK_WINDOWS_PATCHED_IMPORT_LIBS')) {
            [pscustomobject]@{ Config = $config; Leaf = "lib/$module$suffix.lib"; IsRuntime = $false; StockAbsent = $true }
        }
    }
    foreach ($static in @(Get-RexglueBaselineList $Layout 'SDK_WINDOWS_STATIC_LIBS')) {
        [pscustomobject]@{ Config = $config; Leaf = "lib/$static$suffix.lib"; IsRuntime = $false; StockAbsent = $false }
    }
}

# The SDK headers the patches add or change (patched installs copy them over the stock ones, so the project compiles
# against the headers the runtime was built with).
function Get-RexglueHeaderLeaves($Layout) {
    if (-not $Layout.Modular) { return @() }
    $leaves = @{}
    foreach ($patch in @(Get-RexglueRuntimePatches $Layout.PatchDir)) {
        foreach ($match in (Select-String -LiteralPath $patch.Path -Pattern '^diff --git a/(include/rex/\S+) b/')) {
            $leaves[$match.Matches[0].Groups[1].Value] = $true
        }
    }
    $names = [string[]]@($leaves.Keys)
    [Array]::Sort($names, [StringComparer]::Ordinal)
    return $names
}

# The state the patch folder asks for: 'stock' without patches, otherwise 'patched'.
function Get-RexglueMode($Layout) {
    if (@(Get-RexglueRuntimePatches $Layout.PatchDir).Count) { return 'patched' }
    return 'stock'
}

# Everything the installed files depend on, as ordered name=value pairs. The stock files need no toolchain.
function Get-RexglueRuntimeInputs($Layout, [string]$Mode) {
    if (-not $Mode) { $Mode = Get-RexglueMode $Layout }
    $inputs = [ordered]@{}
    $baselineKeys = [string[]]@($Layout.Baseline.Keys)
    [Array]::Sort($baselineKeys, [StringComparer]::Ordinal)
    foreach ($key in $baselineKeys) { $inputs["baseline.$key"] = $Layout.Baseline[$key] }
    $inputs['mode'] = $Mode
    $inputs['platform'] = $RexglueRuntimePlatform
    if ($Layout.Modular) {
        $inputs['layout'] = 'modular'
        $inputs['layout.files'] = (@(Get-RexglueManagedFiles $Layout -Stock:($Mode -eq 'stock') | ForEach-Object { $_.Leaf }) -join ',')
    }
    if ($Mode -eq 'stock') { return $inputs }
    $inputs['build.preset'] = $RexglueRuntimePreset
    $inputs['build.flags'] = $RexglueRuntimeBuildFlags
    $inputs['build.pgo'] = (Get-RexglueRuntimePgo $Layout.Root).Mode
    $inputs['build.targets'] = (Get-RexglueBuildTargets $Layout) -join ','
    $inputs['build.configs'] = $Layout.Config
    $inputs['toolchain'] = (Get-BuildToolchain).Id
    $patches = @(Get-RexglueRuntimePatches $Layout.PatchDir)
    foreach ($patch in $patches) { $inputs["patch.$($patch.Name)"] = Get-FileSha256 $patch.Path }
    if ($Layout.Modular) {
        $inputs['patch.manifest'] = Get-TextSha256 ((@($patches | ForEach-Object { "$($_.Name) $(Get-FileSha256 $_.Path)" })) -join "`n")
        $inputs['layout.headers'] = (@(Get-RexglueHeaderLeaves $Layout) -join ',')
    }
    return $inputs
}

function Get-RexglueInputsSha256($Inputs) {
    return Get-TextSha256 ((@($Inputs.Keys | ForEach-Object { "$_=$($Inputs[$_])" })) -join "`n")
}

# Invalid collects every line that is not part of the stamp format.
function Read-RexglueStamp([string]$StampFile) {
    if (-not (Test-Path -LiteralPath $StampFile -PathType Leaf)) { return $null }
    $stamp = @{ InputsSha256 = ''; Inputs = [ordered]@{}; Files = @{}; Headers = @{}; Invalid = @() }
    foreach ($line in [IO.File]::ReadAllLines($StampFile)) {
        if (-not $line.Trim()) { continue }
        if ($line -match '^inputs_sha256=([0-9A-F]{64})$') { $stamp.InputsSha256 = $Matches[1] }
        elseif ($line -match '^input ([^=]+)=(.*)$') { $stamp.Inputs[$Matches[1]] = $Matches[2] }
        elseif ($line -match '^file ([0-9A-F]{64})  (.+)$') { $stamp.Files[$Matches[2]] = $Matches[1] }
        elseif ($line -match '^header ([0-9A-F]{64})  (.+)$') { $stamp.Headers[$Matches[2]] = $Matches[1] }
        else { $stamp.Invalid += $line }
    }
    return $stamp
}

function Write-RexglueStamp($Layout, $Inputs) {
    $lines = New-Object System.Collections.Generic.List[string]
    $lines.Add("inputs_sha256=$(Get-RexglueInputsSha256 $Inputs)")
    foreach ($key in $Inputs.Keys) { $lines.Add("input $key=$($Inputs[$key])") }
    foreach ($file in @(Get-RexglueManagedFiles $Layout -Stock:($Inputs['mode'] -eq 'stock'))) {
        $lines.Add("file $(Get-FileSha256 (Join-Path $Layout.SdkDir $file.Leaf))  $($file.Leaf)")
    }
    if ($Inputs['mode'] -eq 'patched') {
        foreach ($leaf in @(Get-RexglueHeaderLeaves $Layout)) {
            $path = Join-Path $Layout.SdkDir $leaf
            if (Test-Path -LiteralPath $path -PathType Leaf) { $lines.Add("header $(Get-FileSha256 $path)  $leaf") }
        }
    }
    [IO.File]::WriteAllText($Layout.StampFile, (($lines -join "`n") + "`n"), (New-Object Text.UTF8Encoding $false))
}

function Move-InstalledFile([string]$Temp, [string]$Dest) {
    try { Move-Item -LiteralPath $Temp -Destination $Dest -Force }
    catch { throw "Could not replace $Dest (is crackdown.exe still running?): $($_.Exception.Message)" }
}

# The first quoted value that follows the key in a CMake or header file, or $null.
function Read-RexglueSdkValue([string]$Path, [string]$Pattern) {
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { return $null }
    $match = Select-String -LiteralPath $Path -Pattern $Pattern | Select-Object -First 1
    if ($match) { return $match.Matches[0].Groups[1].Value }
    return $null
}

# What is wrong with the SDK folder itself: another SDK version than the baseline's, or versions that disagree.
function Get-RexglueSdkIdentityProblems($Layout) {
    $expected = $Layout.Baseline['SDK_VERSION']
    $sources = [ordered]@{
        'lib\cmake\rexglue\rexglueConfigVersion.cmake' = @((Join-Path $Layout.SdkDir 'lib\cmake\rexglue\rexglueConfigVersion.cmake'), 'set\(PACKAGE_VERSION "([^"]+)"\)')
        'lib\cmake\rexglue\rexglueConfig.cmake'        = @((Join-Path $Layout.SdkDir 'lib\cmake\rexglue\rexglueConfig.cmake'), 'set\(REXGLUE_VERSION_STRING "([^"]+)"\)')
        'include\rex\version.h'                        = @((Join-Path $Layout.SdkDir 'include\rex\version.h'), '#define REXGLUE_VERSION_STRING "([^"]+)"')
    }
    $problems = New-Object System.Collections.Generic.List[string]
    $found = @{}
    foreach ($name in $sources.Keys) {
        $found[$name] = Read-RexglueSdkValue $sources[$name][0] $sources[$name][1]
        if (-not $found[$name]) { $problems.Add("$name does not state a ReXGlue version (missing or not an SDK $expected file)") }
    }
    $versions = @($found.Values | Where-Object { $_ } | Sort-Object -Unique)
    if ($versions.Count -gt 1) {
        $problems.Add("mixed ReXGlue versions in $($Layout.SdkDir): $(($found.Keys | ForEach-Object { "$_=$($found[$_])" }) -join ', ')")
    } elseif ($versions.Count -eq 1 -and $versions[0] -ne $expected) {
        $problems.Add("wrong ReXGlue baseline: $($Layout.SdkDir) holds ReXGlue $($versions[0]); patches\$($Layout.StackName) selects $expected")
    }
    return $problems.ToArray()
}

# What is wrong with the installed runtime; an empty list means it is current.
function Get-RexglueInstallProblems($Layout, [string]$Mode) {
    if (-not $Mode) { $Mode = Get-RexglueMode $Layout }
    $problems = New-Object System.Collections.Generic.List[string]
    $managed = @(Get-RexglueManagedFiles $Layout -Stock:($Mode -eq 'stock'))
    foreach ($file in $managed | Where-Object { -not $_.StockAbsent }) {
        if (-not $Layout.Baseline.Contains("SHA256_$($file.Leaf)")) { throw "patches\$($Layout.StackName)\baseline.env has no SHA256_$($file.Leaf)" }
    }
    if ($Layout.Modular) {
        $identity = @(Get-RexglueSdkIdentityProblems $Layout)
        if ($identity.Count) { return $identity }
    }
    $stamp = Read-RexglueStamp $Layout.StampFile
    if (-not $stamp) {
        if ($Layout.Modular -and $Mode -eq 'patched') {
            $problems.Add("ReXGlue $($Layout.Baseline['SDK_VERSION']) patched runtime is not built yet: $RexglueRuntimeStampName is missing in $($Layout.SdkDir) (build it with tools\build-patched-rexruntime.ps1 -Config $($Layout.Config))")
        } else {
            $problems.Add("$RexglueRuntimeStampName is missing in $($Layout.SdkDir)")
        }
        return $problems.ToArray()
    }
    if ($stamp.Invalid.Count -or -not $stamp.InputsSha256) {
        $detail = if ($stamp.Invalid.Count) { "unrecognized line '$($stamp.Invalid[0])'" } else { 'no inputs_sha256 line' }
        $problems.Add("$RexglueRuntimeStampName is invalid: $detail")
        return $problems.ToArray()
    }
    if ($stamp.InputsSha256 -ne (Get-RexglueInputsSha256 $stamp.Inputs)) {
        $problems.Add("$RexglueRuntimeStampName is invalid: inputs_sha256 does not match its input lines")
        return $problems.ToArray()
    }
    $inputs = Get-RexglueRuntimeInputs $Layout $Mode
    if ($stamp.InputsSha256 -ne (Get-RexglueInputsSha256 $inputs)) {
        $changes = @(Get-ValueChanges $stamp.Inputs $inputs)
        $detail = if ($changes.Count) { $changes -join ', ' } else { 'the input list' }
        $problems.Add("built from other inputs: $detail")
    }
    $stock = $Mode -eq 'stock'
    foreach ($file in $managed) {
        $name = $file.Leaf.Replace('/', '\')
        $path = Join-Path $Layout.SdkDir $file.Leaf
        if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { $problems.Add("missing: $name"); continue }
        if (-not $stamp.Files.ContainsKey($file.Leaf)) { $problems.Add("$name is not in $RexglueRuntimeStampName"); continue }
        $hash = Get-FileSha256 $path
        if ($hash -ne $stamp.Files[$file.Leaf]) { $problems.Add("$name was replaced or modified after it was installed") }
        $isStock = $hash -eq $Layout.Baseline["SHA256_$($file.Leaf)"]
        if ($stock -and -not $isStock) { $problems.Add("$name is not the stock release file") }
        if (-not $stock -and $isStock -and ($file.IsRuntime -or -not $Layout.Modular)) { $problems.Add("$name is the stock release file") }
    }
    if ($Layout.Modular) {
        $managedLeaves = @($managed | ForEach-Object { $_.Leaf })
        foreach ($leaf in @($stamp.Files.Keys | Sort-Object)) {
            if ($managedLeaves -notcontains $leaf) { $problems.Add("$RexglueRuntimeStampName lists $leaf, which is not part of this runtime") }
        }
        $headers = @(if ($stock) { @() } else { Get-RexglueHeaderLeaves $Layout })
        foreach ($leaf in $headers) {
            $path = Join-Path $Layout.SdkDir $leaf
            if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { $problems.Add("missing header: $($leaf.Replace('/', '\'))"); continue }
            if (-not $stamp.Headers.ContainsKey($leaf)) { $problems.Add("header $($leaf.Replace('/', '\')) is not in $RexglueRuntimeStampName"); continue }
            if ((Get-FileSha256 $path) -ne $stamp.Headers[$leaf]) { $problems.Add("header $($leaf.Replace('/', '\')) does not match the patched build") }
        }
        foreach ($leaf in @($stamp.Headers.Keys | Sort-Object)) {
            if ($headers -notcontains $leaf) { $problems.Add("$RexglueRuntimeStampName lists header $leaf, which the patches do not change") }
        }
    }
    return $problems.ToArray()
}

# Describes the installed files from their stamp.
function Get-RexglueSummary($Layout) {
    $stamp = Read-RexglueStamp $Layout.StampFile
    $patchCount = @($stamp.Inputs.Keys | Where-Object { $_ -like 'patch.*' -and $_ -ne 'patch.manifest' }).Count
    $what = if ($stamp.Inputs['mode'] -eq 'stock') { 'stock release files' } else { "$patchCount patches" }
    return "$what, fingerprint $($stamp.InputsSha256.Substring(0, 12))"
}

# Puts the stock release runtime back from the pinned SDK download, and stamps it.
function Install-StockRexglueRuntime($Layout) {
    if (-not (Test-Path -LiteralPath $Layout.SdkZip -PathType Leaf)) { throw "Missing $($Layout.SdkZip) (run tools\codegen.ps1)" }
    if ((Get-FileSha256 $Layout.SdkZip) -ne $Layout.Baseline['SDK_ZIP_SHA256']) {
        throw "$($Layout.SdkZip) is not the official ReXGlue $($Layout.Baseline['SDK_VERSION']) release"
    }
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $previous = Read-RexglueStamp $Layout.StampFile
    Remove-Item -LiteralPath $Layout.StampFile -ErrorAction SilentlyContinue
    foreach ($file in @(Get-RexglueManagedFiles $Layout | Where-Object { $_.StockAbsent })) {
        Remove-Item -LiteralPath (Join-Path $Layout.SdkDir $file.Leaf) -Force -ErrorAction SilentlyContinue
    }
    $archive = [IO.Compression.ZipFile]::OpenRead($Layout.SdkZip)
    try {
        foreach ($file in @(Get-RexglueManagedFiles $Layout -Stock)) {
            $dest = Join-Path $Layout.SdkDir $file.Leaf
            $stock = $Layout.Baseline["SHA256_$($file.Leaf)"]
            if ((Test-Path -LiteralPath $dest -PathType Leaf) -and (Get-FileSha256 $dest) -eq $stock) { continue }
            $entry = $archive.GetEntry("win-amd64/$($file.Leaf)")
            if (-not $entry) { throw "$($file.Leaf) is not in the SDK download" }
            [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, "$dest.tmp", $true)
            if ((Get-FileSha256 "$dest.tmp") -ne $stock) { throw "$($file.Leaf) in the SDK download is not the stock release file" }
            Move-InstalledFile "$dest.tmp" $dest
        }
        # Headers a patched install replaced or added go back to the stock ones.
        if ($previous) {
            foreach ($leaf in @($previous.Headers.Keys | Sort-Object)) {
                $dest = Join-Path $Layout.SdkDir $leaf
                $entry = $archive.GetEntry("win-amd64/$leaf")
                if ($entry) {
                    [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, "$dest.tmp", $true)
                    Move-InstalledFile "$dest.tmp" $dest
                } else {
                    Remove-Item -LiteralPath $dest -Force -ErrorAction SilentlyContinue
                }
            }
        }
    } finally { $archive.Dispose() }
    Write-RexglueStamp $Layout (Get-RexglueRuntimeInputs $Layout 'stock')
    $problems = @(Get-RexglueInstallProblems $Layout 'stock')
    if ($problems.Count) { throw "The restored runtime does not match the stock release: $($problems -join '; ')" }
    Write-Host "Stock ReXGlue runtime installed ($(Get-RexglueSummary $Layout))."
}

# Makes the installed runtime current, rebuilding or restoring it when it is not, and stops if it still is not afterwards.
function Update-RexglueRuntime($Layout, [int]$Jobs = 0) {
    $mode = Get-RexglueMode $Layout
    $problems = @(Get-RexglueInstallProblems $Layout $mode)
    if ($problems.Count) {
        Write-Host 'ReXGlue patches: stale'
        foreach ($problem in $problems) { Write-Host "  $problem" }
        if ($mode -eq 'patched') {
            Write-Host "Rebuilding the ReXGlue runtime from patches\$($Layout.StackName)..."
            $builder = Join-Path $Layout.Root 'tools\build-patched-rexruntime.ps1'
            $builderArgs = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $builder, '-Config', $Layout.Config)
            if ($Jobs -gt 0) { $builderArgs += @('-Jobs', $Jobs) }
            & (Get-Process -Id $PID).Path @builderArgs
            if ($LASTEXITCODE) { throw "Building the patched ReXGlue runtime failed ($LASTEXITCODE)" }
        } else {
            Write-Host 'Restoring the stock ReXGlue runtime...'
            Install-StockRexglueRuntime $Layout
        }
        $problems = @(Get-RexglueInstallProblems $Layout $mode)
        if ($problems.Count) {
            foreach ($problem in $problems) { Write-Host "  $problem" -ForegroundColor Red }
            throw "The ReXGlue runtime still does not match patches\$($Layout.StackName)"
        }
    }
    Write-Host "ReXGlue patches: current ($(Get-RexglueSummary $Layout))"
}

# The DLLs crackdown.exe needs next to it for a configuration.
function Get-RexglueStagedNames([string]$Config, $Layout = $null) {
    $suffix = Get-RexglueConfigSuffix $Config
    if ($Layout -and $Layout.Modular) {
        $shadow = @{} + $Layout
        $shadow.Config = $Config
        return @(Get-RexglueManagedFiles $shadow | Where-Object { $_.Leaf -like 'bin/*.dll' } | ForEach-Object { Split-Path $_.Leaf -Leaf })
    }
    $names = @("rexruntime$suffix.dll", "rexgpu-xenos$suffix.dll")
    if ($Config -ne 'Release') { $names += "TracyClient$suffix.dll" }
    return $names
}

# The DLLs of the other configurations that must not sit next to crackdown.exe of $Config, with their configuration.
function Get-RexglueMixedStagedNames($Layout, [string]$Config) {
    $expected = @(Get-RexglueStagedNames $Config $Layout)
    $mixed = [ordered]@{}
    foreach ($other in @('Debug', 'RelWithDebInfo', 'Release')) {
        if ($other -eq $Config) { continue }
        foreach ($name in @(Get-RexglueStagedNames $other $Layout)) {
            if ($expected -notcontains $name -and -not $mixed.Contains($name)) { $mixed[$name] = $other }
        }
    }
    return $mixed
}

# What is wrong with the DLLs next to crackdown.exe; an empty list means they are the installed files.
function Get-RexglueStagingProblems($Layout, [string]$BuildDir, [string]$Config) {
    $problems = New-Object System.Collections.Generic.List[string]
    $expectedNames = @(Get-RexglueStagedNames $Config $Layout)
    foreach ($name in $expectedNames) {
        $installed = Join-Path $Layout.SdkDir "bin\$name"
        $staged = Join-Path $BuildDir $name
        if (-not (Test-Path -LiteralPath $installed -PathType Leaf)) { $problems.Add("missing in tools\rexglue: $installed"); continue }
        if (-not (Test-Path -LiteralPath $staged -PathType Leaf)) { $problems.Add("$name is not next to crackdown.exe: $staged"); continue }
        $expected = Get-FileSha256 $installed
        $actual = Get-FileSha256 $staged
        if ($actual -ne $expected) {
            $problems.Add("$name next to crackdown.exe is not the installed file`n    expected: $installed`n    actual:   $staged`n    expected SHA-256: $expected`n    actual SHA-256:   $actual`n    reason: a stale copy from an earlier build")
        }
    }
    $mixed = Get-RexglueMixedStagedNames $Layout $Config
    foreach ($name in $mixed.Keys) {
        if (Test-Path -LiteralPath (Join-Path $BuildDir $name) -PathType Leaf) {
            $problems.Add("mixed configuration artifact in ${Config} output: $name ($($mixed[$name]))")
        }
    }
    return $problems.ToArray()
}

# Copies the installed DLLs over the staged ones that differ, preserving timestamps when identical.
function Sync-RexglueStaging($Layout, [string]$BuildDir, [string]$Config) {
    foreach ($name in Get-RexglueStagedNames $Config $Layout) {
        $installed = Join-Path $Layout.SdkDir "bin\$name"
        $staged = Join-Path $BuildDir $name
        if (-not (Test-Path -LiteralPath $installed -PathType Leaf)) { continue }
        try {
            if (Copy-IfChanged $installed $staged) {
                Write-Host "Restaged $name from tools\rexglue"
            }
        } catch {
            throw "Could not replace $staged (is crackdown.exe still running?): $($_.Exception.Message)"
        }
    }
}

# Refuses every build folder that is not a CMake build folder strictly inside the repository, outside the SDK folder and
# free of links; returns its canonical path.
function Assert-RexglueStagingFolder($Layout, [string]$BuildDir) {
    if ([string]::IsNullOrWhiteSpace($BuildDir)) { throw 'Refusing to reconcile the staging folder: the path is empty' }
    if (-not [IO.Path]::IsPathRooted($BuildDir)) { throw "Refusing to reconcile the staging folder: the path is not absolute: $BuildDir" }
    $root = Get-NormalizedPath $Layout.Root
    $full = Get-NormalizedPath $BuildDir
    if (-not (Test-PathUnder $full $root)) { throw "Refusing to reconcile the staging folder outside the repository: $full" }
    foreach ($segment in $full.Substring($root.Length + 1).Split('\')) {
        if ($segment -in @('.git', '.claude')) { throw "Refusing to reconcile a protected folder: $full" }
    }
    $sdk = Get-NormalizedPath $Layout.SdkDir
    if ($full -ieq $sdk -or (Test-PathUnder $full $sdk) -or (Test-PathUnder $sdk $full)) {
        throw "Refusing to reconcile the SDK folder or one of its ancestors: $full"
    }
    for ($dir = $full; $dir.Length -gt $root.Length; $dir = [IO.Path]::GetDirectoryName($dir)) {
        if ((Test-Path -LiteralPath $dir) -and ((Get-Item -LiteralPath $dir -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw "Refusing to reconcile a folder behind a link: $dir"
        }
    }
    if (-not (Test-Path -LiteralPath (Join-Path $full 'CMakeCache.txt') -PathType Leaf)) {
        throw "Refusing to reconcile a folder that is not a CMake build folder: $full"
    }
    return $full
}

# Deletes the runtime DLLs of the other configurations next to crackdown.exe, and nothing else; returns their names.
function Remove-RexglueMixedStaging($Layout, [string]$BuildDir, [string]$Config) {
    $folder = Assert-RexglueStagingFolder $Layout $BuildDir
    $mixed = Get-RexglueMixedStagedNames $Layout $Config
    $removed = New-Object System.Collections.Generic.List[string]
    foreach ($name in $mixed.Keys) {
        if ($name -ne (Split-Path $name -Leaf)) { throw "Refusing to remove a runtime name that is not a file name: $name" }
        $path = Join-Path $folder $name
        $item = Get-Item -LiteralPath $path -Force -ErrorAction SilentlyContinue
        if (-not $item) { continue }
        if ($item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw "Refusing to remove $path, which is not a regular file"
        }
        try { Remove-Item -LiteralPath $path -Force }
        catch { throw "Could not remove $path (is crackdown.exe still running?): $($_.Exception.Message)" }
        Write-Host "Removed $name ($($mixed[$name]) runtime) from the $Config output"
        $removed.Add($name)
    }
    return $removed.ToArray()
}

# Makes the folder next to crackdown.exe hold the installed DLLs of $Config and none of another configuration.
function Update-RexglueStaging($Layout, [string]$BuildDir, [string]$Config) {
    $null = Remove-RexglueMixedStaging $Layout $BuildDir $Config
    Sync-RexglueStaging $Layout $BuildDir $Config
}

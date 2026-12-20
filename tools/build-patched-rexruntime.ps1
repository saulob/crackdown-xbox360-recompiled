<#
.SYNOPSIS
  Builds the ReXGlue runtime (the modular libraries of v0.12.0, or rexruntime and the Xenos GPU plugin of v0.10.0) from
  the pinned SDK source with the patches in patches\rexglue-sdk, and installs the requested
  configuration into tools\rexglue\win-amd64.

.DESCRIPTION
  tools\build.ps1 runs this by itself when the installed files are not current. Run it by hand only to diagnose
  (-Check) or to put the stock release files back (-Restore). With no patches the installed files are the stock
  release, and no build is needed.

.EXAMPLE
  .\tools\build-patched-rexruntime.ps1           # build and install the patched files
  .\tools\build-patched-rexruntime.ps1 -Check    # report whether the installed files are current
  .\tools\build-patched-rexruntime.ps1 -Check -Staged build   # also require the DLLs in a build folder to be those files
  .\tools\build-patched-rexruntime.ps1 -Check -Staged "$PWD\build" -Reconcile   # first remove other configurations' DLLs and restage
  .\tools\build-patched-rexruntime.ps1 -Restore  # put the stock release files back
  .\tools\build-patched-rexruntime.ps1 -PrepareSource   # reset the source workspace to the pinned commit and apply the Windows series, only when it is not that already
  .\tools\build-patched-rexruntime.ps1 -Codegen  # build the codegen tool from the codegen patches (tools\codegen.ps1 runs this)
#>
param(
    [string]$WorkDir,  # ReXGlue source and build folder; default: out\rexglue-sdk-<version>-<commit>, fetched by the build
    [switch]$Check,
    [string]$Staged,  # with -Check: a build folder whose DLLs must be the installed ones
    [switch]$Reconcile,  # with -Check -Staged: first delete the other configurations' runtime DLLs there and restage the installed ones
    [switch]$Restore,
    [switch]$Codegen,
    [switch]$PrepareSource,  # only make the source workspace this platform's patched tree; builds nothing, needs no compiler
    [ValidateSet('Debug', 'RelWithDebInfo', 'Release')]
    [string]$Config = 'RelWithDebInfo',
    [int]$Jobs = 0
)
$ErrorActionPreference = 'Stop'

$Root = Split-Path $PSScriptRoot -Parent
. (Join-Path $PSScriptRoot 'build-common.ps1')
. (Join-Path $PSScriptRoot 'rexruntime-patch.ps1')
. (Join-Path $PSScriptRoot 'codegen-inputs.ps1')
$Layout = Get-RexglueLayout $Root $Config
if (-not (Test-Path -LiteralPath $Layout.SdkConfigDir)) { throw 'Missing tools\rexglue (run tools\codegen.ps1 first)' }

function Invoke-Native([string]$What, [scriptblock]$Command) {
    & $Command
    if ($LASTEXITCODE) { throw "$What failed ($LASTEXITCODE)" }
}

# Windows checks out libmspack's symlinks as text files; the build needs the files they point to.
function Repair-SymlinkCopies([string]$Folder) {
    if (-not (Test-Path -LiteralPath $Folder -PathType Container)) { return }
    foreach ($line in (git -C $Folder ls-files -s)) {
        if ($line -notmatch '^120000 \S+ \d\t(.+)$') { continue }
        $file = Join-Path $Folder $Matches[1]
        $item = Get-Item -LiteralPath $file
        if ($item.LinkType -or $item.Length -gt 260) { continue }
        $target = Join-Path (Split-Path $file) (Get-Content -LiteralPath $file -Raw).Trim()
        if (Test-Path -LiteralPath $target -PathType Leaf) { Copy-Item -LiteralPath $target $file -Force }
    }
}

function Initialize-RexglueSource($Layout, $Workspace, $Patches) {
    $baseline = $Layout.Baseline
    $Src = $Workspace.Path
    $problem = Get-SdkWorkspaceProblem $Workspace $baseline
    if ($problem) { throw $problem }
    if ($Workspace.State -ne 'ready') {
        Write-Host "Fetching ReXGlue $($baseline['SDK_TAG']) from $($baseline['SDK_REPO']) into $Src (network)..."
        New-Item -ItemType Directory -Force (Split-Path $Src) | Out-Null
        Invoke-Native 'git clone' { git clone --branch $baseline['SDK_TAG'] --depth 1 --recurse-submodules --shallow-submodules --jobs 8 $baseline['SDK_REPO'] $Src }
        $commit = Get-SdkWorkspaceHead $Src
        if ($commit -ne $baseline['SDK_COMMIT']) {
            throw "$($baseline['SDK_REPO']) $($baseline['SDK_TAG']) is $commit; expected $($baseline['SDK_COMMIT']). $Src was left as fetched."
        }
    }
    $series = Get-SdkPatchSeriesStamp $baseline $Patches
    if (Test-SdkWorkspacePatched $Src $series) {
        Write-Host "ReXGlue source $Src already has the patch series applied"
        return
    }
    Assert-SdkWorkspaceResettable $Src
    $times = Get-SdkWorkspaceFileTimes $Src
    New-Item -ItemType Directory -Force (Split-Path (Get-SdkWorkspaceStampPath $Src)) | Out-Null
    [IO.File]::WriteAllText((Get-SdkWorkspaceStampPath $Src), 'incomplete')
    # The build tree lives in out\ and is kept; everything else untracked or modified is reset to the pinned commit.
    Invoke-Native 'git checkout' { git -C $Src checkout -- . }
    # Patches reach into submodule files (SDL3, glslang), which the checkout above does not reset.
    Invoke-Native 'git submodule update' { git -C $Src submodule --quiet update --init --recursive --force --depth 1 }
    Invoke-Native 'git submodule clean' { git -C $Src submodule foreach --quiet --recursive 'git clean -fdq' }
    Invoke-Native 'git clean' { git -C $Src clean -fdq -e out }
    $drift = @(Get-SdkSubmoduleDrift $Src)
    if ($drift.Count) { throw "$Src does not hold the submodules ReXGlue $($baseline['SDK_TAG']) pins: $($drift -join ', ')" }
    Repair-SymlinkCopies (Join-Path $Src 'thirdparty\libmspack')
    foreach ($patch in $Patches) {
        & git -C $Src apply --check $patch.Path
        if ($LASTEXITCODE) { throw "patches\rexglue-sdk\$($patch.Name) no longer applies to ReXGlue $($baseline['SDK_TAG'])" }
        Invoke-Native "git apply $($patch.Name)" { git -C $Src apply $patch.Path }
    }
    Restore-SdkWorkspaceFileTimes $times
    Write-SdkWorkspaceStamp $Src $series
}

function Build-RexglueRuntime($Layout, [string]$Src, $Toolchain, [int]$Jobs) {
    $targets = @(Get-RexglueBuildTargets $Layout)
    $extra = @('-DREXGLUE_BUILD_TESTS=OFF')
    $flags = "$RexglueRuntimeBuildFlags -ffile-prefix-map=$($Src.Replace('\', '/'))=."
    $pgo = Get-RexglueRuntimePgo $Layout.Root
    $parallel = @(if ($Jobs -gt 0) { '--parallel', $Jobs } else { '--parallel' })
    Push-Location $Src
    try {
        Invoke-Native 'ReXGlue configure' {
            & $Toolchain.CMake --preset $RexglueRuntimePreset `
                "-DCMAKE_C_COMPILER:FILEPATH=$($Toolchain.Clang)" "-DCMAKE_CXX_COMPILER:FILEPATH=$($Toolchain.ClangXX)" `
                "-DCMAKE_LINKER:FILEPATH=$($Toolchain.LldLink)" "-DCMAKE_MAKE_PROGRAM:FILEPATH=$($Toolchain.Ninja)" `
                "-DCMAKE_C_FLAGS=$flags" "-DCMAKE_CXX_FLAGS=$flags" `
                "-DREXGPU_PGO_USE=$($pgo.Profile.Replace('\', '/'))" @extra
        }
        foreach ($config in @($Layout.Config)) {
            Invoke-Native "ReXGlue build ($config)" {
                & $Toolchain.CMake --build "out/build/$RexglueRuntimePreset" --config $config --target $targets @parallel
            }
        }
    } finally { Pop-Location }
}

function Build-RexglueCodegen($Layout, [string]$Src, $Toolchain, [int]$Jobs, [string]$Dest) {
    $flags = "$RexglueRuntimeBuildFlags -ffile-prefix-map=$($Src.Replace('\', '/'))=."
    $parallel = @(if ($Jobs -gt 0) { '--parallel', $Jobs } else { '--parallel' })
    Push-Location $Src
    try {
        Invoke-Native 'ReXGlue configure' {
            & $Toolchain.CMake --preset $RexglueRuntimePreset `
                "-DCMAKE_C_COMPILER:FILEPATH=$($Toolchain.Clang)" "-DCMAKE_CXX_COMPILER:FILEPATH=$($Toolchain.ClangXX)" `
                "-DCMAKE_LINKER:FILEPATH=$($Toolchain.LldLink)" "-DCMAKE_MAKE_PROGRAM:FILEPATH=$($Toolchain.Ninja)" `
                "-DCMAKE_C_FLAGS=$flags" "-DCMAKE_CXX_FLAGS=$flags"
        }
        Invoke-Native 'ReXGlue codegen build' {
            & $Toolchain.CMake --build "out/build/$RexglueRuntimePreset" --config Release --target rexglue @parallel
        }
    } finally { Pop-Location }
    $destDir = Split-Path $Dest
    New-Item -ItemType Directory -Force $destDir | Out-Null
    # rexglue.exe imports the runtime, so the matching build goes next to it. The exe goes last: it marks the install.
    foreach ($name in @(Get-RexglueCodegenFiles $Layout)) {
        $built = Join-Path $Src "out\win-amd64\Release\$name"
        if (-not (Test-Path -LiteralPath $built -PathType Leaf)) { throw "ReXGlue build output is missing: $built" }
        $target = Join-Path $destDir $name
        Copy-Item -LiteralPath $built -Destination "$target.tmp" -Force
        if ((Get-FileSha256 "$target.tmp") -ne (Get-FileSha256 $built)) { throw "The copy of $name does not match its build output" }
        Move-InstalledFile "$target.tmp" $target
    }
    Write-Host "Patched ReXGlue codegen installed: $Dest"
}

# The build outputs of every managed file, checked against the stock files and for embedded build paths.
function Get-RexglueBuiltFiles($Layout, [string]$Src) {
    $built = @{}
    foreach ($file in @(Get-RexglueManagedFiles $Layout)) {
        $path = Join-Path $Src ('out\win-amd64\{0}\{1}' -f $file.Config, (Split-Path $file.Leaf -Leaf))
        if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { throw "ReXGlue build output is missing: $path" }
        $stock = $Layout.Baseline["SHA256_$($file.Leaf)"]
        if ($file.IsRuntime -and (Get-FileSha256 $path) -eq $stock) {
            throw "$($file.Leaf) came out identical to the stock release; the patch was not built in"
        }
        $built[$file.Leaf] = $path
    }
    foreach ($file in @(Get-RexglueManagedFiles $Layout | Where-Object { $_.Config -eq 'Release' -and $_.Leaf -like 'bin/*' })) {
        $text = [Text.Encoding]::GetEncoding(28591).GetString([IO.File]::ReadAllBytes($built[$file.Leaf]))
        foreach ($needle in @($Src, $Src.Replace('\', '/'))) {
            if ($text.IndexOf($needle, [StringComparison]::OrdinalIgnoreCase) -ge 0) {
                throw "$(Split-Path $file.Leaf -Leaf) embeds the build folder"
            }
        }
    }
    return $built
}

function Install-RexglueRuntime($Layout, [string]$Src, $Built, $Inputs) {
    foreach ($file in @(Get-RexglueManagedFiles $Layout)) {
        $dest = Join-Path $Layout.SdkDir $file.Leaf
        Copy-Item -LiteralPath $Built[$file.Leaf] -Destination "$dest.tmp" -Force
        if ((Get-FileSha256 "$dest.tmp") -ne (Get-FileSha256 $Built[$file.Leaf])) {
            throw "The copy of $($file.Leaf) does not match its build output"
        }
        Move-InstalledFile "$dest.tmp" $dest
    }
    # The headers the patches change, so the project compiles against what the runtime was built with.
    foreach ($leaf in @(Get-RexglueHeaderLeaves $Layout)) {
        $source = Join-Path $Src $leaf
        $dest = Join-Path $Layout.SdkDir $leaf
        if (-not (Test-Path -LiteralPath $source -PathType Leaf)) { throw "The patched header is missing in the source tree: $leaf" }
        New-Item -ItemType Directory -Force (Split-Path $dest) | Out-Null
        Copy-Item -LiteralPath $source -Destination "$dest.tmp" -Force
        Move-InstalledFile "$dest.tmp" $dest
    }
    Write-RexglueStamp $Layout $Inputs
    $problems = @(Get-RexglueInstallProblems $Layout 'patched')
    if ($problems.Count) { throw "The installed runtime does not match patches\rexglue-sdk: $($problems -join '; ')" }
    Write-Host "Patched ReXGlue runtime installed ($(Get-RexglueSummary $Layout))."
}

if ($Check) {
    if ($Reconcile -and -not $Staged) { throw '-Reconcile needs -Staged' }
    $problems = @(Get-RexglueInstallProblems $Layout)
    if ($Staged) {
        if ($Reconcile -and -not $problems.Count) { Update-RexglueStaging $Layout $Staged $Config }
        $problems += @(Get-RexglueStagingProblems $Layout $Staged $Config)
    }
    foreach ($problem in $problems) { Write-Host "  $problem" -ForegroundColor Red }
    if ($problems.Count) { exit 1 }
    Write-Host "ReXGlue patches: current ($(Get-RexglueSummary $Layout))"
    exit 0
}

$patches = @(Get-RexglueRuntimePatches $Layout.PatchDir)
$workspace = Resolve-SdkWorkspace $Root $Layout.Baseline $WorkDir
$src = $workspace.Path
Write-Host "ReXGlue source: $src ($($workspace.Origin), $($workspace.State))"

if ($PrepareSource) {
    Initialize-RexglueSource $Layout $workspace $patches
    exit 0
}

if ($Codegen) {
    $identity = Get-CodegenToolIdentity $Root
    if ($identity -eq 'stock') { throw "No patch in patches\rexglue-sdk changes the codegen tool" }
    $toolchain = Get-BuildToolchain
    Import-BuildEnvironment $toolchain
    Initialize-RexglueSource $Layout $workspace $patches
    Build-RexglueCodegen $Layout $src $toolchain $Jobs (Get-PatchedCodegenPath $Root $identity)
    exit 0
}

if ($Restore -or -not $patches.Count) {
    Install-StockRexglueRuntime $Layout
    exit 0
}

$toolchain = Get-BuildToolchain
$inputs = Get-RexglueRuntimeInputs $Layout 'patched'
Import-BuildEnvironment $toolchain
Remove-Item -LiteralPath $Layout.StampFile -ErrorAction SilentlyContinue
Initialize-RexglueSource $Layout $workspace $patches
Build-RexglueRuntime $Layout $src $toolchain $Jobs
Install-RexglueRuntime $Layout $src (Get-RexglueBuiltFiles $Layout $src) $inputs

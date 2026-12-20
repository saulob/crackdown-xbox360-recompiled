# Regression tests for the staging reconciliation: switching one build folder between Release and RelWithDebInfo removes
# the other configuration's runtime DLLs, restages the installed ones, keeps every other file, and never touches a folder
# outside the repository's CMake build folders. Everything runs in isolated temporary folders.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
. (Join-Path $PSScriptRoot '..\tools\build-common.ps1')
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

function Write-Utf8([string]$Path, [string]$Text) {
    $parent = Split-Path -Parent $Path
    if ($parent -and -not (Test-Path -LiteralPath $parent -PathType Container)) {
        New-Item -ItemType Directory -Force -Path $parent | Out-Null
    }
    [IO.File]::WriteAllText($Path, $Text, (New-Object Text.UTF8Encoding $false))
}

function Test-Refused([scriptblock]$Action, [string]$Pattern) {
    try { & $Action } catch { return ($_.Exception.Message -match $Pattern) }
    return $false
}

function New-StagingFixture([string]$Tree) {
    $sdk = Join-Path $Tree 'tools\rexglue\win-amd64'
    $patches = Join-Path $Tree 'patches\rexglue-sdk'
    New-Item -ItemType Directory -Force -Path (Join-Path $sdk 'bin'), $patches | Out-Null
    $baseline = @('SDK_VERSION=0.15.0', 'SDK_TAG=v0.15.0', 'SDK_COMMIT=0', 'SDK_REPO=x', 'SDK_RUNTIME_LAYOUT=modular',
        'SDK_WINDOWS_MODULES=rexbase,rexkernel,SDL3,TracyClient', 'SDK_WINDOWS_IMPORT_LIBS=rexbase',
        'SDK_WINDOWS_STATIC_LIBS=rexxenos', 'SDK_WINDOWS_PATCHED_MODULES=rexbase', 'SDK_RELEASE_OMITS=TracyClient')
    Write-Utf8 (Join-Path $patches 'baseline.env') (($baseline -join "`n") + "`n")
    $layout = Get-RexglueLayout $Tree 'Release'
    foreach ($config in @('Debug', 'RelWithDebInfo', 'Release')) {
        foreach ($name in @(Get-RexglueStagedNames $config $layout)) { Write-Utf8 (Join-Path $sdk "bin\$name") "SDK-$name" }
    }
    Write-Utf8 (Join-Path $sdk 'lib\rexbase.lib') 'SDK-rexbase.lib'
    Write-Utf8 (Join-Path $sdk 'lib\rexxenos.lib') 'SDK-rexxenos.lib'
    foreach ($file in @(Get-RexglueManagedFiles $layout)) {
        $baseline += "SHA256_$($file.Leaf)=$(Get-TextSha256 ([IO.File]::ReadAllText((Join-Path $sdk $file.Leaf))))"
    }
    Write-Utf8 (Join-Path $patches 'baseline.env') (($baseline -join "`n") + "`n")
    $layout = Get-RexglueLayout $Tree 'Release'
    Write-Utf8 (Join-Path $sdk 'lib\cmake\rexglue\rexglueConfigVersion.cmake') "set(PACKAGE_VERSION `"0.15.0`")`n"
    Write-Utf8 (Join-Path $sdk 'lib\cmake\rexglue\rexglueConfig.cmake') "set(REXGLUE_VERSION_STRING `"0.15.0`")`n"
    Write-Utf8 (Join-Path $sdk 'include\rex\version.h') "#define REXGLUE_VERSION_STRING `"0.15.0`"`n"
    return $layout
}

function New-BuildFolder([string]$Path, [string]$Config, $Layout) {
    New-Item -ItemType Directory -Force -Path $Path | Out-Null
    Write-Utf8 (Join-Path $Path 'CMakeCache.txt') "CMAKE_BUILD_TYPE:STRING=$Config`n"
    Write-Utf8 (Join-Path $Path 'crackdown.exe') 'EXE'
    Write-Utf8 (Join-Path $Path 'crackdown.toml') 'settings'
    Write-Utf8 (Join-Path $Path 'user_data\saves\profile.bin') 'SAVE'
    Write-Utf8 (Join-Path $Path 'logs\session.log') 'LOG'
    Write-Utf8 (Join-Path $Path 'nvngx_dlss.dll') 'DLSS'
    Write-Utf8 (Join-Path $Path 'rexbaserd.pdb') 'PDB'
    Write-Utf8 (Join-Path $Path 'rexruntime.dll') 'LEGACY-V0.10'
    foreach ($name in @(Get-RexglueStagedNames $Config $Layout)) { Write-Utf8 (Join-Path $Path $name) "SDK-$name" }
}

function Get-DllNames([string]$Folder) {
    return @(Get-ChildItem -LiteralPath $Folder -Filter '*.dll' -File | ForEach-Object Name | Sort-Object)
}

$preserved = @('crackdown.exe', 'crackdown.toml', 'CMakeCache.txt', 'nvngx_dlss.dll', 'rexbaserd.pdb', 'rexruntime.dll',
    'user_data\saves\profile.bin', 'logs\session.log')

$tempRoot = [IO.Path]::GetTempPath()
$work = Assert-SafeIsolatedPath (Join-Path $tempRoot "crackdown-staging-reconcile-$PID") $tempRoot $repoRoot
New-Item -ItemType Directory -Force -Path $work | Out-Null

try {
    $tree = Assert-SafeIsolatedPath (Join-Path $work 'tree') $work $repoRoot
    $layout = New-StagingFixture $tree
    $build = Join-Path $tree 'build'

    # Release -> RelWithDebInfo -> Release in one folder.
    New-BuildFolder $build 'Release' $layout
    Check (@(Get-RexglueStagingProblems $layout $build 'Release').Count -eq 0) 'a Release folder passes the Release staging check'
    Check ((@(Get-RexglueStagingProblems $layout $build 'RelWithDebInfo') -join ' ') -match 'mixed configuration artifact') 'the unreconciled switch is still reported as mixed'

    $removed = @(Remove-RexglueMixedStaging $layout $build 'RelWithDebInfo')
    Check (($removed -join ',') -ceq 'rexbase.dll,rexkernel.dll,SDL3.dll') 'only the Release runtime DLLs are removed for RelWithDebInfo'
    Update-RexglueStaging $layout $build 'RelWithDebInfo'
    Check (@(Get-RexglueStagingProblems $layout $build 'RelWithDebInfo').Count -eq 0) 'RelWithDebInfo staging passes after the switch'
    Check ((Get-DllNames $build) -contains 'rexbaserd.dll' -and (Get-DllNames $build) -contains 'TracyClientrd.dll' -and (Get-DllNames $build) -notcontains 'rexbase.dll') 'the switch leaves the RelWithDebInfo set'
    foreach ($leaf in $preserved) { Check (Test-Path -LiteralPath (Join-Path $build $leaf) -PathType Leaf) "the switch keeps $leaf" }

    Write-Utf8 (Join-Path $build 'TracyClientrd.dll') 'STALE-OLD-TRACY'
    Write-Utf8 (Join-Path $build 'rexbaserd.dll') 'STALE-OLD-BASE'
    Remove-Item -LiteralPath (Join-Path $build 'rexkernelrd.dll') -Force
    Write-Utf8 (Join-Path $build 'rexbased.dll') 'DEBUG-LEFTOVER'
    Update-RexglueStaging $layout $build 'Release'
    Check (@(Get-RexglueStagingProblems $layout $build 'Release').Count -eq 0) 'RelWithDebInfo -> Release leaves a clean Release folder'
    Check (((Get-DllNames $build) -join ',') -ceq 'nvngx_dlss.dll,rexbase.dll,rexkernel.dll,rexruntime.dll,SDL3.dll') 'the Release folder holds the Release runtime and the unrelated DLLs only'
    foreach ($leaf in $preserved) { Check (Test-Path -LiteralPath (Join-Path $build $leaf) -PathType Leaf) "the way back keeps $leaf" }
    Check ([IO.File]::ReadAllText((Join-Path $build 'user_data\saves\profile.bin')) -ceq 'SAVE') 'the way back keeps the saves untouched'

    # A stale expected DLL is replaced by the installed one; an identical one keeps its timestamp.
    Write-Utf8 (Join-Path $build 'rexbase.dll') 'STALE-RELEASE-BASE'
    Update-RexglueStaging $layout $build 'Release'
    Check ([IO.File]::ReadAllText((Join-Path $build 'rexbase.dll')) -ceq 'SDK-rexbase.dll') 'a stale expected DLL is replaced by the installed one'
    $kernel = Join-Path $build 'rexkernel.dll'
    $stamp = [DateTime]::UtcNow.AddSeconds(-40)
    (Get-Item -LiteralPath $kernel).LastWriteTimeUtc = $stamp
    Update-RexglueStaging $layout $build 'Release'
    Check ((Get-Item -LiteralPath $kernel).LastWriteTimeUtc -eq $stamp) 'a second reconcile leaves identical DLLs and their timestamps alone'
    Check (@(Remove-RexglueMixedStaging $layout $build 'Release').Count -eq 0) 'a second reconcile removes nothing'

    # The reconciliation does not replace the runtime and fingerprint validation.
    Write-RexglueStamp $layout (Get-RexglueRuntimeInputs $layout 'stock')
    Write-Utf8 (Join-Path $layout.SdkDir 'bin\rexbase.dll') 'CHANGED-AFTER-INSTALL'
    Update-RexglueStaging $layout $build 'Release'
    Check ((@(Get-RexglueInstallProblems $layout 'stock') -join ' ') -match 'rexbase.dll was replaced or modified') 'a runtime changed after install is still rejected after a reconcile'
    Write-Utf8 (Join-Path $layout.SdkDir 'bin\rexbase.dll') 'SDK-rexbase.dll'
    Check ([IO.File]::ReadAllText((Join-Path $build 'rexbase.dll')) -ceq 'CHANGED-AFTER-INSTALL') 'the reconcile restages what the SDK folder holds'
    Update-RexglueStaging $layout $build 'Release'

    # Release holds no Tracy client of any configuration.
    Write-Utf8 (Join-Path $build 'TracyClientrd.dll') 'TRACY'
    Write-Utf8 (Join-Path $build 'TracyClientd.dll') 'TRACY'
    Update-RexglueStaging $layout $build 'Release'
    Check ((Get-DllNames $build) -notcontains 'TracyClientrd.dll' -and (Get-DllNames $build) -notcontains 'TracyClientd.dll') 'stale Tracy clients leave a Release folder'

    # Refusals: nothing is deleted outside a CMake build folder inside the repository.
    $victims = @{}
    function Add-Victim([string]$Folder) {
        New-Item -ItemType Directory -Force -Path $Folder | Out-Null
        Write-Utf8 (Join-Path $Folder 'rexbaserd.dll') 'VICTIM'
        Write-Utf8 (Join-Path $Folder 'CMakeCache.txt') 'cache'
        $victims[$Folder] = $true
    }
    $outside = Assert-SafeIsolatedPath (Join-Path $work 'outside-build') $work $repoRoot
    $notBuild = Join-Path $tree 'plain'
    $gitDir = Join-Path $tree '.git\worktree'
    $claudeDir = Join-Path $tree '.claude\cache'
    $sdkBin = Join-Path $layout.SdkDir 'bin'
    Add-Victim $outside
    Add-Victim $gitDir
    Add-Victim $claudeDir
    New-Item -ItemType Directory -Force -Path $notBuild | Out-Null
    Write-Utf8 (Join-Path $notBuild 'rexbaserd.dll') 'VICTIM'
    Write-Utf8 (Join-Path $sdkBin 'CMakeCache.txt') 'cache'
    Write-Utf8 (Join-Path $tree 'CMakeCache.txt') 'cache'

    Check (Test-Refused { Update-RexglueStaging $layout '' 'Release' } 'path is empty') 'an empty folder is refused'
    Check (Test-Refused { Update-RexglueStaging $layout '   ' 'Release' } 'path is empty') 'a blank folder is refused'
    Check (Test-Refused { Update-RexglueStaging $layout 'build' 'Release' } 'not absolute') 'a relative folder is refused'
    Check (Test-Refused { Update-RexglueStaging $layout $tree 'Release' } 'outside the repository') 'the repository root is refused'
    Check (Test-Refused { Update-RexglueStaging $layout (Split-Path $tree -Parent) 'Release' } 'outside the repository') 'an ancestor of the repository is refused'
    Check (Test-Refused { Update-RexglueStaging $layout $outside 'Release' } 'outside the repository') 'a folder outside the repository is refused'
    Check (Test-Refused { Update-RexglueStaging $layout $gitDir 'Release' } 'protected folder') 'a folder inside .git is refused'
    Check (Test-Refused { Update-RexglueStaging $layout $claudeDir 'Release' } 'protected folder') 'a folder inside .claude is refused'
    Check (Test-Refused { Update-RexglueStaging $layout $sdkBin 'Release' } 'SDK folder') 'the SDK folder is refused'
    Check (Test-Refused { Update-RexglueStaging $layout (Join-Path $tree 'tools') 'Release' } 'SDK folder') 'an ancestor of the SDK folder is refused'
    Check (Test-Refused { Update-RexglueStaging $layout $notBuild 'Release' } 'not a CMake build folder') 'a folder without CMakeCache.txt is refused'
    Check (Test-Refused { Update-RexglueStaging $layout (Join-Path $tree 'missing') 'Release' } 'not a CMake build folder') 'a missing folder is refused'
    foreach ($victim in @($victims.Keys) + @($notBuild)) {
        Check ([IO.File]::ReadAllText((Join-Path $victim 'rexbaserd.dll')) -ceq 'VICTIM') "a refused folder is left alone: $(Split-Path $victim -Leaf)"
    }

    $target = Join-Path $work 'link-target'
    New-Item -ItemType Directory -Force -Path $target | Out-Null
    Write-Utf8 (Join-Path $target 'CMakeCache.txt') 'cache'
    Write-Utf8 (Join-Path $target 'rexbaserd.dll') 'VICTIM'
    $linked = Join-Path $tree 'linked-build'
    New-Item -ItemType Junction -Path $linked -Target $target | Out-Null
    Check (Test-Refused { Update-RexglueStaging $layout $linked 'Release' } 'behind a link') 'a build folder that is a junction is refused'
    Check ([IO.File]::ReadAllText((Join-Path $target 'rexbaserd.dll')) -ceq 'VICTIM') 'the target of a refused junction is left alone'
    (Get-Item -LiteralPath $linked -Force).Delete()

    $inner = Join-Path $work 'inner-target'
    New-Item -ItemType Directory -Force -Path $inner | Out-Null
    Write-Utf8 (Join-Path $inner 'keep.txt') 'KEEP'
    $folderCase = Join-Path $tree 'folder-build'
    New-BuildFolder $folderCase 'Release' $layout
    New-Item -ItemType Junction -Path (Join-Path $folderCase 'rexbaserd.dll') -Target $inner | Out-Null
    Check (Test-Refused { Update-RexglueStaging $layout $folderCase 'Release' } 'not a regular file') 'a junction named like a runtime DLL is refused'
    Check ((Test-Path -LiteralPath (Join-Path $inner 'keep.txt')) -and (Test-Path -LiteralPath (Join-Path $folderCase 'crackdown.exe'))) 'a refused entry deletes nothing else'
    (Get-Item -LiteralPath (Join-Path $folderCase 'rexbaserd.dll') -Force).Delete()

    # The entry points: strict checks stay strict, only the build paths reconcile.
    $patchedScript = [IO.File]::ReadAllText((Join-Path $repoRoot 'tools\build-patched-rexruntime.ps1'))
    $cmake = [IO.File]::ReadAllText((Join-Path $repoRoot 'CMakeLists.txt'))
    $buildScript = [IO.File]::ReadAllText((Join-Path $repoRoot 'tools\build.ps1'))
    Check ($patchedScript.Contains('-Reconcile needs -Staged')) 'the checker refuses -Reconcile without -Staged'
    Check ($cmake.Contains('-Reconcile -Staged') -and $cmake.Contains('--reconcile-staged')) 'the CMake staging target reconciles on Windows and Linux'
    Check ($buildScript.Contains('Update-RexglueStaging $Layout $BuildDir $Config')) 'build.ps1 reconciles the staging after the build'
    foreach ($strict in @('tools\package-release.ps1', 'tools\test-release-check.ps1', 'tools\package-linux.sh')) {
        Check (-not ([IO.File]::ReadAllText((Join-Path $repoRoot $strict)) -match 'econcile')) "$strict keeps the strict staging check"
    }
    Check (-not ($buildScript -match 'Sync-RexglueStaging')) 'build.ps1 has no staging path that skips the reconcile'

    # Linux counterpart, run when a POSIX shell is available.
    $bash = Get-Command bash -ErrorAction SilentlyContinue
    if ($bash) {
        $linuxTest = Join-Path $PSScriptRoot 'staging_reconcile_tests.sh'
        # Windows PowerShell 5.1 raises the stderr of a native command as an error when its own stderr is redirected, whatever 2>$null says.
        $bashRoot = $null
        $savedPreference = $ErrorActionPreference
        $ErrorActionPreference = 'Continue'
        try { $bashRoot = (& $bash.Source -c 'cygpath -u "$1"' _ $PSScriptRoot 2>$null) } finally { $ErrorActionPreference = $savedPreference }
        if ($LASTEXITCODE -eq 0 -and $bashRoot) {
            $linuxOutput = @(& $bash.Source "$bashRoot/staging_reconcile_tests.sh" 2>&1)
            $linuxCode = $LASTEXITCODE
            foreach ($line in $linuxOutput) { if ("$line" -match '^FAIL ') { Write-Output "$line" } }
            Check ($linuxCode -eq 0) "tests/staging_reconcile_tests.sh passes ($($linuxOutput | Select-Object -Last 1))"
        }
    }
} finally {
    $safeClean = Assert-SafeIsolatedPath $work $tempRoot $repoRoot
    foreach ($junction in @(Get-ChildItem -LiteralPath $safeClean -Recurse -Force -ErrorAction SilentlyContinue | Where-Object { $_.Attributes -band [IO.FileAttributes]::ReparsePoint })) {
        $junction.Delete()
    }
    if (Test-Path -LiteralPath $safeClean) { Remove-Item -LiteralPath $safeClean -Recurse -Force }
}

if ($failures -gt 0) {
    Write-Output "build_staging_reconcile_tests: FAILED ($checks checks, $failures failed)"
    exit 1
}
Write-Output "build_staging_reconcile_tests: passed ($checks checks)"
exit 0

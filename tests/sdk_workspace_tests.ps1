# Regression tests for the SDK source workspace resolver (tools\sdk-workspace.ps1, tools\rexglue-stack.sh) and the
# automatic runtime rebuild selection. Every checkout and tree lives in an isolated temporary folder outside the repository.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
. (Join-Path $PSScriptRoot '..\tools\build-common.ps1')
$script:BuildToolchain = $null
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

function New-GitCheckout([string]$Path, [string]$Content) {
    New-Item -ItemType Directory -Force -Path $Path | Out-Null
    Write-Utf8 (Join-Path $Path 'tracked.txt') $Content
    & git -C $Path init -q
    & git -C $Path add tracked.txt
    & git -C $Path -c user.name=test -c user.email=test@example.invalid commit -q -m $Content
    return "$(& git -C $Path rev-parse HEAD)".Trim()
}

function New-Baseline([string]$Version, [string]$Commit) {
    return [ordered]@{ SDK_VERSION = $Version; SDK_TAG = "v$Version"; SDK_COMMIT = $Commit }
}

function Resolves([scriptblock]$Block) {
    try { $null = & $Block; return $true } catch { return $false }
}

# Git Bash, never the WSL launcher in System32 or WindowsApps that a bare "bash" can resolve to on Windows.
function Get-GitBash {
    if ($env:OS -ne 'Windows_NT') {
        $found = Get-Command bash -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($found) { return $found.Source }
        return $null
    }
    $git = Get-Command git -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $git) { return $null }
    $root = Split-Path (Split-Path $git.Source -Parent) -Parent
    foreach ($base in $root, (Split-Path $root -Parent)) {
        foreach ($candidate in (Join-Path $base 'bin\bash.exe'), (Join-Path $base 'usr\bin\bash.exe')) {
            if ((Test-Path -LiteralPath $candidate -PathType Leaf) -and $candidate -notmatch '\\(Windows|WindowsApps)\\') { return $candidate }
        }
    }
    return $null
}

$tempRoot = [IO.Path]::GetTempPath()
$work = Assert-SafeIsolatedPath (Join-Path $tempRoot "crackdown-sdk-workspace-$PID") $tempRoot $repoRoot
New-Item -ItemType Directory -Force -Path $work | Out-Null
$savedSource = $env:CRACKDOWN_SDK_SOURCE
$env:CRACKDOWN_SDK_SOURCE = $null

try {
    $root = Join-Path $work 'repo'
    $out = Join-Path $root 'out'
    New-Item -ItemType Directory -Force -Path $out | Out-Null
    $olderSource = Join-Path $work 'older-upstream'
    $olderCommit = New-GitCheckout $olderSource 'older checkout'
    $olderName = "rexglue-sdk-0.14.0-$($olderCommit.Substring(0, 12))"
    $null = & git clone -q $olderSource (Join-Path $out $olderName)
    $pinnedSource = Join-Path $work 'pinned-upstream'
    $pinnedCommit = New-GitCheckout $pinnedSource 'pinned checkout'
    $pinned = New-Baseline '0.15.0' $pinnedCommit
    $pinnedName = "rexglue-sdk-0.15.0-$($pinnedCommit.Substring(0, 12))"
    $olderHead = { "$(& git -C (Join-Path $out $olderName) rev-parse HEAD)".Trim() }

    # An older SDK checkout present, the pinned baseline without a workspace yet.
    $selected = Resolve-SdkWorkspace $root $pinned
    Check ($selected.Path -eq (Join-Path $out $pinnedName) -and $selected.Origin -eq 'default' -and $selected.State -eq 'missing') 'the baseline gets its own versioned folder, not an older checkout'
    Check ((Get-SdkWorkspaceProblem $selected $pinned) -eq '') 'a missing workspace is not a problem: the build fetches into it'
    Check ((& $olderHead) -eq $olderCommit -and (Test-Path -LiteralPath (Join-Path $out "$olderName\tracked.txt"))) 'resolution leaves the older checkout untouched'
    Check ($null -eq (Get-ReadySdkWorkspace $root $pinned)) 'the test runner finds no ready workspace while only the older checkout exists'

    # Wrong commit.
    $explicitOlder = Resolve-SdkWorkspace $root $pinned "out\$olderName"
    $problem = Get-SdkWorkspaceProblem $explicitOlder $pinned
    Check ($explicitOlder.State -eq 'wrong-commit' -and $explicitOlder.Commit -eq $olderCommit) 'an older checkout selected for the baseline is rejected as the wrong commit'
    Check ($problem -match [regex]::Escape($pinnedCommit) -and $problem -match 'Nothing was changed' -and $problem -notmatch '(?i)delete') 'the rejection names the pinned commit and never tells the user to delete a folder'

    # Existing matching workspace, found without any override.
    $null = & git clone -q $pinnedSource (Join-Path $out $pinnedName)
    $matching = Resolve-SdkWorkspace $root $pinned
    Check ($matching.State -eq 'ready' -and $matching.Origin -eq 'default' -and $matching.Commit -eq $pinnedCommit) 'an existing matching workspace is reused'
    Check ((Get-ReadySdkWorkspace $root $pinned).Path -eq $matching.Path) 'the test runner selects the same workspace as the build'
    Check ((& $olderHead) -eq $olderCommit) 'the older checkout is still preserved beside the pinned workspace'

    # Explicit selections.
    $elsewhere = Join-Path $work 'elsewhere'
    $null = & git clone -q $pinnedSource $elsewhere
    $byWorkDir = Resolve-SdkWorkspace $root $pinned $elsewhere
    Check ($byWorkDir.Origin -eq 'WorkDir' -and $byWorkDir.Path -eq $elsewhere -and $byWorkDir.State -eq 'ready') 'an explicit WorkDir wins and is reused'
    $relative = Resolve-SdkWorkspace $root $pinned 'out\custom-workspace'
    Check ($relative.Path -eq (Join-Path $out 'custom-workspace') -and $relative.State -eq 'missing') 'a relative WorkDir resolves under the repository'
    $env:CRACKDOWN_SDK_SOURCE = $elsewhere
    $byEnv = Resolve-SdkWorkspace $root $pinned
    Check ($byEnv.Origin -eq 'CRACKDOWN_SDK_SOURCE' -and $byEnv.Path -eq $elsewhere) 'CRACKDOWN_SDK_SOURCE selects an existing workspace'
    Check ((Resolve-SdkWorkspace $root $pinned (Join-Path $work 'other')).Origin -eq 'WorkDir') 'WorkDir takes precedence over CRACKDOWN_SDK_SOURCE'
    Check ((Get-ReadySdkWorkspace $root $pinned).Path -eq $elsewhere) 'the test runner honors CRACKDOWN_SDK_SOURCE'
    $env:CRACKDOWN_SDK_SOURCE = (Join-Path $out $olderName)
    Check ((Resolve-SdkWorkspace $root $pinned).State -eq 'wrong-commit' -and $null -eq (Get-ReadySdkWorkspace $root $pinned)) 'an override at the wrong commit is rejected, not silently replaced by the default'
    $env:CRACKDOWN_SDK_SOURCE = $null

    # Foreign folder.
    $foreign = Join-Path $work 'foreign'
    Write-Utf8 (Join-Path $foreign 'notes.txt') 'not an sdk'
    $foreignWorkspace = Resolve-SdkWorkspace $root $pinned $foreign
    Check ($foreignWorkspace.State -eq 'foreign' -and (Get-SdkWorkspaceProblem $foreignWorkspace $pinned) -match 'Nothing was changed') 'a non-empty folder that is not a checkout is refused untouched'
    Check (Test-Path -LiteralPath (Join-Path $foreign 'notes.txt')) 'the foreign folder keeps its files'

    # A managed folder holding something else is skipped for a numbered sibling, with no override and nothing deleted.
    $root2 = Join-Path $work 'repo2'
    $out2 = Join-Path $root2 'out'
    $older2Commit = New-GitCheckout (Join-Path $out2 $olderName) 'older checkout'
    Write-Utf8 (Join-Path $out2 "$pinnedName\notes.txt") 'something else'
    $skipped = Resolve-SdkWorkspace $root2 $pinned
    Check ($skipped.Path -eq (Join-Path $out2 "$pinnedName-2") -and $skipped.State -eq 'missing' -and $skipped.Origin -eq 'default') 'a foreign managed folder is skipped for a numbered sibling'
    Check (Test-Path -LiteralPath (Join-Path $out2 "$pinnedName\notes.txt")) 'the skipped folder keeps its files'

    # Automatic acquisition: no override, an older checkout beside it, the pinned tag fetched and the patch series applied.
    Remove-Item -LiteralPath (Join-Path $out2 $pinnedName) -Recurse -Force
    & git -C $pinnedSource tag v0.15.0
    $acquire = [ordered]@{ SDK_VERSION = '0.15.0'; SDK_TAG = 'v0.15.0'; SDK_COMMIT = $pinnedCommit; SDK_REPO = ([Uri]$pinnedSource).AbsoluteUri }
    $patchFile = Join-Path $work 'acquire.patch'
    Write-Utf8 $patchFile "diff --git a/tracked.txt b/tracked.txt`n--- a/tracked.txt`n+++ b/tracked.txt`n@@ -1 +1 @@`n-pinned checkout`n\ No newline at end of file`n+pinned patched`n\ No newline at end of file`n"
    $patches = @([pscustomobject]@{ Name = 'acquire.patch'; Path = $patchFile })
    $builder = [Management.Automation.Language.Parser]::ParseFile((Join-Path $repoRoot 'tools\build-patched-rexruntime.ps1'), [ref]$null, [ref]$null)
    foreach ($name in 'Invoke-Native', 'Repair-SymlinkCopies', 'Initialize-RexglueSource') {
        . ([scriptblock]::Create(($builder.FindAll({ param($n) $n -is [Management.Automation.Language.FunctionDefinitionAst] -and $n.Name -eq $name }, $true) | Select-Object -First 1).Extent.Text))
    }
    $layout = [pscustomobject]@{ Baseline = $acquire }
    $fresh = Resolve-SdkWorkspace $root2 $acquire
    Check ($fresh.Path -eq (Join-Path $out2 $pinnedName) -and $fresh.State -eq 'missing') 'without any override the build targets the versioned folder'
    $null = Initialize-RexglueSource $layout $fresh $patches 6>&1
    $acquired = Resolve-SdkWorkspace $root2 $acquire
    Check ($acquired.State -eq 'ready' -and $acquired.Commit -eq $pinnedCommit) 'the pinned commit is fetched into the versioned folder automatically'
    Check ((Get-Content -LiteralPath (Join-Path $acquired.Path 'tracked.txt') -Raw).Trim() -eq 'pinned patched') 'the patch series is applied after the fetch'
    $stampFile = Get-SdkWorkspaceStampPath $acquired.Path
    Check (Test-Path -LiteralPath $stampFile) 'the applied series is recorded'
    $firstStamp = [IO.File]::GetLastWriteTimeUtc($stampFile)
    $null = Initialize-RexglueSource $layout $acquired $patches 6>&1
    Check ([IO.File]::GetLastWriteTimeUtc($stampFile) -eq $firstStamp) 'a second run with the same series does not reset or reapply'
    Write-Utf8 (Join-Path $acquired.Path 'tracked.txt') 'hand edit'
    $null = Initialize-RexglueSource $layout $acquired $patches 6>&1
    Check ((Get-Content -LiteralPath (Join-Path $acquired.Path 'tracked.txt') -Raw).Trim() -eq 'pinned patched') 'a modified workspace is restored to the patched state'
    Check ((Get-SdkWorkspaceHead (Join-Path $out2 $olderName)) -eq $older2Commit) 'the older checkout is untouched by the acquisition'

    $dependency = Join-Path $work 'dependency-upstream'
    $dependencyCommit = New-GitCheckout $dependency 'pinned dependency'
    $composite = Join-Path $work 'composite-upstream'
    $null = New-GitCheckout $composite 'pinned checkout'
    foreach ($setting in @(@('GIT_CONFIG_COUNT', '1'), @('GIT_CONFIG_KEY_0', 'protocol.file.allow'), @('GIT_CONFIG_VALUE_0', 'always'))) { [Environment]::SetEnvironmentVariable($setting[0], $setting[1]) }
    & git -C $composite submodule --quiet add ([Uri]$dependency).AbsoluteUri thirdparty/dep
    & git -C $composite -c user.name=test -c user.email=test@example.invalid commit -q -m 'add dependency'
    & git -C $composite tag v0.15.0
    $compositePin = [ordered]@{ SDK_VERSION = '0.15.0'; SDK_TAG = 'v0.15.0'; SDK_COMMIT = (Get-SdkWorkspaceHead $composite); SDK_REPO = ([Uri]$composite).AbsoluteUri }
    $compositeLayout = [pscustomobject]@{ Baseline = $compositePin }
    $compositePath = Join-Path $work 'composite'
    $prepare = { $null = Initialize-RexglueSource $compositeLayout (Resolve-SdkWorkspace $root2 $compositePin $compositePath) $patches 6>&1 }
    & $prepare
    $compositeSeries = Get-SdkPatchSeriesStamp $compositePin $patches
    $dep = Join-Path $compositePath 'thirdparty\dep'
    Check ((Get-SdkWorkspaceHead $dep) -eq $dependencyCommit -and (Test-SdkWorkspacePatched $compositePath $compositeSeries)) 'a fetched workspace holds the pinned dependency'
    Write-Utf8 (Join-Path $dep 'tracked.txt') 'another version'
    & git -C $dep -c user.name=test -c user.email=test@example.invalid commit -q -a -m 'another version'
    Check (-not (Test-SdkWorkspacePatched $compositePath $compositeSeries)) 'a dependency at another commit makes the workspace stale'
    Write-Utf8 (Join-Path $dep 'planted.h') 'planted'
    & $prepare
    Check ((Get-SdkWorkspaceHead $dep) -eq $dependencyCommit -and (Get-Content -LiteralPath (Join-Path $dep 'tracked.txt') -Raw) -eq 'pinned dependency') 'the dependency goes back to the pinned commit'
    Check (-not (Test-Path -LiteralPath (Join-Path $dep 'planted.h'))) 'a file added to a dependency is removed'
    $hand = Join-Path $work 'hand'
    & git clone -q --recurse-submodules ([Uri]$composite).AbsoluteUri $hand
    Write-Utf8 (Join-Path $hand 'tracked.txt') 'mine'
    $refused = $null
    try { $null = Initialize-RexglueSource $compositeLayout (Resolve-SdkWorkspace $root2 $compositePin $hand) $patches 6>&1 } catch { $refused = $_.Exception.Message }
    Check ($refused -match 'was not prepared by this build' -and (Get-Content -LiteralPath (Join-Path $hand 'tracked.txt') -Raw) -eq 'mine' -and -not (Test-Path -LiteralPath (Get-SdkWorkspaceStampPath $hand))) 'a hand-edited checkout is refused and keeps its edit'
    & git -C $hand checkout -- .
    Write-Utf8 (Join-Path $hand 'thirdparty\dep\tracked.txt') 'mine'
    $refused = $null
    try { $null = Initialize-RexglueSource $compositeLayout (Resolve-SdkWorkspace $root2 $compositePin $hand) $patches 6>&1 } catch { $refused = $_.Exception.Message }
    Check ($refused -match 'was not prepared by this build') 'a hand-edited dependency is refused'
    & git -C (Join-Path $hand 'thirdparty\dep') checkout -- .
    Write-Utf8 (Join-Path $compositePath 'tracked.txt') 'late edit'
    $said = (Initialize-RexglueSource $compositeLayout (Resolve-SdkWorkspace $root2 $compositePin $compositePath) $patches 6>&1 | Out-String)
    Check ($said -match 'Resetting the SDK workspace: 1 files differ') 'a reset of a prepared workspace says what it discards'
    foreach ($name in 'GIT_CONFIG_COUNT', 'GIT_CONFIG_KEY_0', 'GIT_CONFIG_VALUE_0') { [Environment]::SetEnvironmentVariable($name, $null) }
    $badPin = [ordered]@{ SDK_VERSION = '0.15.0'; SDK_TAG = 'v0.15.0'; SDK_COMMIT = ('c' * 40); SDK_REPO = $acquire.SDK_REPO }
    $badWorkspace = Resolve-SdkWorkspace $root2 $badPin
    Check (-not (Resolves { Initialize-RexglueSource ([pscustomobject]@{ Baseline = $badPin }) $badWorkspace $patches 6>&1 })) 'a fetch that does not land on the pinned commit fails'

    # Another baseline: another version and commit get another folder; the earlier ones stay.
    $future = New-Baseline '0.16.0' ('a' * 40)
    $futureWorkspace = Resolve-SdkWorkspace $root $future
    Check ($futureWorkspace.Path -eq (Join-Path $out 'rexglue-sdk-0.16.0-aaaaaaaaaaaa') -and $futureWorkspace.State -eq 'missing') 'another baseline selects a new versioned folder'
    Check ((Test-Path -LiteralPath (Join-Path $out $pinnedName)) -and (Test-Path -LiteralPath (Join-Path $out $olderName))) 'earlier SDK folders are preserved when the baseline moves'
    Check ((Get-SdkWorkspaceFolderName (New-Baseline '0.15.0' ('b' * 40))) -ne $pinnedName) 'two commits of one version never share a folder'

    # Unsafe workspace paths.
    foreach ($unsafe in @($root, $work, (Split-Path $root -Parent), 'C:\', (Join-Path $work '.git\ws'), (Join-Path $work '.claude\ws'), (Join-Path $work 'a\..\..'))) {
        Check (-not (Resolves { Resolve-SdkWorkspace $root $pinned $unsafe })) "an unsafe workspace is rejected: $unsafe"
    }
    Check (-not (Resolves { Resolve-SdkWorkspace $root $pinned ' ' })) 'an empty WorkDir is rejected'

    # Patch series stamp and incremental file times.
    $patchOne = Join-Path $work 'patches\0001-a.patch'
    $patchTwo = Join-Path $work 'patches\0002-b.patch'
    Write-Utf8 $patchOne "one`n"
    Write-Utf8 $patchTwo "two`n"
    $series = @([pscustomobject]@{ Name = '0001-a.patch'; Path = $patchOne })
    $stampA = Get-SdkPatchSeriesStamp $pinned $series
    $stampB = Get-SdkPatchSeriesStamp $pinned ($series + [pscustomobject]@{ Name = '0002-b.patch'; Path = $patchTwo })
    Check ($stampA -ne $stampB -and $stampA -eq (Get-SdkPatchSeriesStamp $pinned $series)) 'adding a patch changes the series stamp and the stamp is stable'
    $built = Join-Path $out $pinnedName
    Check (-not (Test-SdkWorkspacePatched $built $stampA)) 'a workspace without a stamp is not treated as patched'
    Write-Utf8 (Join-Path $built 'tracked.txt') 'patched content'
    Write-SdkWorkspaceStamp $built $stampA
    Check (Test-SdkWorkspacePatched $built $stampA) 'a stamped workspace is reused without applying the series again'
    Check (-not (Test-SdkWorkspacePatched $built $stampB)) 'a new patch makes the workspace stale'
    Write-Utf8 (Join-Path $built 'tracked.txt') 'edited by hand'
    Check (-not (Test-SdkWorkspacePatched $built $stampA)) 'a hand edit makes the workspace stale'
    $times = Get-SdkWorkspaceFileTimes $built
    $tracked = Join-Path $built 'tracked.txt'
    $oldTime = (Get-Item -LiteralPath $tracked).LastWriteTimeUtc
    Start-Sleep -Milliseconds 50
    & git -C $built checkout -- .
    Write-Utf8 $tracked 'edited by hand'
    Check ((Get-Item -LiteralPath $tracked).LastWriteTimeUtc -ne $oldTime) 'a rewrite changes the file time'
    Restore-SdkWorkspaceFileTimes $times
    Check ((Get-Item -LiteralPath $tracked).LastWriteTimeUtc -eq $oldTime) 'a file that comes out identical keeps its time, so the incremental build skips it'
    & git -C $built checkout -- .

    # Automatic runtime rebuild selection and configuration separation.
    $tree = Join-Path $work 'syn-tree'
    $sdk = Join-Path $tree 'tools\rexglue\win-amd64'
    $patchDir = Join-Path $tree 'patches\rexglue-sdk'
    New-Item -ItemType Directory -Force -Path (Join-Path $sdk 'bin'), (Join-Path $sdk 'lib\cmake\rexglue'), (Join-Path $sdk 'include\rex'), $patchDir | Out-Null
    $baselineLines = @("SDK_VERSION=0.15.0", "SDK_TAG=v0.15.0", "SDK_COMMIT=$pinnedCommit", 'SDK_REPO=x', 'SDK_RUNTIME_LAYOUT=modular',
        'SDK_WINDOWS_MODULES=rexbase', 'SDK_WINDOWS_IMPORT_LIBS=rexbase', 'SDK_WINDOWS_STATIC_LIBS=', 'SDK_WINDOWS_PATCHED_MODULES=rexbase',
        "SHA256_bin/rexbase.dll=$(Get-TextSha256 'STOCK')", "SHA256_lib/rexbase.lib=$(Get-TextSha256 'STOCKLIB')", "SHA256_bin/rexbaserd.dll=$(Get-TextSha256 'STOCK')", "SHA256_lib/rexbaserd.lib=$(Get-TextSha256 'STOCKLIB')", 'SDK_RELEASE_OMITS=TracyClient')
    Write-Utf8 (Join-Path $patchDir 'baseline.env') (($baselineLines -join "`n") + "`n")
    Write-Utf8 (Join-Path $patchDir '0001-fix.patch') "diff --git a/src/kernel/x.cpp b/src/kernel/x.cpp`n"
    Write-Utf8 (Join-Path $sdk 'bin\rexbase.dll') 'PATCHED'
    Write-Utf8 (Join-Path $sdk 'lib\rexbase.lib') 'IMPLIB'
    Write-Utf8 (Join-Path $sdk 'lib\cmake\rexglue\rexglueConfigVersion.cmake') "set(PACKAGE_VERSION `"0.15.0`")`n"
    Write-Utf8 (Join-Path $sdk 'lib\cmake\rexglue\rexglueConfig.cmake') "set(REXGLUE_VERSION_STRING `"0.15.0`")`n"
    Write-Utf8 (Join-Path $sdk 'include\rex\version.h') "#define REXGLUE_VERSION_STRING `"0.15.0`"`n"
    $record = Join-Path $work 'builder-calls.txt'
    Write-Utf8 (Join-Path $tree 'tools\build-patched-rexruntime.ps1') "param([string]`$Config, [int]`$Jobs)`nAdd-Content -LiteralPath '$record' -Value `"Config=`$Config WorkDir=`$env:CRACKDOWN_SDK_SOURCE`"`nexit 0`n"
    $env:CRACKDOWN_SDK_SOURCE = $elsewhere
    foreach ($config in 'Release', 'RelWithDebInfo') {
        $layout = Get-RexglueLayout $tree $config
        Check (@(Get-RexglueInstallProblems $layout 'patched').Count -gt 0) "a runtime without a stamp is stale ($config)"
        $threw = $false
        try { Update-RexglueRuntime $layout } catch { $threw = $true }
        Check $threw "a builder that installs nothing leaves the runtime reported stale ($config)"
    }
    $calls = @(Get-Content -LiteralPath $record)
    Check ($calls.Count -eq 2 -and $calls[0] -match '^Config=Release ' -and $calls[1] -match '^Config=RelWithDebInfo ') 'each configuration triggers one rebuild of only that configuration'
    Check ($calls[0] -match [regex]::Escape($elsewhere)) 'the selected workspace reaches the automatic rebuild'
    $env:CRACKDOWN_SDK_SOURCE = $null

    # The Bash resolver of the Linux scripts answers the same way.
    $bashPath = Get-GitBash
    Check ($null -ne $bashPath) 'Git Bash is available for the Linux resolver checks'
    if ($bashPath) {
        $bash = [pscustomobject]@{ Source = $bashPath }
        $baselineFile = Join-Path $work 'baseline.env'
        Write-Utf8 $baselineFile "SDK_VERSION=0.15.0`nSDK_COMMIT=$pinnedCommit`n"
        $stackScript = (Join-Path $repoRoot 'tools\rexglue-stack.sh').Replace('\', '/')
        $shRoot = $root.Replace('\', '/')
        $shBaseline = $baselineFile.Replace('\', '/')
        function Invoke-Resolver([string]$Explicit, [string]$Env) {
            $command = ". '$stackScript'; export CRACKDOWN_SDK_SOURCE='$Env'; rexglue_sdk_workspace '$shRoot' '$shBaseline' '$Explicit'"
            $ErrorActionPreference = 'Continue'
            $text = & $bash.Source -c $command 2>&1
            return [pscustomobject]@{ Code = $LASTEXITCODE; Text = ("$($text -join "`n")").Trim() }
        }
        $default = Invoke-Resolver '' ''
        Check ($default.Code -eq 0 -and $default.Text -eq "$shRoot/out/$pinnedName-linux") 'the Linux resolver picks its own versioned folder, never the one the Windows tools patch'
        $explicit = Invoke-Resolver "$($elsewhere.Replace('\', '/'))" ''
        Check ($explicit.Code -eq 0 -and $explicit.Text -eq $elsewhere.Replace('\', '/')) 'the Linux resolver keeps an explicit workspace'
        $viaEnv = Invoke-Resolver '' $elsewhere.Replace('\', '/')
        Check ($viaEnv.Code -eq 0 -and $viaEnv.Text -eq $elsewhere.Replace('\', '/')) 'the Linux resolver honors CRACKDOWN_SDK_SOURCE'
        Check ((Invoke-Resolver $shRoot '').Code -ne 0) 'the Linux resolver refuses the repository root'
        Check ((Invoke-Resolver "$shRoot/../x/.git/y" '').Code -ne 0) 'the Linux resolver refuses a .git segment'
        Remove-Item -LiteralPath (Join-Path $out $pinnedName) -Recurse -Force
        $noAdoption = Invoke-Resolver '' ''
        Check ($noAdoption.Text -eq "$shRoot/out/$pinnedName-linux") 'the Linux resolver does not adopt an older checkout'
    }

    # The series replay takes the commit from baseline.env and never from the workspace it is given.
    $none = Test-RexglueCandidate $repoRoot ''
    Check ($none.Code -eq 78) 'the replay without the pinned workspace is blocked, not passed'
    $wrong = Test-RexglueCandidate $repoRoot $elsewhere
    $pinnedReal = (Get-RexglueLayout $repoRoot 'Release').Baseline['SDK_COMMIT']
    Check ($wrong.Code -eq 1 -and ($wrong.Lines -join "`n") -match "expected pinned commit $pinnedReal") 'the replay refuses a workspace at another commit'
} finally {
    $env:CRACKDOWN_SDK_SOURCE = $savedSource
    $safeClean = Assert-SafeIsolatedPath $work $tempRoot $repoRoot
    if (Test-Path -LiteralPath $safeClean) {
        Remove-Item -LiteralPath $safeClean -Recurse -Force
    }
}

if ($failures -gt 0) {
    Write-Output "sdk_workspace_tests: FAILED ($checks checks, $failures failed)"
    exit 1
}
Write-Output "sdk_workspace_tests: passed ($checks checks)"
exit 0

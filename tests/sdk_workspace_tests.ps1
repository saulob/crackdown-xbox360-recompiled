# Regression tests for the SDK source workspace resolver (tools\sdk-workspace.ps1, tools\rexglue-stack.sh) and the
# automatic runtime rebuild selection. Every checkout and tree lives in an isolated temporary folder outside the repository.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
. (Join-Path $PSScriptRoot '..\tools\build-common.ps1')
$script:BuildToolchain = $null
. (Join-Path $PSScriptRoot '..\tools\rexruntime-patch.ps1')
. (Join-Path $PSScriptRoot '..\tools\rexglue-migration-ledger.ps1')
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
    $legacyCommit = New-GitCheckout (Join-Path $out 'rexglue-sdk-src') 'v0.10 checkout'
    $v10 = New-Baseline '0.10.0' $legacyCommit
    $pinnedSource = Join-Path $work 'pinned-upstream'
    $pinnedCommit = New-GitCheckout $pinnedSource 'v0.12 checkout'
    $v12 = New-Baseline '0.12.0' $pinnedCommit
    $v12Name = "rexglue-sdk-0.12.0-$($pinnedCommit.Substring(0, 12))"
    $legacyHead = { "$(& git -C (Join-Path $out 'rexglue-sdk-src') rev-parse HEAD)".Trim() }

    # Legacy v0.10 workspace present, v0.12 baseline active, no workspace yet.
    $selected = Resolve-SdkWorkspace $root $v12
    Check ($selected.Path -eq (Join-Path $out $v12Name) -and $selected.Origin -eq 'default' -and $selected.State -eq 'missing') 'the v0.12 baseline gets its own versioned folder, not the legacy v0.10 checkout'
    Check ((Get-SdkWorkspaceProblem $selected $v12) -eq '') 'a missing workspace is not a problem: the build fetches into it'
    Check ((& $legacyHead) -eq $legacyCommit -and (Test-Path -LiteralPath (Join-Path $out 'rexglue-sdk-src\tracked.txt'))) 'resolution leaves the legacy v0.10 checkout untouched'
    Check ($null -eq (Get-ReadySdkWorkspace $root $v12)) 'the test runner finds no ready workspace while only the v0.10 checkout exists'

    # Rollback: the v0.10 baseline still reuses the legacy checkout.
    $rollback = Resolve-SdkWorkspace $root $v10
    Check ($rollback.Origin -eq 'legacy' -and $rollback.State -eq 'ready' -and $rollback.Path -eq (Join-Path $out 'rexglue-sdk-src')) 'rolling back to the v0.10 baseline reuses the legacy checkout'

    # Wrong commit.
    $explicitLegacy = Resolve-SdkWorkspace $root $v12 'out\rexglue-sdk-src'
    $problem = Get-SdkWorkspaceProblem $explicitLegacy $v12
    Check ($explicitLegacy.State -eq 'wrong-commit' -and $explicitLegacy.Commit -eq $legacyCommit) 'a v0.10 checkout selected for the v0.12 baseline is rejected as the wrong commit'
    Check ($problem -match [regex]::Escape($pinnedCommit) -and $problem -match 'Nothing was changed' -and $problem -notmatch '(?i)delete') 'the rejection names the pinned commit and never tells the user to delete a folder'

    # Existing matching workspace, found without any override.
    $null = & git clone -q $pinnedSource (Join-Path $out $v12Name)
    $matching = Resolve-SdkWorkspace $root $v12
    Check ($matching.State -eq 'ready' -and $matching.Origin -eq 'default' -and $matching.Commit -eq $pinnedCommit) 'an existing matching workspace is reused'
    Check ((Get-ReadySdkWorkspace $root $v12).Path -eq $matching.Path) 'the test runner selects the same workspace as the build'
    Check ((& $legacyHead) -eq $legacyCommit) 'the legacy v0.10 checkout is still preserved beside the v0.12 workspace'

    # Explicit selections.
    $elsewhere = Join-Path $work 'elsewhere'
    $null = & git clone -q $pinnedSource $elsewhere
    $byWorkDir = Resolve-SdkWorkspace $root $v12 $elsewhere
    Check ($byWorkDir.Origin -eq 'WorkDir' -and $byWorkDir.Path -eq $elsewhere -and $byWorkDir.State -eq 'ready') 'an explicit WorkDir wins and is reused'
    $relative = Resolve-SdkWorkspace $root $v12 'out\custom-workspace'
    Check ($relative.Path -eq (Join-Path $out 'custom-workspace') -and $relative.State -eq 'missing') 'a relative WorkDir resolves under the repository'
    $env:CRACKDOWN_SDK_SOURCE = $elsewhere
    $byEnv = Resolve-SdkWorkspace $root $v12
    Check ($byEnv.Origin -eq 'CRACKDOWN_SDK_SOURCE' -and $byEnv.Path -eq $elsewhere) 'CRACKDOWN_SDK_SOURCE selects an existing workspace'
    Check ((Resolve-SdkWorkspace $root $v12 (Join-Path $work 'other')).Origin -eq 'WorkDir') 'WorkDir takes precedence over CRACKDOWN_SDK_SOURCE'
    Check ((Get-ReadySdkWorkspace $root $v12).Path -eq $elsewhere) 'the test runner honors CRACKDOWN_SDK_SOURCE'
    $env:CRACKDOWN_SDK_SOURCE = (Join-Path $out 'rexglue-sdk-src')
    Check ((Resolve-SdkWorkspace $root $v12).State -eq 'wrong-commit' -and $null -eq (Get-ReadySdkWorkspace $root $v12)) 'an override at the wrong commit is rejected, not silently replaced by the default'
    $env:CRACKDOWN_SDK_SOURCE = $null

    # Foreign folder.
    $foreign = Join-Path $work 'foreign'
    Write-Utf8 (Join-Path $foreign 'notes.txt') 'not an sdk'
    $foreignWorkspace = Resolve-SdkWorkspace $root $v12 $foreign
    Check ($foreignWorkspace.State -eq 'foreign' -and (Get-SdkWorkspaceProblem $foreignWorkspace $v12) -match 'Nothing was changed') 'a non-empty folder that is not a checkout is refused untouched'
    Check (Test-Path -LiteralPath (Join-Path $foreign 'notes.txt')) 'the foreign folder keeps its files'

    # A managed folder holding something else is skipped for a numbered sibling, with no override and nothing deleted.
    $root2 = Join-Path $work 'repo2'
    $out2 = Join-Path $root2 'out'
    $legacy2Commit = New-GitCheckout (Join-Path $out2 'rexglue-sdk-src') 'v0.10 checkout'
    Write-Utf8 (Join-Path $out2 "$v12Name\notes.txt") 'something else'
    $skipped = Resolve-SdkWorkspace $root2 $v12
    Check ($skipped.Path -eq (Join-Path $out2 "$v12Name-2") -and $skipped.State -eq 'missing' -and $skipped.Origin -eq 'default') 'a foreign managed folder is skipped for a numbered sibling'
    Check (Test-Path -LiteralPath (Join-Path $out2 "$v12Name\notes.txt")) 'the skipped folder keeps its files'

    # Automatic acquisition: no override, a v0.10 checkout beside it, the pinned tag fetched and the patch series applied.
    Remove-Item -LiteralPath (Join-Path $out2 $v12Name) -Recurse -Force
    & git -C $pinnedSource tag v0.12.0
    $acquire = [ordered]@{ SDK_VERSION = '0.12.0'; SDK_TAG = 'v0.12.0'; SDK_COMMIT = $pinnedCommit; SDK_REPO = ([Uri]$pinnedSource).AbsoluteUri }
    $patchFile = Join-Path $work 'acquire.patch'
    Write-Utf8 $patchFile "diff --git a/tracked.txt b/tracked.txt`n--- a/tracked.txt`n+++ b/tracked.txt`n@@ -1 +1 @@`n-v0.12 checkout`n\ No newline at end of file`n+v0.12 patched`n\ No newline at end of file`n"
    $patches = @([pscustomobject]@{ Name = 'acquire.patch'; Path = $patchFile })
    $builder = [Management.Automation.Language.Parser]::ParseFile((Join-Path $repoRoot 'tools\build-patched-rexruntime.ps1'), [ref]$null, [ref]$null)
    foreach ($name in 'Invoke-Native', 'Repair-SymlinkCopies', 'Initialize-RexglueSource') {
        . ([scriptblock]::Create(($builder.FindAll({ param($n) $n -is [Management.Automation.Language.FunctionDefinitionAst] -and $n.Name -eq $name }, $true) | Select-Object -First 1).Extent.Text))
    }
    $layout = [pscustomobject]@{ Baseline = $acquire; StackName = 'synthetic' }
    $fresh = Resolve-SdkWorkspace $root2 $acquire
    Check ($fresh.Path -eq (Join-Path $out2 $v12Name) -and $fresh.State -eq 'missing') 'without any override the build targets the versioned folder'
    $null = Initialize-RexglueSource $layout $fresh $patches 6>&1
    $acquired = Resolve-SdkWorkspace $root2 $acquire
    Check ($acquired.State -eq 'ready' -and $acquired.Commit -eq $pinnedCommit) 'the pinned commit is fetched into the versioned folder automatically'
    Check ((Get-Content -LiteralPath (Join-Path $acquired.Path 'tracked.txt') -Raw).Trim() -eq 'v0.12 patched') 'the patch series is applied after the fetch'
    $stampFile = Get-SdkWorkspaceStampPath $acquired.Path
    Check (Test-Path -LiteralPath $stampFile) 'the applied series is recorded'
    $firstStamp = [IO.File]::GetLastWriteTimeUtc($stampFile)
    $null = Initialize-RexglueSource $layout $acquired $patches 6>&1
    Check ([IO.File]::GetLastWriteTimeUtc($stampFile) -eq $firstStamp) 'a second run with the same series does not reset or reapply'
    Write-Utf8 (Join-Path $acquired.Path 'tracked.txt') 'hand edit'
    $null = Initialize-RexglueSource $layout $acquired $patches 6>&1
    Check ((Get-Content -LiteralPath (Join-Path $acquired.Path 'tracked.txt') -Raw).Trim() -eq 'v0.12 patched') 'a modified workspace is restored to the patched state'
    Check ((Get-SdkWorkspaceHead (Join-Path $out2 'rexglue-sdk-src')) -eq $legacy2Commit) 'the v0.10 checkout is untouched by the acquisition'
    $badPin = [ordered]@{ SDK_VERSION = '0.12.0'; SDK_TAG = 'v0.12.0'; SDK_COMMIT = ('c' * 40); SDK_REPO = $acquire.SDK_REPO }
    $badWorkspace = Resolve-SdkWorkspace $root2 $badPin
    Check (-not (Resolves { Initialize-RexglueSource ([pscustomobject]@{ Baseline = $badPin; StackName = 'synthetic' }) $badWorkspace $patches 6>&1 })) 'a fetch that does not land on the pinned commit fails'

    # Future baseline: another version and commit get another folder; the earlier ones stay.
    $future = New-Baseline '0.13.0' ('a' * 40)
    $futureWorkspace = Resolve-SdkWorkspace $root $future
    Check ($futureWorkspace.Path -eq (Join-Path $out 'rexglue-sdk-0.13.0-aaaaaaaaaaaa') -and $futureWorkspace.State -eq 'missing') 'a future baseline selects a new versioned folder'
    Check ((Test-Path -LiteralPath (Join-Path $out $v12Name)) -and (Test-Path -LiteralPath (Join-Path $out 'rexglue-sdk-src'))) 'earlier SDK folders are preserved when the baseline moves'
    Check ((Get-SdkWorkspaceFolderName (New-Baseline '0.12.0' ('b' * 40))) -ne $v12Name) 'two commits of one version never share a folder'

    # Unsafe workspace paths.
    foreach ($unsafe in @($root, $work, (Split-Path $root -Parent), 'C:\', (Join-Path $work '.git\ws'), (Join-Path $work '.claude\ws'), (Join-Path $work 'a\..\..'))) {
        Check (-not (Resolves { Resolve-SdkWorkspace $root $v12 $unsafe })) "an unsafe workspace is rejected: $unsafe"
    }
    Check (-not (Resolves { Resolve-SdkWorkspace $root $v12 ' ' })) 'an empty WorkDir is rejected'

    # Patch series stamp and incremental file times.
    $patchOne = Join-Path $work 'patches\0001-a.patch'
    $patchTwo = Join-Path $work 'patches\0002-b.patch'
    Write-Utf8 $patchOne "one`n"
    Write-Utf8 $patchTwo "two`n"
    $series = @([pscustomobject]@{ Name = '0001-a.patch'; Path = $patchOne })
    $stampA = Get-SdkPatchSeriesStamp $v12 $series
    $stampB = Get-SdkPatchSeriesStamp $v12 ($series + [pscustomobject]@{ Name = '0002-b.patch'; Path = $patchTwo })
    Check ($stampA -ne $stampB -and $stampA -eq (Get-SdkPatchSeriesStamp $v12 $series)) 'adding a patch changes the series stamp and the stamp is stable'
    $built = Join-Path $out $v12Name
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
    $patchDir = Join-Path $tree 'patches\rexglue-sdk-v0.12'
    New-Item -ItemType Directory -Force -Path (Join-Path $sdk 'bin'), (Join-Path $sdk 'lib\cmake\rexglue'), (Join-Path $sdk 'include\rex'), $patchDir | Out-Null
    $baselineLines = @("SDK_VERSION=0.12.0", "SDK_TAG=v0.12.0", "SDK_COMMIT=$pinnedCommit", 'SDK_REPO=x', 'SDK_RUNTIME_LAYOUT=modular',
        'SDK_WINDOWS_MODULES=rexbase', 'SDK_WINDOWS_IMPORT_LIBS=rexbase', 'SDK_WINDOWS_STATIC_LIBS=', 'SDK_WINDOWS_PATCHED_MODULES=rexbase',
        "SHA256_bin/rexbase.dll=$(Get-TextSha256 'STOCK')", "SHA256_lib/rexbase.lib=$(Get-TextSha256 'STOCKLIB')", "SHA256_bin/rexbaserd.dll=$(Get-TextSha256 'STOCK')", "SHA256_lib/rexbaserd.lib=$(Get-TextSha256 'STOCKLIB')", 'SDK_RELEASE_OMITS=TracyClient')
    Write-Utf8 (Join-Path $patchDir 'baseline.env') (($baselineLines -join "`n") + "`n")
    Write-Utf8 (Join-Path $patchDir '0001-fix.patch') "diff --git a/src/kernel/x.cpp b/src/kernel/x.cpp`n"
    Write-Utf8 (Join-Path $tree 'patches\rexglue-sdk-stack.env') "ACTIVE_SDK_STACK=rexglue-sdk-v0.12`n"
    Write-Utf8 (Join-Path $sdk 'bin\rexbase.dll') 'PATCHED'
    Write-Utf8 (Join-Path $sdk 'lib\rexbase.lib') 'IMPLIB'
    Write-Utf8 (Join-Path $sdk 'lib\cmake\rexglue\rexglueConfigVersion.cmake') "set(PACKAGE_VERSION `"0.12.0`")`n"
    Write-Utf8 (Join-Path $sdk 'lib\cmake\rexglue\rexglueConfig.cmake') "set(REXGLUE_VERSION_STRING `"0.12.0`")`n"
    Write-Utf8 (Join-Path $sdk 'include\rex\version.h') "#define REXGLUE_VERSION_STRING `"0.12.0`"`n"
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
        Write-Utf8 $baselineFile "SDK_VERSION=0.12.0`nSDK_COMMIT=$pinnedCommit`n"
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
        Check ($default.Code -eq 0 -and $default.Text -eq "$shRoot/out/$v12Name") 'the Linux resolver picks the versioned folder'
        $explicit = Invoke-Resolver "$($elsewhere.Replace('\', '/'))" ''
        Check ($explicit.Code -eq 0 -and $explicit.Text -eq $elsewhere.Replace('\', '/')) 'the Linux resolver keeps an explicit workspace'
        $viaEnv = Invoke-Resolver '' $elsewhere.Replace('\', '/')
        Check ($viaEnv.Code -eq 0 -and $viaEnv.Text -eq $elsewhere.Replace('\', '/')) 'the Linux resolver honors CRACKDOWN_SDK_SOURCE'
        Check ((Invoke-Resolver $shRoot '').Code -ne 0) 'the Linux resolver refuses the repository root'
        Check ((Invoke-Resolver "$shRoot/../x/.git/y" '').Code -ne 0) 'the Linux resolver refuses a .git segment'
        Remove-Item -LiteralPath (Join-Path $out $v12Name) -Recurse -Force
        $legacyFallback = Invoke-Resolver '' ''
        Check ($legacyFallback.Text -eq "$shRoot/out/$v12Name") 'the Linux resolver does not adopt a legacy checkout at another commit'
    }

    # The candidate validator takes the commit from the stack it checks and never from the active workspace.
    $env:CRACKDOWN_SDK_SOURCE = $elsewhere
    foreach ($stack in 'rexglue-sdk-v0.12', 'rexglue-sdk-v0.14') {
        $pinned = (Get-RexglueLayout $repoRoot 'Release' $stack).Baseline
        $expectedPath = Join-Path $repoRoot (Join-Path 'out' (Get-SdkWorkspaceFolderName $pinned))
        $found = Get-RexglueStackWorkspace $repoRoot $stack
        Check ($found -eq '' -or $found -eq $expectedPath) "$stack resolves to its own pinned folder whatever CRACKDOWN_SDK_SOURCE says"
    }
    $env:CRACKDOWN_SDK_SOURCE = $savedSource
    $v12Source = Get-RexglueStackWorkspace $repoRoot 'rexglue-sdk-v0.12'
    $v14Source = Get-RexglueStackWorkspace $repoRoot 'rexglue-sdk-v0.14'
    Check ($v12Source -eq '' -or $v12Source -ne $v14Source) 'the v0.12 and v0.14 stacks never share a workspace'
    $none = Test-RexglueCandidate $repoRoot 'rexglue-sdk-v0.14' ''
    Check ($none.Code -eq 78) 'a stack without its pinned workspace is blocked, not passed'
    $rollback = Test-RexglueCandidate $repoRoot 'rexglue-sdk' $v14Source
    Check ($rollback.Code -eq 0 -and $rollback.Skip) 'the two-library rollback stack is skipped with a reason, not replayed'
    if ($v12Source -and $v14Source) {
        $wrong = Test-RexglueCandidate $repoRoot 'rexglue-sdk-v0.12' $v14Source
        Check ($wrong.Code -eq 1 -and ($wrong.Lines -join "`n") -match 'expected pinned commit 80d48f47ea2e68a5edcc8aec8ba758d8de07fefe') 'the v0.12 stack is refused on the v0.14 workspace'
        $wrong = Test-RexglueCandidate $repoRoot 'rexglue-sdk-v0.14' $v12Source
        Check ($wrong.Code -eq 1 -and ($wrong.Lines -join "`n") -match 'expected pinned commit 54dc932a01b044847f022810a6abbb9d4f8ca4d4') 'the v0.14 stack is refused on the v0.12 workspace'
    }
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

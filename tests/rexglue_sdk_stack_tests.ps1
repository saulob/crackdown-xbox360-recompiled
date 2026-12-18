# The ReXGlue patch folder: one series in patches\rexglue-sdk, a baseline.env that pins ReXGlue 0.15.0, the migration ledger
# that names every patch, patch hygiene, the runtime fingerprint and the codegen identity, and no live trace of the
# removed stacks or their selector. Nothing here needs the SDK sources; the replay of the series on the pinned tree is the
# rexglue-active-candidate step (Test-RexglueCandidate in tools\_test_runner.ps1).
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
. (Join-Path $PSScriptRoot '..\tools\build-common.ps1')
$script:BuildToolchain = $null
. (Join-Path $PSScriptRoot '..\tools\codegen-inputs.ps1')
. (Join-Path $PSScriptRoot '..\tools\rexruntime-patch.ps1')

$failures = 0
$checks = 0
function Check([bool]$condition, [string]$what) {
    $script:checks++
    if (-not $condition) {
        $script:failures++
        Write-Output "FAIL $what"
    }
}

$patchDir = Join-Path $repoRoot 'patches\rexglue-sdk'
$commit = '0a5135fadf3befbf7782a7417cef68c730c5b443'

# 1. One patch folder, no selector, no versioned stack folders.
$stackFolders = @(Get-ChildItem -LiteralPath (Join-Path $repoRoot 'patches') -Directory | Where-Object { $_.Name -like 'rexglue-sdk-v*' } | ForEach-Object { $_.Name })
Check ($stackFolders.Count -eq 0) "patches holds no versioned stack folder (found: $($stackFolders -join ', '))"
Check (-not (Test-Path -LiteralPath (Join-Path $repoRoot 'patches\rexglue-sdk-stack.env'))) 'the stack selector patches\rexglue-sdk-stack.env is gone'
$layout = Get-RexglueLayout $repoRoot 'Release'
Check ($layout.PatchDir -eq $patchDir) "the layout reads patches\rexglue-sdk ($($layout.PatchDir))"
Check (-not $layout.Contains('StackName') -and -not $layout.Contains('Modular')) 'the layout has no stack name or layout switch'

# 2. baseline.env pins the release and the stock files of every configuration.
$pins = [ordered]@{ SDK_VERSION = '0.15.0'; SDK_TAG = 'v0.15.0'; SDK_COMMIT = $commit; SDK_RUNTIME_LAYOUT = 'modular' }
foreach ($key in $pins.Keys) { Check ($layout.Baseline[$key] -eq $pins[$key]) "baseline.env pins $key=$($pins[$key]) ($($layout.Baseline[$key]))" }
$ledgerPath = Join-Path $repoRoot 'docs\rexglue-v0.15-migration-ledger.md'
$ledger = [IO.File]::ReadAllText($ledgerPath)
Check ($ledger.Contains($commit)) 'the v0.15 ledger names the pinned commit'
foreach ($key in 'SDK_ZIP_SHA256', 'SDK_LINUX_ZIP_SHA256') {
    Check ($layout.Baseline[$key] -match '^[0-9A-F]{64}$' -and $ledger.Contains($layout.Baseline[$key])) "baseline.env pins $key and the ledger states it"
}
foreach ($config in 'Debug', 'RelWithDebInfo', 'Release') {
    foreach ($file in @(Get-RexglueManagedFiles (Get-RexglueLayout $repoRoot $config) -Stock)) {
        Check ($layout.Baseline["SHA256_$($file.Leaf)"] -match '^[0-9A-F]{64}$') "baseline.env holds the stock hash of $($file.Leaf)"
    }
}
foreach ($leaf in 'bin/rexglue.exe', 'bin/rexglue') { Check ($layout.Baseline["SHA256_$leaf"] -match '^[0-9A-F]{64}$') "baseline.env holds the stock hash of $leaf" }
$staged = @(Get-RexglueStagedNames 'Release' $layout)
Check ($staged -contains 'rexkernel.dll' -and $staged -notcontains 'rexruntime.dll' -and $staged -notcontains 'TracyClient.dll') "Release stages the module DLLs ($($staged -join ', '))"
Check (@(Get-RexglueStagedNames 'Debug' $layout) -contains 'TracyClientd.dll') 'Debug stages TracyClientd.dll'

# 3. Patch hygiene: names, numbers, platform filters, order, LF.
$all = @(Get-ChildItem -LiteralPath $patchDir -File)
$stray = @($all | Where-Object { $_.Name -ne 'baseline.env' -and $_.Name -notmatch '^\d{4}-[a-z0-9]+(-[a-z0-9]+)*(\.(windows|linux))?\.patch$' } | ForEach-Object { $_.Name })
Check ($stray.Count -eq 0) "patches\rexglue-sdk holds only baseline.env and NNNN-name[.windows|.linux].patch files (found: $($stray -join ', '))"
$patches = @($all | Where-Object { $_.Name -like '*.patch' })
$numbers = @{}
foreach ($patch in $patches) {
    $number = $patch.Name.Substring(0, 4)
    Check (-not $numbers.ContainsKey($number)) "number $number is used by one patch"
    $numbers[$number] = $patch.Name
    Check (-not ([IO.File]::ReadAllText($patch.FullName)).Contains("`r")) "LF line endings in $($patch.Name)"
}
Check (-not ([IO.File]::ReadAllText((Join-Path $patchDir 'baseline.env'))).Contains("`r")) 'LF line endings in baseline.env'
foreach ($platform in 'windows', 'linux') {
    $other = if ($platform -eq 'windows') { 'linux' } else { 'windows' }
    $selected = @(Get-PlatformPatches $patchDir $platform | ForEach-Object { $_.Name })
    Check (@($selected | Where-Object { $_ -like "*.$other.patch" }).Count -eq 0) "the $platform series excludes $other patches"
    $expected = @($patches | Where-Object { $_.Name -notlike "*.$other.patch" }).Count
    Check ($selected.Count -eq $expected) "the $platform series holds every shared and $platform patch ($($selected.Count))"
    $sorted = [string[]]@($selected)
    [Array]::Sort($sorted, [StringComparer]::Ordinal)
    Check (($selected -join "`n") -ceq ($sorted -join "`n")) "the $platform series is in ordinal order"
}

# 4. The ledger names every patch once and states the final inventory.
$names = @($patches | ForEach-Object { $_.Name })
$named = @{}
foreach ($m in [regex]::Matches($ledger, '(?m)^\| `\d{4}-[^`]+\.patch` \| (?:shared|windows|linux) \| [^|]+? \| (?<replacement>[^|]+?) \| .+ \|\r?$')) {
    $replacement = [regex]::Match($m.Groups['replacement'].Value, '`([^`]+\.patch)`')
    if ($replacement.Success) { $named[$replacement.Groups[1].Value] = 1 + $(if ($named.ContainsKey($replacement.Groups[1].Value)) { $named[$replacement.Groups[1].Value] } else { 0 }) }
}
foreach ($m in [regex]::Matches($ledger, '(?m)^\| `(?<name>\d{4}-[^`]+\.patch)` \| (?:shared|windows|linux) \| (?<purpose>[^|]+) \|\r?$')) {
    $name = $m.Groups['name'].Value
    $named[$name] = 1 + $(if ($named.ContainsKey($name)) { $named[$name] } else { 0 })
}
foreach ($name in $names) { Check ($named.ContainsKey($name) -and $named[$name] -eq 1) "the v0.15 ledger names $name once" }
$unknown = @($named.Keys | Where-Object { $names -notcontains $_ })
Check ($unknown.Count -eq 0) "every patch the ledger keeps exists (missing: $($unknown -join ', '))"
$final = [regex]::Match($ledger, '\*\*Final inventory\*\*: `(\d+)` patches \(`(\d+)` Windows, `(\d+)` Linux\)')
$counts = @($patches.Count, @(Get-PlatformPatches $patchDir 'windows').Count, @(Get-PlatformPatches $patchDir 'linux').Count)
Check ($final.Success -and [int]$final.Groups[1].Value -eq $counts[0] -and [int]$final.Groups[2].Value -eq $counts[1] -and
    [int]$final.Groups[3].Value -eq $counts[2]) "the v0.15 ledger states the final inventory ($($counts -join '/'))"

# 5. The runtime fingerprint follows the pinned commit, every patch and the layout; the codegen identity follows the
#    commit and the codegen patches only.
$inputs = Get-RexglueRuntimeInputs $layout 'patched'
$reference = Get-RexglueInputsSha256 $inputs
Check ($inputs['layout'] -eq 'modular' -and $inputs['patch.manifest'] -match '^[0-9A-F]{64}$') 'the fingerprint inputs record the module layout and the patch manifest'
foreach ($changed in @('baseline.SDK_COMMIT', @($inputs.Keys | Where-Object { $_ -like 'patch.0*' })[-1], 'layout.files')) {
    $mutated = [ordered]@{}
    foreach ($k in $inputs.Keys) { $mutated[$k] = $inputs[$k] }
    $mutated[$changed] = '0' * 64
    Check ((Get-RexglueInputsSha256 $mutated) -ne $reference) "changing $changed changes the runtime fingerprint"
}
Check ((Get-RexglueInputsSha256 $inputs) -eq $reference) 'the runtime fingerprint is stable for the same inputs'
$identity = Get-CodegenToolIdentity $repoRoot
Check ($identity -match '^patched-[0-9a-f]{12}$') "the codegen patches name a patched codegen tool ($identity)"
$stampLine = @((Get-CodegenInputStamp $repoRoot '0.15.0' 'default') -split "`n")[0]
Check ($stampLine -eq "rexglue  0.15.0 $($commit.Substring(0, 12)) $identity") "the guest code stamp names the SDK version, commit and codegen tool ($stampLine)"
$tree = Join-Path ([IO.Path]::GetTempPath()) ("crackdown-sdk-stack-" + [guid]::NewGuid().ToString('N'))
$treePatches = Join-Path $tree 'patches\rexglue-sdk'
try {
    New-Item -ItemType Directory -Force -Path $treePatches | Out-Null
    foreach ($patch in @(Get-CodegenPatches $repoRoot)) { Copy-Item -LiteralPath $patch.Path -Destination $treePatches }
    $baselineText = [IO.File]::ReadAllText((Join-Path $patchDir 'baseline.env'))
    [IO.File]::WriteAllText((Join-Path $treePatches 'baseline.env'), $baselineText, (New-Object Text.UTF8Encoding($false)))
    Check ((Get-CodegenToolIdentity $tree) -eq $identity) 'the codegen identity depends only on the commit and the codegen patches'
    [IO.File]::WriteAllText((Join-Path $treePatches 'baseline.env'), $baselineText.Replace($commit, '1' * 40), (New-Object Text.UTF8Encoding($false)))
    Check ((Get-CodegenToolIdentity $tree) -ne $identity) 'another SDK commit names another codegen tool'
    [IO.File]::WriteAllText((Join-Path $treePatches '9999-runtime-only.windows.patch'), "diff --git a/src/kernel/x.cpp b/src/kernel/x.cpp`n", (New-Object Text.UTF8Encoding($false)))
    [IO.File]::WriteAllText((Join-Path $treePatches 'baseline.env'), $baselineText, (New-Object Text.UTF8Encoding($false)))
    Check ((Get-CodegenToolIdentity $tree) -eq $identity) 'a runtime-only patch keeps the codegen identity'
} finally {
    $resolved = [IO.Path]::GetFullPath($tree)
    if ($resolved.StartsWith([IO.Path]::GetFullPath([IO.Path]::GetTempPath()), [StringComparison]::OrdinalIgnoreCase) -and
        (Split-Path $resolved -Leaf) -like 'crackdown-sdk-stack-*') {
        Remove-Item -LiteralPath $resolved -Recurse -Force -ErrorAction SilentlyContinue
    }
}

# 6. No tool, test or build file still reads a removed stack or its selector.
$removed = 'rexglue-sdk-v0\.\d+(\.\d+)*(?![-\d.])|rexglue-sdk-stack\.env|ACTIVE_SDK_STACK|Get-RexglueStackName|rexglue_stack_name|rexglue_runtime_modular|RexglueLegacyTargets|Test-RexgluePatchSeries|rexglue-migration-ledger\.ps1|stb_isolation\.cmake'
$self = (Resolve-Path $PSCommandPath).Path
$sources = @(Get-ChildItem -LiteralPath (Join-Path $repoRoot 'tools'), (Join-Path $repoRoot 'tests'), (Join-Path $repoRoot 'cmake') -Recurse -File -Include '*.ps1', '*.sh', '*.cmake', '*.cpp', '*.h', '*.txt', '*.py' |
    Where-Object { $_.FullName -ne $self -and $_.FullName -notmatch '\\tools\\rexglue\\' })
$sources += @(Get-Item -LiteralPath (Join-Path $repoRoot 'CMakeLists.txt'))
$live = @($sources | Where-Object { Select-String -LiteralPath $_.FullName -Pattern $removed -Quiet } | ForEach-Object { $_.FullName.Substring($repoRoot.Length + 1) })
Check ($live.Count -eq 0) "no tool, test or build file refers to a removed stack, its selector or its tools (found in: $($live -join ', '))"

# 7. A runtime of another SDK version, or one without a patched build, is never reported as current.
$problems = @(Get-RexglueInstallProblems $layout (Get-RexglueMode $layout))
$installed = Read-RexglueSdkValue (Join-Path $layout.SdkDir 'lib\cmake\rexglue\rexglueConfigVersion.cmake') 'set\(PACKAGE_VERSION "([^"]+)"\)'
if ($installed -ne $layout.Baseline['SDK_VERSION']) {
    Check ($problems.Count -gt 0) "an installed ReXGlue $installed runtime is rejected by the $($layout.Baseline['SDK_VERSION']) baseline"
} elseif (Test-Path -LiteralPath $layout.StampFile) {
    Check ($problems.Count -eq 0) "the installed Windows Release runtime is current ($($problems -join '; '))"
} else {
    Check (@($problems | Where-Object { $_ -match 'not built yet' }).Count -eq 1) 'a stock runtime of the baseline version without a patched build is reported as not built yet'
}

if ($failures -gt 0) {
    Write-Output "rexglue_sdk_stack_tests: FAILED ($checks checks, $failures failed)"
    exit 1
}
Write-Output "rexglue_sdk_stack_tests: passed ($checks checks)"
exit 0

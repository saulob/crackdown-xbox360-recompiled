# Regression tests for Lote 17.5: ReXGlue SDK v0.10.0 -> v0.12.0 migration.
#
# What this script exercises
#   v0.10.0 (rollback series, patches/rexglue-sdk): the inventory is intact and consistent with the ledger header,
#     its baseline stays pinned to v0.10.0 and its codegen identity is unchanged.
#   v0.12.0 (candidate series, patches/rexglue-sdk-v0.12): every original patch is accounted for exactly once,
#     the candidate files, platform filters, numbering, paths, API surface and evidence text agree with the ledger,
#     and its baseline.env pins the release and the stock files of the modular runtime.
#   v0.13.0 and v0.14.0 (patches/rexglue-sdk-v0.13, -v0.14): every patch of the previous stack has one decision in
#     docs/rexglue-v0.1x-migration-ledger.md, an unchanged patch keeps its added and removed lines, and the ledger counts
#     match the patch directories.
#   patches/rexglue-sdk-stack.env selects the one active stack and its baseline.
# Nothing here needs the SDK sources. The replay of the candidate on the pinned tree and the checks of the final
# trees are in the `rexglue-active-candidate` step (the active stack) and the `rexglue-v012-candidate` step (the historical
# v0.12.0 stack in its own workspace), both Test-RexglueCandidate in tools/_test_runner.ps1.
# Counts come from the patch directories and from the ledger; none is a literal.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
. (Join-Path $PSScriptRoot '..\tools\build-common.ps1')
$script:BuildToolchain = $null
. (Join-Path $PSScriptRoot '..\tools\codegen-inputs.ps1')
. (Join-Path $PSScriptRoot '..\tools\rexruntime-patch.ps1')
. (Join-Path $PSScriptRoot '..\tools\rexglue-migration-ledger.ps1')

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
$candidateDir = Join-Path $repoRoot 'patches\rexglue-sdk-v0.12'
$ledgerPath = Join-Path $repoRoot 'docs\rexglue-v0.12-migration-ledger.md'
$guidePath = Join-Path $repoRoot 'docs\rexglue-migration-guide.md'

Check (Test-Path -LiteralPath $ledgerPath -PathType Leaf) 'migration ledger docs/rexglue-v0.12-migration-ledger.md exists'
Check (Test-Path -LiteralPath $guidePath -PathType Leaf) 'migration guide docs/rexglue-migration-guide.md exists'
if ($failures) {
    Write-Output "lote17_5_migration_ledger_tests: FAILED ($checks checks, $failures failed)"
    exit 1
}

$guideText = [IO.File]::ReadAllText($guidePath)
$ledger = Read-RexgluePatchLedger $ledgerPath

# 1. The pinned target and the rollback baseline are recorded.
Check ($guideText.Contains('80d48f47ea2e68a5edcc8aec8ba758d8de07fefe')) 'migration guide pins the v0.12.0 full commit SHA'
Check ($guideText.Contains('5883139e3309ae0591e180cd3c1a1b54496ead24322994669afda795da02a87d')) 'migration guide pins the v0.12.0 win-amd64 archive SHA-256'
Check ($guideText.Contains('684ccdb0d2b7e27c467282fe1d7e9ea278559bdc7290a3a235609ee22e1101f2')) 'migration guide pins the v0.12.0 linux-amd64 archive SHA-256'
Check ($guideText.Contains('f5337cdc947ff6d4c4196737e2c807a48f2a1fc2')) 'migration guide preserves the v0.10.0 rollback commit SHA'
Check ($guideText.Contains('Rollback Procedure')) 'migration guide documents the rollback procedure'

# 2. The original series: files, ledger header and inventory agree.
Check $ledger.HeaderFound 'ledger header states the original inventory counts'
$original = @(Get-ChildItem -LiteralPath $patchDir -Filter '*.patch' -File | Sort-Object Name | ForEach-Object { $_.Name })
Check ($original.Count -eq $ledger.Total) "original patch count ($($original.Count)) matches the ledger header ($($ledger.Total))"
$windowsOriginal = @(Get-PlatformPatches $patchDir 'windows')
$linuxOriginal = @(Get-PlatformPatches $patchDir 'linux')
Check ($windowsOriginal.Count -eq $ledger.Windows) "original Windows series ($($windowsOriginal.Count)) matches the ledger header ($($ledger.Windows))"
Check ($linuxOriginal.Count -eq $ledger.Linux) "original Linux series ($($linuxOriginal.Count)) matches the ledger header ($($ledger.Linux))"

$inventoryByName = @{}
foreach ($row in $ledger.Inventory) {
    Check (-not $inventoryByName.ContainsKey($row.Name)) "inventory lists $($row.Name) once"
    $inventoryByName[$row.Name] = $row
    Check ($row.Platform -eq (Get-RexglueSeriesPlatform $row.Name)) "inventory platform of $($row.Name) follows its file name"
}
Check ($ledger.Inventory.Count -eq $original.Count) "inventory rows ($($ledger.Inventory.Count)) match the original patches ($($original.Count))"
$notInInventory = @($original | Where-Object { -not $inventoryByName.ContainsKey($_) })
Check ($notInInventory.Count -eq 0) "every original patch is in the inventory (missing: $($notInInventory -join ', '))"
$notOriginal = @($ledger.Inventory | Where-Object { $original -notcontains $_.Name } | ForEach-Object { $_.Name })
Check ($notOriginal.Count -eq 0) "the inventory lists only original patches (extra: $($notOriginal -join ', '))"

# 3. Every original patch has exactly one current decision.
$decisionByName = @{}
foreach ($d in $ledger.Decisions) {
    Check (-not $decisionByName.ContainsKey($d.Name)) "one decision for $($d.Name)"
    $decisionByName[$d.Name] = $d
}
Check ($decisionByName.Count -eq $original.Count) "decisions ($($decisionByName.Count)) cover the original patches ($($original.Count))"
$undecided = @($original | Where-Object { -not $decisionByName.ContainsKey($_) })
Check ($undecided.Count -eq 0) "every original patch has a decision (missing: $($undecided -join ', '))"
$pending = @($ledger.Decisions | Where-Object { $_.Status -eq 'Pending' } | ForEach-Object { $_.Name })
Check ($pending.Count -eq 0) "no decision is pending (pending: $($pending -join ', '))"

$staleEvidence = 'Inherited rebase', 'Semantic review and focused compilation', 'Compare the original delta', 'Port tile'
$candidateOwner = @{}
foreach ($d in $ledger.Decisions) {
    Check ($d.Evidence.Length -gt 40) "evidence for $($d.Name) says what was compared and what remains"
    foreach ($phrase in $staleEvidence) {
        if ($d.Status -ne 'Pending') {
            Check (-not $d.Evidence.Contains($phrase)) "evidence for $($d.Name) has no unresolved placeholder '$phrase'"
        }
    }
    switch ($d.Status) {
        { $_ -in 'Candidate', 'Partial candidate' } {
            Check ($d.Candidate -ne '') "$($d.Name) names its candidate patch"
            if ($d.Candidate) {
                Check (-not $candidateOwner.ContainsKey($d.Candidate)) "candidate $($d.Candidate) belongs to one decision"
                $candidateOwner[$d.Candidate] = $d.Name
                Check (($d.Candidate -replace '^(\d{4}).*$', '$1') -eq ($d.Name -replace '^(\d{4}).*$', '$1')) "candidate $($d.Candidate) keeps the number of $($d.Name)"
                Check ((Get-RexglueSeriesPlatform $d.Candidate) -eq (Get-RexglueSeriesPlatform $d.Name)) "candidate $($d.Candidate) keeps the platform filter of $($d.Name)"
                Check (Test-Path -LiteralPath (Join-Path $candidateDir $d.Candidate) -PathType Leaf) "candidate $($d.Candidate) exists"
            }
            Check ($d.Paths.Count -gt 0) "$($d.Name) lists its v0.12.0 source paths"
            Check (-not $d.Evidence.Contains('Confirmed upstream equivalence')) "$($d.Name) is a candidate and does not claim confirmed upstream equivalence"
            if ($d.Status -eq 'Partial candidate') {
                Check ($d.Evidence -match 'Partial|partial') "$($d.Name) explains which part is upstream and which is local"
            }
        }
        'Upstream' {
            Check ($d.Candidate -eq '') "$($d.Name) is upstream and has no candidate patch"
            Check ($d.Paths.Count -gt 0 -and @($d.Paths | Where-Object { $_ -notmatch '^(src|include|cmake|resources)/' }).Count -eq 0) "$($d.Name) cites v0.12.0 source files"
            Check ($d.Evidence -match 'Confirmed upstream equivalence|Compared source|Class C: replaced') "$($d.Name) records the source comparison behind the upstream claim"
            Check ($d.Evidence -notmatch 'Partial|partial equivalence') "$($d.Name) is upstream and is not a partial equivalence"
        }
        'Obsolete' {
            Check ($d.Candidate -eq '') "$($d.Name) is obsolete and has no candidate patch"
            Check ($d.Evidence.Length -gt 80) "$($d.Name) records the technical reason it is obsolete"
        }
    }
}

$addedByName = @{}
foreach ($a in $ledger.Added) {
    Check (-not $addedByName.ContainsKey($a.Name)) "added patch $($a.Name) is listed once"
    Check (-not $decisionByName.ContainsKey($a.Name)) "added patch $($a.Name) is not an original patch"
    Check ($a.Paths.Count -gt 0 -and $a.Purpose.Length -gt 40) "added patch $($a.Name) lists its paths and its purpose"
    $addedByName[$a.Name] = $a
    $candidateOwner[$a.Name] = $a.Name
}

# 4. The candidate directory holds exactly the candidates of the ledger.
$candidateFiles = @(Get-ChildItem -LiteralPath $candidateDir -File | ForEach-Object { $_.Name })
$strayFiles = @($candidateFiles | Where-Object { $_ -notmatch '\.patch$' -and $_ -ne 'baseline.env' })
Check ($strayFiles.Count -eq 0) "the candidate directory holds only patch files and baseline.env (found: $($strayFiles -join ', '))"
$unreferenced = @($candidateFiles | Where-Object { $_ -ne 'baseline.env' -and -not $candidateOwner.ContainsKey($_) })
Check ($unreferenced.Count -eq 0) "every candidate file belongs to a ledger decision (unreferenced: $($unreferenced -join ', '))"
$missingCandidates = @($candidateOwner.Keys | Where-Object { $candidateFiles -notcontains $_ })
Check ($missingCandidates.Count -eq 0) "every ledger candidate exists (missing: $($missingCandidates -join ', '))"

# Source layout of v0.10.0 and the removed settings API must not survive in a v0.12.0 candidate.
$oldLayout = '^(src/(graphics|system|core|audio|input)/|include/rex/(graphics|system|core|audio|input)/)'
$oldApi = '(?m)^\+.*(REXCVAR_|rex::cvar::|<rex/cvar\.h>|\bGetFlagByName\b|\bSetFlagByName\b)'
foreach ($name in ($candidateOwner.Keys | Sort-Object)) {
    $path = Join-Path $candidateDir $name
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { continue }
    $diff = [IO.File]::ReadAllText($path)
    Check (-not $diff.Contains("`r")) "LF line endings in $name"
    $destinations = @(Get-RexglueDiffPaths $path)
    Check ($destinations.Count -gt 0) "diff headers in $name"
    $documented = if ($addedByName.ContainsKey($name)) { $addedByName[$name].Paths } else { $decisionByName[$candidateOwner[$name]].Paths }
    foreach ($destination in $destinations) {
        Check ($documented -contains $destination) "$name documents its path $destination"
        Check ($destination -notmatch $oldLayout) "$name edits a v0.12.0 path, not the v0.10.0 layout ($destination)"
    }
    Check ($diff -notmatch $oldApi) "$name adds no v0.10.0 settings API"
}

# 5. Numbering, ordering and platform filters of the candidate series.
$numbers = @{}
foreach ($name in $candidateOwner.Keys) {
    $number = $name.Substring(0, 4)
    Check (-not $numbers.ContainsKey($number)) "number $number is used by one candidate"
    $numbers[$number] = $name
}
$expectedCount = @{ shared = 0; windows = 0; linux = 0 }
foreach ($name in $candidateOwner.Keys) { $expectedCount[(Get-RexglueSeriesPlatform $name)]++ }
foreach ($platform in 'windows', 'linux') {
    $selected = @(Get-PlatformPatches $candidateDir $platform | ForEach-Object { $_.Name })
    $other = if ($platform -eq 'windows') { 'linux' } else { 'windows' }
    Check (@($selected | Where-Object { $_ -match "\.$other\.patch$" }).Count -eq 0) "the $platform series excludes $other patches"
    Check ($selected.Count -eq ($expectedCount['shared'] + $expectedCount[$platform])) "the $platform series holds every shared and $platform candidate ($($selected.Count))"
    $sorted = [string[]]@($selected)
    [Array]::Sort($sorted, [StringComparer]::Ordinal)
    Check (($selected -join "`n") -ceq ($sorted -join "`n")) "the $platform series is in ordinal order"
    $previous = ''
    $ascending = $true
    foreach ($name in $selected) {
        if ($previous -and $name.Substring(0, 4) -le $previous) { $ascending = $false }
        $previous = $name.Substring(0, 4)
    }
    Check $ascending "the $platform series numbers ascend without repeats"
}

# 6. Legacy setting names that titles and tools still use must reach the new setting keys.
Check ($ledger.Aliases.Count -gt 0) 'the ledger lists the legacy setting aliases'
$aliasText = (@(Get-ChildItem -LiteralPath $candidateDir -Filter '*.patch' -File | ForEach-Object { [IO.File]::ReadAllText($_.FullName) }) -join "`n")
$seenLegacy = @{}
foreach ($alias in $ledger.Aliases) {
    Check (-not $seenLegacy.ContainsKey($alias.Legacy)) "legacy setting $($alias.Legacy) is listed once"
    $seenLegacy[$alias.Legacy] = $true
    $pair = '(?m)^\+\s*\{"' + [regex]::Escape($alias.Legacy) + '",\s*"' + [regex]::Escape($alias.Key) + '"\}'
    Check ($aliasText -match $pair) "a candidate patch adds the alias $($alias.Legacy) -> $($alias.Key)"
}

# 7. One selector names the active stack; the v0.10.0 rollback stack stays intact and the v0.12.0 baseline is pinned.
$activeStack = Get-RexglueStackName $repoRoot
Check (@('rexglue-sdk', 'rexglue-sdk-v0.12', 'rexglue-sdk-v0.13', 'rexglue-sdk-v0.14') -contains $activeStack) "the selector names a known stack ($activeStack)"
$rollback = Get-RexglueLayout $repoRoot 'Release' 'rexglue-sdk'
Check ($rollback.Baseline['SDK_VERSION'] -eq '0.10.0' -and $rollback.Baseline['SDK_COMMIT'] -eq 'f5337cdc947ff6d4c4196737e2c807a48f2a1fc2' -and -not $rollback.Modular) 'the v0.10.0 rollback baseline stays pinned and keeps the two-library layout'
$stackTools = @('rexglue-sdk', 'rexglue-sdk-v0.12', 'rexglue-sdk-v0.13', 'rexglue-sdk-v0.14' | ForEach-Object { Get-CodegenToolIdentity $repoRoot $_ })
Check (@($stackTools | Where-Object { $_ -match '^patched-[0-9a-f]{12}$' }).Count -eq 4 -and @($stackTools | Sort-Object -Unique).Count -eq 4) "each stack builds its own codegen tool ($($stackTools -join ', '))"
$candidate = Get-RexglueLayout $repoRoot 'Release' 'rexglue-sdk-v0.12'
$pins = [ordered]@{
    SDK_VERSION = '0.12.0'; SDK_TAG = 'v0.12.0'; SDK_COMMIT = '80d48f47ea2e68a5edcc8aec8ba758d8de07fefe'
    SDK_ZIP_SHA256 = '5883139E3309AE0591E180CD3C1A1B54496EAD24322994669AFDA795DA02A87D'
    SDK_LINUX_ZIP_SHA256 = '684CCDB0D2B7E27C467282FE1D7E9EA278559BDC7290A3A235609EE22E1101F2'
    SDK_RUNTIME_LAYOUT = 'modular'
}
foreach ($key in $pins.Keys) { Check ($candidate.Baseline[$key] -eq $pins[$key]) "the v0.12.0 baseline pins $key" }
Check ($candidate.Modular) 'the v0.12.0 baseline declares the modular runtime'
foreach ($config in 'Debug', 'RelWithDebInfo', 'Release') {
    $configLayout = Get-RexglueLayout $repoRoot $config 'rexglue-sdk-v0.12'
    foreach ($file in @(Get-RexglueManagedFiles $configLayout -Stock)) {        $hash = $candidate.Baseline["SHA256_$($file.Leaf)"]
        Check ($hash -match '^[0-9A-F]{64}$') "the v0.12.0 baseline holds the stock hash of $($file.Leaf)"
    }
}
foreach ($leaf in 'bin/rexglue.exe', 'bin/rexglue') { Check ($candidate.Baseline["SHA256_$leaf"] -match '^[0-9A-F]{64}$') "the v0.12.0 baseline holds the stock hash of $leaf" }
Check (-not (@($candidate.Baseline.Keys) -match '^SHA256_.*rexruntime')) 'the v0.12.0 baseline has no v0.10.0 runtime entry'

# 8. Each migrated stack: every patch of the stack before it has one decision in its ledger, and the ledger, its counts
#    and the two patch directories agree.
$classes = @('Fully absorbed', 'Partially absorbed', 'Still required without changes', 'Still required with adaptation', 'Obsolete with evidence')
# The added and removed lines of a patch; hunk positions and context are not part of its change.
$changeLines = { param($Path) @([IO.File]::ReadAllLines($Path) | Where-Object { $_ -match '^[+-]' -and $_ -notmatch '^(\+\+\+|---) ' }) -join "`n" }

function Test-StackLedger([string]$OldStack, [string]$NewStack, [string]$Version, [string]$Commit) {
    $old = $OldStack -replace '^rexglue-sdk-', ''
    $new = $NewStack -replace '^rexglue-sdk-', ''
    $oldDir = Join-Path $repoRoot "patches\$OldStack"
    $newDir = Join-Path $repoRoot "patches\$NewStack"
    $ledgerName = "rexglue-$new-migration-ledger.md"
    $ledgerFile = Join-Path $repoRoot "docs\$ledgerName"
    $layout = Get-RexglueLayout $repoRoot 'Release' $NewStack
    Check ($layout.Baseline['SDK_VERSION'] -eq $Version -and $layout.Baseline['SDK_TAG'] -eq "v$Version" -and
        $layout.Baseline['SDK_COMMIT'] -eq $Commit -and $layout.Modular) "the v$Version baseline pins the release commit and the modular runtime"
    Check (Test-Path -LiteralPath $ledgerFile -PathType Leaf) "migration ledger docs/$ledgerName exists"
    if (-not (Test-Path -LiteralPath $ledgerFile -PathType Leaf)) { return }
    $text = [IO.File]::ReadAllText($ledgerFile)
    Check ($text.Contains($Commit)) "the $new ledger names the pinned commit"
    $oldNames = @(Get-ChildItem -LiteralPath $oldDir -Filter '*.patch' -File | ForEach-Object { $_.Name })
    $newNames = @(Get-ChildItem -LiteralPath $newDir -Filter '*.patch' -File | ForEach-Object { $_.Name })
    $rows = @{}
    $classCounts = @{}
    $named = @{}
    foreach ($m in [regex]::Matches($text, '(?m)^\| `(?<name>\d{4}-[^`]+\.patch)` \| (?<platform>shared|windows|linux) \| (?<class>[^|]+?) \| (?<replacement>[^|]+?) \| (?<evidence>.+) \|\r?$')) {
        $name = $m.Groups['name'].Value
        $class = $m.Groups['class'].Value
        Check (-not $rows.ContainsKey($name)) "$name has one decision in the $new ledger"
        $rows[$name] = $true
        Check ($oldNames -contains $name) "the $new ledger row $name names a $old patch"
        Check ($classes -contains $class) "$name has a known classification ($class)"
        $classCounts[$class] = 1 + $(if ($classCounts.ContainsKey($class)) { $classCounts[$class] } else { 0 })
        $expectedPlatform = if ($name -match '\.(windows|linux)\.patch$') { $Matches[1] } else { 'shared' }
        Check ($m.Groups['platform'].Value -eq $expectedPlatform) "$name is listed with its platform"
        Check ($m.Groups['evidence'].Value.Trim().Length -gt 0) "$name cites its evidence"
        $replacement = [regex]::Match($m.Groups['replacement'].Value, '`([^`]+\.patch)`')
        if ($class -in 'Fully absorbed', 'Obsolete with evidence') {
            Check (-not $replacement.Success -and -not ($newNames -contains $name)) "$name ($class) has no $new patch"
            continue
        }
        Check ($replacement.Success -and ($newNames -contains $replacement.Groups[1].Value)) "$name names a $new patch that exists"
        if (-not $replacement.Success) { continue }
        $named[$replacement.Groups[1].Value] = $true
        if ($class -eq 'Still required without changes' -and ($newNames -contains $replacement.Groups[1].Value)) {
            $same = (& $changeLines (Join-Path $oldDir $name)) -eq (& $changeLines (Join-Path $newDir $replacement.Groups[1].Value))
            Check $same "$name is unchanged in ${new}: its added and removed lines are the same"
        }
    }
    # Patches written during or after the migration: one row each, not an old name, with a stated purpose.
    foreach ($m in [regex]::Matches($text, '(?m)^\| `(?<name>\d{4}-[^`]+\.patch)` \| (?<platform>shared|windows|linux) \| (?<purpose>[^|]+) \|\r?$')) {
        $name = $m.Groups['name'].Value
        Check (-not $named.ContainsKey($name) -and -not ($oldNames -contains $name)) "added patch $name is listed once and is not a $old patch"
        Check ($newNames -contains $name) "added patch $name exists in the $new stack"
        $expectedPlatform = if ($name -match '\.(windows|linux)\.patch$') { $Matches[1] } else { 'shared' }
        Check ($m.Groups['platform'].Value -eq $expectedPlatform) "added patch $name is listed with its platform"
        Check ($m.Groups['purpose'].Value.Trim().Length -gt 40) "added patch $name states its purpose"
        $named[$name] = $true
    }
    foreach ($name in $oldNames) { Check ($rows.ContainsKey($name)) "$old patch $name has a decision in the $new ledger" }
    foreach ($name in $newNames) { Check ($named.ContainsKey($name)) "$new patch $name is named by one ledger decision" }
    foreach ($class in $classes) {
        $summary = [regex]::Match($text, '(?m)^\| ' + [regex]::Escape($class) + ' \| (\d+) \|\r?$')
        $rowCount = if ($classCounts.ContainsKey($class)) { $classCounts[$class] } else { 0 }
        Check ($summary.Success -and [int]$summary.Groups[1].Value -eq $rowCount) "the $new ledger summary counts $rowCount '$class' rows"
    }
    $inventory = '\*\*{0}\*\*: `(\d+)` patches \(`(\d+)` Windows, `(\d+)` Linux\)'
    foreach ($entry in @(@('Original inventory', $oldDir), @('Final inventory', $newDir))) {
        $header = [regex]::Match($text, ($inventory -f $entry[0]))
        $counts = @(@(Get-ChildItem -LiteralPath $entry[1] -Filter '*.patch' -File).Count,
            @(Get-PlatformPatches $entry[1] 'windows').Count, @(Get-PlatformPatches $entry[1] 'linux').Count)
        Check ($header.Success -and [int]$header.Groups[1].Value -eq $counts[0] -and [int]$header.Groups[2].Value -eq $counts[1] -and
            [int]$header.Groups[3].Value -eq $counts[2]) "the $new ledger states the $($entry[0].ToLowerInvariant()) ($($counts -join '/'))"
    }
}

Test-StackLedger 'rexglue-sdk-v0.12' 'rexglue-sdk-v0.13' '0.13.0' 'c6a2915b67f2d62103a896cb5f8ff17c50dd185e'
Test-StackLedger 'rexglue-sdk-v0.13' 'rexglue-sdk-v0.14' '0.14.0' '54dc932a01b044847f022810a6abbb9d4f8ca4d4'
$v14 = Get-RexglueLayout $repoRoot 'Release' 'rexglue-sdk-v0.14'
foreach ($key in 'SDK_ZIP_SHA256', 'SDK_LINUX_ZIP_SHA256') {
    Check ($v14.Baseline[$key] -match '^[0-9A-F]{64}$' -and [IO.File]::ReadAllText((Join-Path $repoRoot 'docs\rexglue-v0.14-migration-ledger.md')).Contains($v14.Baseline[$key])) "the v0.14 ledger states the pinned $key"
}

# A runtime of another SDK version, or a stack without a build, is never reported as current.
$activeLayout = Get-RexglueLayout $repoRoot 'Release'
$rtProblems = @(Get-RexglueInstallProblems $activeLayout (Get-RexglueMode $activeLayout))
$installedVersion = Read-RexglueSdkValue (Join-Path $activeLayout.SdkDir 'lib\cmake\rexglue\rexglueConfigVersion.cmake') 'set\(PACKAGE_VERSION "([^"]+)"\)'
if ($installedVersion -ne $activeLayout.Baseline['SDK_VERSION']) {
    Check ($rtProblems.Count -gt 0) "an installed ReXGlue $installedVersion runtime is rejected by the $($activeLayout.Baseline['SDK_VERSION']) baseline"
} else {
    if (Test-Path -LiteralPath $activeLayout.StampFile) {
        Check ($rtProblems.Count -eq 0) 'the installed Windows Release runtime is current'
    } else {
        Check (@($rtProblems | Where-Object { $_ -match 'not built yet' }).Count -eq 1) 'a stock runtime of the baseline version without a patched build is reported as not built yet'
    }
}

if ($failures -gt 0) {
    Write-Output "lote17_5_migration_ledger_tests: FAILED ($checks checks, $failures failed)"
    exit 1
}
Write-Output "lote17_5_migration_ledger_tests: passed ($checks checks)"
exit 0

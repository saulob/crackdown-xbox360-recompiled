# Reads docs/rexglue-v0.12-migration-ledger.md into objects so the migration tests are driven by the ledger
# and by the patch directories instead of by literal counts.

# Returns the ledger header counts, the Stage 1 inventory rows, the Stage 2 decision rows and the legacy
# setting alias rows.
function Read-RexgluePatchLedger([string]$LedgerPath) {
    # The row patterns end in $, which a CRLF checkout would not match.
    $text = [IO.File]::ReadAllText($LedgerPath).Replace("`r`n", "`n")
    $header = [regex]::Match($text, '\*\*Original inventory\*\*: `(?<total>\d+)` total \(`(?<windows>\d+)` Windows, `(?<linux>\d+)` Linux\)')
    $inventory = [Collections.Generic.List[object]]::new()
    foreach ($m in [regex]::Matches($text, '(?m)^\|\s*(?<index>\d+)\s*\|\s*`(?<name>[^`]+\.patch)`\s*\|\s*(?<platform>shared|windows|linux)\s*\|\s*\*\*(?<class>[A-H])\*\*\s*\|')) {
        $inventory.Add([pscustomobject]@{ Index = [int]$m.Groups['index'].Value; Name = $m.Groups['name'].Value; Platform = $m.Groups['platform'].Value; Class = $m.Groups['class'].Value })
    }
    $decisions = [Collections.Generic.List[object]]::new()
    foreach ($m in [regex]::Matches($text, '(?m)^\| `(?<name>[^`]+\.patch)` \| (?<status>Candidate|Partial candidate|Upstream|Pending|Obsolete) \| (?<candidate>[^|]+) \| (?<paths>[^|]+) \| (?<evidence>.+) \|$')) {
        $candidate = $m.Groups['candidate'].Value.Trim().Trim('`')
        $paths = @([regex]::Matches($m.Groups['paths'].Value, '`([^`]+)`') | ForEach-Object { $_.Groups[1].Value })
        $decisions.Add([pscustomobject]@{
                Name = $m.Groups['name'].Value
                Status = $m.Groups['status'].Value
                Candidate = $(if ($candidate -match '\.patch$') { $candidate } else { '' })
                Paths = $paths
                Evidence = $m.Groups['evidence'].Value.Trim()
            })
    }
    $aliases = [Collections.Generic.List[object]]::new()
    $section = [regex]::Match($text, '(?s)## Legacy setting aliases(?<body>.*?)(?=\r?\n#{1,3} |\z)')
    if ($section.Success) {
        foreach ($m in [regex]::Matches($section.Groups['body'].Value, '(?m)^\| `(?<legacy>[^`]+)` \| `(?<key>[^`]+)` \| (?<source>[^|]+) \|$')) {
            $aliases.Add([pscustomobject]@{ Legacy = $m.Groups['legacy'].Value; Key = $m.Groups['key'].Value; Source = $m.Groups['source'].Value.Trim() })
        }
    }
    $added = [Collections.Generic.List[object]]::new()
    $addedSection = [regex]::Match($text, '(?s)## Added candidate patches(?<body>.*?)(?=\r?\n#{1,3} |\z)')
    if ($addedSection.Success) {
        foreach ($m in [regex]::Matches($addedSection.Groups['body'].Value, '(?m)^\| `(?<name>\d{4}-[^`]+\.patch)` \| (?<paths>[^|]+) \| (?<purpose>[^|]+) \|$')) {
            $added.Add([pscustomobject]@{
                    Name = $m.Groups['name'].Value
                    Paths = @([regex]::Matches($m.Groups['paths'].Value, '`([^`]+)`') | ForEach-Object { $_.Groups[1].Value })
                    Purpose = $m.Groups['purpose'].Value.Trim()
                })
        }
    }
    return [pscustomobject]@{
        HeaderFound = $header.Success
        Total = $(if ($header.Success) { [int]$header.Groups['total'].Value } else { -1 })
        Windows = $(if ($header.Success) { [int]$header.Groups['windows'].Value } else { -1 })
        Linux = $(if ($header.Success) { [int]$header.Groups['linux'].Value } else { -1 })
        Inventory = $inventory.ToArray()
        Decisions = $decisions.ToArray()
        Aliases = $aliases.ToArray()
        Added = $added.ToArray()
    }
}

# Returns the platform of a patch file name: shared, windows or linux.
function Get-RexglueSeriesPlatform([string]$PatchName) {
    if ($PatchName -match '\.(windows|linux)\.patch$') { return $Matches[1] }
    return 'shared'
}

# Returns the destination paths named by the diff headers of a patch file.
function Get-RexglueDiffPaths([string]$PatchPath) {
    $paths = [Collections.Generic.List[string]]::new()
    foreach ($m in [regex]::Matches([IO.File]::ReadAllText($PatchPath), '(?m)^diff --git a/\S+ b/(\S+)$')) {
        if (-not $paths.Contains($m.Groups[1].Value)) { $paths.Add($m.Groups[1].Value) }
    }
    return $paths.ToArray()
}

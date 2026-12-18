# Deterministic checks of tools\_progress.ps1 and tools\_test_history.ps1 on synthetic time.
# Uses isolated temporary directories only; nothing sleeps and no external process is started.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
. (Join-Path $PSScriptRoot '..\tools\_test_history.ps1')
. (Join-Path $PSScriptRoot '..\tools\_progress.ps1')
. (Join-Path $PSScriptRoot '..\tools\_test_runner.ps1')

$failures = 0
$checks = 0
$clock = [datetime]'2026-11-27T16:00:00'

function Equal($actual, $expected, [string]$what) {
    $script:checks++
    if ("$actual" -cne "$expected") {
        $script:failures++
        Write-Host "FAIL $what`n  expected: $expected`n  actual:   $actual"
    }
}

function Check([bool]$condition, [string]$what) {
    $script:checks++
    if (-not $condition) {
        $script:failures++
        Write-Host "FAIL $what"
    }
}

function New-Reporter($Groups, [bool]$Interactive = $false, [double]$Interval = 0, $Sink = $null) {
    if ($null -eq $Sink) { $Sink = New-Object System.Collections.Generic.List[string] }
    $writer = { param([string]$Text, [bool]$NoNewline) $Sink.Add($Text) }.GetNewClosure()
    New-ProgressReporter $Groups 0 $Interactive $writer $Interval $clock
}

function Known([string]$Name, [double]$Seconds, [string]$Platform = 'windows') {
    New-ProgressGroup $Name $Platform 'main' 0 $Seconds $true $Seconds
}

function Eta($R, [double]$Now) { (Get-ProgressEta $R $Now).Seconds }

# Formatting and progress accounting
Equal (Get-ProgressPercent 87 95) 91 'percent of 87/95'
Equal (Get-ProgressPercent 14 14) 100 'complete'
Equal (Get-ProgressPercent 0 0) 0 'zero total avoids divide by zero'
Equal (Get-ProgressPercent 30 10) 100 'done above total is capped'
Equal (Format-Elapsed 3) '3s' 'elapsed seconds'
Equal (Format-Elapsed 59.9) '59s' 'elapsed under a minute'
Equal (Format-Elapsed 60) '1m 00s' 'elapsed one minute'
Equal (Format-Elapsed 1902) '31m 42s' 'elapsed minutes'
Equal (Format-Elapsed 6138) '1h 42m 18s' 'elapsed hours'
Equal (Format-Elapsed -5) '0s' 'negative elapsed'
Equal (Format-ShortDuration 2.1) '2.1s' 'short duration'
Equal (Format-Rounded 270) '4m 30s' 'rounded minutes and seconds'
Equal (Format-Rounded 1080) '18m' 'rounded whole minutes'
Equal (Format-Rounded 6120) '1h 42m' 'rounded hours'
Equal (Format-Rounded 0) '0s' 'zero estimate formats as 0s'
Equal (Format-Rounded -10) '0s' 'negative estimate clamped to 0s'
Equal (Format-Eta $null) 'calculating' 'null ETA'
Equal (Format-Eta ([pscustomobject]@{ Seconds = [double]::NaN; Confident = $true })) 'calculating' 'NaN ETA'
Equal (Format-Eta ([pscustomobject]@{ Seconds = 1260; Confident = $true })) '21m' 'confident ETA'
Equal (Format-Eta ([pscustomobject]@{ Seconds = 1260; Confident = $false })) '~21m (low confidence)' 'low-confidence ETA'
Equal (Format-Finish ([datetime]'2026-11-27T23:20:00') ([pscustomobject]@{ Seconds = 1260; Confident = $true })) '23:41' 'finish time'
Equal (Format-Finish ([datetime]'2026-11-27T23:50:00') ([pscustomobject]@{ Seconds = 1260; Confident = $true })) '00:11 (+1d)' 'finish after midnight'
Equal (Format-Finish ([datetime]'2026-11-27T09:05:00') ([pscustomobject]@{ Seconds = 60; Confident = $false })) '~09:06' 'low-confidence finish'
Equal (Format-Finish ([datetime]'2026-11-27T09:05:00') $null) '' 'no ETA, no finish'
Equal (Format-ChecksText 1284220 2039231 $true) '1,284,220 / ~2,039,231' 'estimated checks total'
Equal (Format-ChecksText 12845 $null $false) '12,845' 'unknown checks total'
Equal (Format-ChecksText $null $null $false) '' 'no checks'
Equal (Format-Change 6480 7440) '-16m 00s, -12.9%' 'faster run delta'
Equal (Format-Change 75 60) '+15s, +25.0%' 'slower run delta'

$child = ConvertFrom-ChildProgress '@@crackdown-progress checks=420 total=1000 estimate=1 detail=heap'
Check ($child.Checks -eq 420 -and $child.Expected -eq 1000 -and $child.Estimate -and $child.Detail -eq 'heap') 'child progress line parsed'
Check ($null -eq (ConvertFrom-ChildProgress 'PASS: ok')) 'normal line is not child progress'
Check ($null -eq (ConvertFrom-ChildProgress '@@crackdown-progress checks=abc')) 'malformed progress ignored'
Equal (Get-FinalCheckCount @('x', 'sdk_patch_guards_tests: passed (92 checks)')) 92 'Crackdown check count format'
Equal (Get-FinalCheckCount @('x', '13666 checks, 0 failed')) 13666 'Dragon check count format'

$savedAnimate = $env:CRACKDOWN_TEST_ANIMATE
$env:CRACKDOWN_TEST_ANIMATE = '1'
Check (Test-InteractiveConsole) 'CRACKDOWN_TEST_ANIMATE=1 forces interactive mode'
$env:CRACKDOWN_TEST_ANIMATE = '0'
Check (-not (Test-InteractiveConsole)) 'CRACKDOWN_TEST_ANIMATE=0 forces plain lines'
if ($null -eq $savedAnimate) { Remove-Item Env:\CRACKDOWN_TEST_ANIMATE } else { $env:CRACKDOWN_TEST_ANIMATE = $savedAnimate }

# ETA accounting
$r = New-Reporter @((Known 'a' 10), (Known 'b' 20), (Known 'huge' 3600), (Known 'tiny' 1))
Equal (Eta $r 0) 3631 'ETA sums remaining groups'
Start-ProgressGroup $r 'a' 0
Complete-ProgressGroup $r 'PASS' 10
Start-ProgressGroup $r 'b' 10
Complete-ProgressGroup $r 'PASS' 30
Equal (Eta $r 30) 3601 'remaining ETA accounts for expensive group'
Start-ProgressGroup $r 'huge' 30
Equal (Eta $r 1830) 1801 'running group subtracts elapsed time'
$at = (Eta $r 3630)
Check ($at -gt 500) 'group at estimate keeps positive overrun buffer'
$later = (Eta $r 7230)
Check ($later -gt $at) 'overrunning group raises ETA instead of sticking at zero'
Equal $later (0.15 * 7200 + 1) 'overrun share matches expected factor'
Check ((Get-ProgressEta $r 7230).Confident) 'history makes ETA confident'
Complete-ProgressGroup $r 'PASS' 7230
Start-ProgressGroup $r 'tiny' 7230
Complete-ProgressGroup $r 'PASS' 7231
Equal (Eta $r 7231) 0 'finished run has zero ETA'

# Skipped/manual groups with 0.0 estimate do not inflate remaining ETA; Complete-ProgressRun emits 100% + ETA 0s
$skipSink = New-Object System.Collections.Generic.List[string]
$skipRep = New-Reporter @((Known 'work' 10), (New-ProgressGroup 'manual_gui' 'windows' 'main' 0 0.0 $true $null)) $false 0 $skipSink
Equal (Eta $skipRep 0) 10 'manual/skipped group adds 0s to ETA'
Check ((Get-ProgressEta $skipRep 0).Confident) 'manual/skipped group does not reduce ETA confidence'
Start-ProgressGroup $skipRep 'work' 0
Complete-ProgressGroup $skipRep 'PASS' 10
Start-ProgressGroup $skipRep 'manual_gui' 10
Complete-ProgressGroup $skipRep 'SKIPPED' 10
Complete-ProgressRun $skipRep 10
Check ($skipSink[$skipSink.Count - 1].Contains('[2/2] 100% | complete') -and $skipSink[$skipSink.Count - 1].Contains('ETA 0s')) 'Complete-ProgressRun emits 100% and ETA 0s'

$unknown = New-Reporter @((New-ProgressGroup 'new-1'), (New-ProgressGroup 'new-2'), (New-ProgressGroup 'new-3'))
$first = Get-ProgressEta $unknown 0
Check ($first.Seconds -eq 45 -and -not $first.Confident) 'unknown groups use conservative default marked low confidence'
Start-ProgressGroup $unknown 'new-1' 0
Complete-ProgressGroup $unknown 'PASS' 40
$second = Get-ProgressEta $unknown 40
Check ($second.Seconds -eq 80 -and -not $second.Confident) 'completed groups calibrate remaining unknown estimates'

# Progress lines and redirected vs interactive rendering
$redirected = New-Object System.Collections.Generic.List[string]
$r = New-Reporter @((Known 'a' 100), (Known 'b' 10)) $false 0 $redirected
Start-ProgressGroup $r 'a' 0
Equal $redirected.Count 1 'group start emits one line'
foreach ($second in 1..29) { $null = Update-Progress $r $second }
Equal $redirected.Count 1 'redirected output throttles within interval'
foreach ($second in 30..90) { $null = Set-ProgressChecks $r $second ($second * 100) 1000000 $true 'step 4' }
Equal $redirected.Count 4 'one line per interval'
Check (($redirected -join '').IndexOf("`r") -lt 0 -and ($redirected -join '').IndexOf([char]27) -lt 0) 'redirected output has no CR or ANSI escapes'

$live = New-Object System.Collections.Generic.List[string]
$i = New-Reporter @('a', 'b') $true 0 $live
$i.Width = 100
Start-ProgressGroup $i 'a' 0
$null = Update-Progress $i 0.5
$null = Update-Progress $i 1.0
$frames = @($live | Where-Object { $_.StartsWith("`r") })
Equal $frames.Count 2 'interactive mode redraws line'
Check ($frames[0].StartsWith("`r| [0/2]") -and $frames[1].StartsWith("`r/ [0/2]") -and $frames[0].Length -eq 101) 'spinner advances and fits width'
Clear-ProgressLine $i
Check ($live[$live.Count - 1].StartsWith("`r") -and $live[$live.Count - 1].Trim() -eq '') 'progress line cleared on completion'

# Timing report
$timing = New-Reporter @((Known 'fast' 2), (Known 'slow' 1000), (Known 'mid' 100), (Known 'broken' 5), (Known 'absent' 5), (Known 'never' 5))
foreach ($row in @(@('fast', 'PASS', 0, 2.5), @('slow', 'PASS', 2.5, 1702.5), @('mid', 'PASS', 1702.5, 1832.5), @('broken', 'FAIL', 1832.5, 2032.5), @('absent', 'SKIPPED', 2032.5, 2032.5))) {
    Start-ProgressGroup $timing $row[0] $row[2]
    Complete-ProgressGroup $timing $row[1] $row[3] 10
}
$report = @(Format-TimingReport $timing 2032.5 0 ([pscustomobject]@{ seconds = 2400.0; at = '2026-11-26T16:00:00' }))
$text = $report -join "`n"
Check ($text.Contains('Total execution time: 33m 52s')) 'total execution time in report'
Check ($text.Contains('Groups: 3 PASS, 1 FAIL, 1 SKIPPED, 0 BLOCKED') -and $text.Contains('Incomplete: 5/6 groups finished')) 'group counts and incomplete marker'
Check ($text.Contains('WARNING: slow took 28m 20s, usually 16m 40s (+11m 40s, +70.0%); not a failure')) 'regression warning emitted'
Check ($text.Contains('Previous comparable run: 40m 00s (2026-11-26T16:00:00)')) 'previous comparable run shown'

# Timing history persistence in isolated temp directory
$tempRoot = [IO.Path]::GetTempPath()
$folder = Join-Path $tempRoot "crackdown-test-history-$PID"
$safeFolder = Assert-SafeIsolatedPath $folder $tempRoot $repoRoot
$path = Join-Path $safeFolder 'test-history\timings.json'
try {
    $history = New-TestHistory $path
    Check ($history.Groups.Count -eq 0 -and $history.Problem -eq '' -and $history.Writable) 'missing history degrades to empty writable state'
    $key = Get-TimingKey 'windows' 'lote1' 'crackdown_lote1_runtime_tests'
    Check (Add-TimingSample $history $key 'PASS' 12.346 25 $clock) 'pass sample stored'
    $fastKey = Get-TimingKey 'windows' 'lote1' 'fast_subsecond_test'
    Check (Add-TimingSample $history $fastKey 'PASS' 0.002 $null $clock) 'subsecond sample (<5ms) clamped to 0.01s and stored'
    foreach ($state in 'FAIL', 'SKIPPED', 'BLOCKED', 'RUNNING', 'WAITING', '') {
        Check (-not (Add-TimingSample $history $key $state 5)) "$state is not stored as timing"
    }
    foreach ($bad in 0, -1, $null, 'soon', [double]::NaN, [double]::PositiveInfinity) {
        Check (-not (Add-TimingSample $history $key 'PASS' $bad)) "invalid duration '$bad' rejected"
    }
    Check (-not (Add-RunSample $history 'lote1' $false 100 5)) 'incomplete run not stored'
    Check (Add-RunSample $history 'lote1' $true 100 5 $clock) 'complete run stored'
    Check (Save-TestHistory $history) 'atomic save succeeds'
    Check (-not (Save-TestHistory $history)) 'no-op save returns false'
    Equal (@(Get-ChildItem -LiteralPath (Split-Path $path)).Count) 1 'no leftover temp files'

    $again = New-TestHistory $path
    Equal ((Get-HistoryDurations $again $key) -join ',') '12.35' 'persisted duration round-trips'
    Equal ((Get-HistoryDurations $again $fastKey) -join ',') '0.01' 'subsecond duration survives persistence'
    Equal $again.Groups[$key][0].checks 25 'persisted check count round-trips'
    Check ((Get-PreviousRun $again 'lote1').seconds -eq 100 -and $null -eq (Get-PreviousRun $again 'pure')) 'mode isolation preserved'

    foreach ($seconds in 1..20) { $null = Add-TimingSample $again $key 'PASS' $seconds; $null = Save-TestHistory $again }
    $bounded = New-TestHistory $path
    Equal ((Get-HistoryDurations $bounded $key) -join ',') '13,14,15,16,17,18,19,20' 'sample window bounded to 8'
    Equal (Get-DurationEstimate $bounded 'windows' 'lote1' 'crackdown_lote1_runtime_tests').Seconds 16.5 'median estimate'

    # Concurrent merge preserves samples from both handles
    $one = New-TestHistory $path
    $two = New-TestHistory $path
    $null = Add-TimingSample $one 'windows|lote1|from-one' 'PASS' 3
    $null = Add-TimingSample $two 'windows|lote1|from-two' 'PASS' 4
    Check ((Save-TestHistory $one) -and (Save-TestHistory $two)) 'two writers both save'
    $both = New-TestHistory $path
    Check ($both.Groups.ContainsKey('windows|lote1|from-one') -and $both.Groups.ContainsKey('windows|lote1|from-two')) 'merge preserves both entries'

    # Corrupt/invalid history recovery and future-schema protection
    $good = [IO.File]::ReadAllText($path)
    foreach ($broken in @('', '   ', '{', 'not json', '[1, 2]', '{"schema":0}', '{"schema":1,"groups":{"k":[{"seconds":"bad"}]}}')) {
        [IO.File]::WriteAllText($path, $broken)
        $recovered = New-TestHistory $path
        Check ($recovered.Groups.Count -eq 0 -and $recovered.Writable) "corrupt history handled safely"
        $null = Add-TimingSample $recovered $key 'PASS' 9
        Check ((Save-TestHistory $recovered) -and (New-TestHistory $path).Groups.ContainsKey($key)) 'next save repairs corrupt file'
    }
    $newer = '{"schema":99,"groups":{"windows|lote1|a":[{"seconds":5}]}}'
    [IO.File]::WriteAllText($path, $newer)
    $future = New-TestHistory $path
    $null = Add-TimingSample $future $key 'PASS' 12
    Check ($future.Groups.Count -eq 0 -and $future.Problem -eq 'a newer schema' -and -not (Save-TestHistory $future) -and [IO.File]::ReadAllText($path) -eq $newer) 'newer schema never overwritten'

    # Atomic replace leaves existing file intact when locked
    [IO.File]::WriteAllText($path, $good)
    $locked = New-TestHistory $path
    $null = Add-TimingSample $locked $key 'PASS' 12
    $hold = [IO.File]::Open($path, 'Open', 'Read', 'None')
    try { Check (-not (Save-TestHistory $locked)) 'locked file fails save gracefully' } finally { $hold.Dispose() }
    Equal ([IO.File]::ReadAllText($path)) $good 'locked file remains intact'
    Equal (@(Get-ChildItem -LiteralPath (Split-Path $path)).Count) 1 'failed atomic write cleans up temp file'
} finally {
    $verified = Assert-SafeIsolatedPath $safeFolder $tempRoot $repoRoot
    Remove-Item -LiteralPath $verified -Recurse -Force -ErrorAction SilentlyContinue
}

# The estimate a compact parent run draws: one marker line at most every two seconds, none without a sink.
$etaLines = New-Object System.Collections.Generic.List[string]
$etaReporter = New-Reporter @((Known 'a' 100), (Known 'b' 100))
$etaReporter.EtaSink = { param([string]$Line) $etaLines.Add($Line) }.GetNewClosure()
Start-ProgressGroup $etaReporter 'a' 0
Equal $etaLines.Count 1 'the estimate is sent when a group starts'
Check ($etaLines[0] -match '^@@crackdown-eta\|.+\|~?\d\d:\d\d$') 'the estimate marker carries the ETA text and the finish time'
$null = Update-Progress $etaReporter 1 -Force
Equal $etaLines.Count 1 'the estimate is not repeated within two seconds'
$null = Update-Progress $etaReporter 3 -Force
Equal $etaLines.Count 2 'the estimate is repeated after two seconds'
$quietReporter = New-Reporter @((Known 'a' 100))
Start-ProgressGroup $quietReporter 'a' 0
$null = Update-Progress $quietReporter 5 -Force
Check ($null -eq $quietReporter.EtaSink) 'a run without a parent sends no estimate'

# A history of near-zero durations never produces absurd percentages or regressions.
Equal (Format-Change 0.3 0.01) '+0s' 'a change against a base of about nothing shows no percentage'
Equal (Format-Change 90 60) '+30s, +50.0%' 'a change against a real base keeps its percentage'
$tiny = New-Reporter @((Known 'tiny' 0.02))
Start-ProgressGroup $tiny 'tiny' 0
Complete-ProgressGroup $tiny 'PASS' 40
Equal (Get-Regressions $tiny).Count 0 'a group whose history is a fraction of a second is never reported as a regression'
$real = New-Reporter @((Known 'real' 20))
Start-ProgressGroup $real 'real' 0
Complete-ProgressGroup $real 'PASS' 60
Equal (Get-Regressions $real).Count 1 'a group three times slower than a real history is still reported'

if ($failures) { Write-Host "$failures of $checks progress script checks failed"; exit 1 }
Write-Host "progress_script_tests: passed ($checks checks)"
exit 0

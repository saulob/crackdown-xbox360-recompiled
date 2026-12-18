# Simulated: synthetic schema 1 and 2 CSV files through the production comparison of tools\sdk-benchmark-compare.ps1. No
# benchmark is built or run.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
. (Join-Path $repoRoot 'tools\_test_runner.ps1')
. (Join-Path $repoRoot 'tools\sdk-benchmark-compare.ps1')

$failures = 0
$checks = 0
function Check([bool]$Condition, [string]$What) {
    $script:checks++
    if (-not $Condition) { $script:failures++; Write-Output "FAIL: $What" }
}

$tempRoot = [IO.Path]::GetTempPath()
$work = Assert-SafeIsolatedPath (Join-Path $tempRoot "crackdown-benchmark-compare-$PID") $tempRoot $repoRoot
New-Item -ItemType Directory -Force -Path $work | Out-Null

$header = 'schema,test_case,benchmark,samples,iterations,mean_ns,mean_low_ns,mean_high_ns,std_dev_ns,outlier_variance,outliers_low_severe,outliers_high_severe,config,commit,sdk_version,compiler,os,os_version,arch,cpu,logical_cores,memory_mb,run_utc'
function Write-Csv([string]$Name, [object[]]$Rows, [string]$Config = 'Release', [string]$Cpu = 'Test CPU', [string]$Schema = '2') {
    # Schema 1 (v0.14) has no outlier columns.
    $outliers = if ($Schema -eq '1') { '' } else { '0,0,0,' }
    $lines = @($(if ($Schema -eq '1') { $header.Replace('outlier_variance,outliers_low_severe,outliers_high_severe,', '') } else { $header }))
    foreach ($row in $Rows) {
        $lines += "$Schema,""$($row[0])"",""$($row[1])"",100,10,$($row[2]),$($row[3]),$($row[4]),1,$outliers$Config,abc1234,0.15.0,clang 22,Windows,10.0,x86_64,""$Cpu"",16,32768,20261216T000000Z"
    }
    $path = Join-Path $work $Name
    [IO.File]::WriteAllLines($path, $lines)
    return $path
}

try {
    $old = Write-Csv 'old.csv' @(
        @('Shared memory requests', 'valid range, batch', 100, 95, 105),
        @('Shared memory requests', 'one invalid page', 200, 190, 210),
        @('Register runs', 'old: one at a time', 300, 290, 310),
        @('Removed case', 'gone, with a comma', 50, 45, 55))
    $new = Write-Csv 'new.csv' @(
        @('Shared memory requests', 'valid range, batch', 80, 75, 85),
        @('Shared memory requests', 'one invalid page', 230, 220, 240),
        @('Register runs', 'old: one at a time', 305, 295, 315),
        @('Host viewport', 'cached', 10, 9, 11))
    $report = Compare-SdkBenchmarkCsv $old $new
    $verdict = @{}
    foreach ($row in $report.Rows) { $verdict[$row.Key] = $row }
    Check ($report.Rows.Count -eq 3) 'three benchmarks are in both runs'
    Check ($verdict['Shared memory requests | valid range, batch'].Verdict -eq 'faster') 'disjoint lower interval is faster'
    Check ($verdict['Shared memory requests | one invalid page'].Verdict -eq 'slower') 'disjoint higher interval is slower'
    Check ($verdict['Register runs | old: one at a time'].Verdict -eq 'no difference') 'overlapping intervals show no difference'
    Check ([Math]::Abs($verdict['Shared memory requests | valid range, batch'].Ratio - 0.8) -lt 1e-9) 'the ratio is candidate over baseline'
    Check ($report.OnlyBaseline -contains 'Removed case | gone, with a comma') 'a quoted name with a comma is read and reported as baseline only'
    Check ($report.OnlyCandidate -contains 'Host viewport | cached') 'a case new in the candidate is reported, not compared'
    Check ($report.Warnings.Count -eq 0) 'two Release runs of one machine give no warning'
    Check (@($report.Lines | Where-Object { $_ -match '1 faster, 1 slower, 1 without a difference' }).Count -eq 1) 'the summary counts each verdict'

    $debug = Write-Csv 'debug.csv' @(,@('Shared memory requests', 'valid range, batch', 80, 75, 85)) -Config 'Debug'
    $other = Write-Csv 'other.csv' @(,@('Shared memory requests', 'valid range, batch', 80, 75, 85)) -Cpu 'Other CPU'
    Check (@((Compare-SdkBenchmarkCsv $old $debug).Warnings | Where-Object { $_ -match 'not Release' }).Count -eq 1) 'a Debug run is flagged'
    Check (@((Compare-SdkBenchmarkCsv $old $other).Warnings | Where-Object { $_ -match 'different machines' }).Count -eq 1) 'runs of two machines are flagged'

    $schema1 = Write-Csv 'schema1.csv' @(,@('Shared memory requests', 'valid range, batch', 80, 75, 85)) -Schema '1'
    Check (@((Compare-SdkBenchmarkCsv $schema1 $new).Rows).Count -eq 1) 'a v0.14 schema 1 run compares with a v0.15 schema 2 run'
    $schema3 = Write-Csv 'schema3.csv' @(,@('A', 'b', 1, 1, 1)) -Schema '3'
    $threw = $false
    try { $null = Compare-SdkBenchmarkCsv $old $schema3 } catch { $threw = $_.Exception.Message -match 'schema 3' }
    Check $threw 'another schema is refused'
    $twice = Write-Csv 'twice.csv' @(@('A', 'b', 1, 1, 1), @('A', 'b', 2, 2, 2))
    $threw = $false
    try { $null = Read-SdkBenchmarkCsv $twice } catch { $threw = $_.Exception.Message -match 'twice' }
    Check $threw 'a benchmark listed twice is refused'
    $threw = $false
    try { $null = Read-SdkBenchmarkCsv (Join-Path $work 'missing.csv') } catch { $threw = $true }
    Check $threw 'a missing file is refused'

    # A run measured under other conditions, or one whose whole figures moved together, is not evidence about the SDK.
    function New-Rows([double]$Scale = 1.0, [hashtable]$Only = @{}, [double]$ReferenceScale = 0) {
        if ($ReferenceScale -le 0) { $ReferenceScale = $Scale }
        $rows = @()
        foreach ($i in 1..24) {
            $mean = (100 + 40 * $i) * $(if ($Only.ContainsKey($i)) { $Only[$i] } else { $Scale })
            $rows += , @('Cases', "benchmark $i", $mean, ($mean * 0.97), ($mean * 1.03))
        }
        foreach ($i in 1..4) { $mean = 2.0 * $i * $ReferenceScale; $rows += , @('Cases', "baseline: empty $i", $mean, ($mean * 0.97), ($mean * 1.03)) }
        return $rows
    }
    function Write-Record([string]$Csv, [hashtable]$Changes = @{}) {
        $record = [ordered]@{ affinity = 'performance cores 0xFFFF'; power_plan = 'High performance'; priority = 'high'; optimization = '-O3 -DNDEBUG'; flags_hash = 'AAAA'
            instrumentation = ''; topology = 'class 1: 8 cores, 16 threads'; cpu = 'Test CPU'; samples = 100; sdk_commit = ('a' * 40); patch_fingerprint = ('b' * 64)
            harness_equivalent = $true; load_percent_start = 5; busy_processes_start = @() }
        foreach ($key in $Changes.Keys) { $record[$key] = $Changes[$key] }
        [IO.File]::WriteAllText((Get-SdkBenchmarkEnvironmentPath $Csv), ($record | ConvertTo-Json))
    }
    $steadyA = Write-Csv 'steady-a.csv' (New-Rows 1.0)
    Write-Record $steadyA

    $slowAll = Write-Csv 'slow-all.csv' (New-Rows 1.64)
    Write-Record $slowAll
    $report = Compare-SdkBenchmarkCsv @($steadyA) @($slowAll)
    Check ($report.Compromised -and $report.Reasons -match 'whole run moved together' -and $report.Reasons -match 'empty reference benchmarks') 'a uniform slowdown, the empty reference benchmarks included, is a compromised comparison'
    Check ($report.MedianRatio -gt 1.6 -and $report.MedianRatio -lt 1.7 -and $report.SameDirectionShare -gt 0.9) 'the shift of the whole run is measured'
    Check ((Get-SdkBenchmarkSummary $report)[0] -like 'COMPARISON POTENTIALLY COMPROMISED*' -and (Get-SdkBenchmarkSummary $report) -match 'candidates to repeat, not findings') 'the summary says the differences are not findings'
    Check (@($report.Rows | Where-Object Beyond -ne '').Count -eq 0) 'a pure shift leaves no case beyond the shift of the run'

    $oneSlow = Write-Csv 'one-slow.csv' (New-Rows 1.0 @{ 7 = 2.0 })
    Write-Record $oneSlow
    $report = Compare-SdkBenchmarkCsv @($steadyA) @($oneSlow)
    Check (-not $report.Compromised -and @($report.Rows | Where-Object Verdict -eq 'slower').Count -eq 1) 'one genuinely slower case is a finding, not a compromised comparison'

    $shiftedCase = Write-Csv 'shifted-and-slow.csv' (New-Rows 1.64 @{ 7 = 3.2 })
    Write-Record $shiftedCase
    $report = Compare-SdkBenchmarkCsv @($steadyA) @($shiftedCase)
    Check ($report.Compromised -and @($report.Rows | Where-Object Beyond -eq 'slower').Count -eq 1 -and (@($report.Rows | Where-Object Beyond -eq 'slower')[0].Key -like '*benchmark 7*')) 'a case that moved beyond the shift of the whole run is singled out as a candidate'

    $referenceOnly = Write-Csv 'reference-only.csv' (New-Rows 1.0 @{} 1.6)
    Write-Record $referenceOnly
    $report = Compare-SdkBenchmarkCsv @($steadyA) @($referenceOnly)
    Check ($report.Compromised -and $report.Reasons -match 'empty reference benchmarks' -and $report.Reasons -notmatch 'whole run moved') 'empty benchmarks that run no SDK code moving is enough to compromise a comparison'

    $same = Write-Csv 'same.csv' (New-Rows 1.01)
    Write-Record $same
    Check (-not (Compare-SdkBenchmarkCsv @($steadyA) @($same)).Compromised) 'two runs under the same conditions are not compromised'

    # The conditions of the two sides.
    foreach ($case in @(
            @{ Name = 'affinity'; Change = @{ affinity = 'none' }; Reason = 'affinity differs' },
            @{ Name = 'power'; Change = @{ power_plan = 'Balanced' }; Reason = 'power_plan differs' },
            @{ Name = 'flags'; Change = @{ flags_hash = 'BBBB' }; Reason = 'flags_hash differs' },
            @{ Name = 'optimization'; Change = @{ optimization = '-O1' }; Reason = 'optimization differs' },
            @{ Name = 'instrumentation'; Change = @{ instrumentation = '-DTRACY_ENABLE' }; Reason = 'instrumentation differs' },
            @{ Name = 'priority'; Change = @{ priority = 'normal' }; Reason = 'priority differs' },
            @{ Name = 'topology'; Change = @{ topology = 'class 0: 8 cores, 8 threads' }; Reason = 'topology differs' },
            @{ Name = 'samples'; Change = @{ samples = 10 }; Reason = 'samples differs' },
            @{ Name = 'harness'; Change = @{ harness_equivalent = $false; harness_problems = @('rexapp-objects-monolithic compiles a.cpp with other flags than rexapp-objects') }; Reason = 'harness is not equivalent' },
            @{ Name = 'busy'; Change = @{ load_percent_start = 80; busy_processes_start = @('Game 83%') }; Reason = 'machine was busy' }
        )) {
        $candidate = Write-Csv "cond-$($case.Name).csv" (New-Rows 1.0)
        Write-Record $candidate $case.Change
        $report = Compare-SdkBenchmarkCsv @($steadyA) @($candidate)
        Check ($report.Compromised -and ($report.Reasons -join ';') -like "*$($case.Reason)*") "a candidate with another $($case.Name) is a compromised comparison"
    }
    $unknownCpu = Write-Csv 'cpu-unknown.csv' (New-Rows 1.0)
    Write-Record $unknownCpu @{ cpu = 'unknown' }
    Check (-not (Compare-SdkBenchmarkCsv @($steadyA) @($unknownCpu)).Compromised) 'a processor name that was not recorded is unknown, not another processor'
    $commits = Write-Csv 'commits.csv' (New-Rows 1.0)
    Write-Record $commits @{ sdk_commit = ('c' * 40); patch_fingerprint = ('d' * 64) }
    $report = Compare-SdkBenchmarkCsv @($steadyA) @($commits)
    Check (-not $report.Compromised -and ($report.Limits -join ';') -like '*sdk_commit differs*' -and ($report.Limits -join ';') -like '*patch_fingerprint differs*') 'another SDK commit or patch series is the change under test: said, not judged'
    $noRecord = Write-Csv 'no-record.csv' (New-Rows 1.0)
    $report = Compare-SdkBenchmarkCsv @($steadyA) @($noRecord)
    Check (-not $report.Compromised -and ($report.Limits -join ';') -like '*no environment record*') 'a run without a record is a limit of the comparison, not a verdict'
    $otherMachine = Write-Csv 'machine.csv' (New-Rows 1.0) 'Release' 'Another CPU'
    Write-Record $otherMachine
    Check ((Compare-SdkBenchmarkCsv @($steadyA) @($otherMachine)).Compromised) 'runs from different machines are a compromised comparison'

    # Several runs a side: a case counts only when every candidate run is beyond every baseline run.
    $steadyB = Write-Csv 'steady-b.csv' (New-Rows 1.0 @{ 3 = 1.02 })
    Write-Record $steadyB
    $mixedA = Write-Csv 'mixed-a.csv' (New-Rows 1.0 @{ 5 = 1.6 })
    Write-Record $mixedA
    $mixedB = Write-Csv 'mixed-b.csv' (New-Rows 1.0)
    Write-Record $mixedB
    $report = Compare-SdkBenchmarkCsv @($steadyA, $steadyB) @($mixedA, $mixedB)
    Check (-not $report.Compromised -and @($report.Rows | Where-Object Verdict -eq 'slower').Count -eq 0) 'a case slower in only one of two candidate runs is not slower'
    $steadyC = Write-Csv 'steady-c.csv' (New-Rows 1.0 @{ 5 = 1.62 })
    Write-Record $steadyC
    $report = Compare-SdkBenchmarkCsv @($steadyA, $steadyB) @($mixedA, $steadyC)
    Check (@($report.Rows | Where-Object Verdict -eq 'slower').Count -eq 1 -and (@($report.Rows | Where-Object Verdict -eq 'slower')[0].Key -like '*benchmark 5*') -and ($report.Lines -join "`n") -like '*Runs: 2 baseline, 2 candidate*') 'a case slower in every candidate run is slower, and the report says how many runs each side has'
    Check ((Get-SdkBenchmarkEnvironmentPath 'x.csv') -eq 'x.environment.json') 'the record sits beside its CSV'
} finally {
    $safe = Assert-SafeIsolatedPath $work $tempRoot $repoRoot
    Remove-Item -LiteralPath $safe -Recurse -Force -ErrorAction SilentlyContinue
}

if ($failures -gt 0) {
    Write-Output "sdk_benchmark_compare_tests: FAILED ($checks checks, $failures failed)"
    exit 1
}
Write-Output "sdk_benchmark_compare_tests: passed ($checks checks)"
exit 0

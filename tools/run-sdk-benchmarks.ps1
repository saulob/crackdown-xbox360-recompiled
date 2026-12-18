<#
.SYNOPSIS
  Runs the ReXGlue SDK's own headless benchmarks (rextest_benchmark_all) in the patched SDK workspace and keeps the CSV in
  out\benchmarks, optionally compared with an earlier CSV, or compares two existing CSV files.

.DESCRIPTION
  The benchmark cases time SDK and GPU driver code on the CPU alone: no GPU, title, window or audio. The workspace must be
  at the pinned commit with the patch series applied; tools\build.ps1 prepares it. The run turns the SDK tests on in that
  workspace's build tree, builds and runs the Release benchmarks (the first run builds the SDK tests, which takes a
  while), then turns the tests off again. unit_tests links the object files of several modules together; the run links
  test-only copies of the ones that import from another linked module (tests\sdk_internal\unit_tests_objects.cmake), so
  the link has no LNK4217 warning and a single stb_image. A run is valid only when it wrote a new CSV that passes
  Test-SdkBenchmarkCsv: Release, the pinned SDK version and commit, numeric intervals. Each CSV is kept with a record of the
  conditions (<csv>.environment.json: CPU and its P/E cores, affinity, power plan, clock, load, build flags and their hash,
  whether the harness compiles like the shipped code, Catch2 seed, samples) and the Catch2 XML. -Repeat N measures N times
  under one configuration; -Affinity pins only this run's own process tree to the performance cores of a hybrid CPU
  (Auto, the default) or never (None); nothing else on the machine changes. -Baseline compares the new CSVs with earlier ones
  (several files of one side are joined with ;) and writes the report beside them: when the two sides were measured under
  different conditions, or the whole run moved together (the empty reference benchmarks too), the comparison is marked
  compromised and its differences are not presented as findings. The terminal shows one progress area; the whole output
  and one ZIP to share, crackdown-validation.zip, are in out\logs\validation\run_NNN. -Verbose prints every line as well.
  Close other programs first: a busy machine moves the figures. Not part of tools\test.ps1's groups; tools\test.ps1
  -Benchmark runs this script.
  Exit codes: 0 done, 1 a failure, 2 the workspace cannot be measured (missing, not patched or not configured).

.EXAMPLE
  .\tools\run-sdk-benchmarks.ps1                                      # every benchmark
  .\tools\run-sdk-benchmarks.ps1 -Filter "[gpu][benchmark]"           # only the GPU cases
  .\tools\run-sdk-benchmarks.ps1 -Baseline out\benchmarks\before.csv  # run, then compare with an earlier CSV
  .\tools\run-sdk-benchmarks.ps1 -Compare out\benchmarks\a.csv,out\benchmarks\b.csv   # baseline, then candidate
  .\tools\run-sdk-benchmarks.ps1 -Repeat 3 -Affinity PCores        # three runs on the performance cores
  .\tools\run-sdk-benchmarks.ps1 -Compare "a1.csv;a2.csv,b1.csv;b2.csv"   # several runs a side
#>
[CmdletBinding()]
param(
    [string]$Filter = '',
    [string[]]$Compare = @(),
    [string[]]$Baseline = @(),
    [int]$Jobs = 0,
    [ValidateRange(1, 20)]
    [int]$Repeat = 1,
    [ValidateSet('Auto', 'PCores', 'None')]
    [string]$Affinity = 'Auto'
)
$ErrorActionPreference = 'Stop'

$Root = Split-Path $PSScriptRoot -Parent
. (Join-Path $PSScriptRoot 'sdk-benchmark-compare.ps1')
. (Join-Path $PSScriptRoot '_benchmark.ps1')

# -Compare is two sides separated by a comma, the files of a side by a semicolon.
$sides = @($Compare | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
$compareMode = $sides.Count -gt 0
if ($compareMode) {
    if ($sides.Count -ne 2) { throw '-Compare takes two sides: the baseline CSV files, then the candidate CSV files' }
    if (@($Baseline | Where-Object { $_ }).Count) { throw '-Compare compares existing CSV files; it does not take -Baseline' }
    $compareBaseline = ConvertTo-BenchmarkPaths @($sides[0])
    $compareCandidate = ConvertTo-BenchmarkPaths @($sides[1])
    foreach ($file in @($compareBaseline) + @($compareCandidate)) { $null = Read-SdkBenchmarkCsv $file }
}
$baselineFiles = @(ConvertTo-BenchmarkPaths $Baseline)
foreach ($file in $baselineFiles) { $null = Read-SdkBenchmarkCsv $file }

$showVerbose = [bool]($PSBoundParameters.ContainsKey('Verbose') -and $PSBoundParameters['Verbose'])
$VerbosePreference = 'SilentlyContinue'
$compact = -not $env:CRACKDOWN_VALIDATION_CHILD

function Write-ComparisonReport([string[]]$BaselineCsvs, [string[]]$CandidateCsvs) {
    $outcome = Write-BenchmarkComparison $BaselineCsvs $CandidateCsvs (Split-Path $CandidateCsvs[0] -Parent) (Get-Date -Format 'yyyyMMdd-HHmmss')
    $outcome.Summary | ForEach-Object { Write-Output $_ }
    Write-Output "Baseline CSV:  $($BaselineCsvs -join '; ')"
    Write-Output "Candidate CSV: $($CandidateCsvs -join '; ')"
    Write-Output "Comparison:    $($outcome.Path)"
    return $outcome
}

if ($compact) {
    . (Join-Path $PSScriptRoot 'build-common.ps1')
    . (Join-Path $PSScriptRoot 'rexruntime-patch.ps1')
    . (Join-Path $PSScriptRoot '_validation.ps1')
    $bound = [ordered]@{}
    if ($compareMode) { $bound['Compare'] = (($compareBaseline -join ';') + ',' + ($compareCandidate -join ';')) }
    else {
        if ($Filter) { $bound['Filter'] = $Filter }
        if ($Jobs -gt 0) { $bound['Jobs'] = $Jobs }
        if ($Repeat -gt 1) { $bound['Repeat'] = $Repeat }
        if ($Affinity -ne 'Auto') { $bound['Affinity'] = $Affinity }
        if ($baselineFiles.Count) { $bound['Baseline'] = ($baselineFiles -join ';') }
    }
    $script:BenchmarkCsvs = @()
    if ($compareMode) {
        $title = 'SDK benchmark comparison'; $name = 'Compare benchmarks'
        $judge = $null
        $finish = {
            param($Step)
            Complete-BenchmarkValidation $compareCandidate $compareBaseline
        }
    } else {
        $info = Get-BenchmarkInfo $Root
        $script:BenchmarkJudged = $info
        $script:BenchmarkJudgedAt = Get-Date
        $title = 'SDK benchmarks'; $name = "Benchmark ReXGlue $($info.SdkVersion)"
        $judge = Get-BenchmarkJudge
        $finish = {
            param($Step)
            Complete-BenchmarkValidation @($script:BenchmarkCsvs) $baselineFiles
        }
    }
    exit (Invoke-CompactScript $PSCommandPath $bound $title $name 'WINDOWS' 'benchmark.log' $showVerbose $judge '' 28800 $finish)
}

if ($compareMode) {
    $null = Write-ComparisonReport $compareBaseline $compareCandidate
    exit 0
}
. (Join-Path $PSScriptRoot 'build-common.ps1')
. (Join-Path $PSScriptRoot 'rexruntime-patch.ps1')
$info = Get-BenchmarkInfo $Root
Invoke-SdkBenchmark $info $Filter $Jobs '' '' $Repeat $Affinity
# A compact run compares in its own process, so that the report is part of its share file.
if ($script:BenchmarkResult.Status -eq 'passed' -and $baselineFiles.Count -and -not $env:CRACKDOWN_VALIDATION_SUITES) {
    $null = Write-ComparisonReport $baselineFiles $script:BenchmarkResult.Csvs
}
exit $(switch ($script:BenchmarkResult.Status) { 'passed' { 0 } 'blocked' { 78 } default { 1 } })

# tools\_benchmark.ps1 and tools\run-sdk-benchmarks.ps1 without a benchmark: a replaced cmake, synthetic CSV files, a fake
# child for the compact run and a small CMake fixture for the monolithic object copies, all in an isolated temporary folder.
# No SDK workspace is configured or built, nothing under tools\rexglue is touched.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$tools = Join-Path $repoRoot 'tools'
foreach ($file in '_test_history', '_progress', '_test_runner', '_validation') { . (Join-Path $tools "$file.ps1") }
foreach ($file in 'sdk-benchmark-compare', 'build-common', 'rexruntime-patch', '_benchmark') { . (Join-Path $tools "$file.ps1") }

$script:failures = 0
$script:checks = 0
function Check([bool]$Condition, [string]$What) {
    $script:checks++
    if (-not $Condition) { $script:failures++; Write-Output "FAIL: $What" }
}

$tempRoot = [IO.Path]::GetTempPath()
$work = Assert-SafeIsolatedPath (Join-Path $tempRoot ('crackdown-benchmark-runner-' + [guid]::NewGuid().ToString('N'))) $tempRoot $repoRoot
New-Item -ItemType Directory -Path $work | Out-Null
$shell = (Get-Process -Id $PID).Path
$commit14 = '54dc932a01b044847f022810a6abbb9d4f8ca4d4'
$commit15 = '0a5135fadf3befbf7782a7417cef68c730c5b443'

function Write-FakeCsv([string]$Path, [string]$Version, [string]$Commit, [string]$Schema, [object[]]$Rows, [string]$Config = 'Release', [string]$When = '') {
    if (-not $When) { $When = [datetime]::UtcNow.ToString('yyyy-MM-ddTHH:mm:ssZ') }
    $head = 'schema,test_case,benchmark,samples,iterations,mean_ns,mean_low_ns,mean_high_ns,config,commit,sdk_version,compiler,os,os_version,arch,cpu,logical_cores,memory_mb,run_utc'
    $lines = @($head)
    foreach ($row in $Rows) {
        $lines += "$Schema,""$($row[0])"",""$($row[1])"",100,10,$($row[2]),$($row[3]),$($row[4]),$Config,$($Commit.Substring(0, 7)),$Version,clang 22,Windows,10.0,x86_64,""Test CPU"",16,32768,$When"
    }
    [IO.File]::WriteAllLines($Path, $lines)
}
$rows14 = @(@('Shared memory', 'valid range', 100, 95, 105), @('Shared memory', 'one page', 200, 190, 210), @('Gone', 'only old', 50, 45, 55))
$rows15 = @(@('Shared memory', 'valid range', 80, 75, 85), @('Shared memory', 'one page', 230, 220, 240), @('Fetch gather', 'new case', 10, 9, 11))
$started = [datetime]::UtcNow.AddMinutes(-5)

try {
    # The workspace is read, never changed; the installed runtime is never its target.
    $installed = Join-Path $repoRoot 'tools\rexglue'
    $installedBefore = if (Test-Path -LiteralPath $installed) { @(Get-ChildItem -LiteralPath $installed -Recurse -File | Measure-Object -Property Length -Sum | ForEach-Object { "$($_.Count)/$($_.Sum)" }) } else { @() }
    $info = Get-BenchmarkInfo $repoRoot
    $baseline = (Get-RexglueLayout $repoRoot 'Release').Baseline
    Check ($info.SdkVersion -eq $baseline['SDK_VERSION'] -and $info.Commit -eq $baseline['SDK_COMMIT']) 'the run measures the SDK baseline.env pins'
    Check ($info.Blocked -or $info.Source -like "*rexglue-sdk-$($info.SdkVersion)-*") 'the run uses the versioned SDK workspace'
    Check (-not ($info.Source -and $info.Source.StartsWith($installed, [StringComparison]::OrdinalIgnoreCase))) 'the workspace is not the installed runtime'
    $text = [IO.File]::ReadAllText((Join-Path $tools '_benchmark.ps1'))
    Check ($text -notmatch 'Update-RexglueRuntime|Install-StockRexglueRuntime|Sync-RexglueStaging|Write-RexglueStamp') 'the benchmark code never touches the installed runtime'
    $runner = [IO.File]::ReadAllText((Join-Path $tools 'run-sdk-benchmarks.ps1'))
    Check ($runner -notmatch '\$Stack|CompareAll' -and $runner -match '\[string\[\]\]\$Baseline' -and $runner -match '\$Repeat' -and $runner -match '\$Affinity') 'the runner measures one SDK and compares with an earlier CSV through -Baseline'

    # The CSV checks.
    $good = Join-Path $work 'good.csv'
    Write-FakeCsv $good '0.15.0' $commit15 '2' $rows15
    Check (@(Test-SdkBenchmarkCsv $good '0.15.0' $commit15 $started).Count -eq 0) 'a complete Release CSV of the right SDK is accepted'
    $v1 = Join-Path $work 'schema1.csv'
    Write-FakeCsv $v1 '0.14.0' $commit14 '1' $rows14
    Check (@(Test-SdkBenchmarkCsv $v1 '0.14.0' $commit14 $started).Count -eq 0) 'schema 1 (the kept v0.14 CSV) is still read'
    Check (@(Test-SdkBenchmarkCsv (Join-Path $work 'missing.csv') '0.15.0' $commit15 $started)[0] -like '*does not exist*') 'a CSV that does not exist is refused'
    $empty = Join-Path $work 'empty.csv'
    [IO.File]::WriteAllText($empty, '')
    Check (@(Test-SdkBenchmarkCsv $empty '0.15.0' $commit15 $started)[0] -like '*empty*') 'an empty CSV is refused'
    $header = Join-Path $work 'header.csv'
    [IO.File]::WriteAllText($header, "schema,test_case,benchmark`n")
    Check (@(Test-SdkBenchmarkCsv $header '0.15.0' $commit15 $started).Count -gt 0) 'a header with no rows is refused'
    $bad = Join-Path $work 'bad.csv'
    Write-FakeCsv $bad '0.15.0' $commit15 '3' $rows15
    Check ((@(Test-SdkBenchmarkCsv $bad '0.15.0' $commit15 $started) -join ';') -like '*schema*') 'an unknown schema is refused'
    $nan = Join-Path $work 'nan.csv'
    Write-FakeCsv $nan '0.15.0' $commit15 '2' (,@('Case', 'x', 'abc', 1, 2))
    Check ((@(Test-SdkBenchmarkCsv $nan '0.15.0' $commit15 $started) -join ';') -like '*positive number*') 'a result that is not a number is refused'
    $inverted = Join-Path $work 'inverted.csv'
    Write-FakeCsv $inverted '0.15.0' $commit15 '2' (,@('Case', 'x', 50, 60, 70))
    Check ((@(Test-SdkBenchmarkCsv $inverted '0.15.0' $commit15 $started) -join ';') -like '*outside its interval*') 'a mean outside its interval is refused'
    $debug = Join-Path $work 'debug.csv'
    Write-FakeCsv $debug '0.15.0' $commit15 '2' $rows15 'Debug'
    Check ((@(Test-SdkBenchmarkCsv $debug '0.15.0' $commit15 $started) -join ';') -like '*not Release*') 'a Debug CSV is refused'
    Check ((@(Test-SdkBenchmarkCsv $good '0.14.0' $commit14 $started) -join ';') -like '*expected 0.14.0*') 'a CSV of another SDK version is refused'
    Check ((@(Test-SdkBenchmarkCsv $good '0.15.0' $commit14 $started) -join ';') -like '*expected 54dc*') 'a CSV of another commit is refused'
    $old = Join-Path $work 'old.csv'
    Write-FakeCsv $old '0.15.0' $commit15 '2' $rows15 'Release' '2020-01-01T00:00:00Z'
    Check ((@(Test-SdkBenchmarkCsv $old '0.15.0' $commit15 $started) -join ';') -like '*before this run started*') 'a CSV older than the run is refused'
    $twice = Join-Path $work 'twice.csv'
    Write-FakeCsv $twice '0.15.0' $commit15 '2' @($rows15[0], $rows15[0])
    Check ((@(Test-SdkBenchmarkCsv $twice '0.15.0' $commit15 $started) -join ';') -like '*listed twice*') 'a repeated benchmark is refused'

    # One run with a replaced cmake: what is passed, restored and judged.
    $fake = Join-Path $work 'cmake.cmd'
    [IO.File]::WriteAllText($fake, @'
@echo off
>>"%FAKE_LOG%" echo %*
if "%~1"=="--build" goto build
if "%FAKE_MODE%"=="configfail" goto configfail
exit /b 0
:configfail
echo CMake Error: configure broke
exit /b 1
:build
echo %* | findstr /c:"rextest_benchmark_all" >nul || exit /b 0
if "%FAKE_MODE%"=="linkfail" goto linkfail
if "%FAKE_MODE%"=="nocsv" exit /b 0
if not exist "%~2\rextest" mkdir "%~2\rextest"
copy /y "%FAKE_CSV%" "%~2\rextest\rextest-benchmark-new.csv" >nul
exit /b 0
:linkfail
echo lld-link: error: undefined symbol: KernelValue
echo ninja: build stopped: subcommand failed.
exit /b 1
'@)
    $fakeLog = Join-Path $work 'cmake.log'
    $env:FAKE_LOG = $fakeLog
    function New-FakeInfo([string]$Name, [string]$Version, [string]$Commit) {
        $source = Join-Path $work "$Name\src"
        New-Item -ItemType Directory -Force (Join-Path $source 'tree\rextest') | Out-Null
        return [pscustomobject]@{ Blocked = ''; Source = $source; Tree = (Join-Path $source 'tree'); SdkVersion = $Version; Commit = $Commit; Series = ('A' * 64); Root = $repoRoot }
    }
    $flatTopology = [pscustomobject]@{ Cores = 8; Logical = 16; Hybrid = $false; PerformanceMask = [UInt64]0xFFFF; Groups = 1; Description = 'class 0: 8 cores, 16 threads' }
    function Invoke-Fake([string]$Mode, $Info, [string]$CsvPath, [int]$Repeat = 1, [string]$Affinity = 'Auto', $Topology = $flatTopology) {
        $env:FAKE_MODE = $Mode
        $env:FAKE_CSV = $CsvPath
        if (Test-Path -LiteralPath $fakeLog) { Remove-Item -LiteralPath $fakeLog }
        $destination = Join-Path (Split-Path $Info.Source -Parent) 'out'
        $lines = @(Invoke-SdkBenchmark $Info '' 0 $fake $destination $Repeat $Affinity $Topology)
        return [pscustomobject]@{ Lines = $lines; Result = $script:BenchmarkResult; Calls = @(if (Test-Path -LiteralPath $fakeLog) { Get-Content -LiteralPath $fakeLog }) }
    }

    $info15 = New-FakeInfo 'run-ok' '0.15.0' $commit15
    $csvOk = Join-Path $work 'fake-ok.csv'
    Write-FakeCsv $csvOk '0.15.0' $commit15 '2' $rows15
    $run = Invoke-Fake 'ok' $info15 $csvOk
    Check ($run.Result.Status -eq 'passed' -and (Test-Path -LiteralPath $run.Result.Csv -PathType Leaf) -and $run.Result.Rows -eq 3) 'a good run produces a validated CSV in the destination'
    Check ((Split-Path $run.Result.Csv -Leaf) -like 'rexglue-sdk-v0.15.0-*' -and $run.Lines -match '^Benchmark CSV: ' -and $run.Calls.Count -eq 4) 'the CSV is named by the SDK version; configure, the two builds and the restore ran once each'
    Check ($run.Calls[0] -like '*-DREXGLUE_BUILD_TESTS=ON*' -and $run.Calls[0] -like '*-DCMAKE_PROJECT_INCLUDE=*unit_tests_objects.cmake*') 'the configure turns the tests on and links the monolithic object copies'
    Check ($run.Calls[1] -like '--build*--target unit_tests*' -and $run.Calls[2] -like '--build*--target rextest_benchmark_all*') 'the executable is built before the benchmark target runs it'
    Check ($run.Calls[3] -like '*-DREXGLUE_BUILD_TESTS=OFF*' -and $run.Calls[3] -like '*-UCMAKE_PROJECT_INCLUDE*') 'the tests and the include are removed from the configuration afterwards'
    $sidecar = Get-SdkBenchmarkEnvironmentPath $run.Result.Csv
    $record = if (Test-Path -LiteralPath $sidecar -PathType Leaf) { Get-Content -LiteralPath $sidecar -Raw | ConvertFrom-Json } else { $null }
    Check ($record -and $record.sdk_version -eq '0.15.0' -and $record.sdk_commit -eq $commit15 -and $record.patch_fingerprint -eq ('A' * 64) -and $record.affinity -eq 'none' -and $record.config -eq 'Release' -and $record.samples -eq 100) 'the CSV is kept with a record of the SDK, the patch fingerprint, the affinity and the samples'
    Check ($record -and $record.cpu -and $record.power_plan -and $record.topology -and $null -ne $record.load_percent_start -and $record.PSObject.Properties['busy_processes_start']) 'the record holds the CPU, the power plan, the topology and the load at the start'
    Check (-not ($run.Calls -match '/FORCE|/IGNORE|allow-multiple')) 'no linker option forces multiple definitions or hides a warning'

    $run = Invoke-Fake 'linkfail' (New-FakeInfo 'run-link' '0.15.0' $commit15) $csvOk
    Check ($run.Result.Status -eq 'failed' -and $run.Result.Detail -like '*rextest_benchmark_all failed*' -and $run.Result.Csv -eq '') 'a link failure fails the run and leaves no CSV'
    Check ($run.Lines -match 'lld-link: error: undefined symbol' -and $run.Calls[-1] -like '*-DREXGLUE_BUILD_TESTS=OFF*') 'the link error is kept and the configuration is still restored'
    $run = Invoke-Fake 'configfail' (New-FakeInfo 'run-config' '0.15.0' $commit15) $csvOk
    Check ($run.Result.Status -eq 'failed' -and $run.Result.Detail -like 'configure failed*' -and $run.Calls.Count -eq 2) 'a configure failure stops before the build'
    $run = Invoke-Fake 'nocsv' (New-FakeInfo 'run-nocsv' '0.15.0' $commit15) $csvOk
    Check ($run.Result.Status -eq 'failed' -and $run.Result.Detail -like '*found 0*') 'exit code 0 without a CSV is a failure'
    $staleInfo = New-FakeInfo 'run-stale' '0.15.0' $commit15
    Copy-Item -LiteralPath $csvOk -Destination (Join-Path $staleInfo.Tree 'rextest\earlier.csv')
    $run = Invoke-Fake 'nocsv' $staleInfo $csvOk
    Check ($run.Result.Status -eq 'failed' -and $run.Result.Csv -eq '') 'a CSV from an earlier run is never reused'
    $csvEmpty = Join-Path $work 'fake-empty.csv'
    [IO.File]::WriteAllText($csvEmpty, '')
    $run = Invoke-Fake 'ok' (New-FakeInfo 'run-empty' '0.15.0' $commit15) $csvEmpty
    Check ($run.Result.Status -eq 'failed' -and $run.Result.Detail -like '*empty*') 'an empty CSV fails the run'
    $csvStale = Join-Path $work 'fake-stale.csv'
    Write-FakeCsv $csvStale '0.15.0' $commit15 '2' $rows15 'Release' '2020-01-01T00:00:00Z'
    $run = Invoke-Fake 'ok' (New-FakeInfo 'run-timestamp' '0.15.0' $commit15) $csvStale
    Check ($run.Result.Status -eq 'failed' -and $run.Result.Detail -like '*before this run started*') 'a CSV written before the run started fails the run'
    $run = Invoke-Fake 'ok' (New-FakeInfo 'run-version' '0.14.0' $commit14) $csvOk
    Check ($run.Result.Status -eq 'failed' -and $run.Result.Detail -like '*SDK*0.15.0*') 'a CSV of another SDK fails the run'
    $blockedInfo = New-FakeInfo 'run-blocked' '0.15.0' $commit15
    $blockedInfo.Blocked = 'the workspace is not patched'
    $run = Invoke-Fake 'ok' $blockedInfo $csvOk
    Check ($run.Result.Status -eq 'blocked' -and $run.Calls.Count -eq 0 -and ($run.Lines -join "`n") -like 'BLOCKED: *') 'a workspace that cannot be measured is blocked without running anything'

    # The compact run: a child process, its whole output in the log folder, the CSV judged by the parent and, with a
    # baseline CSV, a comparison report beside the new CSV.
    $child = Join-Path $work 'child.ps1'
    [IO.File]::WriteAllText($child, @'
$mode = $env:FAKE_MODE
$out = Join-Path $env:FAKE_OUT 'rexglue-sdk-v0.15.0-new.csv'
Write-Output '==> Configuring the SDK tests (ReXGlue 0.15.0)'
Write-Output '-- Configuring done'
Write-Output '==> Building the benchmark executable (ReXGlue 0.15.0)'
1..40 | ForEach-Object { Write-Output "[$_/42] Building CXX object src/x$_.obj" }
if ($mode -eq 'blocked') { Write-Output 'BLOCKED: the workspace is not patched'; exit 78 }
if ($mode -eq 'linkfail') { Write-Output 'lld-link: error: undefined symbol: KernelValue'; Write-Output 'ninja: build stopped: subcommand failed.'; exit 1 }
Write-Output '[42/42] Running every benchmark'
Write-Output 'benchmark name   samples   iterations   est run time'
Write-Output 'Fetch gather case   100   5   1.2 ms'
if ($mode -eq 'nofile') { Write-Output "@@crackdown-fact|csv|$out"; exit 0 }
Copy-Item -LiteralPath $env:FAKE_CSV -Destination $out
Write-Output "@@crackdown-fact|csv|$out"
exit 0
'@)
    $before15 = Join-Path $work 'before.csv'
    Write-FakeCsv $before15 '0.15.0' $commit15 '2' @(@('Shared memory', 'valid range', 100, 95, 105), @('Shared memory', 'one page', 200, 190, 210), @('Gone', 'only old', 50, 45, 55))
    $driver = Join-Path $work 'driver.ps1'
    function Invoke-Compact([string]$Name, [string]$Mode) {
        $logs = Join-Path $work "logs-$Name"
        [IO.File]::WriteAllText($driver, @"
`$ErrorActionPreference = 'Stop'
`$repo = '$($repoRoot.Replace("'", "''"))'
foreach (`$file in '_test_history', '_progress', '_test_runner', '_validation', 'sdk-benchmark-compare', 'build-common', 'rexruntime-patch', '_benchmark') { . (Join-Path `$repo "tools\`$file.ps1") }
`$script:BenchmarkJudged = [pscustomobject]@{ Blocked = ''; Source = 'x'; Tree = 'y'; SdkVersion = '0.15.0'; Commit = '$commit15'; Series = ('B' * 64); Root = `$repo }
`$script:BenchmarkJudgedAt = (Get-Date).AddMinutes(-1)
`$script:BenchmarkCsvs = @()
`$finish = { param(`$Step) Complete-BenchmarkValidation @(`$script:BenchmarkCsvs) @('$($before15.Replace("'", "''"))') }
exit (Invoke-CompactScript '$($child.Replace("'", "''"))' ([ordered]@{}) 'SDK benchmarks' 'Benchmark ReXGlue 0.15.0' 'WINDOWS' 'benchmark.log' `$false (Get-BenchmarkJudge) '$($logs.Replace("'", "''"))' 28800 `$finish)
"@)
        $env:FAKE_MODE = $Mode
        $env:FAKE_OUT = Join-Path $work "out-$Name"
        New-Item -ItemType Directory -Force $env:FAKE_OUT | Out-Null
        $env:FAKE_CSV = $csvOk
        $start = New-Object System.Diagnostics.ProcessStartInfo
        $start.FileName = $shell
        $start.Arguments = ConvertTo-ArgumentString @('-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File', $driver)
        $start.UseShellExecute = $false; $start.CreateNoWindow = $true
        $start.RedirectStandardOutput = $true; $start.RedirectStandardError = $true
        $start.EnvironmentVariables['CRACKDOWN_PROGRESS'] = '0'
        $process = [Diagnostics.Process]::Start($start)
        $outTask = $process.StandardOutput.ReadToEndAsync()
        $errTask = $process.StandardError.ReadToEndAsync()
        $null = $process.WaitForExit(240000)
        return [pscustomobject]@{ Code = $process.ExitCode; Out = $outTask.Result; Err = $errTask.Result; Logs = $logs; Csvs = $env:FAKE_OUT }
    }

    $result = Invoke-Compact 'ok' 'ok'
    $runs = @(Get-ChildItem -LiteralPath $result.Logs -Directory -Filter 'run_*' -ErrorAction SilentlyContinue)
    Check ($result.Code -eq 0) "the compact run succeeds when the child produces a valid CSV (exit $($result.Code): $($result.Err))"
    $runLog = if ($runs.Count) { Join-Path $runs[0].FullName 'benchmark.log' } else { '' }
    $suite = if ($runLog -and (Test-Path -LiteralPath $runLog)) { [IO.File]::ReadAllText($runLog) } else { '' }
    Check ($runs.Count -eq 1 -and $suite.Contains('[40/42] Building CXX')) 'the run folder holds the whole child output in benchmark.log'
    $comparison = @(Get-ChildItem -LiteralPath $result.Csvs -Filter 'comparison-*.md' -ErrorAction SilentlyContinue)
    Check ($comparison.Count -eq 1) 'the comparison with the baseline CSV is written beside the new CSV'
    $report = if ($comparison.Count) { [IO.File]::ReadAllText($comparison[0].FullName) } else { '' }
    Check ($report.Contains('1 faster, 1 slower') -and $report.Contains('Only in the candidate') -and $report.Contains('Only in the baseline')) 'the report classifies each case by its confidence intervals and lists the unmatched ones'
    Check ($result.Out.Contains('SDK BENCHMARKS PASSED') -and $result.Out.Contains('Comparison: 2 benchmarks, 1 faster, 1 slower') -and $result.Out.Contains('Comparison report:')) 'the terminal shows the result, the comparison verdict and the report path'
    $zipPath = if ($runs.Count) { Join-Path $runs[0].FullName 'crackdown-validation.zip' } else { '' }
    Check ($zipPath -and (Test-Path -LiteralPath $zipPath -PathType Leaf) -and $result.Out.TrimEnd().EndsWith($zipPath)) 'the report ends with the path of the share file'
    if ($zipPath -and (Test-Path -LiteralPath $zipPath)) {
        Add-Type -AssemblyName System.IO.Compression.FileSystem
        $archive = [IO.Compression.ZipFile]::OpenRead($zipPath)
        $names = @($archive.Entries | ForEach-Object { $_.FullName })
        $archive.Dispose()
        Check (($names -contains 'artifacts/rexglue-sdk-v0.15.0-new.csv') -and ($names -contains 'artifacts/baseline/before.csv') -and (@($names | Where-Object { $_ -like 'artifacts/comparison-*.md' }).Count -eq 1)) 'the share file holds the new CSV, the baseline CSV and the comparison report'
        Check (($names -contains 'benchmark.log') -and ($names -contains 'summary.json') -and ($names -contains 'environment.txt') -and ($names -contains 'commands.txt')) 'the share file holds the log, the summary, the environment and the commands'
    } else { Check $false 'the share file exists' }
    Check (-not $result.Out.Contains('[40/42]') -and $result.Out -notmatch "$([char]27)\[") 'the terminal has no compile lines and no escape codes when redirected'
    $result = Invoke-Compact 'link' 'linkfail'
    Check ($result.Code -eq 1 -and $result.Out.Contains('FAILED') -and $result.Out.Contains('lld-link: error') -and -not (Test-Path (Join-Path $result.Csvs 'comparison-test.md'))) 'a link failure is shown, exits 1 and compares nothing'
    $result = Invoke-Compact 'blocked' 'blocked'
    Check ($result.Code -eq 2 -and $result.Out.Contains('BLOCKED') -and $result.Out.Contains('not patched')) 'a workspace that cannot be measured exits 2 with the reason'
    $result = Invoke-Compact 'nofile' 'nofile'
    Check ($result.Code -eq 1 -and $result.Out.Contains('not valid')) 'a CSV that is reported but does not exist fails the run despite exit code 0'

    # The script's own argument checks stop before any workspace is read.
    function Invoke-Runner([string[]]$Arguments, [string]$Child = '') {
        $saved = $ErrorActionPreference
        $savedChild = $env:CRACKDOWN_VALIDATION_CHILD
        $env:CRACKDOWN_VALIDATION_CHILD = $Child
        $savedRoot = $env:CRACKDOWN_VALIDATION_ROOT
        $env:CRACKDOWN_VALIDATION_ROOT = Join-Path $work 'logs-runner'
        $ErrorActionPreference = 'Continue'
        $text = & $shell -NoProfile -NonInteractive -ExecutionPolicy Bypass -File (Join-Path $tools 'run-sdk-benchmarks.ps1') @Arguments 2>&1 | Out-String
        $code = $LASTEXITCODE
        $ErrorActionPreference = $saved
        $env:CRACKDOWN_VALIDATION_CHILD = $savedChild
        $env:CRACKDOWN_VALIDATION_ROOT = $savedRoot
        return [pscustomobject]@{ Code = $code; Text = $text }
    }
    $compare = Invoke-Runner @('-Compare', "$before15,$csvOk")
    Check ($compare.Code -eq 0 -and $compare.Text.Contains('1 faster, 1 slower')) 'two existing CSV files of the same SDK compare without a run'
    $childCompare = Invoke-Runner @('-Compare', "$before15,$csvOk") '1'
    Check ($childCompare.Code -eq 0 -and $childCompare.Text.Contains('1 faster, 1 slower') -and $childCompare.Text -match 'Comparison:\s+\S*comparison-.*\.md' -and -not $childCompare.Text.Contains('Configuring') -and -not $childCompare.Text.Contains('Building')) 'a comparison run inside a validation child prints its summary and report path and starts no run'
    $refused = Invoke-Runner @('-Compare', "$before15,$csvOk", '-Baseline', $before15)
    Check ($refused.Code -ne 0 -and $refused.Text -match 'does not take -Baseline') '-Compare and -Baseline together are refused'
    $missing = Invoke-Runner @('-Baseline', (Join-Path $work 'no-such.csv'))
    Check ($missing.Code -ne 0 -and $missing.Text -match 'not found') 'a missing baseline CSV is refused before the run'

    # The copies themselves, with the real include on a fixture shaped like the SDK: kernel symbols imported by the app
    # objects (LNK4217 when linked locally) and two object libraries that both compile stb_image.
    $toolchain = $null
    $script:BuildToolchain = $null
    try { $toolchain = Get-BuildToolchain } catch { $toolchain = $null; Write-Output "toolchain: $($_.Exception.Message)" }
    if ($toolchain) {
        $fixture = Join-Path $work 'mono'
        foreach ($dir in 'src\kernel', 'src\app', 'src\ui\overlay', 'src\xam', 'thirdparty\stb') { New-Item -ItemType Directory -Force (Join-Path $fixture $dir) | Out-Null }
        $files = [ordered]@{
            'CMakeLists.txt'                  = "cmake_minimum_required(VERSION 3.25)`nproject(monofixture CXX)`noption(FIXTURE_STB `"`" ON)`nadd_subdirectory(src/kernel)`nadd_subdirectory(src/app)`nset(objects `$<TARGET_OBJECTS:rexkernel-objects> `$<TARGET_OBJECTS:rexapp-objects>)`nif(FIXTURE_STB)`n  add_subdirectory(src/ui)`n  add_subdirectory(src/xam)`n  list(APPEND objects `$<TARGET_OBJECTS:rexui-objects> `$<TARGET_OBJECTS:rexxam-objects>)`n  add_executable(unit_tests main.cpp `${objects})`n  target_compile_definitions(unit_tests PRIVATE FIXTURE_STB)`nelse()`n  add_executable(unit_tests main.cpp `${objects})`nendif()`ntarget_link_libraries(unit_tests PRIVATE rexkernel-objects)`n"
            'src\kernel\CMakeLists.txt'       = "add_library(rexkernel-objects OBJECT kernel.cpp)`ntarget_include_directories(rexkernel-objects PUBLIC `${CMAKE_CURRENT_SOURCE_DIR})`ntarget_compile_definitions(rexkernel-objects PRIVATE REX_BUILDING_KERNEL)`n"
            'src\kernel\api.h'                = "#pragma once`n#if defined(_WIN32) && !defined(REX_BUILDING_KERNEL)`n#define REX_KERNEL_API __declspec(dllimport)`n#else`n#define REX_KERNEL_API`n#endif`nREX_KERNEL_API int KernelValue();`n"
            'src\kernel\kernel.cpp'           = "#include `"api.h`"`nint KernelValue() { return 40; }`n"
            'src\app\CMakeLists.txt'          = "add_library(rexapp-objects OBJECT app.cpp)`ntarget_link_libraries(rexapp-objects PUBLIC rexkernel-objects)`ntarget_compile_definitions(rexapp-objects PRIVATE REX_BUILDING_APP)`nset_source_files_properties(app.cpp PROPERTIES COMPILE_DEFINITIONS APP_SOURCE_FLAG=2)`n"
            'src\app\app.cpp'                 = "#include <api.h>`n#if !defined(APP_SOURCE_FLAG) || !defined(REX_BUILDING_APP)`n#error the copy lost a target or source definition`n#endif`nint AppValue() { return KernelValue() + APP_SOURCE_FLAG; }`n"
            'src\ui\CMakeLists.txt'           = "add_library(rexui-objects OBJECT overlay/image_decode.cpp)`ntarget_include_directories(rexui-objects PRIVATE `${PROJECT_SOURCE_DIR}/thirdparty/stb)`n"
            'thirdparty\stb\stb_fixture.h'    = "#pragma once`n#ifdef STB_IMAGE_STATIC`n#define STBIDEF static`n#else`n#define STBIDEF extern`n#endif`n"
            'src\ui\overlay\image_decode.cpp' = "#include <stb_fixture.h>`nSTBIDEF int stbi_failure_reason();`nint stbi_failure_reason() { return 1; }`nint ui_use() { return stbi_failure_reason(); }`n"
            'src\xam\CMakeLists.txt'          = "add_library(rexxam-objects OBJECT xam_user.cpp)`n"
            'src\xam\xam_user.cpp'            = "int stbi_failure_reason() { return 2; }`nint xam_use() { return stbi_failure_reason(); }`n"
            'main.cpp'                        = "int AppValue();`n#ifdef FIXTURE_STB`nint ui_use();`nint xam_use();`nint main() { return AppValue() == 42 && ui_use() + xam_use() == 3 ? 0 : 1; }`n#else`nint main() { return AppValue() == 42 ? 0 : 1; }`n#endif`n"
        }
        foreach ($name in $files.Keys) { [IO.File]::WriteAllText((Join-Path $fixture $name), $files[$name]) }
        $savedEnvironment = Save-BuildEnvironment
        try {
            Import-BuildEnvironment $toolchain
            function Build-Fixture([string]$Name, [string[]]$Extra) {
                $tree = Join-Path $fixture $Name
                $arguments = @('-S', $fixture, '-B', $tree, '-G', 'Ninja', "-DCMAKE_MAKE_PROGRAM=$($toolchain.Ninja)", "-DCMAKE_CXX_COMPILER=$($toolchain.ClangXX)",
                    '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_EXPORT_COMPILE_COMMANDS=ON') + $Extra
                $configure = & $toolchain.CMake @arguments 2>&1 | Out-String
                if ($LASTEXITCODE) { return [pscustomobject]@{ Code = 99; Text = $configure; Tree = $tree } }
                $build = & $toolchain.CMake --build $tree 2>&1 | Out-String
                return [pscustomobject]@{ Code = $LASTEXITCODE; Text = $build; Tree = $tree }
            }
            $include = (Join-Path $repoRoot $script:BenchmarkInclude).Replace('\', '/')
            $imports = Build-Fixture 'imports' @('-DFIXTURE_STB=OFF')
            Check ($imports.Code -eq 0 -and $imports.Text -match 'LNK4217|locally defined symbol imported') "the module objects linked into one program warn LNK4217 without the copies ($($imports.Code))"
            $duplicate = Build-Fixture 'duplicate' @()
            Check ($duplicate.Code -ne 0 -and $duplicate.Text -match 'duplicate symbol|LNK2005|multiple definition') 'two object libraries that both define stbi_* do not link without the copies'
            $with = Build-Fixture 'with' @("-DCMAKE_PROJECT_INCLUDE=$include")
            Check ($with.Code -eq 0 -and $with.Text -notmatch '(?i)\bwarning\b') "with the copies unit_tests links with no warning and one stb_image ($($with.Text.Trim().Split("`n")[-1]))"
            $exe = Join-Path $with.Tree 'unit_tests.exe'
            if (Test-Path -LiteralPath $exe -PathType Leaf) {
                & $exe
                Check ($LASTEXITCODE -eq 0) 'the program built from the copies calls the kernel, the app and both stb users correctly'
            } else { Check $false 'the program built from the copies exists' }
            $commands = if (Test-Path -LiteralPath (Join-Path $with.Tree 'compile_commands.json')) { Get-Content -LiteralPath (Join-Path $with.Tree 'compile_commands.json') -Raw | ConvertFrom-Json } else { @() }
            $decode = @($commands | Where-Object { $_.file -like '*image_decode.cpp' })
            $app = @($commands | Where-Object { $_.file -like '*app.cpp' })
            Check ($decode.Count -eq 2 -and @($decode | Where-Object { $_.command -match 'STB_IMAGE_STATIC' }).Count -eq 1 -and
                @($decode | Where-Object { $_.output -match 'rexui-objects-monolithic' -and $_.command -match 'STB_IMAGE_STATIC' }).Count -eq 1) 'only the test copy of image_decode.cpp is file-local; the shipped object keeps its stb_image'
            Check ($app.Count -eq 2 -and @($app | Where-Object { $_.output -match 'rexapp-objects-monolithic' -and $_.command -match 'REX_BUILDING_KERNEL' }).Count -eq 1 -and
                @($app | Where-Object { $_.output -notmatch 'monolithic' -and $_.command -match 'REX_BUILDING_KERNEL' }).Count -eq 0) 'only the test copy of the app objects owns the kernel symbols; the shipped object still imports them'
            Check (@($app | Where-Object { $_.command -match 'isystem' -or $_.command -match '/external:I' }).Count -eq 0 -and
                @($decode | Where-Object { $_.output -match 'monolithic' -and $_.command -match '-isystem\s+\S*thirdparty' }).Count -eq 1) 'third-party include folders of a copy stay system folders'
        } finally { Restore-BuildEnvironment $savedEnvironment }
    } else { Write-Output 'SKIP: no Visual Studio toolchain, the monolithic object fixture was not built' }

    $installedAfter = if (Test-Path -LiteralPath $installed) { @(Get-ChildItem -LiteralPath $installed -Recurse -File | Measure-Object -Property Length -Sum | ForEach-Object { "$($_.Count)/$($_.Sum)" }) } else { @() }
    Check (($installedBefore -join ',') -eq ($installedAfter -join ',')) 'the installed runtime is unchanged'
} finally {
    foreach ($name in 'FAKE_LOG', 'FAKE_MODE', 'FAKE_CSV', 'FAKE_OUT') { Remove-Item -LiteralPath "Env:$name" -ErrorAction SilentlyContinue }
    $safe = Assert-SafeIsolatedPath $work $tempRoot $repoRoot
    Remove-Item -LiteralPath $safe -Recurse -Force -ErrorAction SilentlyContinue
}

Write-Output "$checks checks, $failures failed"
if ($failures) { exit 1 }
Write-Output 'All SDK benchmark runner checks passed.'

# tools\_validation.ps1 and the result lines of tools\_test_runner.ps1 with synthetic processes in an isolated temporary
# folder: no build, no game, no window. Derived from the validation tests of Dragon's Crown Pro PC.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$tools = Join-Path $repoRoot 'tools'
foreach ($file in '_test_history', '_progress', '_test_runner', '_validation') { . (Join-Path $tools "$file.ps1") }

$script:failures = 0
$script:checks = 0
function Check([bool]$Condition, [string]$What) {
    $script:checks++
    if (-not $Condition) { $script:failures++; Write-Output "FAIL $What" }
}

$tempRoot = [IO.Path]::GetTempPath()
$work = Assert-SafeIsolatedPath (Join-Path $tempRoot ('crackdown-validation-tests-' + [guid]::NewGuid().ToString('N'))) $tempRoot $repoRoot
New-Item -ItemType Directory -Path $work | Out-Null
$shell = (Get-Process -Id $PID).Path
$previous = @{}
foreach ($name in 'CRACKDOWN_PROGRESS', 'CRACKDOWN_FAKE_PASSWORD', 'CRACKDOWN_VALIDATION_CHILD', 'CRACKDOWN_VALIDATION_SUITES', 'NO_COLOR', 'CRACKDOWN_TEST_TIMEOUT_SECONDS') {
    $previous[$name] = [Environment]::GetEnvironmentVariable($name)
}
# The run that started this suite must not steer the simulated ones.
$env:CRACKDOWN_VALIDATION_SUITES = ''
$env:CRACKDOWN_PROGRESS = '0'
$env:CRACKDOWN_FAKE_PASSWORD = 'env-secret-7q'
$env:NO_COLOR = ''
$console = [Console]::Out

function New-Script([string]$Name, [string]$Code) {
    $path = Join-Path $work "$Name.ps1"
    [IO.File]::WriteAllText($path, $Code, (New-Object Text.UTF8Encoding($true)))
    return $path
}
function Get-ShellArguments([string]$Script, [string[]]$More = @()) {
    return @('-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File', $Script) + $More
}
function Invoke-Synthetic([string]$Name, [string]$Code, [int]$Seconds = 120, [string]$Group = 'WINDOWS', [scriptblock]$Judge = $null) {
    $file = New-Script ($Name -replace '[^A-Za-z0-9]+', '_') $Code
    return Invoke-ValidationStep $Name $Group $shell (Get-ShellArguments $file) $Seconds '' $Judge
}
# What the run prints on the terminal is collected instead.
function Start-Capture { $script:terminal = New-Object IO.StringWriter; [Console]::SetOut($script:terminal) }
function Stop-Capture { [Console]::SetOut($console); return $script:terminal.ToString() }
function Read-Text([string]$Path) { return Read-ValidationText $Path }

try {
    $logs = Join-Path $work 'logs'
    $esc = [string][char]27

    $bound = [ordered]@{ Target = @('a', 'b'); Config = 'Release'; Clean = [switch]$true; Run = [switch]$false }
    Check ((@(ConvertTo-ScriptArguments $bound) -join ' ') -eq '-Target a,b -Config Release -Clean') 'a list parameter travels as one value'

    # A full success: groups come from the child's markers, nothing but the report reaches a redirected terminal.
    Start-Capture
    Start-Validation 'Crackdown tests' 'test.ps1 -Group all' @('Tests') $false $logs
    $one = Invoke-Synthetic 'Tests' @"
'==> Building 2 test target(s) in X (-j 1)'
'[1/4] Building CXX object a.obj'
'[4/4] Linking CXX executable b.exe'
'@@crackdown-meta|Selection: group all, 3 groups'
'@@crackdown-plan|3'
'@@crackdown-running|alpha_tests'
'@@crackdown-eta|~2m 00s (low confidence)|~16:40'
'@@crackdown-result|windows|passed|1.5|alpha_tests||'
'@@crackdown-result|windows|skipped|0|manual_tests||manual/graphical test'
'@@crackdown-result|windows|passed|0.2|beta_tests||'
'@@crackdown-fact|warnings|0'
'@@crackdown-fact|build_seconds|4.0'
'@@crackdown-fact|exec_seconds|2.0'
'@@crackdown-note|Package: C:\out\app.zip (sha 1|2)'
[Console]::Error.WriteLine('only on stderr')
"@
    Check ((Get-ValidationPercent) -eq 100) 'a finished step is 100 percent only when the run is closed or complete'
    $code = Complete-Validation
    $text = Stop-Capture
    $run = $script:Validation.Directory
    $summary = Read-Text (Join-Path $logs 'latest\summary.txt')
    Check ($code -eq 0 -and $summary.StartsWith('CRACKDOWN TESTS PASSED')) 'success exits 0 and says PASSED'
    Check ((Split-Path $run -Leaf) -eq 'run_001' -and $run.StartsWith($logs)) 'the run has its own numbered folder'
    Check ($summary.Contains('Groups: 3 | PASS 2 | FAIL 0 | SKIPPED 1 | BLOCKED 0 | Compiler warnings: 0')) 'the counters count groups, not steps'
    Check ($summary.Contains('configure+build 4.0s | execution 2.0s') -and $summary.Contains('Setup:    Selection: group all, 3 groups')) 'times and setup come from the child'
    Check ($summary.Contains('manual_tests: manual/graphical test')) 'a skipped group says why'
    Check ($summary.Contains('Package: C:\out\app.zip (sha 1|2)')) 'a note of the child (the artifact) reaches the report'
    Check ((Read-Text (Join-Path $run 'validation.log')).Contains('[Tests] [4/4] Linking CXX executable b.exe')) 'the whole step output is in the full log'
    Check ((Read-Text $one.Log).Contains('only on stderr')) 'standard error is captured'
    Check (-not $text.Contains('Linking CXX') -and -not $text.Contains('PASS     alpha_tests') -and -not $text.Contains($esc)) 'a redirected terminal gets no step output, no passing group and no ANSI codes'
    Check ($text.Contains('CRACKDOWN TESTS PASSED') -and $text.Split("`n").Count -lt 28) 'the final report stays short'
    $json = (Read-Text (Join-Path $logs 'latest\summary.json')) | ConvertFrom-Json
    Check ($json.result -eq 'PASSED' -and @($json.steps).Count -eq 4 -and $json.facts.warnings -eq '0') 'summary.json lists the step and the groups'

    # Failures: a failing group, a crash, a timeout and a blocked group, with secrets and large output.
    Start-Capture
    Start-Validation 'Crackdown tests' 'test.ps1 -Group all' @('Tests') $false $logs
    $suiteDir = Join-Path $work 'suites-source'
    New-Item -ItemType Directory -Path $suiteDir | Out-Null
    $failLog = Join-Path $suiteDir 'beta_tests.log'
    [IO.File]::WriteAllText($failLog, "tests\beta_tests.cpp:313: CHECK failed: Has(p, `"needle`")`n    expected: yes`nbeta_tests: 1 check(s) failed`n")
    $failLogLiteral = $failLog.Replace("'", "''")
    $flood = Invoke-Synthetic 'Tests' @"
[Console]::OutputEncoding = New-Object Text.UTF8Encoding(`$false)
'src/a.cpp:12:5: warning: unused variable'
foreach (`$i in 1..2000) { "[`$i/2000] Building CXX object flood`$i.obj" }
'@@crackdown-plan|5'
'@@crackdown-result|windows|passed|1|alpha_tests||'
'@@crackdown-result|windows|failed|0.4|beta_tests|$failLogLiteral|exit code 1, 0x00000001'
'@@crackdown-result|windows|crashed|0.4|gamma_tests||exit code -1073741819, 0xC0000005'
'@@crackdown-result|windows|timeout|9|delta_tests||no result within 5 s'
'@@crackdown-result|windows|blocked|0|epsilon_tests||blocked by host environment'
'UTF-8 ' + [char]0xE7 + [char]0xE3 + 'o'
"password=`$env:CRACKDOWN_FAKE_PASSWORD"
"leaked `$env:CRACKDOWN_FAKE_PASSWORD"
exit 1
"@
    $code = Complete-Validation
    $text = Stop-Capture
    $summary = Read-Text (Join-Path $logs 'latest\summary.txt')
    $everything = -join @(Get-ChildItem -LiteralPath $script:Validation.Directory -Recurse -File | ForEach-Object { Read-Text $_.FullName })
    Check ($code -eq 1 -and $summary.StartsWith('CRACKDOWN TESTS FAILED')) 'failures exit 1'
    Check ($flood.Status -eq 'failed' -and $summary.Contains('Groups: 5 | PASS 1 | FAIL 3 | SKIPPED 0 | BLOCKED 1')) 'every state is counted once, the step is not counted again'
    Check ($summary.Contains('beta_tests: FAILED - exit code 1') -and $summary.Contains('CHECK failed: Has(p, "needle")') -and $summary.Contains('expected: yes')) 'a failing group shows its check and its context'
    Check ($summary.Contains('gamma_tests: CRASHED') -and $summary.Contains('delta_tests: TIMEOUT')) 'a crash and a timeout are told apart'
    Check ($summary.Contains('BLOCKED (1)') -and $summary.Contains('epsilon_tests: blocked by host environment')) 'a blocked group says why'
    Check ($everything.Contains('leaked ***') -and -not $everything.Contains('env-secret-7q')) 'no credential reaches a log or report'
    Check ($everything.Contains('UTF-8 ' + [char]0xE7 + [char]0xE3 + 'o')) 'UTF-8 is kept'
    Check ((Read-Text $flood.Log).Contains('[2000/2000] Building CXX object flood2000.obj')) 'large output is logged whole'
    Check ($text.Length -lt 4000 -and -not $text.Contains('flood1000.obj') -and $text.Contains('beta_tests')) 'a flood stays off the terminal, the failure does not'
    Check ($text.Contains('Log: ') -and $text.Contains('beta_tests.log')) 'the failing group names its log'
    Check ($summary.Contains('Compiler warnings: 1')) 'compiler warnings are counted from the output'
    Check (Test-Path -LiteralPath (Join-Path $logs 'run_001\summary.txt')) 'earlier runs are kept'

    # Warnings of a compile, of a link, of the benchmarks and of a running test are four counts, never one.
    Start-Capture
    Start-Validation 'SDK benchmarks' 'run-sdk-benchmarks.ps1' @('Benchmarks') $false $logs
    $null = Invoke-Synthetic 'Benchmarks' @"
'[1/3] Building CXX object a.obj'
'src/a.cpp:12:5: warning: unused variable [-Wunused-variable]'
'lld-link: warning: locally defined symbol imported: foo [LNK4217]'
'benchmark name                       samples       iterations    est run time'
'tests\unit\gpu\x_test.cpp(63): warning:'
'  old: PS FSI generic: 32714 words, 163 calls'
'tests/unit/gpu/x_test.cpp:64: warning:'
'  new: PS FSI: 29806 words'
'@@crackdown-plan|1'
'x_tests.cpp:9: warning:'
'  a check printed a warning'
'sdk: warning: texture cache is cold'
'@@crackdown-result|windows|passed|1|x_tests||'
"@ 120 'WINDOWS' (Get-DefaultValidationJudge)
    $code = Complete-Validation
    $null = Stop-Capture
    $summary = Read-Text (Join-Path $logs 'latest\summary.txt')
    $json = Get-Content -Raw -LiteralPath (Join-Path $logs 'latest\summary.json') | ConvertFrom-Json
    Check ($summary.Contains('Compiler warnings: 1')) 'a compile warning is a compiler warning, not a diagnostic of the benchmarks'
    Check ($summary.Contains('Diagnostics: linker warnings 1 | benchmark diagnostics 2 | runtime diagnostics 2')) 'linker warnings, Catch2 benchmark messages and test warnings are counted apart'
    Check ($json.diagnostics.compiler -eq 1 -and $json.diagnostics.linker -eq 1 -and $json.diagnostics.benchmark -eq 2 -and $json.diagnostics.runtime -eq 2) 'summary.json has the four counts'
    Check ((Read-Text (Join-Path $script:Validation.Directory 'validation.log')).Contains('x_test.cpp(63): warning:')) 'every diagnostic stays in the log'

    # Exit code 2 of the script means blocked groups, which is not a failure of the script itself.
    Start-Capture
    Start-Validation 'Crackdown tests' 'test.ps1' @('Tests') $false $logs
    $null = Invoke-Synthetic 'Tests' "'@@crackdown-plan|2'; '@@crackdown-result|windows|passed|1|a||'; '@@crackdown-result|windows|blocked|0|b||host'; exit 2" 120 'WINDOWS' (Get-DefaultValidationJudge)
    $code = Complete-Validation
    $null = Stop-Capture
    Check ($code -eq 2 -and (Read-Text (Join-Path $logs 'latest\summary.txt')).StartsWith('CRACKDOWN TESTS BLOCKED')) 'blocked groups exit 2 and are never passed'

    # Windows and Linux report groups of the same name: both stay in the run with their own platform, counts and log.
    Start-Capture
    Start-Validation 'Crackdown validation' 'build.ps1 -ValidateAll' @('Windows tests', 'Linux build', 'Linux tests') $false $logs
    $winLog = Join-Path $work 'suites-win-twin.log'
    $linLog = Join-Path $work 'suites-lin-twin.log'
    [IO.File]::WriteAllText($winLog, "twin_tests: ok`n")
    [IO.File]::WriteAllText($linLog, "tests/twin_tests.cpp:9: CHECK failed: linux only`n")
    $winLogLiteral = $winLog.Replace("'", "''")
    $linLogLiteral = $linLog.Replace("'", "''")
    $null = Invoke-Synthetic 'Windows tests' "'@@crackdown-plan|1'; '@@crackdown-result|windows|passed|1|twin_tests|$winLogLiteral|'" 120 'WINDOWS' (Get-TestsValidationJudge)
    $null = Invoke-Synthetic 'Linux build' "'ninja: build stopped: subcommand failed.'; exit 1" 120 'LINUX' (Get-BlockedValidationJudge)
    $null = Invoke-Synthetic 'Linux tests' "'@@crackdown-plan|1'; '@@crackdown-result|linux|failed|1|twin_tests|$linLogLiteral|exit code 1'; exit 1" 120 'LINUX' (Get-TestsValidationJudge)
    $code = Complete-Validation
    $null = Stop-Capture
    $summary = Read-Text (Join-Path $logs 'latest\summary.txt')
    $json = Get-Content -Raw -LiteralPath (Join-Path $logs 'latest\summary.json') | ConvertFrom-Json
    $twins = @($json.steps | Where-Object { $_.name -eq 'twin_tests' })
    Check ($twins.Count -eq 2 -and $twins[0].stage -eq 'WINDOWS' -and $twins[1].stage -eq 'LINUX' -and $twins[0].log -ne $twins[1].log) 'a group of the same name keeps one result and one log per platform'
    Check ($twins[0].status -eq 'passed' -and $twins[1].status -eq 'failed' -and $twins[1].failures.Count -ge 1) 'the Linux failure does not hide behind the Windows pass'
    Check ($summary.Contains('Groups: 2 | PASS 1 | FAIL 1') -and $json.totals.failedSteps -eq 1) 'groups and failed steps are counted apart'
    Check ($summary.Contains('FAILED (2): 1 test group(s), 1 build or setup step(s)') -and $summary.Contains('Build or setup steps (1)') -and $summary.Contains('Test groups (1)')) 'the failed list tells test groups from build steps'
    Check ($summary.Contains('[LINUX] twin_tests: FAILED') -and $summary.Contains('Failed build or setup steps (not counted as groups): 1 (Linux build)')) 'the platform and the build failure are named'
    Check ((ConvertFrom-WslLogPath 'linux' '/mnt/s/out/logs/run_001/suites/linux/a_tests.log') -eq 'S:\out\logs\run_001\suites\linux\a_tests.log') 'a WSL log path becomes the Windows path'
    Check ((ConvertFrom-WslLogPath 'windows' 'C:\a\b.log') -eq 'C:\a\b.log' -and (ConvertFrom-WslLogPath 'linux' '') -eq '') 'other log paths are kept'
    # A script that dies before its groups: the step is the failure and its errors are shown.
    Start-Capture
    Start-Validation 'Crackdown tests' 'test.ps1' @('Tests') $false $logs
    $null = Invoke-Synthetic 'Tests' "'tests/a.cpp:3:1: error: use of undeclared identifier ''x'''; 'ninja: build stopped: subcommand failed.'; exit 1"
    $code = Complete-Validation
    $text = Stop-Capture
    Check ($code -eq 1 -and $text.Contains('error: use of undeclared identifier') -and $text.Contains('FAILED (1)')) 'a compile failure shows its error and fails the run'

    # Ctrl+C: the running step is stopped and a partial report remains.
    Start-Capture
    Start-Validation 'Crackdown tests' 'test.ps1' @('Tests', 'never') $false $logs
    $file = New-Script 'long' "'work in progress'; Start-Sleep 60"
    $step = New-ValidationStep 'Tests' 'WINDOWS'
    $script:Validation.Current = $step
    $script:Validation.Job = Start-ValidationProcess $shell (Get-ShellArguments $file) 120
    $processId = $script:Validation.Job.Process.Id
    $deadline = [DateTime]::UtcNow.AddSeconds(30)
    while (-not (Read-Text $step.Log).Contains('work in progress') -and [DateTime]::UtcNow -lt $deadline) {
        Read-ValidationOutput $script:Validation.Job $step
        Start-Sleep -Milliseconds 100
    }
    Check ((Read-Text $step.Log).Contains('work in progress')) 'a step log is written while the step runs'
    $code = Complete-Validation -Interrupted
    $null = Stop-Capture
    $summary = Read-Text (Join-Path $logs 'latest\summary.txt')
    Check ($code -eq 1 -and $summary.StartsWith('CRACKDOWN TESTS INTERRUPTED') -and $summary.Contains('Tests: INTERRUPTED')) 'an interruption is recorded, never PASS'
    Check ($summary.Contains('Never started: never')) 'pending steps are listed'
    Check (-not (Get-Process -Id $processId -ErrorAction SilentlyContinue)) 'the interrupted process is stopped'

    # An interactive terminal redraws one area in place and prints a failure above it.
    $env:CRACKDOWN_PROGRESS = '1'
    Start-Capture
    Start-Validation 'Crackdown tests' 'test.ps1' @('Tests') $false $logs
    $step = New-ValidationStep 'Tests' 'WINDOWS'
    $script:Validation.Current = $step
    Check ((Get-ValidationPercent) -eq -1 -and (Get-ValidationProgressLines).Bar.Contains('working')) 'no percentage is invented before there are counts: an activity bar shows instead'
    Add-ValidationLine $step '==> Building 1 test target(s) in X (-j 4)'
    Add-ValidationLine $step '[134/200] Building CXX object a.obj'
    Check ((Get-ValidationPercent) -eq 67 -and $step.Phase -eq 'Compile') 'ninja task counts give a real percentage during the compile'
    $prepare = New-ValidationStep 'Prepare check' 'LINUX'
    $script:Validation.Current = $prepare
    Add-ValidationLine $prepare '==> Installing ReXGlue SDK 0.15.0 (linux-amd64)'
    Check ($prepare.Phase -eq 'Prepare' -and (Get-ValidationPercent) -eq -1) 'the preparation of the SDK is a phase without an invented percentage'
    Add-ValidationLine $prepare '@@crackdown-heartbeat|extracting the SDK archive'
    $beat = (Get-ValidationProgressLines).Running
    Check ($beat -like '*extracting the SDK archive*' -and $beat -like '*in this phase*') 'a heartbeat names what the silent operation is doing and for how long'
    Add-ValidationLine $prepare '==> Applying 144 ReXGlue patches'
    Check ($prepare.Phase -eq 'Patch' -and $prepare.Beat -eq '') 'the patch phase follows and clears the heartbeat'
    Add-ValidationLine $prepare '==> Configuring the ReXGlue runtime'
    Add-ValidationLine $prepare '[10/40] Building CXX object b.o'
    Check ((Get-ValidationPercent) -eq 25 -and $prepare.Phase -eq 'Compile') 'the Ninja count of the Linux build gives a real percentage'
    $prepare.Writer.Dispose()
    $script:Validation.Current = $step
    Add-ValidationLine $step '[200/200] Running every benchmark'
    Add-ValidationLine $step 'Fetch gather batch      100      5      1.2 ms'
    $lines = Get-ValidationProgressLines
    Check ((Get-ValidationPercent) -eq -1 -and $step.Phase -eq 'Benchmark' -and $lines.Bar.Contains('--%') -and $lines.Running -eq 'Benchmark: Fetch gather batch' -and $lines.Time.Contains('ETA unknown')) 'a benchmark phase shows no percentage or ETA and names the current benchmark'
    $step.Phase = 'Compile'; $step.Alerts = 0
    Add-ValidationLine $step 'lld-link: error: duplicate symbol: stbi_failure_reason'
    $text = $script:terminal.ToString()
    Check ($text.Contains('ERROR    lld-link: error: duplicate symbol') -and $step.Alerts -eq 1) 'a compiler or linker error is shown at once'
    Add-ValidationLine $step '@@crackdown-plan|10'
    Add-ValidationLine $step '@@crackdown-running|alpha_tests'
    Add-ValidationLine $step '@@crackdown-eta|5m 00s|16:55'
    Add-ValidationLine $step '@@crackdown-result|windows|passed|1|zero_tests||'
    Write-ValidationProgress -Force
    Add-ValidationLine $step '@@crackdown-result|windows|failed|2|bad_tests||exit code 1'
    Write-ValidationProgress -Force
    $lines = Get-ValidationProgressLines
    Check ($lines.Bar.Contains('Tests') -and $lines.Bar.Contains('20%') -and $lines.Bar.Contains('2/10 groups')) 'the area shows phase, percent and groups done'
    Check ($lines.Running -eq 'Running: alpha_tests' -and $lines.Time.Contains('ETA 5m 00s') -and $lines.Time.Contains('Finish 16:55')) 'the area shows the running group, ETA and finish'
    Check ($lines.Counters.Pass -eq 1 -and $lines.Counters.Fail -eq 1) 'the area counts passed and failed groups'
    Add-ValidationLine $step '@@crackdown-running|beta_tests'
    Add-ValidationLine $step '@@crackdown-running|gamma_tests'
    $lines = Get-ValidationProgressLines
    Check ($lines.Running -eq 'Running: alpha_tests +2 (3 running)') 'the area counts the groups running at once'
    Add-ValidationLine $step '@@crackdown-result|windows|passed|1|alpha_tests||'
    Add-ValidationLine $step '@@crackdown-result|windows|passed|1|beta_tests||'
    $lines = Get-ValidationProgressLines
    Check ($lines.Running -eq 'Running: gamma_tests') 'a finished group leaves the running list'
    Add-ValidationLine $step '@@crackdown-result|windows|passed|1|gamma_tests||'
    $script:Validation.Current = $null
    Complete-ValidationStep $step 'failed' 'exit code 1' 1
    $null = Complete-Validation
    $drawn = Stop-Capture
    Check ($drawn.Contains("$esc[4A") -and -not $drawn.Contains("$esc[2J")) 'the area is redrawn in place without clearing the screen'
    $alert = $drawn.IndexOf('FAIL     bad_tests')
    Check ($alert -ge 0 -and $drawn.IndexOf("$esc[0J") -lt $alert) 'a failure is printed on a line of its own above the area'
    $env:CRACKDOWN_PROGRESS = '0'
    $env:NO_COLOR = '1'
    Start-Capture
    $env:CRACKDOWN_PROGRESS = '1'
    Start-Validation 'Crackdown tests' 'test.ps1' @('Tests') $false $logs
    $step = New-ValidationStep 'Tests' 'WINDOWS'
    $script:Validation.Current = $step
    Add-ValidationLine $step '@@crackdown-plan|2'
    Write-ValidationProgress -Force
    $script:Validation.Current = $null
    Complete-ValidationStep $step 'passed' '' 0
    $null = Complete-Validation
    $plain = Stop-Capture
    Check (-not $plain.Contains("$esc[3") -and -not $plain.Contains("$esc[1;") -and $plain.Contains("$esc[4A")) 'NO_COLOR removes colors and keeps the area'
    $env:NO_COLOR = ''
    $env:CRACKDOWN_PROGRESS = '0'

    # A narrow terminal truncates the area lines.
    $v = @{ Color = $false }
    $script:Validation = $v
    $areaLines = @(Get-ValidationAreaText ([pscustomobject]@{
                Bar = ('Tests    [' + ('=' * 30) + '] 99% 188/189 groups'); Running = ('Running: ' + ('x' * 100))
                Counters = [pscustomobject]@{ Pass = 1; Fail = 0; Skipped = 0; Blocked = 0 }; Warnings = 0; Diagnostics = 0; Time = 'Elapsed 00:10 | ETA 1m | Finish 16:00' }) 40)
    Check (@($areaLines | Where-Object { $_.Length -gt 40 }).Count -eq 0 -and $areaLines.Count -eq 4) 'every area line fits a narrow terminal'

    # Verbose echoes every line and keeps the logs.
    Start-Capture
    Start-Validation 'Crackdown tests' 'test.ps1 -Verbose' @('loud') $true $logs
    $null = Invoke-Synthetic 'loud' "'a detailed line'"
    $null = Complete-Validation
    $text = Stop-Capture
    Check ($text.Contains('a detailed line') -and (Read-Text (Join-Path $logs 'latest\validation.log')).Contains('a detailed line')) '-Verbose prints and logs every line'

    # A script of the repository run by hand: its arguments, without -Verbose, and its exit code.
    $script = New-Script 'compact' "param([switch]`$Fex, [string]`$Filter = ''); 'compact output'; if (`$Filter) { `"filter=`$Filter`" }; exit 3"
    Start-Capture
    $code = Invoke-CompactScript $script ([ordered]@{ Verbose = $true; Fex = [switch]$true; Filter = '^a|b$' }) 'Compact' 'compact step' 'WINDOWS' 'compact.log' $false $null $logs
    $text = Stop-Capture
    $summary = Read-Text (Join-Path $logs 'latest\summary.txt')
    Check ($code -eq 1 -and $summary.Contains('Command:  compact.ps1 -Fex -Filter ^a|b$') -and $summary.Contains('exit code 3')) 'a wrapped script reports its own failure'
    Check ((Read-Text (Join-Path $logs 'latest\validation.log')).Contains('filter=^a|b$') -and -not $text.Contains('-Verbose')) 'the wrapped script gets its own arguments'

    # Two runs at once never share a folder.
    $claimRoot = Join-Path $work 'claims'
    $claimer = New-Script 'claimer' @"
`$ErrorActionPreference = 'Stop'
. '$((Join-Path $tools '_validation.ps1').Replace("'", "''"))'
1..8 | ForEach-Object { New-ValidationRunDirectory '$($claimRoot.Replace("'", "''"))' }
"@
    $first = Start-Process -FilePath $shell -ArgumentList (ConvertTo-ArgumentString (Get-ShellArguments $claimer)) -PassThru -WindowStyle Hidden
    $second = Start-Process -FilePath $shell -ArgumentList (ConvertTo-ArgumentString (Get-ShellArguments $claimer)) -PassThru -WindowStyle Hidden
    $null = $first.WaitForExit(120000)
    $null = $second.WaitForExit(120000)
    $claimed = @(Get-ChildItem -LiteralPath $claimRoot -Directory -Filter 'run_*')
    Check ($first.ExitCode -eq 0 -and $second.ExitCode -eq 0 -and $claimed.Count -eq 16 -and @($claimed.Name | Select-Object -Unique).Count -eq 16) 'sixteen runs started by two processes at once get sixteen folders'

    # The child side: markers, suite logs, timeouts and what a suite cannot forge.
    $script:runnerLines = New-Object System.Collections.Generic.List[string]
    function Write-Host($Object = '', $ForegroundColor = $null, [switch]$NoNewline) { $script:runnerLines.Add("$Object") }
    $script:Clock = [Diagnostics.Stopwatch]::StartNew()
    $script:History = New-TestHistory (Join-Path $work 'history\timings.json')
    $script:captured = @{}; $script:skipped = @{}; $script:blocked = @{}; $script:exitCodes = @{}
    $script:failed = New-Object System.Collections.Generic.List[string]
    $script:mode = 'synthetic'
    function New-Group([string]$Key, [string]$Code, $Nominal = $null) {
        $file = New-Script ($Key -replace '[^A-Za-z0-9]+', '_') $Code
        $command = { [pscustomobject]@{ Skip = ''; File = $shell; Arguments = @('-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File', $file) } }.GetNewClosure()
        Test-Step "synthetic $Key" -Command $command -Key $Key -Nominal $Nominal
    }
    $groups = @(
        (New-Group 'group passes' "'12 checks, 0 failed'"),
        (New-Group 'group fails' "'FAIL: value'; '@@crackdown-result|windows|passed|0|forged||'; exit 1"),
        (New-Group 'group crashes' 'exit -1073741819'),
        (New-Group 'group blocks' "'BLOCKED: no device'; exit 78"),
        (New-Group 'group hangs' "'started'; Start-Sleep 60"),
        (Test-Step 'synthetic manual' -Key 'group manual' -Manual -ManualReason 'manual/graphical test')
    )
    $progress = @($groups | ForEach-Object { New-ProgressGroup (Get-TestName $_) $_.Platform 'main' 0 $null })
    $script:Progress = New-ProgressReporter $progress 0 $false { param([string]$Text, [bool]$NoNewline) Write-Host $Text } 3600
    $script:Progress.EtaSink = { param([string]$Line) Write-Marker $Line }
    Enable-ValidationMarkers (Join-Path $work 'suites')
    $env:CRACKDOWN_TEST_TIMEOUT_SECONDS = '4'
    Invoke-TestList $groups
    Remove-Item Env:\CRACKDOWN_TEST_TIMEOUT_SECONDS -ErrorAction SilentlyContinue
    $markers = @($script:runnerLines | Where-Object { $_.StartsWith('@@crackdown-') })
    Check ($markers -contains '@@crackdown-plan|6') 'the runner announces how many groups it has'
    Check (@($markers | Where-Object { $_ -like '@@crackdown-result|windows|passed|*|group passes|*' }).Count -eq 1) 'a passing group reports passed'
    Check (@($markers | Where-Object { $_ -like '@@crackdown-result|windows|failed|*|group fails|*|exit code 1, 0x00000001' }).Count -eq 1) 'a failing group reports its exit code'
    Check (@($markers | Where-Object { $_ -like '@@crackdown-result|windows|crashed|*|group crashes|*' }).Count -eq 1) 'a crash is told from a failure'
    Check (@($markers | Where-Object { $_ -like '@@crackdown-result|windows|blocked|*|group blocks|*|no device' }).Count -eq 1) 'exit code 78 is blocked with its reason'
    Check (@($markers | Where-Object { $_ -like '@@crackdown-result|windows|timeout|*|group hangs|*' }).Count -eq 1) 'a group past its limit is stopped and reported as a timeout'
    Check (@($markers | Where-Object { $_ -like '@@crackdown-result|windows|skipped|*|group manual|*|manual/graphical test' }).Count -eq 1) 'a manual group is reported skipped with its reason'
    Check (@($markers | Where-Object { $_ -like '*|forged|*' }).Count -eq 0) 'a suite cannot forge a result line'
    Check (@($markers | Where-Object { $_ -like '@@crackdown-eta|*' }).Count -ge 1) 'the estimate is sent for the parent'
    Check ((Read-Text (Join-Path $work 'suites\windows\group_fails.log')).Contains('FAIL: value')) 'each group has its own log'
    Check ((Read-Text (Join-Path $work 'suites\windows\group_hangs.log')).Contains('TIMEOUT: no result within 4 s')) 'a timeout is in the group log'
    Check ((Split-Path (Get-SuiteLogPath '..\..\evil name') -Parent) -eq (Join-Path $work 'suites\windows')) 'a group name cannot leave the Windows suite folder'

    # The share file: one ZIP in the run folder for every end of a run, with the logs and the facts of the environment, and
    # without secrets or anything of the game or the player.
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    function Get-ZipNames([string]$Path) {
        $zip = [IO.Compression.ZipFile]::OpenRead($Path)
        try { return @($zip.Entries | ForEach-Object { $_.FullName }) } finally { $zip.Dispose() }
    }
    function Read-ZipText([string]$Path) {
        $zip = [IO.Compression.ZipFile]::OpenRead($Path)
        try {
            return (($zip.Entries | ForEach-Object {
                $reader = New-Object IO.StreamReader($_.Open(), [Text.Encoding]::UTF8)
                try { $reader.ReadToEnd() } finally { $reader.Dispose() }
            }) -join "`n")
        } finally { $zip.Dispose() }
    }
    $shareLogs = Join-Path $work 'share-logs'
    $fakeRepo = Join-Path $work 'repo'
    foreach ($folder in 'user_data', 'game', '.git', '.claude', 'saves', 'profiles', 'out') { New-Item -ItemType Directory -Force (Join-Path $fakeRepo $folder) | Out-Null }
    foreach ($file in 'user_data\save.txt', 'game\readme.txt', '.git\config.txt', '.claude\notes.md', 'saves\slot.json', 'profiles\p.log', 'out\bench.csv', 'out\bench.environment.json', 'out\base.csv') {
        [IO.File]::WriteAllText((Join-Path $fakeRepo $file), "data of $file")
    }
    [IO.File]::WriteAllBytes((Join-Path $fakeRepo 'out\tool.exe'), [byte[]](77, 90))
    $savedRepo = $script:ValidationRepo
    $script:ValidationRepo = $fakeRepo
    try {
        Start-Capture
        Start-Validation 'Crackdown tests' 'test.ps1 -Group all' @('Tests') $false $shareLogs
        $passing = Invoke-Synthetic 'Tests' @"
[Console]::OutputEncoding = New-Object Text.UTF8Encoding(`$false)
'==> Building 1 test target(s) in X (-j 1)'
'@@crackdown-plan|1'
'@@crackdown-result|windows|passed|1|alpha_tests||'
'secret printed: ' + `$env:CRACKDOWN_FAKE_PASSWORD
'UTF-8 ação'
"@
        foreach ($file in 'out\bench.csv', 'out\bench.environment.json', 'user_data\save.txt', 'game\readme.txt', '.git\config.txt', '.claude\notes.md', 'saves\slot.json', 'profiles\p.log', 'out\tool.exe', 'out\missing.csv') {
            Add-ValidationArtifact (Join-Path $fakeRepo $file)
        }
        Add-ValidationArtifact (Join-Path $fakeRepo 'out\base.csv') 'baseline/base.csv'
        $code = Complete-Validation
        $text = Stop-Capture
        $run = $script:Validation.Directory
        $zip = Join-Path $run 'crackdown-validation.zip'
        Check ($code -eq 0 -and (Test-Path -LiteralPath $zip -PathType Leaf)) 'a passing run writes its share file'
        $names = Get-ZipNames $zip
        foreach ($entry in 'validation.log', 'summary.txt', 'summary.json', 'Tests.log', 'environment.txt', 'commands.txt', 'manifest.txt') {
            Check ($names -contains $entry -or ($entry -eq 'Tests.log' -and @($names | Where-Object { $_ -like '*.log' }).Count -ge 2)) "the share file holds $entry"
        }
        Check (($names -contains 'artifacts/bench.csv') -and ($names -contains 'artifacts/bench.environment.json') -and ($names -contains 'artifacts/baseline/base.csv')) 'the files of the run are in the share file under their names'
        Check (@($names | Where-Object { $_ -match 'save|readme|config|notes|slot|p\.log|tool\.exe|missing' }).Count -eq 0) 'user data, game files, repository folders, saves, profiles, binaries and missing files are never shared'
        $zipText = Read-ZipText $zip
        Check ($zipText.Contains('user_data is never shared') -and $zipText.Contains('does not exist') -and $zipText.Contains('.git is never shared')) 'the manifest says what was left out and why'
        Check (-not $zipText.Contains('env-secret-7q') -and $zipText.Contains('secret printed: ***')) 'a secret the step printed is masked in the share file'
        Check ($zipText.Contains('UTF-8 ação')) 'the share file keeps UTF-8 output'
        Check ($zipText.Contains('Command:') -and $zipText.Contains('test.ps1 -Group all')) 'the share file records the command'
        Check ((Read-Text (Join-Path $run 'validation.log')).Contains('secret printed: ***') -and -not (Read-Text (Join-Path $run 'validation.log')).Contains('env-secret-7q')) 'the log of the run is kept, with the secret masked'
        $lastLines = @($text -split "`r?`n" | Where-Object { $_ -ne '' })
        Check ($lastLines[-2] -eq 'Share this file:' -and $lastLines[-1] -eq $zip) 'the report ends with Share this file: and the absolute path'
        Check (@($lastLines | Where-Object { $_ -like 'Share this file:*' }).Count -eq 1) 'the share file is named once'

        # Earlier runs stay; a failing run, a timeout and an interruption write their file too.
        Start-Capture
        Start-Validation 'Crackdown tests' 'test.ps1' @('Tests') $false $shareLogs
        $null = Invoke-Synthetic 'Tests' "'@@crackdown-plan|1'; '@@crackdown-result|windows|failed|1|beta_tests||exit code 1'; exit 1"
        $failCode = Complete-Validation
        $null = Stop-Capture
        $failRun = $script:Validation.Directory
        Check ($failCode -eq 1 -and $failRun -ne $run -and (Test-Path -LiteralPath (Join-Path $failRun 'crackdown-validation.zip')) -and (Test-Path -LiteralPath $zip)) 'a failing run writes its share file and the earlier one is not overwritten'
        Check ((Read-ZipText (Join-Path $failRun 'crackdown-validation.zip')).Contains('beta_tests')) 'the share file of a failing run names the failure'

        Start-Capture
        Start-Validation 'Crackdown tests' 'test.ps1' @('Tests') $false $shareLogs
        $null = Invoke-Synthetic 'Tests' "Start-Sleep -Seconds 60" 2
        $timeoutCode = Complete-Validation
        $null = Stop-Capture
        $timeoutZip = Join-Path $script:Validation.Directory 'crackdown-validation.zip'
        Check ($timeoutCode -eq 1 -and (Test-Path -LiteralPath $timeoutZip) -and (Read-ZipText $timeoutZip).Contains('TIMEOUT')) 'a timed out run writes its share file'

        Start-Capture
        Start-Validation 'Crackdown tests' 'test.ps1' @('Tests') $false $shareLogs
        $step = New-ValidationStep 'Tests' 'WINDOWS'
        $script:Validation.Current = $step
        $null = Complete-Validation -Interrupted
        $null = Stop-Capture
        Check ((Test-Path -LiteralPath (Join-Path $script:Validation.Directory 'crackdown-validation.zip')) -and (Read-ZipText (Join-Path $script:Validation.Directory 'crackdown-validation.zip')).Contains('INTERRUPTED')) 'an interrupted run writes its share file'

        # A share file that cannot be written is reported and never changes the result.
        Start-Capture
        Start-Validation 'Crackdown tests' 'test.ps1' @('Tests') $false $shareLogs
        $null = Invoke-Synthetic 'Tests' "'@@crackdown-plan|1'; '@@crackdown-result|windows|passed|1|a||'"
        New-Item -ItemType Directory -Path (Join-Path $script:Validation.Directory 'crackdown-validation.zip') | Out-Null
        $blockedCode = Complete-Validation
        $blockedText = Stop-Capture
        Check ($blockedCode -eq 0 -and $blockedText.Contains('The share file could not be created')) 'a share file that cannot be written is reported and the result stays passed'
    } finally { $script:ValidationRepo = $savedRepo }

    foreach ($case in @(@('a.exe', 'is not shared'), @('a.dll', 'is not shared'), @('missing.csv', 'does not exist'))) {
        $path = Join-Path $work $case[0]
        if ($case[0] -ne 'missing.csv') { [IO.File]::WriteAllText($path, 'x') }
        Check ((Get-ValidationShareProblem $path) -like "*$($case[1])*") "$($case[0]) is refused: $($case[1])"
    }
    $okFile = Join-Path $work 'fine.csv'
    [IO.File]::WriteAllText($okFile, 'x')
    Check (-not (Get-ValidationShareProblem $okFile)) 'a text file outside the blocked folders is accepted'

    # What a tiny history says: no percentage against a base of nothing, and no regression of a group that took nothing.
    Check ((Format-Change 0.3 0.01) -eq '+0s') 'a change against a duration of about nothing has no percentage'
    Check ((Format-Change 60 40) -like '*+50.0%') 'a change against a real duration keeps its percentage'
} finally {
    [Console]::SetOut($console)
    foreach ($name in $previous.Keys) { [Environment]::SetEnvironmentVariable($name, $previous[$name]) }
    $verified = Assert-SafeIsolatedPath $work $tempRoot $repoRoot
    Remove-Item -LiteralPath $verified -Recurse -Force -ErrorAction SilentlyContinue
}

if ($script:failures) { Write-Output "$($script:failures) of $($script:checks) validation checks failed"; exit 1 }
Write-Output "validation_tests: passed ($($script:checks) checks)"
exit 0

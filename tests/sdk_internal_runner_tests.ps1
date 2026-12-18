# tools\_sdk_internal.ps1 and the compact run around it with a stand-in cmake and test executable in an isolated temporary
# folder: no SDK workspace, no build, no window. The stand-ins print hundreds of lines, as the real tools do.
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
$work = Assert-SafeIsolatedPath (Join-Path $tempRoot ('crackdown-sdk-internal-tests-' + [guid]::NewGuid().ToString('N'))) $tempRoot $repoRoot
New-Item -ItemType Directory -Path $work | Out-Null
$shell = (Get-Process -Id $PID).Path
$previous = @{}
foreach ($name in 'CRACKDOWN_PROGRESS', 'CRACKDOWN_FAKE_PASSWORD', 'CRACKDOWN_VALIDATION_CHILD', 'CRACKDOWN_VALIDATION_SUITES', 'NO_COLOR', 'FAKE_MODE', 'FAKE_CALLS') {
    $previous[$name] = [Environment]::GetEnvironmentVariable($name)
}
$env:CRACKDOWN_VALIDATION_SUITES = ''
$env:CRACKDOWN_VALIDATION_CHILD = ''
$env:CRACKDOWN_PROGRESS = '0'
$env:CRACKDOWN_FAKE_PASSWORD = 'env-secret-7q'
$env:NO_COLOR = ''
$console = [Console]::Out
$calls = Join-Path $work 'calls.txt'
$env:FAKE_CALLS = $calls

function New-Script([string]$Name, [string]$Code) {
    $path = Join-Path $work "$Name.ps1"
    [IO.File]::WriteAllText($path, $Code, (New-Object Text.UTF8Encoding($true)))
    return $path
}

# The stand-in cmake: a noisy configure and build, a warning, an error or a failing build by FAKE_MODE; every call is recorded.
$fakeCmake = New-Script 'fake_cmake' @'
$text = "$args"
Add-Content -LiteralPath $env:FAKE_CALLS -Value $text
if ($args -contains '--build') {
    1..300 | ForEach-Object { "[$_/300] Building CXX object noise$_.obj" }
    if ($env:FAKE_MODE -eq 'warning') { 'src/a.cpp(3): warning C4100: unused parameter' }
    if ($env:FAKE_MODE -eq 'builderror') { 'src/a.cpp(9): error C2065: undeclared identifier'; exit 1 }
} elseif ($args -contains '-S' -and -not ($args -contains '-UCMAKE_PROJECT_INCLUDE')) {
    1..40 | ForEach-Object { "-- configure noise $_" }
}
exit 0
'@
$fakeExe = New-Script 'fake_exe' @'
1..500 | ForEach-Object { "PASS: assertion $_" }
[Console]::Error.WriteLine('negative test: expected error from stderr')
"password=$env:CRACKDOWN_FAKE_PASSWORD"
if ($env:FAKE_MODE -eq 'testfail') { 'FAIL: tests/x.cpp:10: CHECK failed'; '12 checks, 1 failures'; exit 3 }
'12574 checks, 0 failures'
exit 0
'@
$harness = New-Script 'harness' @"
`$env:FAKE_MODE = `$env:FAKE_MODE
. '$($tools -replace "'", "''")\_sdk_internal.ps1'
if (`$env:FAKE_MODE -eq 'blocked') { Write-Output 'BLOCKED: no patched workspace'; exit 78 }
Invoke-SdkInternalTest -Name x_tests -Config Release -Cmake @('$($shell -replace "'", "''")', '-NoProfile', '-File', '$($fakeCmake -replace "'", "''")') ``
    -Source '$work' -Tree '$work' -Include '$work\include.cmake' -Exe @('$($shell -replace "'", "''")', '-NoProfile', '-File', '$($fakeExe -replace "'", "''")') ``
    -Parallel 2 -Reported ([bool]`$env:CRACKDOWN_VALIDATION_SUITES)
exit `$script:SdkInternalExit
"@

function Invoke-Harness([string]$Mode, [bool]$Reported) {
    $env:FAKE_MODE = $Mode
    $env:CRACKDOWN_VALIDATION_SUITES = $(if ($Reported) { Join-Path $work 'suites' } else { '' })
    Remove-Item -LiteralPath $calls -ErrorAction SilentlyContinue
    $lines = @(& $shell -NoProfile -NonInteractive -ExecutionPolicy Bypass -File $harness 2>&1 | ForEach-Object { "$_" })
    $env:CRACKDOWN_VALIDATION_SUITES = ''
    return [pscustomobject]@{ Code = $LASTEXITCODE; Lines = $lines; Text = ($lines -join "`n"); Calls = @(Get-Content -LiteralPath $calls -ErrorAction SilentlyContinue) }
}
function Start-Capture { $script:terminal = New-Object IO.StringWriter; [Console]::SetOut($script:terminal) }
function Stop-Capture { [Console]::SetOut($console); return $script:terminal.ToString() }
function Get-ZipEntries([string]$Path) {
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $zip = [IO.Compression.ZipFile]::OpenRead($Path)
    try { return @($zip.Entries | ForEach-Object { $_.FullName }) } finally { $zip.Dispose() }
}
function Read-ZipText([string]$Path) {
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $zip = [IO.Compression.ZipFile]::OpenRead($Path)
    try {
        return (($zip.Entries | ForEach-Object {
            $reader = New-Object IO.StreamReader($_.Open(), [Text.Encoding]::UTF8)
            try { $reader.ReadToEnd() } finally { $reader.Dispose() }
        }) -join "`n")
    } finally { $zip.Dispose() }
}
function Invoke-Compact([string]$Mode, [string]$Logs) {
    $env:FAKE_MODE = $Mode
    Start-Capture
    try {
        $code = Invoke-CompactScript $harness ([ordered]@{}) 'SDK internal test' 'x_tests' 'WINDOWS' 'sdk-internal.log' $false (Get-BlockedValidationJudge) $Logs
    } finally { $text = Stop-Capture }
    return [pscustomobject]@{ Code = $code; Text = $text; Lines = @($text -split "`r?`n" | Where-Object { $_ -ne '' }); Run = $script:Validation.Directory }
}

try {
    # Plain run (a quiet group of tools\test.ps1): the build noise stays out, errors and the test's own output come through.
    $plain = Invoke-Harness 'pass' $false
    Check ($plain.Code -eq 0) 'a passing run exits 0'
    Check (-not ($plain.Text -match '\[\d+/300\]') -and -not ($plain.Text -match 'configure noise')) 'a plain run prints none of the configure and build lines'
    Check ($plain.Text -match 'Built x_tests \(Release\) against the patched SDK objects, without warnings') 'the build line states the build was clean'
    Check ($plain.Text -match 'negative test: expected error from stderr') 'stderr of the test is captured with its output'
    Check ($plain.Calls.Count -eq 3 -and $plain.Calls[2] -match '-UCMAKE_PROJECT_INCLUDE') 'the option is removed again after the build'

    $warned = Invoke-Harness 'warning' $false
    Check ($warned.Code -eq 1 -and $warned.Text -match 'FAIL: 1 compiler or linker warning' -and $warned.Text -match 'C4100') 'a warning fails the run and is shown'
    Check (-not ($warned.Text -match 'PASS: assertion')) 'the test does not run after a warning'
    Check ($warned.Calls[-1] -match '-UCMAKE_PROJECT_INCLUDE') 'the option is removed after a warning too'

    $broken = Invoke-Harness 'builderror' $false
    Check ($broken.Code -eq 1 -and $broken.Text -match 'error C2065' -and $broken.Text -match 'FAIL: Build of x_tests failed \(1\)') 'a build error is shown at once and fails the run'
    Check (-not ($broken.Text -match 'noise\d+\.obj') -and $broken.Calls[-1] -match '-UCMAKE_PROJECT_INCLUDE') 'a failed build prints no progress lines and still restores the configure'

    $failed = Invoke-Harness 'testfail' $false
    Check ($failed.Code -eq 3 -and $failed.Text -match 'CHECK failed') 'the exit code of the test is the exit code of the run'

    # Reported to a compact run: every line is there for the log, and the markers say what is happening.
    $reported = Invoke-Harness 'pass' $true
    Check ($reported.Lines -contains '@@crackdown-plan|1' -and $reported.Lines -contains '@@crackdown-running|x_tests') 'a reported run announces its plan and the test it runs'
    Check ($reported.Lines -contains '[150/300] Building CXX object noise150.obj') 'a reported run keeps the build lines for the log'
    Check ($reported.Lines -contains '@@crackdown-meta|x_tests: 12574 checks, 0 failures') 'the check counts of the test become setup information'
    Check (@($reported.Lines | Where-Object { $_ -like '@@crackdown-result|windows|passed|*|x_tests||' }).Count -eq 1) 'exactly one result marker, passed'
    $reportedFail = Invoke-Harness 'testfail' $true
    Check (@($reportedFail.Lines | Where-Object { $_ -like '@@crackdown-result|windows|failed|*|x_tests||exit code 3' }).Count -eq 1) 'a failing test reports failed with its exit code'

    # The compact run: a short terminal, the whole output in the log, one share file.
    $logs = Join-Path $work 'logs'
    $env:CRACKDOWN_VALIDATION_CHILD = ''
    $ok = Invoke-Compact 'pass' $logs
    Check ($ok.Code -eq 0) 'the compact run exits 0 for a passing test'
    Check ($ok.Lines.Count -le 25) "the terminal stays short ($($ok.Lines.Count) lines)"
    Check (-not ($ok.Text -match 'Building CXX object' -or $ok.Text -match 'PASS: assertion' -or $ok.Text -match 'configure noise')) 'no build or assertion line reaches the terminal'
    Check (@($ok.Lines | Where-Object { $_ -match '^\S+\s+\[[=\-]+\]' }).Count -le 1) 'at most one progress bar is printed'
    Check (@($ok.Lines | Where-Object { $_ -like '*Share this file:*' }).Count -eq 1) 'the share file is announced once'
    $zip = Join-Path $ok.Run 'crackdown-validation.zip'
    Check (Test-Path -LiteralPath $zip -PathType Leaf) 'a passing run writes its share file'
    Check ($ok.Text.Contains($zip)) 'the report shows the absolute path of the share file'
    $log = Get-Content -LiteralPath (Join-Path $ok.Run 'validation.log') -Raw
    Check ($log.Contains('[150/300] Building CXX object noise150.obj') -and $log.Contains('PASS: assertion 250')) 'validation.log keeps the build and test output'
    Check ($log.Contains('negative test: expected error from stderr')) 'validation.log keeps the intentional stderr output'
    $entries = Get-ZipEntries $zip
    foreach ($entry in 'validation.log', 'summary.txt', 'summary.json', 'environment.txt', 'commands.txt', 'manifest.txt') {
        Check ($entries -contains $entry) "the share file holds $entry"
    }
    $zipText = Read-ZipText $zip
    Check (-not $zipText.Contains('env-secret-7q')) 'the share file does not hold the secret the test printed'

    $bad = Invoke-Compact 'testfail' $logs
    Check ($bad.Code -ne 0 -and (Test-Path -LiteralPath (Join-Path $bad.Run 'crackdown-validation.zip') -PathType Leaf)) 'a failing run writes its share file and exits non-zero'
    Check ($bad.Text -match 'FAIL' -and $bad.Text -match 'x_tests') 'the failure is named in the report'
    Check ($bad.Run -ne $ok.Run -and (Test-Path -LiteralPath $zip -PathType Leaf)) 'a second run does not overwrite the first run''s share file'

    $blocked = Invoke-Compact 'blocked' $logs
    Check ((Test-Path -LiteralPath (Join-Path $blocked.Run 'crackdown-validation.zip') -PathType Leaf) -and $blocked.Text -match 'BLOCKED') 'a blocked run is reported as blocked and writes its share file'
    $summary = Get-Content -LiteralPath (Join-Path $blocked.Run 'summary.json') -Raw
    Check ($summary -match '"blocked"') 'summary.json records the blocked status'

    $brokenRun = Invoke-Compact 'builderror' $logs
    Check ($brokenRun.Code -ne 0 -and $brokenRun.Text -match 'C2065') 'a build error is shown in the compact report'
} finally {
    [Console]::SetOut($console)
    foreach ($name in $previous.Keys) { [Environment]::SetEnvironmentVariable($name, $previous[$name]) }
    if ($work -and (Test-Path -LiteralPath $work)) {
        $null = Assert-SafeIsolatedPath $work $tempRoot $repoRoot
        Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue
    }
}
Write-Output "sdk_internal_runner tests: $script:checks checks, $script:failures failed"
exit $(if ($script:failures) { 1 } else { 0 })

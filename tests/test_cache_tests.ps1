# Regression tests for the result cache of tools\test.ps1 (-Incremental, -Fresh): eligibility, fingerprint invalidation, corrupt and
# interrupted entries, concurrent writers, and the reporting of CACHED PASS. Everything happens in a temporary repository and a
# temporary cache; the real checkout and its build\test-cache are never read or written.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
. (Join-Path $PSScriptRoot '..\tools\build-common.ps1')
$script:BuildToolchain = $null
. (Join-Path $PSScriptRoot '..\tools\rexruntime-patch.ps1')
. (Join-Path $PSScriptRoot '..\tools\_test_history.ps1')
. (Join-Path $PSScriptRoot '..\tools\_progress.ps1')
. (Join-Path $PSScriptRoot '..\tools\_test_runner.ps1')

$failures = 0
$checks = 0
$output = New-Object System.Collections.Generic.List[string]
function Check([bool]$condition, [string]$what) {
    $script:checks++
    if (-not $condition) { $script:failures++; Write-Output "FAIL $what" }
}
function Equal($actual, $expected, [string]$what) {
    $script:checks++
    if ("$actual" -cne "$expected") { $script:failures++; Write-Output "FAIL $what (expected '$expected', got '$actual')" }
}
function Write-Host($Object = '', $ForegroundColor = $null, [switch]$NoNewline) { $script:output.Add("$Object") }
function Write-Step([string]$Text) { $script:output.Add("==> $Text") }

$tempRoot = [IO.Path]::GetTempPath()
$work = Assert-SafeIsolatedPath (Join-Path $tempRoot "crackdown-cache-tests-$PID") $tempRoot $repoRoot
New-Item -ItemType Directory -Force -Path $work | Out-Null
$shell = (Get-Process -Id $PID).Path
$runnerScript = Join-Path $repoRoot 'tools\_test_runner.ps1'
$fakeRepo = Join-Path $work 'repo'
$cacheRoot = Join-Path $work 'cache'
$buildDir = Join-Path $work 'build'
$savedCacheEnv = $env:CRACKDOWN_TEST_CACHE
$savedSetting = $env:CRACKDOWN_CACHE_TEST_SETTING
$savedMode = $env:CRACKDOWN_TEST_CACHE_MODE

function Write-RepoFile([string]$Relative, [string]$Text) {
    $path = Join-Path $fakeRepo $Relative
    $folder = Split-Path -Parent $path
    if (-not (Test-Path -LiteralPath $folder)) { New-Item -ItemType Directory -Force -Path $folder | Out-Null }
    [IO.File]::WriteAllText($path, $Text)
}

function New-CachedStep([string]$Name, [string]$Program = 'hostname.exe') {
    $source = Join-Path $env:SystemRoot "System32\$Program"
    Copy-Item -LiteralPath $source -Destination (Join-Path $buildDir "$Name.exe") -Force
    Test-Step $Name -Exe $Name -Target $Name -Kind 'pure' -Groups @('pure') -Key $Name -Quiet -Nominal 1
}

function Start-CacheRun($Tests, [string]$Mode) {
    $script:output.Clear()
    $script:captured = @{}; $script:skipped = @{}; $script:blocked = @{}; $script:exitCodes = @{}; $script:cached = @{}
    $script:failed = New-Object System.Collections.Generic.List[string]
    $script:mode = 'cache-tests'
    $script:BuildSeconds = 0
    $script:Clock = [Diagnostics.Stopwatch]::StartNew()
    $script:History = New-TestHistory (Join-Path $work 'history\timings.json')
    $null = Initialize-ResultCache ($Mode -eq 'incremental') ($Mode -eq 'fresh')
    $groups = @($Tests | ForEach-Object { New-ProgressGroup (Get-TestName $_) $_.Platform 'main' 0 $_.Nominal })
    $script:Progress = New-ProgressReporter $groups 0 $false { param([string]$Text, [bool]$NoNewline) Write-Host $Text } 3600
    $script:TestWorkers = 1
    Invoke-TestList $Tests
}

try {
    New-Item -ItemType Directory -Force -Path $buildDir | Out-Null
    $script:RepoRoot = $fakeRepo
    $script:PureBuildDir = $buildDir
    $script:ResultCacheRootOverride = $cacheRoot
    New-Item -ItemType Directory -Force -Path $fakeRepo | Out-Null
    Remove-Item Env:\CRACKDOWN_TEST_CACHE_MODE -ErrorAction SilentlyContinue
    Remove-Item Env:\CRACKDOWN_CACHE_TEST_SETTING -ErrorAction SilentlyContinue

    $ErrorActionPreference = 'Continue'
    $null = & git -C $fakeRepo -c core.safecrlf=false init -q 2>&1
    Write-RepoFile 'tests\cmake\synthetic.cmake' "crackdown_add_test(syn_ok SOURCES syn_ok.cpp)`ncrackdown_add_test(syn_bad SOURCES syn_bad.cpp)`ncrackdown_add_test(syn_threads SOURCES syn_threads.cpp)`ncrackdown_add_test(syn_nosrc SOURCES x.cpp)`n"
    Write-RepoFile 'tests\syn_ok.cpp' "int main() { return 0; }`n"
    Write-RepoFile 'tests\syn_bad.cpp' "int main() { return 1; }`n"
    Write-RepoFile 'tests\syn_threads.cpp' "#include <thread>`nint main() { std::thread t([] {}); t.join(); }`n"
    Write-RepoFile 'src\core.h' "inline int core() { return 1; }`n"
    Write-RepoFile 'docs\notes.md' "notes`n"
    Write-RepoFile 'tools\test.ps1' "# runner`n"
    $null = & git -C $fakeRepo -c core.safecrlf=false add -A 2>&1
    $ErrorActionPreference = 'Stop'

    # 1. Modes
    $threw = $false
    try { $null = Initialize-ResultCache $true $true } catch { $threw = $true }
    Check $threw '-Incremental with -Fresh is refused'
    Equal (Initialize-ResultCache $true $false) 'incremental' '-Incremental selects the incremental mode'
    Equal (Initialize-ResultCache $false $true) 'fresh' '-Fresh selects the fresh mode'
    Equal (Initialize-ResultCache $false $false) 'fresh' 'a normal run runs everything'
    $env:CRACKDOWN_TEST_CACHE_MODE = 'off'
    Equal (Initialize-ResultCache $true $false) 'off' 'CRACKDOWN_TEST_CACHE_MODE=off turns the cache off even with -Incremental'
    Remove-Item Env:\CRACKDOWN_TEST_CACHE_MODE

    # 2. Eligibility
    $plain = [pscustomobject]@{ Alone = $false; Resources = @() }
    $ok = New-CachedStep 'syn_ok'
    Check (Get-GroupCachePolicy $ok $plain).Eligible 'a native test of one process with a clean source is eligible'
    Check (-not (Get-GroupCachePolicy (Test-Step 'script_group' -Script 'tests\x.ps1' -Kind 'script' -Key 'script_group') $plain).Eligible) 'a script group is not eligible'
    Check (-not (Get-GroupCachePolicy (Test-Step 'runtime_group' -Exe 'rt' -Kind 'runtime' -Key 'runtime_group') $plain).Eligible) 'a runtime group is not eligible'
    Check (-not (Get-GroupCachePolicy (Test-Step 'block_group' -Kind 'script' -Key 'block_group' -Block { 1 }) $plain).Eligible) 'a block group is not eligible'
    Check (-not (Get-GroupCachePolicy (Test-Step 'manual_group' -Exe 'm' -Kind 'pure' -Key 'manual_group' -Manual) $plain).Eligible) 'a manual group is not eligible'
    Check (-not (Get-GroupCachePolicy $ok ([pscustomobject]@{ Alone = $true; Resources = @() })).Eligible) 'an exclusive group is not eligible'
    Check (-not (Get-GroupCachePolicy $ok ([pscustomobject]@{ Alone = $false; Resources = @('net') })).Eligible) 'a group that holds the network is not eligible'
    $threads = New-CachedStep 'syn_threads'
    $reason = (Get-GroupCachePolicy $threads $plain)
    Check (-not $reason.Eligible -and $reason.Why -like "*std::thread*") 'a source that starts threads is not eligible and says why'
    $nosrc = New-CachedStep 'syn_nosrc'
    Check (-not (Get-GroupCachePolicy $nosrc $plain).Eligible) 'a group whose own source is not found is not eligible'
    foreach ($name in 'online_connection_tests', 'worker_tests', 'sdk_benchmark_runner_tests') {
        $schedule = Get-GroupSchedule (Test-Step $name -Exe $name -Kind 'pure' -Key $name -Groups @('online')) $name
        Check (-not (Get-GroupCachePolicy (Test-Step $name -Exe $name -Kind 'pure' -Key $name) $schedule).Eligible) "$name keeps running every time"
    }

    # 3. Fingerprint
    $null = Initialize-ResultCache $true $false
    $first = Get-GroupFingerprint $ok
    Check ([bool]$first.Key) 'an eligible group has a fingerprint'
    Reset-FingerprintMemo
    Equal (Get-GroupFingerprint $ok).Key $first.Key 'the same inputs give the same key'
    Write-RepoFile 'src\core.h' "inline int core() { return 2; }`n"
    Reset-FingerprintMemo
    $afterHeader = Get-GroupFingerprint $ok
    Check ($afterHeader.Key -ne $first.Key -and (Get-FingerprintChange ([pscustomobject]@{ parts = [pscustomobject]$first.Parts }) $afterHeader.Parts) -eq 'changed: tree') 'an edited header that is not committed changes the key'
    Write-RepoFile 'src\core.h' "inline int core() { return 1; }`n"
    Write-RepoFile 'src\added.h' "inline int added() { return 1; }`n"
    Reset-FingerprintMemo
    Check ((Get-GroupFingerprint $ok).Key -ne $first.Key) 'a new untracked source file changes the key'
    Remove-Item -LiteralPath (Join-Path $fakeRepo 'src\added.h')
    Reset-FingerprintMemo
    Equal (Get-GroupFingerprint $ok).Key $first.Key 'undoing the change gives the old key again'
    Write-RepoFile 'tools\test.ps1' "# runner changed`n"
    Reset-FingerprintMemo
    Equal (Get-GroupFingerprint $ok).Key $first.Key 'a file that only drives the run does not change the key'
    Write-RepoFile 'docs\notes.md' "notes edited`n"
    Reset-FingerprintMemo
    Check ((Get-GroupFingerprint $ok).Key -ne $first.Key) 'any other tracked file changes the key'
    Write-RepoFile 'docs\notes.md' "notes`n"
    Reset-FingerprintMemo
    Equal (Get-GroupFingerprint $ok).Key $first.Key 'restoring a file gives the old key again'
    Copy-Item -LiteralPath (Join-Path $env:SystemRoot 'System32\whoami.exe') -Destination (Join-Path $buildDir 'syn_ok.exe') -Force
    Reset-FingerprintMemo
    $rebuilt = Get-GroupFingerprint $ok
    Check ($rebuilt.Key -ne $first.Key -and (Get-FingerprintChange ([pscustomobject]@{ parts = [pscustomobject]$first.Parts }) $rebuilt.Parts) -eq 'changed: program') 'a rebuilt program (another toolchain or flags) changes the key'
    Copy-Item -LiteralPath (Join-Path $env:SystemRoot 'System32\hostname.exe') -Destination (Join-Path $buildDir 'syn_ok.exe') -Force
    $env:CRACKDOWN_CACHE_TEST_SETTING = 'on'
    Reset-FingerprintMemo
    Check ((Get-GroupFingerprint $ok).Key -ne $first.Key) 'a CRACKDOWN_ environment switch changes the key'
    Remove-Item Env:\CRACKDOWN_CACHE_TEST_SETTING
    $env:CRACKDOWN_TEST_WORKERS = '2'
    Reset-FingerprintMemo
    Equal (Get-GroupFingerprint $ok).Key $first.Key 'a switch that only steers the runner does not change the key'
    Remove-Item Env:\CRACKDOWN_TEST_WORKERS
    Remove-Item -LiteralPath (Join-Path $buildDir 'syn_ok.exe')
    Reset-FingerprintMemo
    Check (-not (Get-GroupFingerprint $ok).Key) 'a missing program has no fingerprint'
    Copy-Item -LiteralPath (Join-Path $env:SystemRoot 'System32\hostname.exe') -Destination (Join-Path $buildDir 'syn_ok.exe') -Force
    Reset-FingerprintMemo

    # 4. A run that passes is recorded; the next incremental run reuses it and says so
    $bad = New-CachedStep 'syn_bad' 'findstr.exe'
    Start-CacheRun @($ok, $bad) 'fresh'
    Check ($script:failed -contains 'syn_bad' -and $script:failed.Count -eq 1) 'the failing group fails in a fresh run'
    Equal @(Read-GroupRecords 'syn_ok').Count 1 'a passing group is recorded'
    Equal @(Read-GroupRecords 'syn_bad').Count 0 'a failing group is never recorded'
    Equal $script:cached.Count 0 'a fresh run reuses nothing'

    Start-CacheRun @($ok, $bad) 'incremental'
    Check ($script:cached.ContainsKey('syn_ok')) 'an unchanged passing group is reused in an incremental run'
    Check (-not $script:cached.ContainsKey('syn_bad') -and $script:failed -contains 'syn_bad') 'a failed group runs again and still fails'
    Equal (Get-ProgressGroup $script:Progress 'syn_ok').State 'CACHED' 'the progress state of a reused group is CACHED, not PASS'
    Check (@($output | Where-Object { $_ -like '*CACHED PASS*' }).Count -ge 1) 'the output says CACHED PASS'
    Check (@($output | Where-Object { $_ -like '*runs, not reused:*' }).Count -ge 1) 'a group that runs says why it was not reused'
    $samples = @(Get-ProgressGroup $script:Progress 'syn_ok')
    Check ($samples[0].Seconds -lt 5) 'a reused group takes no time'
    Equal (Get-ProgressGroup $script:Progress 'syn_bad').State 'FAIL' 'the failed group is FAIL'

    Start-CacheRun @($ok) 'fresh'
    Equal $script:cached.Count 0 '-Fresh runs a group that could be reused'
    Equal (Get-ProgressGroup $script:Progress 'syn_ok').State 'PASS' '-Fresh reports PASS, not CACHED PASS'

    Start-CacheRun @($ok) 'fresh'
    Write-RepoFile 'src\core.h' "inline int core() { return 3; }`n"
    Reset-FingerprintMemo
    Start-CacheRun @($ok) 'incremental'
    Equal $script:cached.Count 0 'a changed header makes the group run again'
    Check (@($output | Where-Object { $_ -like '*changed: tree*' }).Count -ge 1) 'the reason names the input that changed'
    Equal (Get-ProgressGroup $script:Progress 'syn_ok').State 'PASS' 'a group that runs again reports PASS'
    Start-CacheRun @($ok) 'incremental'
    Check ($script:cached.ContainsKey('syn_ok')) 'the new result is reused next time'
    Write-RepoFile 'src\core.h' "inline int core() { return 1; }`n"
    Start-CacheRun @($ok) 'incremental'
    Check ($script:cached.ContainsKey('syn_ok')) 'the record of the earlier tree is kept, so going back reuses it'

    # 5. A reused group is not a measurement
    $historyFile = Join-Path $work 'history\timings.json'
    $before = if (Test-Path -LiteralPath $historyFile) { (Get-Item -LiteralPath $historyFile).Length } else { 0 }
    $script:SuiteLogDir = Join-Path $work 'suites'
    New-Item -ItemType Directory -Force -Path $script:SuiteLogDir | Out-Null
    Start-CacheRun @($ok) 'incremental'
    $marker = @($output | Where-Object { $_ -like '@@crackdown-result|windows|cached|*' })
    Check ($marker.Count -eq 1 -and $marker[0] -like '*|syn_ok|*') 'a reused group writes a cached result marker'
    Check (@($output | Where-Object { $_ -like '@@crackdown-result|windows|passed|*' }).Count -eq 0) 'a reused group writes no passed marker'
    Check (Test-Path -LiteralPath (Join-Path $script:SuiteLogDir 'syn_ok.log')) 'a reused group keeps a log that says it was not run'
    $script:SuiteLogDir = ''

    # 6. A tree that changed while the run was going leaves no result behind
    Start-CacheRun @($ok) 'fresh'
    $null = Resolve-GroupCache $ok $plain
    Write-RepoFile 'src\core.h' "inline int core() { return 4; }`n"
    Check (-not (Confirm-ResultCacheSession)) 'a tree that changed during the run is noticed'
    Write-RepoFile 'src\core.h' "inline int core() { return 1; }`n"
    Reset-FingerprintMemo
    $null = Initialize-ResultCache $true $false

    # 7. Corrupt, edited, truncated, foreign and interrupted entries
    $null = Initialize-ResultCache $false $false
    $record = [pscustomobject]@{ key = 'k1'; parts = [ordered]@{ tree = 'a' }; created = 1; createdText = 'x'; session = 's'; seconds = 1.0; checks = 2 }
    Check (Save-GroupRecord 'corrupt_probe' $record) 'a record can be written'
    $path = Get-CacheEntryPath 'groups' (Get-CacheTextDigest 'group|corrupt_probe')
    Equal @(Read-GroupRecords 'corrupt_probe').Count 1 'a record can be read back'
    $good = [IO.File]::ReadAllText($path)
    [IO.File]::WriteAllText($path, $good.Substring(0, $good.Length - 20))
    Equal @(Read-GroupRecords 'corrupt_probe').Count 0 'a truncated entry is ignored'
    Check (-not (Test-Path -LiteralPath $path)) 'a truncated entry is removed'
    [IO.File]::WriteAllText($path, $good.Replace('"seconds":1', '"seconds":9'))
    Equal @(Read-GroupRecords 'corrupt_probe').Count 0 'an edited entry fails its digest and is ignored'
    [IO.File]::WriteAllText($path, 'not an entry at all')
    Equal @(Read-GroupRecords 'corrupt_probe').Count 0 'garbage is ignored'
    [IO.File]::WriteAllText($path, '')
    Equal @(Read-GroupRecords 'corrupt_probe').Count 0 'an empty entry is ignored'
    Check (Save-GroupRecord 'corrupt_probe' $record) 'a corrupt entry is replaced by the next write'
    Equal @(Read-GroupRecords 'corrupt_probe').Count 1 'the replacement reads back'
    $partial = "$path.12345.abcd.tmp"
    [IO.File]::WriteAllText($partial, 'half a record')
    Equal @(Read-GroupRecords 'corrupt_probe').Count 1 'an interrupted write beside an entry does not disturb it'
    (Get-Item -LiteralPath $partial).LastWriteTimeUtc = [DateTime]::UtcNow.AddHours(-3)
    Remove-StaleCacheTemps
    Check (-not (Test-Path -LiteralPath $partial)) 'the leftover of an interrupted write is removed once it is old'
    $fresh = "$path.99999.ffff.tmp"
    [IO.File]::WriteAllText($fresh, 'being written now')
    Remove-StaleCacheTemps
    Check (Test-Path -LiteralPath $fresh) 'a temporary file that may be in use is kept'
    Remove-Item -LiteralPath $fresh
    $script:ResultCacheEpoch = 2
    Equal @(Read-GroupRecords 'corrupt_probe').Count 0 'another epoch makes every record stale'
    $script:ResultCacheEpoch = 1

    # 8. Records of several trees are kept side by side, at most four
    foreach ($index in 1..6) { $null = Save-GroupRecord 'many_probe' ([pscustomobject]@{ key = "key$index"; parts = [ordered]@{ tree = "$index" }; created = $index; createdText = 'x'; session = 's'; seconds = 1.0; checks = 1 }) }
    $kept = @(Read-GroupRecords 'many_probe')
    Check ($kept.Count -eq 4 -and $kept[0].key -eq 'key6') 'four records are kept, the newest first'

    # 9. Concurrent writers
    $worker = Join-Path $work 'writer.ps1'
    [IO.File]::WriteAllText($worker, @"
param([string]`$Root, [string]`$Cache, [string]`$Index)
`$ErrorActionPreference = 'Stop'
`$script:RepoRoot = `$Root
. '$($runnerScript.Replace("'", "''"))'
`$script:ResultCacheRootOverride = `$Cache
`$null = Initialize-ResultCache `$false `$false
foreach (`$round in 1..5) {
    `$null = Save-GroupRecord 'race_probe' ([pscustomobject]@{ key = "w`$Index-`$round"; parts = [ordered]@{ tree = "`$Index" }; created = `$round; createdText = 'x'; session = 's'; seconds = 1.0; checks = 1 })
}
"@)
    $processes = foreach ($index in 1..5) {
        Start-Process -FilePath $shell -ArgumentList @('-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File', $worker, $fakeRepo, $cacheRoot, "$index") -PassThru -WindowStyle Hidden
    }
    $allDone = $true
    foreach ($process in $processes) { if (-not $process.WaitForExit(120000)) { $allDone = $false; $process.Kill() } }
    Check $allDone 'concurrent writers finish'
    $raced = @(Read-GroupRecords 'race_probe')
    Check ($raced.Count -ge 1 -and $raced.Count -le 4) 'concurrent writers leave one readable entry'
    Check (@($raced | Where-Object { $_.key -notmatch '^w[1-5]-[1-5]$' }).Count -eq 0) 'no concurrent record is garbled'
    Check (@(Get-ChildItem -LiteralPath $cacheRoot -Recurse -File -Filter '*.tmp' -ErrorAction SilentlyContinue).Count -eq 0) 'concurrent writers leave no temporary file'

    # 9b. Windows PowerShell 5.1 and PowerShell 7 make the same key for the same tree
    $editions = @(@($shell) + @(Get-Command powershell.exe -ErrorAction SilentlyContinue | ForEach-Object { $_.Source }) | Select-Object -Unique)
    if ($editions.Count -ge 2) {
        Write-RepoFile 'docs\_Order.md' "a`n"
        Write-RepoFile 'docs\a-order.md' "b`n"
        Write-RepoFile 'docs\Zeta.md' "c`n"
        Write-RepoFile 'docs\alpha.md' "d`n"
        $probe = Join-Path $work 'edition.ps1'
        [IO.File]::WriteAllText($probe, "`$script:RepoRoot = '$($fakeRepo.Replace("'", "''"))'`n. '$($runnerScript.Replace("'", "''"))'`n`$m = Get-CacheTreeManifest `$script:RepoRoot`n`$m.Digest + ' ' + (Get-CacheOsBuild) + ' ' + (Get-CacheSettingsDigest)`n")
        $answers = @($editions | ForEach-Object { (& $_ -NoProfile -NonInteractive -ExecutionPolicy Bypass -File $probe 2>&1 | Out-String).Trim() })
        Check ($answers.Count -ge 2 -and $answers[0] -match '^[0-9a-f]{64} ' -and @($answers | Select-Object -Unique).Count -eq 1) 'both PowerShell editions digest the same tree, build and settings alike'
        Remove-Item -LiteralPath (Join-Path $fakeRepo 'docs\_Order.md'), (Join-Path $fakeRepo 'docs\a-order.md'), (Join-Path $fakeRepo 'docs\Zeta.md'), (Join-Path $fakeRepo 'docs\alpha.md') -Force -ErrorAction SilentlyContinue
    }

    # 10. The cache only deletes inside its own folder
    Check (-not (Test-CachePath $cacheRoot)) 'the cache root itself is never deleted'
    Check (-not (Test-CachePath (Split-Path -Parent $cacheRoot))) 'the folder above the cache is never deleted'
    Check (-not (Test-CachePath (Join-Path $cacheRoot '..\other\x.json'))) 'a path that climbs out of the cache is refused'
    Check (-not (Test-CachePath '')) 'an empty path is refused'
    Check (Test-CachePath (Join-Path $cacheRoot 'groups\ab\abc.json')) 'a path inside the cache is accepted'
    $outside = Join-Path $work 'outside.txt'
    [IO.File]::WriteAllText($outside, 'keep')
    Remove-CacheFile $outside
    Check (Test-Path -LiteralPath $outside) 'a file outside the cache survives Remove-CacheFile'
    Check ((Get-ResultCacheRoot).StartsWith($work, [StringComparison]::OrdinalIgnoreCase)) 'the tests used their own cache folder'
}
finally {
    $script:ResultCacheRootOverride = ''
    $env:CRACKDOWN_TEST_CACHE = $savedCacheEnv
    if ($null -eq $savedCacheEnv) { Remove-Item Env:\CRACKDOWN_TEST_CACHE -ErrorAction SilentlyContinue }
    if ($null -eq $savedSetting) { Remove-Item Env:\CRACKDOWN_CACHE_TEST_SETTING -ErrorAction SilentlyContinue } else { $env:CRACKDOWN_CACHE_TEST_SETTING = $savedSetting }
    if ($null -eq $savedMode) { Remove-Item Env:\CRACKDOWN_TEST_CACHE_MODE -ErrorAction SilentlyContinue } else { $env:CRACKDOWN_TEST_CACHE_MODE = $savedMode }
    Stop-LiveNative
    if (Test-Path -LiteralPath $work) {
        Get-ChildItem -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue | ForEach-Object { if ($_.Attributes -band [IO.FileAttributes]::ReadOnly) { $_.Attributes = 'Normal' } }
        Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue
    }
}

if ($failures) { Write-Output "test_cache_tests: $failures of $checks checks failed"; exit 1 }
Write-Output "test_cache_tests: passed ($checks checks)"
exit 0

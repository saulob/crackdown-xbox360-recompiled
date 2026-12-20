# Tests for the PowerShell front of the Linux commands (tools\_wsl.ps1, build.ps1 -Linux, test.ps1 -Linux, package-linux.ps1):
# distribution selection, argument passing, error propagation, the blocked state, the one ZIP of a run and the absence of
# local paths. Nothing here starts a build, and every file it writes is in an isolated temp folder.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$tools = Join-Path $repoRoot 'tools'
. (Join-Path $tools '_wsl.ps1')
. (Join-Path $tools '_validation.ps1')

$failures = 0
$checks = 0
function Check([bool]$condition, [string]$what) {
    $script:checks++
    if (-not $condition) { $script:failures++; Write-Output "FAIL $what" }
}

function New-Facts([string]$Name, [string]$Glibc, [string[]]$Missing = @(), [bool]$Shared = $false) {
    $version = if ($Glibc) { [version]$Glibc } else { $null }
    [pscustomobject]@{ Name = $Name; Glibc = $version; Missing = @($Missing); SharedRunner = $Shared; Usable = ($null -ne $version -and $Missing.Count -eq 0) }
}
function Select-Name($Facts, [switch]$Packaging, [string]$Override = '') {
    $reason = $null
    $choice = Select-WslDistro $Facts -Packaging:$Packaging -Override $Override -Reason ([ref]$reason)
    return [pscustomobject]@{ Name = $(if ($choice) { $choice.Name } else { $null }); Reason = "$reason" }
}

# Selection from injected facts.
$new = New-Facts 'new' '2.39'
$old = New-Facts 'old' '2.31'
$mid = New-Facts 'mid' '2.35'
$bare = New-Facts 'bare' '2.27' @('ninja', 'clang-20')
$dead = New-Facts 'dead' ''
Check ((Select-Name @($new, $old, $mid)).Name -eq 'old') 'builds and tests take the oldest glibc'
Check ((Select-Name @($new, $mid)).Name -eq 'mid') 'without an old one, the next oldest'
Check ((Select-Name @($new, $mid, $old) -Packaging).Name -eq 'old') 'packaging takes glibc 2.31'
$onlyNew = Select-Name @($new, $mid) -Packaging
Check ($null -eq $onlyNew.Name -and $onlyNew.Reason -match '2\.31' -and $onlyNew.Reason -match 'new' -and $onlyNew.Reason -match 'mid') 'packaging refuses a newer glibc and says why'
$none = Select-Name @($bare, $dead)
Check ($null -eq $none.Name -and $none.Reason -match 'missing ninja, clang-20' -and $none.Reason -match 'does not start') 'a distribution without the tools or that does not start is never chosen'
Check ($null -eq (Select-Name @()).Name -and (Select-Name @()).Reason -match 'no WSL distribution') 'no distribution is blocked'
Check ((Select-Name @($new, $old) -Override 'new').Name -eq 'new') 'the override picks a usable distribution'
$badOverride = Select-Name @($new, $old) -Override 'bare'
Check ($null -eq $badOverride.Name -and $badOverride.Reason -match 'not an installed') 'an override that is not installed is blocked'
$unfit = Select-Name @($new, $old, $bare) -Override 'bare'
Check ($null -eq $unfit.Name -and $unfit.Reason -match 'missing ninja') 'an override that lacks tools is blocked, never replaced silently'
$unfitPackage = Select-Name @($new, $old) -Packaging -Override 'new'
Check ($null -eq $unfitPackage.Name -and $unfitPackage.Reason -match 'newer than 2\.31') 'an override cannot package with a newer glibc'
Check ((Select-Name @($old, (New-Facts 'a-old' '2.31'))).Name -eq 'a-old') 'equal glibc picks by name, so the choice is stable'
Check ((Select-Name @((New-Facts 'a-old' '2.31'), (New-Facts 'z-shared' '2.31' @() $true))).Name -eq 'z-shared') 'equal glibc prefers the distribution with the shared build runner'
Check ((Select-Name @((New-Facts 'a-old' '2.31'), (New-Facts 'z-shared' '2.35' @() $true))).Name -eq 'a-old') 'an older glibc still beats the shared runner'

# Arguments arrive untouched, in order, with the environment before the script and no user switch.
$line = Get-WslCommandLine 'old' '/mnt/x/my repo' 'test.sh' @('a b', 'c|d', 'e"f', '^x{1,2}$', 'S:\p q\r', '--verbose') @{ CRACKDOWN_VALIDATION_CHILD = '1'; CI = '1' }
Check ($line[0] -eq '-d' -and $line[1] -eq 'old' -and $line[2] -eq '--exec' -and $line[3] -eq 'env') 'the line starts with the distribution and --exec'
Check ($line -notcontains '-u' -and $line -notcontains 'root') 'no user is named'
Check ($line[4] -eq 'CI=1' -and $line[5] -eq 'CRACKDOWN_VALIDATION_CHILD=1' -and $line[6] -eq 'bash' -and $line[7] -eq '/mnt/x/my repo/tools/test.sh') 'environment, then bash and the script of the checkout'
Check (($line[8..13] -join '@') -eq 'a b@c|d@e"f@^x{1,2}$@S:\p q\r@--verbose') 'filters with spaces, pipes, quotes and backslashes pass unchanged'

# The real wsl.exe, when a distribution is installed: --exec keeps every argument as it is. Checked against the selected one.
$names = @(Get-WslDistroNames)
if ($names.Count) {
    $probe = $names[0]
    $out = @(& wsl.exe -d $probe --exec printf '[%s]' 'a b' 'c|d' '^x{1,2}$' 'S:\p q\r' 2>$null)
    Check (($out -join '') -eq '[a b][c|d][^x{1,2}$][S:\p q\r]') 'wsl.exe --exec keeps the arguments'
    $linuxRoot = ConvertTo-WslPath $probe $repoRoot
    Check ($linuxRoot.StartsWith('/') -and $linuxRoot -notmatch '\\') 'the checkout path converts to a Linux path'
    $facts = Get-WslDistroFacts $probe
    Check ($null -ne $facts -and $facts.Name -eq $probe) 'the capability probe answers for an installed distribution'
}

# The scripts, run for real but stopped before any work: arguments that do not fit -Linux and a platform that is not there.
$shell = (Get-Process -Id $PID).Path
function Invoke-Script([string]$Script, [string[]]$Arguments, [hashtable]$Environment = @{}) {
    $saved = @{}
    foreach ($key in $Environment.Keys) { $saved[$key] = [Environment]::GetEnvironmentVariable($key); [Environment]::SetEnvironmentVariable($key, $Environment[$key]) }
    try {
        $text = @(& $shell -NoProfile -NonInteractive -ExecutionPolicy Bypass -File (Join-Path $tools $Script) @Arguments 2>&1 | ForEach-Object { "$_" })
        return [pscustomobject]@{ Code = $LASTEXITCODE; Text = ($text -join "`n") }
    } finally {
        foreach ($key in $saved.Keys) { [Environment]::SetEnvironmentVariable($key, $saved[$key]) }
    }
}
$blockedEnv = @{ CRACKDOWN_VALIDATION_CHILD = '1'; CRACKDOWN_WSL_DISTRO = 'no-such-distribution-for-the-test' }
foreach ($case in @(@('build.ps1', '-Linux'), @('test.ps1', '-Linux', '-Filter', 'a b'), @('package-linux.ps1'))) {
    $result = Invoke-Script $case[0] @($case | Select-Object -Skip 1) $blockedEnv
    Check ($result.Code -eq 78 -and $result.Text -match 'BLOCKED: Linux is unavailable' -and $result.Text -match 'no-such-distribution-for-the-test') "$($case[0]): a missing distribution exits 78 with a BLOCKED line"
}
$unsupported = Invoke-Script 'build.ps1' @('-Linux', '-Run')
Check ($unsupported.Code -eq 1 -and $unsupported.Text -match '-Linux does not take -Run') 'build.ps1 -Linux -Run is refused'
$unsupported = Invoke-Script 'build.ps1' @('-Linux', '-Clean', '-Target', 'x')
Check ($unsupported.Code -eq 1 -and $unsupported.Text -match 'Clean' -and $unsupported.Text -match 'Target') 'build.ps1 -Linux names every unsupported parameter'
$unsupported = Invoke-Script 'build.ps1' @('-Run', '-ValidateAll')
Check ($unsupported.Code -eq 1 -and $unsupported.Text -match '-ValidateAll does not take -Run') 'build.ps1 -Run -ValidateAll is refused'
$unsupported = Invoke-Script 'test.ps1' @('-Linux', '-Group', 'pure')
Check ($unsupported.Code -eq 1 -and $unsupported.Text -match '-Linux takes only -Filter') 'test.ps1 -Linux -Group is refused'
$unsupported = Invoke-Script 'test.ps1' @('-Incremental', '-Fresh')
Check ($unsupported.Code -eq 1 -and $unsupported.Text -match '-Incremental and -Fresh exclude each other') 'test.ps1 -Incremental -Fresh is refused'
$unsupported = Invoke-Script 'test.ps1' @('-Linux', '-Incremental', '-Fresh')
Check ($unsupported.Code -eq 1 -and $unsupported.Text -match 'exclude each other') 'test.ps1 -Linux -Incremental -Fresh is refused'
$linuxCases = Invoke-Script 'test.ps1' @('-Linux', '-Incremental', '-Filter', 'a b') $blockedEnv
Check ($linuxCases.Code -eq 78) 'test.ps1 -Linux -Incremental is accepted (a missing distribution blocks it)'

# A blocked platform is a blocked run, never a success, with its ZIP.
$tempRoot = [IO.Path]::GetTempPath()
$work = Join-Path $tempRoot "crackdown-wsl-tests-$PID"
$full = [IO.Path]::GetFullPath($work)
if (-not $full.StartsWith([IO.Path]::GetFullPath($tempRoot), [StringComparison]::OrdinalIgnoreCase) -or $full.StartsWith($repoRoot, [StringComparison]::OrdinalIgnoreCase) -or $full.Length -lt ([IO.Path]::GetFullPath($tempRoot).Length + 10)) {
    throw "unsafe test folder $full"
}
New-Item -ItemType Directory -Force -Path $work | Out-Null
try {
    $fake = Join-Path $work 'fake-linux.ps1'
    Set-Content -LiteralPath $fake -Encoding UTF8 -Value "Write-Host 'BLOCKED: Linux is unavailable: test'; exit 78"
    $logs = Join-Path $work 'logs'
    $code = Invoke-CompactScript $fake ([ordered]@{}) 'Linux build' 'Linux build' 'LINUX' 'linux-build.log' $false (Get-BlockedValidationJudge) $logs 6>$null
    $latest = Join-Path $logs 'latest'
    $summary = Get-Content -LiteralPath (Join-Path $latest 'summary.txt') -Raw
    Check ($code -eq 2 -and $summary -match 'BLOCKED') 'a blocked Linux step makes the run blocked with exit code 2'
    Check (@(Get-ChildItem -LiteralPath $logs -Recurse -Filter 'crackdown-validation.zip').Count -ge 1) 'the blocked run still produces its ZIP'

    $fail = Join-Path $work 'fake-fail.ps1'
    Set-Content -LiteralPath $fail -Encoding UTF8 -Value "Write-Host 'linux build failed'; exit 1"
    $logs2 = Join-Path $work 'logs2'
    $code = Invoke-CompactScript $fail ([ordered]@{}) 'Linux build' 'Linux build' 'LINUX' 'linux-build.log' $false (Get-BlockedValidationJudge) $logs2 6>$null
    Check ($code -eq 1) 'a failing Linux step stays a failure through the blocked judge'
    # The Linux output reaches the host line by line and the exit code is the only value returned, so a compact run sees the
    # progress markers of the Linux scripts.
    $fakeWsl = Join-Path $work 'fake-wsl.cmd'
    Set-Content -LiteralPath $fakeWsl -Encoding ASCII -Value "@echo off`r`necho ==^> Building linux-amd64-release`r`necho [3/9] Compiling x.o`r`necho @@crackdown-note^|Executable: x`r`nexit /b 7"
    $script:WslExecutable = $fakeWsl
    $captured = New-Object System.Collections.Generic.List[string]
    $stdout = [Console]::Out
    $writer = New-Object IO.StringWriter
    [Console]::SetOut($writer)
    try { $streamed = Invoke-WslProcess @('-d', 'x') } finally { [Console]::SetOut($stdout) }
    $lines = @($writer.ToString() -split "\r?\n" | Where-Object { $_ })
    Check ($streamed -is [int] -and $streamed -eq 7) 'the exit code of wsl.exe is the only value returned'
    Check ($lines.Count -eq 3 -and $lines[0] -eq '==> Building linux-amd64-release' -and $lines[1] -eq '[3/9] Compiling x.o' -and $lines[2] -eq '@@crackdown-note|Executable: x') 'every stdout line of Linux reaches the host'
    $script:WslExecutable = 'wsl.exe'
} finally {
    if ((Test-Path -LiteralPath $full) -and $full.StartsWith([IO.Path]::GetFullPath($tempRoot), [StringComparison]::OrdinalIgnoreCase)) { Remove-Item -LiteralPath $full -Recurse -Force }
}

# The tests judge: blocked groups and a script that cannot start are both blocked.
Check ($null -ne (Get-TestsValidationJudge)) 'the tests judge exists'

# No local paths, users or distribution names in the scripts, and the wiring is in place.
$front = @('_wsl.ps1', 'package-linux.ps1', 'build.ps1', 'test.ps1') | ForEach-Object { Get-Content -LiteralPath (Join-Path $tools $_) -Raw }
$text = $front -join "`n"
Check ($text -notmatch '(?i)\b[A-Z]:\\(Users|VisualStudio)' -and $text -notmatch '/mnt/[a-z]/' -and $text -notmatch '/root/' -and $text -notmatch 'SauloB') 'no hardcoded local path or user'
Check ($text -notmatch '(?i)CrackdownFocalBuild|Ubuntu-\d|FocalBuild|JammyBuild') 'no hardcoded distribution name'
Check ($text -notmatch "-u['`" ]+root") 'no root user is selected'
$buildText = Get-Content -LiteralPath (Join-Path $tools 'build.ps1') -Raw
Check ($buildText -match "'Windows build'" -and $buildText -match "'Windows tests'" -and $buildText -match "'Linux build'" -and $buildText -match "'Linux tests'") 'build.ps1 -ValidateAll has the four steps'
Check ((Get-Content -LiteralPath (Join-Path $tools 'test.ps1') -Raw) -match "wsl_script_tests") 'test.ps1 runs this test'

if ($failures) { Write-Output "wsl_script_tests: FAILED ($checks checks, $failures failed)"; exit 1 }
Write-Output "wsl_script_tests: passed ($checks checks)"

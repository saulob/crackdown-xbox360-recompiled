# tools\online-instance.ps1 -PrepareOnly in an isolated temporary folder outside the repository: two instances get their
# own settings and online names, the main user folder is read only, and unsafe folders are refused. Starts nothing.
$ErrorActionPreference = 'Stop'

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$tool = Join-Path $repoRoot 'tools\online-instance.ps1'
$tempRoot = [IO.Path]::GetFullPath([IO.Path]::GetTempPath()).TrimEnd('\', '/')
$work = Join-Path $tempRoot ('crackdown-online-instance-test-' + [Guid]::NewGuid().ToString('N').Substring(0, 12))
if ($work.StartsWith($repoRoot, [StringComparison]::OrdinalIgnoreCase)) { throw "temporary folder is inside the repository: $work" }

$failures = [System.Collections.Generic.List[string]]::new()
$script:checks = 0
function Check([bool]$condition, [string]$what) {
    $script:checks++
    if (-not $condition) { $failures.Add($what) }
}

New-Item -ItemType Directory -Path $work | Out-Null
try {
    $main = Join-Path $work 'main_user_data'
    $instances = Join-Path $work 'instances'
    New-Item -ItemType Directory -Path $main | Out-Null
    $mainSettings = Join-Path $main 'settings.toml'
    $mainText = @('crackdown_online_enabled = true', 'crackdown_online_name = "MainPlayer"', 'crackdown_launcher_x = 10',
        'crackdown_online_connection_test = "udp 7001-7004"', 'resolution_scale = 2') -join "`n"
    Set-Content -LiteralPath $mainSettings -Value $mainText -Encoding utf8 -NoNewline
    $mainIdentity = Join-Path $main 'online_identity.ini'
    Set-Content -LiteralPath $mainIdentity -Value 'token = keep-me' -Encoding utf8 -NoNewline

    foreach ($name in 'a', 'b') {
        $summary = & $tool -Name $name -CopyFrom $main -InstanceRoot $instances -PrepareOnly 6>&1 | Out-String
        Check ($summary -match 'online service: wss://crackdown\.saulobenigno\.workers\.dev') "instance $name does not name the production service"
        $settings = Join-Path $instances "$name\user_data\settings.toml"
        Check (Test-Path -LiteralPath $settings -PathType Leaf) "instance $name has no settings file"
        $text = Get-Content -Raw -LiteralPath $settings
        Check ($text -match "(?m)^crackdown_online_name = `"Test-$name`"") "instance $name has no own online name"
        Check ($text -match '(?m)^resolution_scale = 2') "instance $name did not copy the shared settings"
        Check ($text -notmatch 'crackdown_online_enabled|crackdown_launcher_x|crackdown_online_connection_test') "instance $name copied the main folder's own keys"
        Check (-not (Test-Path -LiteralPath (Join-Path $instances "$name\user_data\online_identity.ini"))) "instance $name copied an identity"
    }
    Check (-not (Get-Command $tool).Parameters.ContainsKey('Lobby')) 'a test instance can be pointed away from production'
    Check ((Get-Content -Raw -LiteralPath $mainSettings) -eq $mainText) 'the main settings changed'
    Check ((Get-Content -Raw -LiteralPath $mainIdentity) -eq 'token = keep-me') 'the main identity changed'

    $missing = Join-Path $work 'not-built.exe'
    $free = ''
    try { & $tool -Name a -CopyFrom $main -InstanceRoot $instances -Executable $missing 6>&1 | Out-Null } catch { $free = $_.Exception.Message }
    Check ($free -match 'Not built yet') 'a free instance folder was refused'

    $lockFile = Join-Path $instances 'a\user_data\online_instance.lock'
    $settingsBefore = Get-Content -Raw -LiteralPath (Join-Path $instances 'a\user_data\settings.toml')
    $holder = [IO.File]::Open($lockFile, 'OpenOrCreate', 'ReadWrite', 'None')
    try {
        $busy = ''
        try { & $tool -Name a -CopyFrom $main -InstanceRoot $instances -Executable $missing 6>&1 | Out-Null } catch { $busy = $_.Exception.Message }
        Check ($busy -match 'already in use') 'an instance folder whose lock is held was started again'
        Check ($busy -notmatch 'Not built yet') 'the refusal came after the executable check'
        $other = ''
        try { & $tool -Name b -CopyFrom $main -InstanceRoot $instances -Executable $missing 6>&1 | Out-Null } catch { $other = $_.Exception.Message }
        Check ($other -match 'Not built yet') 'another instance was refused because instance a is running'
    } finally {
        $holder.Dispose()
    }
    $after = ''
    try { & $tool -Name a -CopyFrom $main -InstanceRoot $instances -Executable $missing 6>&1 | Out-Null } catch { $after = $_.Exception.Message }
    Check ($after -match 'Not built yet') 'an instance folder stayed refused after its lock was released'
    Check ((Get-Content -Raw -LiteralPath (Join-Path $instances 'a\user_data\settings.toml')) -eq $settingsBefore) 'a refused start changed the instance settings'
    Check ((Get-Content -Raw -LiteralPath $tool) -match 'CRACKDOWN_ONLINE_INSTANCE') 'the instance is not marked for the game'

    $refused = $false
    try { & $tool -Name c -CopyFrom $main -InstanceRoot (Join-Path $repoRoot 'tools\instances') -PrepareOnly | Out-Null } catch { $refused = $true }
    Check $refused 'an instance folder inside the repository was accepted'
    Check (-not (Test-Path -LiteralPath (Join-Path $repoRoot 'tools\instances'))) 'a folder was made inside the repository'
    $refused = $false
    try { & $tool -Name c -CopyFrom $main -InstanceRoot (Join-Path $main 'inner') -PrepareOnly | Out-Null } catch { $refused = $true }
    Check $refused 'an instance folder inside the main user folder was accepted'
} finally {
    $resolved = [IO.Path]::GetFullPath($work)
    if ($resolved.StartsWith($tempRoot + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase) -and
        (Split-Path -Leaf $resolved) -like 'crackdown-online-instance-test-*') {
        Remove-Item -LiteralPath $resolved -Recurse -Force -Confirm:$false
    }
}

foreach ($failure in $failures) { Write-Output "FAIL: $failure" }
Write-Output "$($script:checks) checks, $($failures.Count) failures"
exit ([int]($failures.Count -gt 0))

# tools\online-instance.ps1 -PrepareOnly in an isolated temporary folder outside the repository: instances get their own
# settings, online names and folders, the main user folder is read only, and unsafe folders are refused. Starts nothing.
# With -SettingsReader (the stored_settings_tests program) the settings files it wrote are also read by the game's and the
# launcher's own code.
param([string]$SettingsReader = '')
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

function Write-Main([string]$folder, [string[]]$lines) {
    New-Item -ItemType Directory -Path $folder | Out-Null
    Set-Content -LiteralPath (Join-Path $folder 'settings.toml') -Value ($lines -join "`n") -Encoding utf8 -NoNewline
}

# The settings file the game and the launcher read must show the expected online name.
function Test-ReadByProduction([string]$file, [string]$expected, [string]$who, [bool]$launcher = $true) {
    if (-not $SettingsReader) { return }
    $output = & $SettingsReader --online-instance-file $file $expected $(if ($launcher) { 'launcher' } else { 'game' }) 2>&1 | Out-String
    Check ($LASTEXITCODE -eq 0) "the production readers do not see $expected in $who ($($output.Trim()))"
}

New-Item -ItemType Directory -Path $work | Out-Null
try {
    $main = Join-Path $work 'main_user_data'
    $instances = Join-Path $work 'instances'
    $legacyLines = @('crackdown_online_enabled = true', 'crackdown_online_name = "MainPlayer"', 'crackdown_launcher_x = 10',
        'crackdown_online_connection_test = "udp 7001-7004"', 'resolution_scale = 2')
    Write-Main $main $legacyLines
    $mainSettings = Join-Path $main 'settings.toml'
    $mainText = $legacyLines -join "`n"
    $mainIdentity = Join-Path $main 'online_identity.ini'
    Set-Content -LiteralPath $mainIdentity -Value 'token = keep-me' -Encoding utf8 -NoNewline

    # Two instances from a main folder that still uses the v0.10 names.
    $folders = @{}
    $texts = @{}
    foreach ($name in 'a', 'b') {
        $summary = & $tool -Name $name -CopyFrom $main -InstanceRoot $instances -PrepareOnly 6>&1 | Out-String
        Check ($summary -match 'online service: wss://crackdown\.saulobenigno\.workers\.dev') "instance $name does not name the production service"
        Check ($summary -match "online name:\s+Test-$name\b") "instance $name does not report its own online name"
        Check ($summary -match 'first free of UDP 7001-7004' -and $summary -notmatch '--port|udp_port') "instance $name pins a gameplay port"
        $settings = Join-Path $instances "$name\user_data\settings.toml"
        $folders[$name] = Join-Path $instances "$name\user_data"
        Check (Test-Path -LiteralPath $settings -PathType Leaf) "instance $name has no settings file"
        $text = Get-Content -Raw -LiteralPath $settings
        $texts[$name] = $text
        Check ($text -match "(?m)^crackdown\.online_name = `"Test-$name`"\r?$") "instance $name has no own online name under the current name"
        Check ($text -notmatch 'crackdown_online_name|MainPlayer') "instance $name kept a v0.10 online name or the main player's"
        Check ($text -match '(?m)^crackdown\.detailed_logging = true') "instance $name does not log in detail under the current name"
        Check ($text -match '(?m)^resolution_scale = 2') "instance $name did not copy the shared settings"
        Check ($text -notmatch 'online_enabled|launcher_x|online_connection_test') "instance $name copied the main folder's own keys"
        Check (-not (Test-Path -LiteralPath (Join-Path $instances "$name\user_data\online_identity.ini"))) "instance $name copied an identity"
        Check (@(Get-ChildItem -LiteralPath $folders[$name] -Force).Count -eq 1) "-PrepareOnly left more than the settings file in instance $name"
        Test-ReadByProduction $settings "Test-$name" "instance $name"
    }
    Check ($folders['a'] -ne $folders['b'] -and $texts['a'] -ne $texts['b']) 'instances a and b share a folder or their settings'
    Check (-not (Get-ChildItem -LiteralPath $instances -Recurse -Filter 'online_identity.ini')) 'an instance has an identity before it ran'
    Check (-not (Get-Command $tool).Parameters.ContainsKey('Lobby')) 'a test instance can be pointed away from production'
    Check ((Get-Content -Raw -LiteralPath $mainSettings) -eq $mainText) 'the main settings changed'
    Check ((Get-Content -Raw -LiteralPath $mainIdentity) -eq 'token = keep-me') 'the main identity changed'

    # -OnlineName: the name is cleaned and capped, and only a new instance takes it.
    & $tool -Name c -OnlineName 'Cust om_Name!-0123456789ABC' -CopyFrom $main -InstanceRoot $instances -PrepareOnly 6>&1 | Out-Null
    $customFile = Join-Path $instances 'c\user_data\settings.toml'
    Check ((Get-Content -Raw -LiteralPath $customFile) -match '(?m)^crackdown\.online_name = "Custom_Name-0123"\r?$') 'an explicit -OnlineName was not cleaned, capped and stored'
    Test-ReadByProduction $customFile 'Custom_Name-0123' 'instance c'

    # A later start keeps the instance's own files.
    $before = Get-Content -Raw -LiteralPath $customFile
    $again = & $tool -Name c -OnlineName 'Other' -CopyFrom $main -InstanceRoot $instances -PrepareOnly 6>&1 | Out-String
    Check ((Get-Content -Raw -LiteralPath $customFile) -eq $before) 'a second start rewrote the instance settings'
    Check ($again -match 'online name:\s+Custom_Name-0123') 'a second start reported another name than the stored one'
    Check ($again -notmatch '\(new\)') 'a second start called the instance new'

    # An instance made by an earlier version stores the v0.10 name: it stays its own and gets no second name.
    $legacyInstance = Join-Path $instances 'old\user_data'
    New-Item -ItemType Directory -Path $legacyInstance | Out-Null
    $legacyText = "resolution_scale = 3`ncrackdown_online_name = `"Old-Name`"`n"
    Set-Content -LiteralPath (Join-Path $legacyInstance 'settings.toml') -Value $legacyText -Encoding utf8 -NoNewline
    & $tool -Name old -CopyFrom $main -InstanceRoot $instances -PrepareOnly 6>&1 | Out-Null
    Check ((Get-Content -Raw -LiteralPath (Join-Path $legacyInstance 'settings.toml')) -eq $legacyText) 'an instance with a v0.10 name was rewritten'
    Test-ReadByProduction (Join-Path $legacyInstance 'settings.toml') 'Old-Name' 'the v0.10 instance'

    # An instance file without a name gets one under the current name, below nothing else's table.
    $nameless = Join-Path $instances 'bare\user_data'
    New-Item -ItemType Directory -Path $nameless | Out-Null
    Set-Content -LiteralPath (Join-Path $nameless 'settings.toml') -Value "resolution_scale = 3`n`n[ui]`nfullscreen = false`n" -Encoding utf8 -NoNewline
    & $tool -Name bare -CopyFrom $main -InstanceRoot $instances -PrepareOnly 6>&1 | Out-Null
    $bare = @(Get-Content -LiteralPath (Join-Path $nameless 'settings.toml'))
    Check (($bare.IndexOf('crackdown.online_name = "Test-bare"') -ge 0) -and ($bare.IndexOf('crackdown.online_name = "Test-bare"') -lt $bare.IndexOf('[ui]'))) 'a name added to an existing file landed inside a table'
    Test-ReadByProduction (Join-Path $nameless 'settings.toml') 'Test-bare' 'the nameless instance' $true

    # A main file with the current names is read the same way.
    $currentMain = Join-Path $work 'main_current'
    Write-Main $currentMain @('crackdown.online_name = "MainPlayer"', 'crackdown.launcher_width = 800', 'crackdown.show_fps = true',
        'crackdown.online_lobby_visible = true', 'ui.fullscreen = false')
    & $tool -Name cur -CopyFrom $currentMain -InstanceRoot $instances -PrepareOnly 6>&1 | Out-Null
    $curText = Get-Content -Raw -LiteralPath (Join-Path $instances 'cur\user_data\settings.toml')
    Check ($curText -match '(?m)^crackdown\.online_name = "Test-cur"' -and $curText -notmatch 'MainPlayer|launcher_width|online_lobby_visible') 'a main file with current names leaked its own keys'
    Check ($curText -match '(?m)^crackdown\.show_fps = true' -and $curText -match '(?m)^ui\.fullscreen = false') 'a main file with current names lost its shared settings'
    Test-ReadByProduction (Join-Path $instances 'cur\user_data\settings.toml') 'Test-cur' 'the current-names instance'

    # A main file that uses tables: the instance's keys stay in the right table and the main player's own ones are not copied.
    $tableMain = Join-Path $work 'main_tables'
    Write-Main $tableMain @('resolution_scale = 2', '', '[crackdown]', 'online_name = "MainPlayer"', 'launcher_x = 10', 'show_fps = true',
        '', '[ui]', 'fullscreen = false')
    & $tool -Name tab -CopyFrom $tableMain -InstanceRoot $instances -PrepareOnly 6>&1 | Out-Null
    $tabFile = Join-Path $instances 'tab\user_data\settings.toml'
    $tab = @(Get-Content -LiteralPath $tabFile)
    $crackdownAt = $tab.IndexOf('[crackdown]')
    $uiAt = $tab.IndexOf('[ui]')
    Check ($crackdownAt -ge 0 -and $uiAt -gt $crackdownAt) 'the tables of the main file were not kept in order'
    $nameAt = $tab.IndexOf('online_name = "Test-tab"')
    Check ($nameAt -gt $crackdownAt -and $nameAt -lt $uiAt) 'the instance online name is not inside [crackdown]'
    Check (@($tab | Where-Object { $_ -match '^crackdown[._]' }).Count -eq 0) 'a flat crackdown key sits beside the [crackdown] table'
    Check (($tab -join "`n") -notmatch 'MainPlayer|launcher_x' -and $tab.IndexOf('show_fps = true') -gt $crackdownAt) 'a table main file leaked its own keys or lost a shared one'
    Test-ReadByProduction $tabFile 'Test-tab' 'the table instance' $false

    # Local Network: every start names the LAN ports, and neither -Lan nor a plain start changes Online play.
    $lanFile = Join-Path $instances 'lan\user_data\settings.toml'
    $plain = & $tool -Name lan -CopyFrom $main -InstanceRoot $instances -PrepareOnly 6>&1 | Out-String
    Check ($plain -match 'UDP 31001' -and $plain -match 'online service' -and $plain -match 'online play:\s+Off') 'a plain start hides the LAN ports or the Online play state'
    Set-Content -LiteralPath $lanFile -Value @((Get-Content -LiteralPath $lanFile) + 'crackdown.online_enabled = true') -Encoding utf8
    $before = Get-Content -Raw -LiteralPath $lanFile
    $lan = & $tool -Name lan -Lan -CopyFrom $main -InstanceRoot $instances -PrepareOnly 6>&1 | Out-String
    Check ((Get-Content -Raw -LiteralPath $lanFile) -eq $before) '-Lan changed the instance settings'
    Check ($lan -match 'UDP 31001' -and $lan -notmatch 'online service|7001-7004') '-Lan names the online service or no LAN ports'
    $again = & $tool -Name lan -CopyFrom $main -InstanceRoot $instances -PrepareOnly 6>&1 | Out-String
    Check ((Get-Content -Raw -LiteralPath $lanFile) -eq $before -and $again -match 'online play:\s+On') 'Online play did not survive a -Lan start'
    Test-ReadByProduction $lanFile 'Test-lan' 'the Local Network instance'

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
    Check ((Get-Content -Raw -LiteralPath $mainSettings) -eq $mainText) 'the main settings changed during the run'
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

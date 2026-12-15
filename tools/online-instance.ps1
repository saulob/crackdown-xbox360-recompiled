<#
.SYNOPSIS
  Starts one isolated test instance of Crackdown for online or Local Network (LAN) testing on a single PC: its own user
  folder (settings, online identity, friend code, saves, caches) and its own gameplay UDP port.
.DESCRIPTION
  Instance "a" uses build\online-instances\a\user_data, instance "b" build\online-instances\b\user_data, and so on.
  The first start copies the main user folder's settings.toml (-CopyFrom) without its window placement, online choices
  and Connection test result, and gives the instance its own online name (Test-a, Test-b, or -OnlineName) with Online
  play Off. Later starts keep the instance's own files. Nothing else is copied: the online identity, saves, profiles,
  achievements and DLC of the main user folder are never read or changed, so every instance makes its own friend code on
  first use and plays the base game unless its own DLC page installs a pack. The gameplay socket takes the first free of
  UDP 7001-7004, then any free port, so instances need no port arguments; they find each other through the deployed
  online service (wss://crackdown.saulobenigno.workers.dev), like any player; no local server is involved.
  A start is refused while the instance's folder is in use: a process started with its --user_data_root, or a held
  online_instance.lock. Nothing is closed for you. The game gets CRACKDOWN_ONLINE_INSTANCE, so this instance keeps its own
  identity and friends and waits for the folder instead of playing under a temporary identity.
  The summary names the executable, its build time, configuration and SHA-256, and the source revision. A start is
  refused when the executable is older than src\ or CMakeLists.txt, so a stale build cannot be tested by accident;
  pass -AllowStaleExecutable only when that is intentional.
  Local Network (LAN) games need no switch: every instance finds the others on UDP 31001 and talks on the first free of
  31002-31005, with Online play on or off and without an Internet connection. -Lan only leaves out the online summary
  lines; it changes no setting.
  -PrepareOnly sets the folders up and prints the summary without starting the game.
.EXAMPLE
  .\tools\online-instance.ps1 -Name a     # terminal 1
  .\tools\online-instance.ps1 -Name b     # terminal 2
.EXAMPLE
  .\tools\online-instance.ps1 -Name a -Lan   # terminal 1: Host/Join Local Network Game, host
  .\tools\online-instance.ps1 -Name b -Lan   # terminal 2: Host/Join Local Network Game, join
.EXAMPLE
  .\tools\online-instance.ps1 -Name a -Executable .\build\crackdown.exe -PrepareOnly
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][ValidatePattern('^[A-Za-z0-9-]{1,16}$')][string]$Name,
    [string]$OnlineName = '',
    [string]$CopyFrom = '',
    [string]$Executable = '',
    [string]$GameData = '',
    [string]$InstanceRoot = '',
    [switch]$PrepareOnly,
    [switch]$AllowStaleExecutable,
    [switch]$Lan
)
$ErrorActionPreference = 'Stop'

$separator = [IO.Path]::DirectorySeparatorChar
function Get-Canonical([string]$path) { [IO.Path]::GetFullPath($path).TrimEnd('\', '/') }
function Test-Inside([string]$path, [string]$root) {
    $path -ieq $root -or $path.StartsWith($root + $separator, [StringComparison]::OrdinalIgnoreCase)
}
function Get-SourceRevision {
    try {
        $hash = (& git -C $Root rev-parse --short=12 HEAD 2>$null)
        if (-not $hash) { return 'unknown' }
        $dirty = @(& git -C $Root status --porcelain --untracked-files=no 2>$null).Count -gt 0
        if ($dirty) { return "$hash-dirty" }
        return $hash
    } catch {
        return 'unknown'
    }
}
function Get-ExecutableFacts([string]$path) {
    $item = Get-Item -LiteralPath $path -ErrorAction Stop
    $hash = (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLowerInvariant()
    [pscustomobject]@{
        Path = $item.FullName
        Size = $item.Length
        Written = $item.LastWriteTime
        Sha256 = $hash
        Config = (Get-BuildConfig $item.DirectoryName)
    }
}
function Get-BuildConfig([string]$folder) {
    $cache = Join-Path $folder 'CMakeCache.txt'
    if (-not (Test-Path -LiteralPath $cache -PathType Leaf)) { return '' }
    foreach ($line in [IO.File]::ReadAllLines($cache)) {
        if ($line -match '^CMAKE_BUILD_TYPE:STRING=(.*)$') { return $Matches[1] }
    }
    return ''
}
function Test-ExecutableCurrent($facts) {
    $newest = Get-ChildItem -LiteralPath (Join-Path $Root 'src') -Recurse -File -Include '*.cpp', '*.h' |
        Sort-Object LastWriteTime -Descending | Select-Object -First 1
    $cmake = Get-Item -LiteralPath (Join-Path $Root 'CMakeLists.txt')
    $sourceTime = @($newest.LastWriteTime, $cmake.LastWriteTime) | Sort-Object -Descending | Select-Object -First 1
    if ($facts.Written -lt $sourceTime) {
        throw ("The selected executable is older than the sources it must contain: $($facts.Path) " +
            "(built $($facts.Written.ToString('yyyy-MM-dd HH:mm:ss')), source $($sourceTime.ToString('yyyy-MM-dd HH:mm:ss'))). " +
            'Rebuild it or pass -AllowStaleExecutable only when you know this is intentional.')
    }
}

$Root = Get-Canonical (Split-Path $PSScriptRoot -Parent)
$BuildDir = Join-Path $Root 'build'
if (-not $Executable) { $Executable = Join-Path $BuildDir 'crackdown.exe' }
$Executable = Get-Canonical $Executable
if (-not $GameData) { $GameData = Join-Path $Root 'game\assets' }
if (-not $CopyFrom) { $CopyFrom = Join-Path $BuildDir 'user_data' }
$DefaultInstanceRoot = Join-Path $BuildDir 'online-instances'
if (-not $InstanceRoot) { $InstanceRoot = $DefaultInstanceRoot }
elseif (-not [IO.Path]::IsPathRooted($InstanceRoot)) { $InstanceRoot = Join-Path $DefaultInstanceRoot $InstanceRoot }
$InstanceRoot = Get-Canonical $InstanceRoot
$CopyFrom = Get-Canonical $CopyFrom

# Instances live outside the repository or under build\online-instances, never in the main user folder.
if ((Test-Inside $InstanceRoot $Root) -and -not (Test-Inside $InstanceRoot (Get-Canonical $DefaultInstanceRoot))) {
    throw "InstanceRoot must be outside the repository or under build\online-instances: $InstanceRoot"
}
if ((Test-Inside $InstanceRoot $CopyFrom) -or (Test-Inside $CopyFrom $InstanceRoot)) {
    throw "InstanceRoot and the main user folder must not contain each other: $InstanceRoot, $CopyFrom"
}

$label = $Name.ToLowerInvariant()
if (-not $OnlineName) { $OnlineName = "Test-$label" }
$OnlineName = ($OnlineName -replace '[^A-Za-z0-9_-]', '')
if ($OnlineName.Length -gt 16) { $OnlineName = $OnlineName.Substring(0, 16) }
if (-not $OnlineName) { $OnlineName = 'Player' }

$instance = Join-Path $InstanceRoot $label
$user = Join-Path $instance 'user_data'
$settingsFile = Join-Path $user 'settings.toml'

# The window placement, the online choices and the logging choice are the instance's own; the rest is copied once.
$OwnSettings = '^crackdown\.(launcher_(x|y|width|height|maximized|fullscreen)|online_(enabled|name|lobby_visible|ping_display|connection_test)|detailed_logging)$'
$NameSetting = 'crackdown.online_name'

# The current name of the setting a line stores (flat crackdown.x, the v0.10 crackdown_x, or x inside [crackdown]),
# or an empty string for any other line.
function Get-SettingEntries([string[]]$Lines) {
    $table = ''
    foreach ($line in $Lines) {
        $name = ''
        if ($line -match '^\s*\[\[?\s*([^\]\s]+)\s*\]') {
            $table = $Matches[1]
        } elseif ($line -match '^\s*([A-Za-z0-9_.-]+)\s*=') {
            $name = if ($table -eq '') { $Matches[1] } elseif ($table -eq 'crackdown') { 'crackdown.' + $Matches[1] } else { '' }
            $name = $name -replace '^crackdown_', 'crackdown.'
        }
        [pscustomobject]@{ Line = $line; Name = $name }
    }
}

# Replaces the setting. A file with a [crackdown] table keeps it there, because a flat crackdown.x key beside the table is
# not valid TOML; otherwise it is a flat key above the first table, because below one it would belong to that table.
function Set-Setting([string[]]$Lines, [string]$Name, [string]$Value) {
    $kept = [Collections.Generic.List[string]]::new()
    foreach ($entry in (Get-SettingEntries $Lines)) { if ($entry.Name -ne $Name) { $kept.Add($entry.Line) } }
    $header = $kept.FindIndex([Predicate[string]]{ param($l) $l -match '^\s*\[crackdown\]\s*(#.*)?$' })
    if ($header -ge 0) {
        $kept.Insert($header + 1, ($Name -replace '^crackdown\.', '') + " = $Value")
        return $kept.ToArray()
    }
    $at = $kept.FindIndex([Predicate[string]]{ param($l) $l -match '^\s*\[' })
    if ($at -lt 0) { $at = $kept.Count }
    while ($at -gt 0 -and $kept[$at - 1].Trim() -eq '') { $at-- }
    $kept.Insert($at, "$Name = $Value")
    return $kept.ToArray()
}

$fresh = -not (Test-Path -LiteralPath $user)
if ($fresh) {
    New-Item -ItemType Directory -Force $user | Out-Null
    $lines = @('# Crackdown: online test instance settings.')
    $source = Join-Path $CopyFrom 'settings.toml'
    if (Test-Path -LiteralPath $source -PathType Leaf) {
        $lines = @(Get-SettingEntries (Get-Content -LiteralPath $source) | Where-Object { $_.Name -notmatch $OwnSettings } |
            ForEach-Object { $_.Line })
    }
    $lines = Set-Setting $lines $NameSetting ('"' + $OnlineName + '"')
    $lines = Set-Setting $lines 'crackdown.detailed_logging' 'true'
    Set-Content -LiteralPath $settingsFile -Value $lines -Encoding utf8
} elseif (-not (@(Get-SettingEntries (Get-Content -LiteralPath $settingsFile)) | Where-Object { $_.Name -eq $NameSetting })) {
    Set-Content -LiteralPath $settingsFile -Value (Set-Setting (Get-Content -LiteralPath $settingsFile) $NameSetting ('"' + $OnlineName + '"')) -Encoding utf8
}

# The game holds online_instance.lock for the life of the process; a second process on the folder would not share the
# instance's identity.
function Test-LockHeld([string]$lockFile) {
    if (-not (Test-Path -LiteralPath $lockFile -PathType Leaf)) { return $false }
    try {
        [IO.File]::Open($lockFile, 'Open', 'ReadWrite', 'None').Dispose()
        return $false
    } catch [IO.IOException] {
        return $true
    }
}
function Get-FolderProcessIds([string]$folder, [string]$executable) {
    $exact = '--user_data_root="?' + [regex]::Escape($folder) + '\\?("|\s|$)'
    @(Get-CimInstance Win32_Process -Filter ("Name = '" + (Split-Path -Leaf $executable) + "'") -ErrorAction SilentlyContinue |
        Where-Object { $_.CommandLine -and $_.CommandLine -match $exact } | ForEach-Object { [int]$_.ProcessId })
}

Write-Host "Online test instance $($label.ToUpperInvariant())$(if ($fresh) { ' (new)' })"
Write-Host "  user folder:    $user"
Write-Host "  settings:       $settingsFile"
Write-Host "  identity:       $(Join-Path $user 'online_identity.ini') (made on first use; this instance has its own friend code)"
$storedName = @(Get-SettingEntries (Get-Content -LiteralPath $settingsFile) | Where-Object { $_.Name -eq $NameSetting })[0]
Write-Host "  online name:    $($storedName.Line -replace '^[^=]*=\s*"?([^"]*)"?.*$', '$1')"
$onlineSetting = @(Get-SettingEntries (Get-Content -LiteralPath $settingsFile) | Where-Object { $_.Name -eq 'crackdown.online_enabled' })
$onlineOn = $onlineSetting.Count -gt 0 -and $onlineSetting[-1].Line -match '=\s*true\b'
if (-not $Lan) {
    Write-Host "  online play:    $(if ($onlineOn) { 'On' } else { 'Off (turn it on in the launcher''s Online page for online games)' })"
    Write-Host "  gameplay port:  first free of UDP 7001-7004, then any free port"
    Write-Host "  online service: wss://crackdown.saulobenigno.workers.dev"
}
Write-Host '  local network:  search on UDP 31001, game traffic on the first free of 31002-31005 (no Internet needed)'
Write-Host "  code revision:  $(Get-SourceRevision)"
$facts = $null
if (Test-Path -LiteralPath $Executable -PathType Leaf) {
    $facts = Get-ExecutableFacts $Executable
    Write-Host "  executable:     $($facts.Path)"
    Write-Host "  built:          $($facts.Written.ToString('yyyy-MM-dd HH:mm:ss')) | $($facts.Config) | $([math]::Round($facts.Size / 1MB, 1)) MiB"
    Write-Host "  sha256:         $($facts.Sha256)"
} else {
    Write-Host "  executable:     $Executable (missing)"
}
Write-Host "  command:        & `"$Executable`" --game_data_root=`"$GameData`" --user_data_root=`"$user`""

if ($PrepareOnly) { return }

$holders = @(Get-FolderProcessIds $user $Executable)
if ($holders.Count -gt 0 -or (Test-LockHeld (Join-Path $user 'online_instance.lock'))) {
    $who = if ($holders.Count -gt 0) { " by process $($holders -join ', ')" } else { '' }
    throw "Instance $($label.ToUpperInvariant()) is already in use${who}: $user. Close it first; nothing was started or stopped."
}
if (-not $facts) { throw "Not built yet: $Executable" }
if (-not $AllowStaleExecutable) { Test-ExecutableCurrent $facts }
if ($facts.Config -and $facts.Config -ne 'RelWithDebInfo') {
    Write-Warning "The selected build is $($facts.Config); the tested co-op configuration is RelWithDebInfo."
}
# A leftover developer override must not move a test instance off the production service.
Remove-Item Env:CRACKDOWN_LOBBY -ErrorAction SilentlyContinue
$env:CRACKDOWN_ONLINE_INSTANCE = $label
$gameArgs = @("--game_data_root=`"$GameData`"", "--user_data_root=`"$user`"")
Start-Process -FilePath $Executable -ArgumentList $gameArgs -WorkingDirectory (Split-Path -Parent $Executable)

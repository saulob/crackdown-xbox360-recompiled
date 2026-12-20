# Result cache of tools\test.ps1 (-Incremental, -Fresh): the passing result of a group, kept under build\test-cache with the
# fingerprint it was made from. A result is used again only when every input has the same content now; whatever cannot be
# proven equal is run again. The design (digest-line entries, atomic writes, named mutexes, cache-only deletes) follows the
# Sons of Sparta test cache. Works in Windows PowerShell 5.1 and PowerShell 7.
#
# Modes (-Incremental / -Fresh / CRACKDOWN_TEST_CACHE_MODE=off):
#   off          nothing is read or written
#   incremental  an eligible group with a passing record of the same fingerprint is reported CACHED PASS and not run
#   fresh        every group runs; the passing results are still recorded
# A normal run (no switch) is 'fresh' without the name: it runs everything and records what passed.

$script:ResultCacheSchema = 1
# Raise it when the way a group decides pass or fail changes: every record is then stale.
$script:ResultCacheEpoch = 1
$script:ResultCacheMode = 'fresh'
$script:ResultCacheSession = ''
$script:ResultCacheRootOverride = ''
$script:CacheFileMemo = @{}
$script:CacheTreeMemo = $null
$script:CacheDecisions = @{}
$script:CacheCmakeTexts = $null
$script:CacheTextEncoding = New-Object System.Text.UTF8Encoding($false)

function ConvertTo-CacheHex([byte[]]$Bytes) {
    $text = New-Object System.Text.StringBuilder ($Bytes.Length * 2)
    foreach ($byte in $Bytes) { [void]$text.Append($byte.ToString('x2')) }
    return $text.ToString()
}

function Get-CacheTextDigest([string]$Text) {
    $sha = [System.Security.Cryptography.SHA256]::Create()
    try { return ConvertTo-CacheHex ($sha.ComputeHash($script:CacheTextEncoding.GetBytes($Text))) } finally { $sha.Dispose() }
}

function Get-CachePartsDigest([object[]]$Parts) { return Get-CacheTextDigest ((@($Parts) | ForEach-Object { "$_" }) -join "`0") }

# SHA-256 of a file's content, remembered for an unchanged size and write time. 'missing' or 'unreadable' when it cannot be read.
function Get-CacheFileDigest([string]$Path) {
    $item = New-Object System.IO.FileInfo $Path
    if (-not $item.Exists) { return 'missing' }
    $memo = '{0}|{1}|{2}' -f $item.FullName, $item.Length, $item.LastWriteTimeUtc.Ticks
    if ($script:CacheFileMemo.ContainsKey($memo)) { return $script:CacheFileMemo[$memo] }
    $sha = [System.Security.Cryptography.SHA256]::Create()
    $stream = $null
    try {
        $stream = [System.IO.File]::Open($item.FullName, [System.IO.FileMode]::Open, [System.IO.FileAccess]::Read, [System.IO.FileShare]::ReadWrite)
        $digest = ConvertTo-CacheHex ($sha.ComputeHash($stream))
    } catch { return 'unreadable' } finally { if ($stream) { $stream.Dispose() }; $sha.Dispose() }
    $script:CacheFileMemo[$memo] = $digest
    return $digest
}

function Reset-FingerprintMemo {
    $script:CacheFileMemo = @{}
    $script:CacheTreeMemo = $null
}

function Get-ResultCacheRoot {
    $root = if ($script:ResultCacheRootOverride) { $script:ResultCacheRootOverride } elseif ($env:CRACKDOWN_TEST_CACHE) { $env:CRACKDOWN_TEST_CACHE } else { Join-Path $script:RepoRoot 'build\test-cache' }
    return [System.IO.Path]::GetFullPath($root).TrimEnd('\', '/')
}

# -Incremental and -Fresh are exclusive; CRACKDOWN_TEST_CACHE_MODE=off turns the cache off for a run.
function Initialize-ResultCache([bool]$Incremental, [bool]$Fresh) {
    if ($Incremental -and $Fresh) { throw '-Incremental and -Fresh exclude each other.' }
    $script:CacheFileMemo = @{}
    $script:CacheTreeMemo = $null
    $script:CacheDecisions = @{}
    $script:CacheCmakeTexts = $null
    $script:ResultCacheSession = [guid]::NewGuid().ToString('N').Substring(0, 12)
    $mode = if ($Incremental) { 'incremental' } else { 'fresh' }
    if ("$env:CRACKDOWN_TEST_CACHE_MODE".Trim().ToLowerInvariant() -eq 'off') { $mode = 'off' }
    $script:ResultCacheMode = $mode
    return $mode
}

# A path the cache may delete: inside its root, never the root itself, with no reparse point on the way down.
function Test-CachePath([string]$Path) {
    if ([string]::IsNullOrWhiteSpace($Path)) { return $false }
    try { $full = [System.IO.Path]::GetFullPath($Path) } catch { return $false }
    $root = Get-ResultCacheRoot
    if ($full.Length -le $root.Length + 1 -or -not $full.StartsWith($root + [System.IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)) { return $false }
    $cursor = $full
    while ($cursor.Length -gt $root.Length) {
        if (Test-Path -LiteralPath $cursor) {
            if ((Get-Item -LiteralPath $cursor -Force).Attributes -band [System.IO.FileAttributes]::ReparsePoint) { return $false }
        }
        $cursor = Split-Path -Parent $cursor
        if (-not $cursor) { return $false }
    }
    return $true
}

function Remove-CacheFile([string]$Path) {
    if (-not (Test-CachePath $Path)) { return }
    try { Remove-Item -LiteralPath $Path -Force -ErrorAction Stop } catch { $null = $_ }
}

# One holder at a time of a named piece of the cache across processes, with a time limit: $null when it could not be had.
function Enter-CacheLock([string]$Name, [int]$Seconds = 30) {
    $mutex = New-Object System.Threading.Mutex($false, ('Local\crackdown-test-cache-' + (Get-CacheTextDigest $Name).Substring(0, 24)))
    $held = $false
    try { $held = $mutex.WaitOne($Seconds * 1000) } catch [System.Threading.AbandonedMutexException] { $held = $true }
    if ($held) { return $mutex }
    $mutex.Dispose()
    return $null
}

function Exit-CacheLock($Mutex) {
    if (-not $Mutex) { return }
    try { $Mutex.ReleaseMutex() } catch { $null = $_ }
    $Mutex.Dispose()
}

# The new content is written beside the target and moved over it: a reader sees the old file or the whole new one.
function Write-CacheFileAtomic([string]$Path, [string]$Text) {
    $folder = Split-Path -Parent $Path
    if (-not (Test-Path -LiteralPath $folder)) { New-Item -ItemType Directory -Force -Path $folder | Out-Null }
    $partial = '{0}.{1}.{2}.tmp' -f $Path, $PID, [guid]::NewGuid().ToString('N').Substring(0, 8)
    $lock = Enter-CacheLock "file|$Path"
    if (-not $lock) { return $false }
    try {
        [System.IO.File]::WriteAllText($partial, $Text, $script:CacheTextEncoding)
        for ($attempt = 0; $attempt -lt 5; $attempt++) {
            try {
                if (Test-Path -LiteralPath $Path) { [System.IO.File]::Replace($partial, $Path, [NullString]::Value) } else { [System.IO.File]::Move($partial, $Path) }
                return $true
            } catch { Start-Sleep -Milliseconds (20 * ($attempt + 1)) }
        }
        return $false
    } finally {
        Exit-CacheLock $lock
        if (Test-Path -LiteralPath $partial) { Remove-Item -LiteralPath $partial -Force -ErrorAction SilentlyContinue }
    }
}

function Get-CacheEntryPath([string]$Kind, [string]$Key) {
    $safe = ($Key -replace '[^A-Za-z0-9._-]', '_')
    return Join-Path (Join-Path (Join-Path (Get-ResultCacheRoot) $Kind) $safe.Substring(0, [Math]::Min(2, $safe.Length))) "$safe.json"
}

# One entry: the digest of its own text on the first line, the record on the second. A truncated or edited file fails the check.
function Write-CacheEntry([string]$Kind, [string]$Key, $Body) {
    if ($script:ResultCacheMode -eq 'off') { return $false }
    try {
        $record = [ordered]@{ schema = $script:ResultCacheSchema; kind = $Kind; key = $Key; epoch = $script:ResultCacheEpoch
                              created = [DateTimeOffset]::UtcNow.ToUnixTimeSeconds(); session = $script:ResultCacheSession; body = $Body }
        $json = ConvertTo-Json -InputObject $record -Depth 10 -Compress
        return Write-CacheFileAtomic (Get-CacheEntryPath $Kind $Key) ((Get-CacheTextDigest $json) + "`n" + $json)
    } catch { return $false }
}

function Read-CacheEntry([string]$Kind, [string]$Key) {
    if ($script:ResultCacheMode -eq 'off') { return $null }
    $path = Get-CacheEntryPath $Kind $Key
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { return $null }
    try {
        $text = [System.IO.File]::ReadAllText($path)
        $split = $text.IndexOf("`n")
        if ($split -ne 64) { throw 'no digest line' }
        $json = $text.Substring($split + 1)
        if ((Get-CacheTextDigest $json) -ne $text.Substring(0, $split)) { throw 'digest mismatch' }
        $record = $json | ConvertFrom-Json
        if ($record.schema -ne $script:ResultCacheSchema -or $record.kind -ne $Kind -or $record.key -ne $Key -or $record.epoch -ne $script:ResultCacheEpoch) { throw 'another schema, key or epoch' }
        return $record
    } catch {
        Remove-CacheFile $path
        return $null
    }
}

function Invoke-CacheGit([string]$Root, [string[]]$Arguments) {
    $info = New-Object System.Diagnostics.ProcessStartInfo('git')
    $info.Arguments = ConvertTo-ArgumentString (@('-C', $Root, '-c', 'core.quotepath=off', '-c', 'core.fileMode=false') + $Arguments)
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true
    $info.RedirectStandardOutput = $true
    $info.RedirectStandardError = $true
    $info.StandardOutputEncoding = [System.Text.Encoding]::UTF8
    $process = [System.Diagnostics.Process]::Start($info)
    $errorText = $process.StandardError.ReadToEndAsync()
    $text = $process.StandardOutput.ReadToEnd()
    $process.WaitForExit()
    $code = $process.ExitCode
    $process.Dispose()
    if ($code -ne 0) { throw "git $($Arguments -join ' ') failed: $($errorText.Result.Trim())" }
    return $text
}

# Files that only drive or report a run and that no group's verdict reads, except the groups that test them (those take
# every one of these files through the 'runner' part of their key).
$script:CacheRunnerFiles = @('tools/test.ps1', 'tools/_progress.ps1', 'tools/_test_history.ps1', 'tools/_test_scheduler.ps1', 'tools/_test_cache.ps1',
    'tools/_validation.ps1', 'tools/_validation.sh')

function Get-CacheTreeManifest([string]$Root, [switch]$Refresh) {
    $full = [System.IO.Path]::GetFullPath($Root).TrimEnd('\', '/')
    if (-not $Refresh -and $script:CacheTreeMemo -and $script:CacheTreeMemo.Root -eq $full) { return $script:CacheTreeMemo }
    $entries = @{}
    $problem = ''
    try {
        $separator = [char]0
        foreach ($record in ((Invoke-CacheGit $full @('ls-files', '-s', '-z')).Split($separator))) {
            if (-not $record) { continue }
            $tab = $record.IndexOf("`t")
            $entries[$record.Substring($tab + 1)] = 'g:' + $record.Substring(0, $tab).Split(' ')[1]
        }
        foreach ($path in ((Invoke-CacheGit $full @('ls-files', '-d', '-z')).Split($separator))) { if ($path) { [void]$entries.Remove($path) } }
        foreach ($listing in @('-m'), @('-o', '--exclude-standard')) {
            foreach ($path in ((Invoke-CacheGit $full (@('ls-files') + $listing + @('-z'))).Split($separator))) {
                if (-not $path) { continue }
                $file = Join-Path $full $path
                if (Test-Path -LiteralPath $file -PathType Leaf) { $entries[$path] = 's:' + (Get-CacheFileDigest $file) } else { [void]$entries.Remove($path) }
            }
        }
    } catch { $problem = $_.Exception.Message }
    $base = New-Object System.Collections.Generic.List[string]
    $runner = New-Object System.Collections.Generic.List[string]
    # Ordinal order: the culture order of Windows PowerShell 5.1 and PowerShell 7 differs, and the digest must not.
    $ordered = [string[]]@($entries.Keys)
    [Array]::Sort($ordered, [StringComparer]::Ordinal)
    foreach ($path in $ordered) {
        $line = "$path`t$($entries[$path])"
        if ($script:CacheRunnerFiles -contains $path) { $runner.Add($line) } else { $base.Add($line) }
    }
    $manifest = [pscustomobject]@{ Root = $full; Problem = $problem; Count = $entries.Count
                                   Digest = $(if ($problem) { '' } else { Get-CacheTextDigest ($base -join "`n") })
                                   RunnerDigest = $(if ($problem) { '' } else { Get-CacheTextDigest ($runner -join "`n") }) }
    $script:CacheTreeMemo = $manifest
    return $manifest
}

# The switches of the environment a group's behavior may follow, apart from what only steers the runner.
function Get-CacheSettingsDigest {
    $skip = '^CRACKDOWN_(TEST_.*|PROGRESS|VALIDATION_.*|RUN_.*|WSL_.*)$'
    $pairs = [string[]]@(Get-ChildItem Env: | Where-Object { $_.Name -like 'CRACKDOWN_*' -and $_.Name -notmatch $skip } | ForEach-Object { "$($_.Name)=$($_.Value)" })
    [Array]::Sort($pairs, [StringComparer]::Ordinal)
    return Get-CacheTextDigest ($pairs -join "`n")
}

# What a program of a group may do that a fingerprint of files cannot see: reach the network, other processes, windows, the clock,
# threads, the environment or files that git does not track. A group whose source mentions any of it runs every time.
$script:CacheDenyPattern = '(?i)\b(socket|WSAStartup|CreateProcess[AW]?|_?popen|std::system|CreateThread|std::thread|std::async|std::jthread|sleep_for|Sleep|GetTickCount\d*|steady_clock|high_resolution_clock|system_clock|getenv|_dupenv_s|GetEnvironmentVariable[AW]?|SHGetKnownFolderPath|GetModuleFileName[AW]?)\b|SDL_|user_data|APPDATA|USERPROFILE|ProgramData|generated[/\\]|[''"/\\](out|build)[/\\]|"(out|build|generated|game)"\s*/|\.iso\b|Default\.xex|rexglue[/\\]'

function Get-CacheTestSource([string]$Exe) {
    $texts = New-Object System.Collections.Generic.List[string]
    $source = Join-Path $script:RepoRoot "tests\$Exe.cpp"
    if (-not (Test-Path -LiteralPath $source -PathType Leaf)) { return $null }
    $texts.Add([IO.File]::ReadAllText($source))
    $defined = $false
    if ($null -eq $script:CacheCmakeTexts) {
        $script:CacheCmakeTexts = @(Get-ChildItem -LiteralPath (Join-Path $script:RepoRoot 'tests\cmake') -Filter '*.cmake' -File | ForEach-Object { [IO.File]::ReadAllText($_.FullName) })
    }
    foreach ($text in $script:CacheCmakeTexts) {
        if ($text -match ('crackdown_add_test\(\s*' + [regex]::Escape($Exe) + '[\s\)]')) { $texts.Add($text); $defined = $true }
    }
    if (-not $defined) { return $null }
    return ($texts -join "`n")
}

# Whether a group's result may ever be reused, and why not. Only a native test program of one process with no input but the
# tracked tree and its own build is eligible; every other kind of group is run each time until its inputs are proven.
function Get-GroupCachePolicy($Test, $Schedule) {
    $name = Get-TestName $Test
    if ($Test.Manual -or $Test.SkipReason -or $Test.BlockedReason) { return [pscustomobject]@{ Eligible = $false; Why = 'not run' } }
    if ($Test.Kind -ne 'pure' -or -not $Test.Exe) { return [pscustomobject]@{ Eligible = $false; Why = "$($Test.Kind) group: inputs not proven" } }
    if ($Test.Script -or $Test.Block -or $Test.Command) { return [pscustomobject]@{ Eligible = $false; Why = 'runs a script or a command: inputs not proven' } }
    if ($Schedule.Alone -or @($Schedule.Resources).Count) { return [pscustomobject]@{ Eligible = $false; Why = 'shares a port, a folder or a process with other groups' } }
    $source = Get-CacheTestSource $Test.Exe
    if ($null -eq $source) { return [pscustomobject]@{ Eligible = $false; Why = 'its source could not be found' } }
    $hit = [regex]::Match($source, $script:CacheDenyPattern)
    if ($hit.Success) { return [pscustomobject]@{ Eligible = $false; Why = "its source uses '$($hit.Value.Trim())'" } }
    return [pscustomobject]@{ Eligible = $true; Why = '' }
}

# Windows PowerShell 5.1 reports a compatibility version from OSVersion, PowerShell 7 the real one; the registry gives both the same build.
function Get-CacheOsBuild {
    try {
        $version = Get-ItemProperty -LiteralPath 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion' -ErrorAction Stop
        return "$($version.CurrentBuild).$($version.UBR)"
    } catch { return 'unknown' }
}

function Get-CacheRunnerDigest {
    $parts = @($script:ResultCacheEpoch)
    foreach ($file in '_test_runner.ps1', '_test_cache.ps1') { $parts += Get-CacheFileDigest (Join-Path $PSScriptRoot $file) }
    return Get-CachePartsDigest $parts
}

# The inputs of one eligible group as named digests, and the key they make. Key is $null with a Why when an input cannot be told.
function Get-GroupFingerprint($Test) {
    $manifest = Get-CacheTreeManifest $script:RepoRoot
    if ($manifest.Problem) { return [pscustomobject]@{ Key = $null; Parts = $null; Why = "the working tree could not be read: $($manifest.Problem)" } }
    $exe = Join-Path $script:PureBuildDir "$($Test.Exe).exe"
    $exeDigest = Get-CacheFileDigest $exe
    if ($exeDigest -in 'missing', 'unreadable') { return [pscustomobject]@{ Key = $null; Parts = $null; Why = "the test program is $exeDigest" } }
    $parts = [ordered]@{}
    $parts['runner'] = Get-CacheRunnerDigest
    $parts['group'] = Get-CachePartsDigest @($Test.Platform, (Get-TestName $Test), ($Test.Arguments -join ' '))
    $parts['program'] = $exeDigest
    $parts['tree'] = $manifest.Digest
    $parts['settings'] = Get-CacheSettingsDigest
    $parts['host'] = Get-CachePartsDigest @((Get-CacheOsBuild), [Environment]::Is64BitOperatingSystem, $env:PROCESSOR_IDENTIFIER, $env:PROCESSOR_REVISION, [Environment]::ProcessorCount)
    return [pscustomobject]@{ Key = (Get-CachePartsDigest @($parts.Values)); Parts = $parts; Why = '' }
}

# The part that changed since the last passing record, for the line that explains why a group ran.
function Get-FingerprintChange($Record, $Parts) {
    if (-not $Record -or -not $Record.parts) { return 'no earlier passing result' }
    $changed = @($Parts.Keys | Where-Object { -not $Record.parts.PSObject.Properties[$_] -or $Record.parts.$_ -ne $Parts[$_] })
    if ($changed.Count) { return 'changed: ' + ($changed -join ', ') }
    return 'nothing changed'
}

function Read-GroupRecords([string]$Name) {
    $entry = Read-CacheEntry 'groups' (Get-CacheTextDigest "group|$Name")
    if (-not $entry -or -not $entry.body) { return @() }
    return @($entry.body.records)
}

# A handful of records per group, newest first, so that alternating between two checkouts does not erase either.
function Save-GroupRecord([string]$Name, $Record) {
    $lock = Enter-CacheLock "group|$Name"
    if (-not $lock) { return $false }
    try {
        $keep = @(Read-GroupRecords $Name | Where-Object { $_.key -ne $Record.key } | Select-Object -First 3)
        return Write-CacheEntry 'groups' (Get-CacheTextDigest "group|$Name") ([ordered]@{ group = $Name; records = @(@($Record) + $keep) })
    } finally { Exit-CacheLock $lock }
}

# Decides one group before it runs: Cached with the Record to reuse, or the Reason it runs. The decision is kept for Save-GroupResult.
function Resolve-GroupCache($Test, $Schedule) {
    $name = Get-TestName $Test
    if ($script:CacheDecisions.ContainsKey($name)) { return $script:CacheDecisions[$name] }
    $decision = [pscustomobject]@{ Name = $name; Cached = $false; Record = $null; Reason = ''; Key = $null; Parts = $null; Eligible = $false }
    $script:CacheDecisions[$name] = $decision
    if ($script:ResultCacheMode -eq 'off') { $decision.Reason = 'the result cache is off'; return $decision }
    $policy = Get-GroupCachePolicy $Test $Schedule
    if (-not $policy.Eligible) { $decision.Reason = $policy.Why; return $decision }
    $decision.Eligible = $true
    $print = Get-GroupFingerprint $Test
    if (-not $print.Key) { $decision.Eligible = $false; $decision.Reason = $print.Why; return $decision }
    $decision.Key = $print.Key
    $decision.Parts = $print.Parts
    $records = @(Read-GroupRecords $name)
    $same = @($records | Where-Object { $_.key -eq $print.Key } | Select-Object -First 1)
    $last = if ($records.Count) { $records[0] } else { $null }
    if ($script:ResultCacheMode -ne 'incremental') { $decision.Reason = 'incremental mode is not selected'; return $decision }
    if (-not $same.Count) { $decision.Reason = Get-FingerprintChange $last $print.Parts; return $decision }
    $decision.Cached = $true
    $decision.Record = $same[0]
    return $decision
}

# Why a group runs although -Incremental was asked for.
function Write-CacheReason($Decision) {
    if ($script:ResultCacheMode -ne 'incremental' -or -not $Decision -or -not $Decision.Reason) { return }
    Write-Host "    runs, not reused: $($Decision.Reason)" -ForegroundColor DarkGray
}

# Records a group that passed in full, with the fingerprint it started from.
function Save-GroupResult($Test, [double]$Seconds, $Checks) {
    $name = Get-TestName $Test
    if ($script:ResultCacheMode -eq 'off' -or -not $script:CacheDecisions.ContainsKey($name)) { return $false }
    $decision = $script:CacheDecisions[$name]
    if (-not $decision.Eligible -or -not $decision.Key -or $decision.Cached) { return $false }
    $stamp = [DateTime]::UtcNow.ToString('yyyy-MM-dd HH:mm', [Globalization.CultureInfo]::InvariantCulture) + ' UTC'
    $record = [ordered]@{ key = $decision.Key; parts = $decision.Parts; created = [DateTimeOffset]::UtcNow.ToUnixTimeSeconds(); createdText = $stamp
                          session = $script:ResultCacheSession; seconds = [Math]::Round($Seconds, 1); checks = $Checks }
    return Save-GroupRecord $name ([pscustomobject]$record)
}

# A run that saw the tree change while it ran recorded results of unknown inputs: the records of this session are dropped.
function Confirm-ResultCacheSession {
    if ($script:ResultCacheMode -eq 'off' -or $null -eq $script:CacheTreeMemo) { return $true }
    $before = $script:CacheTreeMemo.Digest
    $now = Get-CacheTreeManifest $script:RepoRoot -Refresh
    if ($now.Digest -eq $before) { return $true }
    foreach ($decision in @($script:CacheDecisions.Values)) {
        $lock = Enter-CacheLock "group|$($decision.Name)"
        if (-not $lock) { continue }
        try {
            $records = @(Read-GroupRecords $decision.Name)
            $kept = @($records | Where-Object { $_.session -ne $script:ResultCacheSession })
            if ($kept.Count -ne $records.Count) {
                if ($kept.Count) { $null = Write-CacheEntry 'groups' (Get-CacheTextDigest "group|$($decision.Name)") ([ordered]@{ group = $decision.Name; records = $kept }) }
                else { Remove-CacheFile (Get-CacheEntryPath 'groups' (Get-CacheTextDigest "group|$($decision.Name)")) }
            }
        } finally { Exit-CacheLock $lock }
    }
    return $false
}

# Leftovers of an interrupted write: older than an hour, inside the cache only.
function Remove-StaleCacheTemps {
    $root = Get-ResultCacheRoot
    if (-not (Test-Path -LiteralPath $root -PathType Container)) { return }
    foreach ($file in @(Get-ChildItem -LiteralPath $root -Recurse -File -Filter '*.tmp' -Force -ErrorAction SilentlyContinue)) {
        if ($file.LastWriteTimeUtc -lt [DateTime]::UtcNow.AddHours(-1)) { Remove-CacheFile $file.FullName }
    }
}

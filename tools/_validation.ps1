# One compact run of tools\test.ps1: a numbered folder under out\logs\validation, the script and every test group writing their
# own log as they run, one progress area, and summary.txt and summary.json (copied to latest\). Ported from the validation
# framework of Dragon's Crown Pro PC. Works in Windows PowerShell 5.1 and PowerShell 7.

if (-not (Get-Command ConvertTo-ArgumentString -ErrorAction SilentlyContinue)) { . (Join-Path $PSScriptRoot '_test_runner.ps1') }
if (-not (Get-Command Format-Elapsed -ErrorAction SilentlyContinue)) { . (Join-Path $PSScriptRoot '_progress.ps1') }
if (-not (Get-Command Get-DiagnosticKind -ErrorAction SilentlyContinue)) { . (Join-Path $PSScriptRoot '_diagnostics.ps1') }

$script:Validation = $null
$script:ValidationBad = 'failed', 'crashed', 'timeout', 'interrupted'
$script:ValidationRepo = Split-Path $PSScriptRoot -Parent
$script:ValidationAreaLines = 4

function Test-ValidationTerminal {
    switch ($env:CRACKDOWN_PROGRESS) { '1' { return $true } '0' { return $false } }
    if ($env:TERM -eq 'dumb') { return $false }
    try { return -not [Console]::IsOutputRedirected -and [bool]$Host.UI.SupportsVirtualTerminal } catch { return $false }
}

function Test-ValidationColor { return $null -eq $env:NO_COLOR -or $env:NO_COLOR -eq '' }

function Get-ValidationSecrets {
    $values = New-Object System.Collections.Generic.List[string]
    foreach ($item in @(Get-ChildItem Env:)) {
        if ($item.Name -match 'PASSWORD|PASSWD|SECRET|TOKEN|STOREPASS|KEYPASS|API_KEY') { $values.Add("$($item.Value)") }
    }
    return @($values | Where-Object { $_ -and $_.Length -ge 3 } | Select-Object -Unique | Sort-Object -Property Length -Descending)
}

function Protect-ValidationText([string]$Text, [string[]]$Secrets) {
    foreach ($secret in $Secrets) { if ($Text.Contains($secret)) { $Text = $Text.Replace($secret, '***') } }
    return $Text -replace '\b(\w*(?:password|passwd|secret|token|storepass|keypass)\w*["'']?\s*[=:]\s*)("[^"]*"|''[^'']*''|[^\s,;]+)', '$1***'
}

function Open-ValidationLog([string]$Path) {
    $stream = New-Object IO.FileStream($Path, [IO.FileMode]::Append, [IO.FileAccess]::Write, [IO.FileShare]::ReadWrite)
    $writer = New-Object IO.StreamWriter($stream, (New-Object Text.UTF8Encoding($false)))
    $writer.AutoFlush = $true
    return $writer
}

# The logs are read while they are still being written.
function Read-ValidationText([string]$Path) {
    $stream = New-Object IO.FileStream($Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite)
    $reader = New-Object IO.StreamReader($stream, [Text.Encoding]::UTF8)
    try { return $reader.ReadToEnd() } finally { $reader.Dispose() }
}

# Every run gets its own folder, claimed atomically: two runs at once never share one and earlier runs are never touched.
function New-ValidationRunDirectory([string]$Root) {
    New-Item -ItemType Directory -Force -Path $Root, (Join-Path $Root 'latest') | Out-Null
    $last = 0
    foreach ($directory in @(Get-ChildItem -LiteralPath $Root -Directory -Filter 'run_*')) {
        if ($directory.Name -match '^run_(\d+)$') { $last = [Math]::Max($last, [int]$Matches[1]) }
    }
    for ($number = $last + 1; $number -lt $last + 1000; $number++) {
        $path = Join-Path $Root ('run_{0:D3}' -f $number)
        try {
            $null = [IO.Directory]::CreateDirectory($path)
            $claim = Join-Path $path '.claimed'
            $stream = New-Object IO.FileStream($claim, [IO.FileMode]::CreateNew, [IO.FileAccess]::Write, [IO.FileShare]::None)
            $stream.Dispose()
            return $path
        } catch { if (-not (Test-Path -LiteralPath $path)) { throw } }
    }
    throw "no free run folder under $Root"
}

function Get-ValidationCommit {
    if (-not (Get-Command git -ErrorAction SilentlyContinue)) { return 'unknown' }
    try {
        $commit = "$(& git -C $script:ValidationRepo rev-parse --short=8 HEAD 2>$null)".Trim()
        if (& git -C $script:ValidationRepo status --porcelain --untracked-files=no 2>$null) { $commit += ' with local changes' }
        return $commit
    } catch { return 'unknown' }
}

# $Plan names the top-level steps: what never ran is listed as pending.
function Start-Validation([string]$Title, [string]$Command, [string[]]$Plan, [bool]$ShowVerbose = $false, [string]$Root = '') {
    if (-not $Root) { $Root = $env:CRACKDOWN_VALIDATION_ROOT }
    if (-not $Root) { $Root = Join-Path $script:ValidationRepo 'out\logs\validation' }
    $directory = New-ValidationRunDirectory $Root
    foreach ($folder in 'suites', 'steps') { New-Item -ItemType Directory -Force -Path (Join-Path $directory $folder) | Out-Null }
    $encoding = [Console]::OutputEncoding
    try { [Console]::OutputEncoding = New-Object Text.UTF8Encoding($false) } catch { $null = $_ }
    $script:Validation = @{
        Title = $Title; Command = $Command; Plan = @($Plan); Directory = $directory; Latest = (Join-Path $Root 'latest')
        Clock = [Diagnostics.Stopwatch]::StartNew(); StartedAt = [datetime]::Now; Results = (New-Object System.Collections.Generic.List[object])
        Current = $null; Job = $null; Group = ''; Verbose = $ShowVerbose; Interactive = (-not $ShowVerbose -and (Test-ValidationTerminal))
        Color = (Test-ValidationColor); Drawn = 0; LastDraw = 0.0; Closed = $false; Encoding = $encoding
        Secrets = @(Get-ValidationSecrets); Commit = (Get-ValidationCommit)
        Meta = (New-Object System.Collections.Generic.List[string]); Facts = @{}; Diagnostics = @{ compiler = 0; linker = 0; benchmark = 0; runtime = 0 }; Notes = (New-Object System.Collections.Generic.List[string])
        Artifacts = (New-Object System.Collections.Generic.List[object]); ShareSkipped = (New-Object System.Collections.Generic.List[string])
        SharePath = (Join-Path $directory 'crackdown-validation.zip'); ShareState = 'pending'; ShareError = ''
        Log = (Open-ValidationLog (Join-Path $directory 'validation.log'))
    }
    $script:Validation.Log.WriteLine("$Title | $Command | started $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss zzz') | commit $($script:Validation.Commit) | PowerShell $($PSVersionTable.PSVersion)")
    [Console]::WriteLine("$Title - logs: $directory")
    Write-ValidationFiles 'RUNNING'
}

function ConvertTo-ValidationFileName([string]$Name) { return ($Name -replace '[^A-Za-z0-9._-]+', '_').Trim('_') }

function New-ValidationStep([string]$Name, [string]$Group, [string]$LogName = '') {
    $v = $script:Validation
    $v.Group = $Group
    if (-not $LogName) { $LogName = 'steps\' + (ConvertTo-ValidationFileName $Name) + '.log' }
    $log = Join-Path $v.Directory $LogName
    return [pscustomobject]@{
        Name = $Name; Group = $Group; Parent = ''; Status = 'running'; Code = $null; Seconds = 0.0; Detail = ''; Log = $log
        Failures = @(); Info = (New-Object System.Collections.Generic.List[string]); Writer = (Open-ValidationLog $log)
        Clock = [Diagnostics.Stopwatch]::StartNew(); SubPlan = 0; SubDone = 0; Activity = ''; Phase = 'Prepare'; Running = ''; RunningSet = (New-Object System.Collections.Generic.List[string])
        Ninja = ''; NinjaShare = 0.0; Eta = ''; Finish = ''; PhaseSeconds = 0.0; Alerts = 0; Command = ''; PhaseDone = 0; Beat = ''; BeatLogged = 0.0
    }
}

function Set-ValidationPhase($Step, [string]$Phase) {
    if ($Step.Phase -eq $Phase) { return }
    $Step.Phase = $Phase
    $Step.PhaseSeconds = $Step.Clock.Elapsed.TotalSeconds
}

function Write-ValidationAlert([string]$Text, [string]$Color = '') {
    $v = $script:Validation
    if ($v.Interactive) {
        $escape = [char]27
        $rewind = if ($v.Drawn) { "$escape[$($v.Drawn)A`r$escape[0J" } else { '' }
        $painted = if ($v.Color -and $Color) { "$escape[$($Color)m$Text$escape[0m" } else { $Text }
        [Console]::Out.Write("$rewind$painted`n")
        $v.Drawn = 0
        Write-ValidationProgress -Force
    } else { [Console]::WriteLine($Text) }
}

# Several groups can run at once: the first by name and how many more.
function Format-ValidationRunning($Set) {
    $names = @($Set)
    if (-not $names.Count) { return '' }
    if ($names.Count -eq 1) { return $names[0] }
    return '{0} +{1} ({2} running)' -f $names[0], ($names.Count - 1), $names.Count
}

# The Linux side names its logs by WSL path; the report and the ZIP need the Windows one.
function ConvertFrom-WslLogPath([string]$Platform, [string]$Path) {
    if ($Platform -ne 'linux' -or $Path -notmatch '^/mnt/([A-Za-z])/(.*)$') { return $Path }
    return ('{0}:\{1}' -f $Matches[1].ToUpperInvariant(), ($Matches[2] -replace '/', '\'))
}

# A marker of a child test run: @@crackdown-result|platform|status|seconds|name|log|detail.
function Read-ValidationMarker($Step, [string]$Line) {
    $v = $script:Validation
    $parts = $Line.Split('|')
    switch ($parts[0]) {
        '@@crackdown-plan' { $Step.SubPlan = [int]$parts[1]; $Step.Phase = 'Tests'; $Step.Ninja = ''; return }
        '@@crackdown-heartbeat' {
            $Step.Beat = $parts[1]
            $spent = $Step.Clock.Elapsed.TotalSeconds
            if ($spent - $Step.BeatLogged -ge 60) { $Step.BeatLogged = $spent; $v.Log.WriteLine("[heartbeat] $($Step.Beat) after $([int]$spent) s") }
            return
        }
        '@@crackdown-running' { if (-not $Step.RunningSet.Contains($parts[1])) { $Step.RunningSet.Add($parts[1]) }; $Step.Running = Format-ValidationRunning $Step.RunningSet; $Step.Activity = ''; return }
        '@@crackdown-bench' { $Step.SubPlan = [int]$parts[1]; $Step.SubDone = 0; $Step.PhaseDone = 1; return }
        '@@crackdown-eta' { $Step.Eta = $parts[1]; if ($parts.Count -gt 2) { $Step.Finish = $parts[2] }; return }
        '@@crackdown-meta' { $text = ($parts[1..($parts.Count - 1)] -join '|'); $v.Meta.Add($text); $v.Log.WriteLine("[meta] $text"); return }
        '@@crackdown-note' { Add-ValidationNote ($parts[1..($parts.Count - 1)] -join '|'); return }
        '@@crackdown-fact' { $v.Facts[$parts[1]] = ($parts[2..($parts.Count - 1)] -join '|'); $v.Log.WriteLine("[fact] $($parts[1]) = $($v.Facts[$parts[1]])"); return }
    }
    if ($parts[0] -ne '@@crackdown-result' -or $parts.Count -lt 7) { return }
    $name = $parts[4]
    $result = [pscustomobject]@{
        Name = $name; Group = $parts[1].ToUpperInvariant(); Parent = $Step.Name; Status = $parts[2]; Code = $null; Seconds = [double]$parts[3]
        Detail = ($parts[6..($parts.Count - 1)] -join '|'); Log = $parts[5]; Failures = @(); Info = (New-Object System.Collections.Generic.List[string])
    }
    $result.Log = ConvertFrom-WslLogPath $parts[1] $result.Log
    if (-not $result.Log) { $result.Log = $Step.Log }
    if ($result.Status -in $script:ValidationBad) { $result.Failures = @(Get-ValidationFailures $result.Log) }
    $v.Results.Add($result)
    $Step.SubDone++
    if ($Step.RunningSet.Remove($name)) { $Step.Running = Format-ValidationRunning $Step.RunningSet }
    $v.Log.WriteLine("[$name] $($result.Status.ToUpperInvariant()) after $($result.Seconds) s $($result.Detail)")
    if ($result.Status -in 'failed', 'crashed', 'timeout', 'blocked') {
        $note = if ($result.Detail) { " - $($result.Detail)" } else { '' }
        $word = @{ failed = 'FAIL'; crashed = 'CRASH'; timeout = 'TIMEOUT'; blocked = 'BLOCKED' }[$result.Status]
        Write-ValidationAlert ('  {0,-8} {1}{2}' -f $word, $name, $note) $(if ($result.Status -eq 'blocked') { '33' } else { '31' })
    }
}

function Add-ValidationLine($Step, [string]$Line) {
    $v = $script:Validation
    $Line = $Line -replace "$([char]27)\[[0-9;?]*[A-Za-z]", ''
    if ($Line.StartsWith('@@crackdown-')) { Read-ValidationMarker $Step $Line; return }
    $Line = Protect-ValidationText $Line $v.Secrets
    if ($Step.Writer) { $Step.Writer.WriteLine($Line) }
    $v.Log.WriteLine("[$($Step.Name)] $Line")
    if ($v.Verbose) { [Console]::WriteLine($Line) }
    if ($Line -match '^\[(\d+)/(\d+)\] ') {
        $Step.Ninja = "ninja $($Matches[1])/$($Matches[2])"
        $Step.NinjaShare = [double]$Matches[1] / [Math]::Max([int]$Matches[2], 1)
        if ($Line -match '\] Running every benchmark') { Set-ValidationPhase $Step 'Benchmark'; $Step.NinjaShare = 0.0 }
        elseif ($Step.Phase -notin 'Tests', 'Benchmark') { Set-ValidationPhase $Step 'Compile' }
    } elseif ($Line -match '^benchmark name\s+samples') {
        Set-ValidationPhase $Step 'Benchmark'
        $Step.Ninja = ''
    } elseif ($Step.Phase -eq 'Benchmark' -and $Line -match '^(\S.*?)\s{2,}\d+\s+\d+\s+[\d.]+\s*\S+\s*$') {
        $Step.Activity = $Matches[1]
        if ($Step.PhaseDone) { $Step.SubDone = [Math]::Min($Step.SubDone + 1, $Step.SubPlan) }
    } elseif ($Line -match '^==> (.+)$') {
        $Step.Activity = $Matches[1] -replace ' in \S.*? \(-j', ' (-j'
        $Step.Beat = ''
        if ($Step.Phase -ne 'Tests') {
            if ($Step.Activity -match '^(Installing|Preparing|Fetching|Downloading)') { Set-ValidationPhase $Step 'Prepare'; $Step.Ninja = ''; $Step.NinjaShare = 0.0 }
            elseif ($Step.Activity -like 'Applying*') { Set-ValidationPhase $Step 'Patch'; $Step.Ninja = ''; $Step.NinjaShare = 0.0 }
            elseif ($Step.Activity -like 'Configuring*') { Set-ValidationPhase $Step 'Configure'; $Step.Ninja = ''; $Step.NinjaShare = 0.0 }
            elseif ($Step.Activity -like 'Building*') { Set-ValidationPhase $Step 'Compile'; $Step.Ninja = ''; $Step.NinjaShare = 0.0 }
            elseif ($Step.Activity -like 'Benchmarking*') { Set-ValidationPhase $Step 'Benchmark'; $Step.Ninja = ''; $Step.NinjaShare = 0.0 }
        }
    }
    $kind = Get-DiagnosticKind $Line $Step.Phase
    if ($kind) { $v.Diagnostics[$kind]++ }
    if (-not $v.Verbose -and $Step.Phase -ne 'Tests' -and $Step.Alerts -lt 5 -and $Line -cmatch '\b(error|fatal error):|^ninja: (error|build stopped)|^CMake Error|^ERROR:') {
        $Step.Alerts++
        $shown = $Line.Trim()
        if ($shown.Length -gt 200) { $shown = $shown.Substring(0, 197) + '...' }
        Write-ValidationAlert "  ERROR    $shown" '31'
    }
}

# Every failure line with what explains it below, repeats counted.
function Get-ValidationFailures([string]$Path) {
    if (-not $Path -or -not (Test-Path -LiteralPath $Path -PathType Leaf)) { return @() }
    $pattern = '^\s*\|?\s*FAIL(ED)?\b|^not ok\b|\b(error|fatal error):|^ERROR:|^\s*[\w.]*(Error|Exception):|\bundefined (symbol|reference)\b|' +
        '\berror [A-Z]+\d+\b|^CMake Error|^\S+\.ps1:\s|\bCHECK failed\b|\bAssertion\b.*\bfailed|^TIMEOUT\b|^ninja: (error|build stopped)|^BLOCKED:'
    $found = [ordered]@{}
    $last = $null
    $context = 0
    $stream = New-Object IO.FileStream($Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite)
    $reader = New-Object IO.StreamReader($stream, [Text.Encoding]::UTF8)
    try {
        while ($null -ne ($line = $reader.ReadLine())) {
            if ($line -cmatch $pattern) {
                $last = $line.Trim()
                if ($found.Contains($last)) { $found[$last].Count++; $context = 0; continue }
                if ($found.Count -ge 100) { break }
                $found[$last] = [pscustomobject]@{ Text = $last; Count = 1; Context = @() }
                $context = 4
            } elseif ($context -gt 0 -and $line.Trim() -and $line -cmatch '^\s+\S|^\s*>>>|^(expected|actual|observed|got|value|symbol|location)\b') {
                $found[$last].Context += $line.TrimEnd()
                $context--
            } else { $context = 0 }
        }
    } finally { $reader.Dispose() }
    return @($found.Values)
}

function Complete-ValidationStep($Step, [string]$Status, [string]$Detail = '', $Code = $null, $Seconds = $null) {
    $v = $script:Validation
    if ($Step.Writer) { $Step.Writer.Dispose(); $Step.Writer = $null }
    $Step.Status = $Status
    $Step.Detail = Protect-ValidationText $Detail $v.Secrets
    $Step.Code = $Code
    $Step.Seconds = if ($null -ne $Seconds) { $Seconds } else { [Math]::Round($Step.Clock.Elapsed.TotalSeconds, 1) }
    if ($Status -in $script:ValidationBad) { $Step.Failures = @(Get-ValidationFailures $Step.Log) }
    $v.Results.Add($Step)
    $v.Log.WriteLine("[$($Step.Name)] $($Status.ToUpperInvariant()) after $($Step.Seconds) s $($Step.Detail)")
    if (-not $v.Interactive -and -not $v.Verbose -and $Status -ne 'passed') {
        [Console]::WriteLine(('{0,-8} {1} ({2}) {3}' -f $Status.ToUpperInvariant(), $Step.Name, (Format-Elapsed $Step.Seconds), $Step.Detail).TrimEnd())
    }
    Write-ValidationFiles 'RUNNING'
    Write-ValidationProgress -Force
}

# A step that did not execute: blocked (a prerequisite failed), skipped or not run.
function Add-ValidationSkip([string]$Name, [string]$Group, [string]$Status, [string]$Detail, [string]$LogName = '') {
    $step = New-ValidationStep $Name $Group $LogName
    Add-ValidationLine $step "$($Status.ToUpperInvariant()): $Detail"
    Complete-ValidationStep $step $Status $Detail $null 0
}

function Get-ValidationResult([string]$Name) {
    return $script:Validation.Results | Where-Object { $_.Name -eq $Name } | Select-Object -Last 1
}

function Start-ValidationProcess([string]$File, [string[]]$Arguments, [int]$Seconds) {
    $info = New-Object System.Diagnostics.ProcessStartInfo
    $info.FileName = $File
    $info.Arguments = ConvertTo-ArgumentString $Arguments
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true
    $info.RedirectStandardInput = $true
    $info.RedirectStandardOutput = $true
    $info.RedirectStandardError = $true
    $info.StandardOutputEncoding = New-Object System.Text.UTF8Encoding($false)
    $info.StandardErrorEncoding = New-Object System.Text.UTF8Encoding($false)
    $info.EnvironmentVariables['CRACKDOWN_VALIDATION_CHILD'] = '1'
    $info.EnvironmentVariables['CRACKDOWN_VALIDATION_SUITES'] = Join-Path $script:Validation.Directory 'suites'
    $process = [Diagnostics.Process]::Start($info)
    # A captured step can never be asked anything: a prompt fails at once instead of waiting unseen.
    $process.StandardInput.Close()
    $job = @{ Process = $process; Timeout = $Seconds; TimedOut = $false; Clock = [Diagnostics.Stopwatch]::StartNew(); ExitedAt = $null
              Readers = @($process.StandardOutput, $process.StandardError); Pending = @($null, $null) }
    $job.Pending = @($job.Readers[0].ReadLineAsync(), $job.Readers[1].ReadLineAsync())
    return $job
}

function Read-ValidationOutput($Job, $Step) {
    foreach ($slot in 0, 1) {
        for ($count = 0; $count -lt 500 -and $Job.Pending[$slot] -and $Job.Pending[$slot].IsCompleted; $count++) {
            $line = $Job.Pending[$slot].Result
            if ($null -eq $line) { $Job.Pending[$slot] = $null; break }
            $Job.Pending[$slot] = $Job.Readers[$slot].ReadLineAsync()
            Add-ValidationLine $Step $line
        }
    }
}

# True while the step is still running or has output to read.
function Read-ValidationProcess($Job, $Step) {
    Read-ValidationOutput $Job $Step
    if ($Job.Process.HasExited) {
        if (-not ($Job.Pending[0] -or $Job.Pending[1])) { return $false }
        # A daemon the step left behind can hold its pipes open: the step has ended all the same.
        if ($null -eq $Job.ExitedAt) { $Job.ExitedAt = $Job.Clock.Elapsed.TotalSeconds }
        return $Job.Clock.Elapsed.TotalSeconds - $Job.ExitedAt -lt 10
    }
    if ($Job.Clock.Elapsed.TotalSeconds -ge $Job.Timeout) {
        $Job.TimedOut = $true
        Stop-NativeTree $Job.Process
        $null = $Job.Process.WaitForExit(10000)
        Read-ValidationOutput $Job $Step
        return $false
    }
    return $true
}

# $Judge receives the finished step and its status and may return @{ Status; Detail; Info }.
function Invoke-ValidationStep([string]$Name, [string]$Group, [string]$File, [string[]]$Arguments = @(), [int]$Seconds = 28800,
    [string]$LogName = '', [scriptblock]$Judge = $null) {
    $v = $script:Validation
    $step = New-ValidationStep $Name $Group $LogName
    $step.Command = "$File $($Arguments -join ' ')".Trim()
    Add-ValidationLine $step "> $($step.Command)"
    $v.Current = $step
    Write-ValidationProgress -Force
    $status = 'failed'
    $detail = ''
    $code = $null
    try { $v.Job = Start-ValidationProcess $File $Arguments $Seconds }
    catch {
        $detail = "could not start ${File}: $($_.Exception.Message)"
        Add-ValidationLine $step "ERROR: $detail"
    }
    if ($v.Job) {
        $job = $v.Job
        while (Read-ValidationProcess $job $step) {
            $active = @($job.Pending | Where-Object { $_ -and -not $_.IsCompleted })
            if ($active.Count) { $null = [Threading.Tasks.Task]::WaitAny([Threading.Tasks.Task[]]$active, 200) }
            else { Start-Sleep -Milliseconds 20 }
            Write-ValidationProgress
        }
        if ($job.TimedOut) {
            $status = 'timeout'
            $detail = "no result within $($job.Timeout) s; the process and what it started were stopped"
            Add-ValidationLine $step "TIMEOUT: $detail"
        } else {
            $job.Process.WaitForExit()
            $code = $job.Process.ExitCode
            $unsigned = [uint32]($code -band 0xFFFFFFFFL)
            $status = if ($code -eq 0) { 'passed' } elseif ($unsigned -ge [uint32]3221225472 -or $unsigned -eq [uint32]2147483651) { 'crashed' } else { 'failed' }
            $detail = Format-ExitCode $code
        }
        $job.Process.Dispose()
        $v.Job = $null
    }
    $step.Code = $code
    if ($Judge) {
        try { $verdict = & $Judge $step $status }
        catch { $verdict = @{ Status = 'failed'; Detail = "the result could not be verified: $($_.Exception.Message)" } }
        if ($verdict) {
            if ($verdict['Status']) { $status = $verdict['Status'] }
            if ($null -ne $verdict['Detail']) { $detail = $verdict['Detail']; if ($detail) { Add-ValidationLine $step $(if ($status -eq 'passed') { $detail } else { "ERROR: $detail" }) } }
            foreach ($line in @($verdict['Info'])) { if ($line) { $step.Info.Add($line) } }
        }
    }
    $v.Current = $null
    Complete-ValidationStep $step $status $detail $code
    return $step
}

$script:ValidationShareLimit = 64MB
$script:ValidationShareExtensions = '.csv', '.md', '.json', '.txt', '.log', '.xml'
$script:ValidationShareBlocked = 'user_data', 'game', '.git', '.claude', 'saves', 'profiles'

# Why a file never goes into the share file, or '' when it may: game data, saves, profiles and repository internals stay out,
# and only text of the kinds a run writes is shared.
function Get-ValidationShareProblem([string]$Path) {
    if (-not $Path) { return 'no path' }
    $full = [IO.Path]::GetFullPath($Path)
    foreach ($name in $script:ValidationShareBlocked) {
        $folder = (Join-Path $script:ValidationRepo $name).TrimEnd('\', '/') + [IO.Path]::DirectorySeparatorChar
        if ($full.StartsWith($folder, [StringComparison]::OrdinalIgnoreCase)) { return "$name is never shared" }
    }
    if (-not (Test-Path -LiteralPath $full -PathType Leaf)) { return 'the file does not exist' }
    $extension = [IO.Path]::GetExtension($full).ToLowerInvariant()
    if ($extension -notin $script:ValidationShareExtensions) { return "the '$extension' extension is not shared" }
    if ((Get-Item -LiteralPath $full).Length -gt $script:ValidationShareLimit) { return 'the file is larger than 64 MB' }
    return ''
}

# A line of the final report, for what the run itself concluded (a comparison, for example); the text starts with WARNING: when
# the reader has to act on it.
function Add-ValidationNote([string]$Text) {
    $v = $script:Validation
    if ($v -and $Text) { $v.Notes.Add($Text); $v.Log.WriteLine("[note] $Text") }
}

# A file the run produced besides its own logs, for the share file: the benchmark CSV, the baseline, the comparison.
function Add-ValidationArtifact([string]$Path, [string]$Name = '') {
    $v = $script:Validation
    if (-not $v -or -not $Path) { return }
    $problem = Get-ValidationShareProblem $Path
    if ($problem) { $v.ShareSkipped.Add("$Path - $problem"); return }
    $full = [IO.Path]::GetFullPath($Path)
    if (@($v.Artifacts | Where-Object { $_.Path -eq $full }).Count) { return }
    if (-not $Name) { $Name = Split-Path $full -Leaf }
    $v.Artifacts.Add(@{ Path = $full; Name = $Name })
}

function Protect-ValidationShareText([string]$Text) {
    $Text = Protect-ValidationText $Text $script:Validation.Secrets
    foreach ($profile in @($env:USERPROFILE, $env:HOME | Where-Object { $_ -and $_.Length -ge 4 } | Select-Object -Unique)) {
        $Text = $Text.Replace($profile, '~').Replace($profile.Replace('\', '/'), '~')
    }
    return $Text
}

function Get-ValidationEnvironmentText([string]$State) {
    $v = $script:Validation
    $lines = New-Object System.Collections.Generic.List[string]
    $lines.Add("Run:          $($v.Title)")
    $lines.Add("Command:      $($v.Command)")
    $lines.Add("Result:       $State")
    $lines.Add("Commit:       $($v.Commit)")
    $lines.Add("Started:      $($v.StartedAt.ToString('yyyy-MM-dd HH:mm:ss zzz'))")
    $lines.Add("Seconds:      $([Math]::Round($v.Clock.Elapsed.TotalSeconds, 1))")
    $lines.Add("OS:           $([Environment]::OSVersion.VersionString), $(if ([Environment]::Is64BitOperatingSystem) { '64-bit' } else { '32-bit' })")
    $lines.Add("PowerShell:   $($PSVersionTable.PSVersion)")
    $cpu = ''
    try { $cpu = "$([Microsoft.Win32.Registry]::GetValue('HKEY_LOCAL_MACHINE\HARDWARE\DESCRIPTION\System\CentralProcessor\0', 'ProcessorNameString', ''))".Trim() } catch { $cpu = '' }
    if ($cpu) { $lines.Add("CPU:          $cpu") }
    $lines.Add("Logical CPUs: $([Environment]::ProcessorCount)")
    foreach ($line in $v.Meta) { $lines.Add("Setup:        $line") }
    foreach ($key in @($v.Facts.Keys | Sort-Object)) { $lines.Add("Fact:         $key = $($v.Facts[$key])") }
    foreach ($item in @(Get-ChildItem Env: | Where-Object { $_.Name -match '^(CRACKDOWN_|CI$|NO_COLOR$|TERM$)' } | Sort-Object Name)) {
        $lines.Add("Environment:  $($item.Name)=$($item.Value)")
    }
    return ($lines -join "`n") + "`n"
}

function Get-ValidationCommandsText {
    $v = $script:Validation
    $lines = New-Object System.Collections.Generic.List[string]
    $lines.Add("Run command: $($v.Command)")
    foreach ($result in $v.Results.ToArray()) {
        $command = if ($result.PSObject.Properties['Command'] -and $result.Command) { $result.Command } else { '(reported by its step)' }
        $code = if ($null -ne $result.Code) { $result.Code } else { '-' }
        $lines.Add(('{0} | {1} | exit {2} | {3} s | {4}' -f $result.Name, $result.Status, $code, $result.Seconds, $command))
    }
    return ($lines -join "`n") + "`n"
}

# One ZIP per run with everything needed to read it elsewhere: the logs, the summaries, the compiler output, the benchmark
# files and the facts of the environment. Text only, with secrets masked; it is written for failed, blocked, timed out and
# interrupted runs as well. A problem here never changes the run's result.
function New-ValidationShare([string]$State) {
    $v = $script:Validation
    $path = $v.SharePath
    if (-not $path) { return }
    $temporary = "$path.tmp"
    $archive = $null
    $manifest = New-Object System.Collections.Generic.List[string]
    try {
        Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
        if (Test-Path -LiteralPath $temporary) { Remove-Item -LiteralPath $temporary -Force }
        $stream = New-Object IO.FileStream($temporary, [IO.FileMode]::CreateNew, [IO.FileAccess]::ReadWrite, [IO.FileShare]::None)
        $archive = New-Object IO.Compression.ZipArchive($stream, [IO.Compression.ZipArchiveMode]::Create, $false)
        $utf8 = New-Object Text.UTF8Encoding($false)
        $add = {
            param([string]$Entry, [string]$Text)
            $item = $archive.CreateEntry($Entry, [IO.Compression.CompressionLevel]::Optimal)
            $writer = New-Object IO.StreamWriter($item.Open(), $utf8)
            try { $writer.Write((Protect-ValidationShareText $Text)) } finally { $writer.Dispose() }
            $manifest.Add($Entry)
        }
        $directory = $v.Directory.TrimEnd('\', '/')
        $own = @(Get-ChildItem -LiteralPath $directory -Recurse -File -ErrorAction SilentlyContinue | Where-Object {
                $_.Extension.ToLowerInvariant() -in $script:ValidationShareExtensions -and $_.FullName -ne $path -and $_.Name -ne 'environment.txt'
            } | Sort-Object FullName)
        foreach ($file in $own) {
            $problem = Get-ValidationShareProblem $file.FullName
            $entry = $file.FullName.Substring($directory.Length).TrimStart('\', '/').Replace('\', '/')
            if ($problem) { $v.ShareSkipped.Add("$entry - $problem"); continue }
            try { & $add $entry (Read-ValidationText $file.FullName) } catch { $v.ShareSkipped.Add("$entry - $($_.Exception.Message)") }
        }
        & $add 'environment.txt' (Get-ValidationEnvironmentText $State)
        & $add 'commands.txt' (Get-ValidationCommandsText)
        foreach ($artifact in $v.Artifacts.ToArray()) {
            $entry = 'artifacts/' + $artifact.Name
            if ($manifest.Contains($entry)) { $entry = 'artifacts/' + [Guid]::NewGuid().ToString('N').Substring(0, 6) + '-' + $artifact.Name }
            try { & $add $entry (Read-ValidationText $artifact.Path) } catch { $v.ShareSkipped.Add("$($artifact.Name) - $($_.Exception.Message)") }
        }
        $notes = New-Object System.Collections.Generic.List[string]
        $notes.Add('Files in this archive:')
        foreach ($entry in $manifest) { $notes.Add("  $entry") }
        if ($v.ShareSkipped.Count) { $notes.Add(''); $notes.Add('Left out:'); foreach ($skipped in $v.ShareSkipped) { $notes.Add("  $skipped") } }
        & $add 'manifest.txt' (($notes -join "`n") + "`n")
        $archive.Dispose()
        $archive = $null
        if (Test-Path -LiteralPath $path -PathType Container) { throw "$path is a folder" }
        Move-Item -LiteralPath $temporary -Destination $path -Force
        $v.ShareState = 'ready'
    } catch {
        $v.ShareState = 'failed'
        $v.ShareError = $_.Exception.Message
        if ($archive) { try { $archive.Dispose() } catch { $null = $_ } }
        if (Test-Path -LiteralPath $temporary) { try { Remove-Item -LiteralPath $temporary -Force } catch { $null = $_ } }
    }
}

function Get-ValidationShareLines {
    $v = $script:Validation
    if (-not $v.SharePath) { return @() }
    if ($v.ShareState -eq 'failed') { return @('', "The share file could not be created ($($v.ShareError)); the logs are in $($v.Directory)") }
    return @('', 'Share this file:', $v.SharePath)
}

function Format-ValidationTime([double]$Seconds) {
    $span = [TimeSpan]::FromSeconds([Math]::Floor($Seconds))
    if ($span.TotalHours -ge 1) { return '{0}:{1:00}:{2:00}' -f [int][Math]::Floor($span.TotalHours), $span.Minutes, $span.Seconds }
    return '{0:00}:{1:00}' -f $span.Minutes, $span.Seconds
}

# What is counted: every test group, and a step unless its own groups already tell how it went.
function Get-ValidationUnits {
    $all = $script:Validation.Results
    foreach ($result in $all) {
        if ($result.Parent) { $result; continue }
        $children = @($all | Where-Object { $_.Parent -eq $result.Name })
        if (-not $children.Count) { $result; continue }
        if ($result.Status -notin 'passed', 'cached' -and -not @($children | Where-Object { $_.Status -in $script:ValidationBad }).Count) { $result }
    }
}

function Get-ValidationCount($Steps, [string[]]$States) { return @($Steps | Where-Object { $_.Status -in $States }).Count }

# The groups when there are any, else the steps: a step that fails around its groups is listed under FAILED, not counted again.
function Get-ValidationCounted {
    $units = @(Get-ValidationUnits)
    $groups = @($units | Where-Object { $_.Parent })
    if ($groups.Count) { return $groups }
    return $units
}

function Get-ValidationTotals {
    $units = @(Get-ValidationCounted)
    return [ordered]@{
        total = $units.Count
        passed = (Get-ValidationCount $units 'passed'); cached = (Get-ValidationCount $units 'cached'); failed = (Get-ValidationCount $units 'failed')
        crashed = (Get-ValidationCount $units 'crashed'); timedOut = (Get-ValidationCount $units 'timeout')
        interrupted = (Get-ValidationCount $units 'interrupted')
        skipped = (Get-ValidationCount $units 'skipped', 'not run'); blocked = (Get-ValidationCount $units 'blocked')
        failedSteps = @(Get-ValidationUnits | Where-Object { -not $_.Parent -and $_.Status -in $script:ValidationBad }).Count
    }
}

function Get-ValidationPercent {
    $v = $script:Validation
    $step = $v.Current
    $percent = 0
    if ($step -and $step.Phase -eq 'Benchmark' -and $step.SubPlan -le 0) { return -1 }
    if ($step -and $step.Phase -ne 'Tests' -and $step.SubPlan -le 0 -and $step.NinjaShare -le 0) { return -1 }
    if ($step -and $step.Phase -eq 'Benchmark') { return [int][Math]::Min(99, [Math]::Floor(100 * $step.SubDone / $step.SubPlan)) }
    if ($step -and $step.SubPlan -gt 0) { $percent = [int][Math]::Floor(100 * [Math]::Min(1.0, $step.SubDone / $step.SubPlan)) }
    elseif ($step) { $percent = [int][Math]::Floor(100 * $step.NinjaShare) }
    elseif ($v.Closed -or @($v.Results | Where-Object { -not $_.Parent -and $_.Status -ne 'interrupted' }).Count) { $percent = 100 }
    if (-not $v.Closed -and $step) { $percent = [Math]::Min($percent, 99) }
    return $percent
}

function Get-ValidationCounters {
    $units = @(Get-ValidationCounted)
    return [pscustomobject]@{
        Pass = (Get-ValidationCount $units 'passed')
        Cached = (Get-ValidationCount $units 'cached')
        Fail = (Get-ValidationCount $units 'failed', 'crashed', 'timeout', 'interrupted')
        Skipped = (Get-ValidationCount $units 'skipped', 'not run')
        Blocked = (Get-ValidationCount $units 'blocked')
    }
}

function Get-ValidationProgressLines {
    $v = $script:Validation
    $percent = Get-ValidationPercent
    $fill = [int][Math]::Floor([Math]::Max($percent, 0) * 30 / 100)
    $percentText = if ($percent -lt 0) { ' --' } else { '{0,3}' -f $percent }
    $step = $v.Current
    $phase = if ($step) { $step.Phase } else { 'Done' }
    $detail = ''
    $running = ''
    $eta = ''
    $finish = ''
    if ($step) {
        if ($step.SubPlan -gt 0) { $detail = " $($step.SubDone)/$($step.SubPlan) $(if ($step.Phase -eq 'Benchmark') { 'benchmarks' } else { 'groups' })" }
        elseif ($step.Ninja) { $detail = " $($step.Ninja)" }
        if ($step.Phase -eq 'Tests') {
            $running = if ($step.Running) { "Running: $($step.Running)" }
                       elseif ($step.SubDone -ge $step.SubPlan) { 'Finishing: timing history and report' }
                       else { 'Running: starting the next group' }
        } else {
            $running = "$($step.Phase): " + $(if ($step.Activity) { $step.Activity } else { 'preparing the build' })
            $phaseTime = Format-ValidationTime ($step.Clock.Elapsed.TotalSeconds - $step.PhaseSeconds)
            $position = @($v.Plan).IndexOf($step.Name)
            if (@($v.Plan).Count -gt 1 -and $position -ge 0) { $running = "[$($position + 1)/$(@($v.Plan).Count) $($step.Name)] $running" }
            if ($step.Phase -ne 'Benchmark') { $running += " | $phaseTime in this phase" + $(if ($step.Beat) { " (still $($step.Beat))" } else { '' }) }
        }
        $eta = $step.Eta
        $finish = $step.Finish
        $spent = $step.Clock.Elapsed.TotalSeconds - $step.PhaseSeconds
        if (-not $eta -and $step.Phase -eq 'Benchmark' -and $step.SubPlan -gt 0 -and $step.SubDone -ge 3 -and $spent -ge 20) {
            $left = $spent * ($step.SubPlan - $step.SubDone) / $step.SubDone
            $eta = '~' + (Format-ValidationTime $left)
            $finish = [datetime]::Now.AddSeconds($left).ToString('HH:mm')
        }
        if (-not $eta -and $step.Phase -eq 'Compile' -and $step.NinjaShare -ge 0.1 -and $step.NinjaShare -lt 1 -and $spent -ge 15) {
            $left = $spent * (1 - $step.NinjaShare) / $step.NinjaShare
            $eta = '~' + (Format-ValidationTime $left) + ' (compile)'
            $finish = [datetime]::Now.AddSeconds($left).ToString('HH:mm')
        }
    }
    $counters = Get-ValidationCounters
    $diagnostics = Get-ValidationDiagnostics
    return [pscustomobject]@{
        Bar = $(if ($percent -ge 0 -or ($step -and $step.Phase -eq 'Benchmark')) { ('{0,-9} [{1}{2}] {3}%{4}' -f $phase, ('=' * $fill), ('-' * (30 - $fill)), $percentText, $detail) }
                else { $at = [int]($v.Clock.Elapsed.TotalSeconds * 2) % 27; ('{0,-9} [{1}{2}{3}] working{4}' -f $phase, ('-' * $at), '===', ('-' * (27 - $at)), $detail) })
        Running = $running
        Counters = $counters
        Warnings = ($diagnostics.compiler + $diagnostics.linker)
        Diagnostics = ($diagnostics.benchmark + $diagnostics.runtime)
        Time = ('Elapsed {0} | ETA {1} | Finish {2}' -f (Format-ValidationTime $v.Clock.Elapsed.TotalSeconds), $(if ($eta) { $eta } elseif ($step -and $step.Phase -eq 'Benchmark') { 'unknown' } else { 'calculating' }), $(if ($finish) { $finish } else { '--:--' }))
    }
}

function Get-ValidationAreaText($Lines, [int]$Width) {
    $escape = [char]27
    $color = $script:Validation.Color
    $paint = {
        param([string]$Text, [string]$Code)
        if ($color) { "$escape[$($Code)m$Text$escape[0m" } else { $Text }
    }
    $fit = { param([string]$Text) if ($Text.Length -gt $Width) { $Text.Substring(0, [Math]::Max(1, $Width - 3)) + '...' } else { $Text } }
    $c = $Lines.Counters
    $extra = if ($Lines.Diagnostics -gt 0) { ' | Diagnostics {0}' -f $Lines.Diagnostics } else { '' }
    $cachedCount = if ($c.PSObject.Properties['Cached']) { [int]$c.Cached } else { 0 }
    $cachedText = if ($cachedCount -gt 0) { ' | CACHED PASS {0}' -f $cachedCount } else { '' }
    $counterText = 'PASS {0}{6} | FAIL {1} | SKIPPED {2} | BLOCKED {3} | Warnings {4}{5}' -f $c.Pass, $c.Fail, $c.Skipped, $c.Blocked, $Lines.Warnings, $extra, $cachedText
    $result = New-Object System.Collections.Generic.List[string]
    $result.Add((& $paint (& $fit $Lines.Bar) '36'))
    $result.Add((& $fit $Lines.Running))
    if ($counterText.Length -gt $Width) { $result.Add((& $fit $counterText)) }
    else {
        $failCode = if ($c.Fail -gt 0) { '31' } else { '32' }
        $parts = @(
            (& $paint ('PASS {0}{1}' -f $c.Pass, $(if ($cachedCount -gt 0) { " (+$cachedCount CACHED)" } else { '' })) '32'), (& $paint ('FAIL {0}' -f $c.Fail) $failCode),
            (& $paint ('SKIPPED {0}' -f $c.Skipped) '33'), (& $paint ('BLOCKED {0}' -f $c.Blocked) '33'),
            (('Warnings {0}' -f $Lines.Warnings) + $extra))
        $result.Add($parts -join ' | ')
    }
    $result.Add((& $paint (& $fit $Lines.Time) '90'))
    return $result
}

# An interactive terminal redraws one area in place; other outputs get one line every 30 seconds while a step runs.
function Write-ValidationProgress([switch]$Force) {
    $v = $script:Validation
    if (-not $v -or $v.Verbose) { return }
    $now = $v.Clock.Elapsed.TotalSeconds
    if ($v.Interactive) {
        if (-not $Force -and $now - $v.LastDraw -lt 0.5) { return }
        $width = 120
        try { $width = [Math]::Max(20, [Console]::WindowWidth - 1) } catch { $null = $_ }
        $escape = [char]27
        $text = if ($v.Drawn) { "$escape[$($v.Drawn)A`r" } else { '' }
        $lines = @(Get-ValidationAreaText (Get-ValidationProgressLines) $width)
        foreach ($line in $lines) { $text += "$escape[2K$line`n" }
        [Console]::Out.Write("$text$escape[0J")
        $v.Drawn = $lines.Count
    } elseif ($v.Current -and -not $Force -and $now - $v.LastDraw -ge 30) {
        $lines = Get-ValidationProgressLines
        $c = $lines.Counters
        [Console]::WriteLine(('   {0} | {1} | PASS {2} FAIL {3} SKIPPED {4} BLOCKED {5} | {6}' -f ($lines.Bar -replace '\s+', ' '), $lines.Running, $c.Pass, $c.Fail, $c.Skipped, $c.Blocked, $lines.Time))
    } else { return }
    $v.LastDraw = $now
}

function Get-ValidationErrorText($Step, [int]$Shown) {
    if ($Step.Failures.Count) {
        foreach ($failure in @($Step.Failures | Select-Object -First $Shown)) {
            $repeat = if ($failure.Count -gt 1) { "  (x$($failure.Count))" } else { '' }
            "    $($failure.Text)$repeat"
            foreach ($line in $failure.Context) { "      $($line.Trim())" }
        }
        if ($Step.Failures.Count -gt $Shown) { "    ... $($Step.Failures.Count - $Shown) more distinct lines in the log" }
    } elseif ($Step.Log -and (Test-Path -LiteralPath $Step.Log -PathType Leaf)) {
        '    Last output:'
        Get-Content -LiteralPath $Step.Log -Tail 8 -Encoding UTF8 | ForEach-Object { "      $_" }
    }
}

function Format-ValidationDuration($Seconds) { return Format-ShortDuration $Seconds }

# The terminal report is compact; the file written to the run folder repeats it and adds every group.
function Get-ValidationReport([string]$State, [int]$Shown = 100, [bool]$Full = $true) {
    $v = $script:Validation
    $units = @(Get-ValidationUnits)
    $totals = Get-ValidationTotals
    $word = $v.Title.ToUpperInvariant()
    "$word $State"
    ''
    "Command:  $($v.Command)"
    "Commit:   $($v.Commit)"
    foreach ($line in $v.Meta) { "Setup:    $line" }
    $diagnostics = Get-ValidationDiagnostics
    ''
    'Groups: {0} | PASS {1}{6} | FAIL {2} | SKIPPED {3} | BLOCKED {4} | Compiler warnings: {5}' -f $totals.total, $totals.passed,
        ($totals.failed + $totals.crashed + $totals.timedOut + $totals.interrupted), $totals.skipped, $totals.blocked, $diagnostics.compiler, $(if ($totals.cached -gt 0) { " | CACHED PASS $($totals.cached)" } else { '' })
    $failedSteps = @($units | Where-Object { -not $_.Parent -and $_.Status -in $script:ValidationBad })
    if ($failedSteps.Count -and $totals.total -gt 0 -and @($units | Where-Object { $_.Parent }).Count) { 'Failed build or setup steps (not counted as groups): {0} ({1})' -f $failedSteps.Count, (($failedSteps | ForEach-Object { $_.Name }) -join ', ') }
    'Diagnostics: linker warnings {0} | benchmark diagnostics {1} | runtime diagnostics {2} (all kept in the logs)' -f $diagnostics.linker, $diagnostics.benchmark, $diagnostics.runtime
    $total = $v.Clock.Elapsed.TotalSeconds
    $build = if ($v.Facts.ContainsKey('build_seconds')) { [double]::Parse($v.Facts['build_seconds'], [cultureinfo]::InvariantCulture) } else { $null }
    $exec = if ($v.Facts.ContainsKey('exec_seconds')) { [double]::Parse($v.Facts['exec_seconds'], [cultureinfo]::InvariantCulture) } else { $null }
    $times = @()
    if ($null -ne $build) { $times += "configure+build $(Format-ValidationDuration $build)" }
    if ($null -ne $exec) { $times += "execution $(Format-ValidationDuration $exec)" }
    $times += "total $(Format-ValidationDuration $total)"
    'Time:   ' + ($times -join ' | ')
    if ($v.Facts.ContainsKey('previous')) { "Previous comparable run: $($v.Facts['previous'])" }
    foreach ($key in @($v.Facts.Keys | Where-Object { $_ -like 'regression*' } | Sort-Object)) { "WARNING: $($v.Facts[$key])" }
    foreach ($note in $v.Notes) { $note }

    $bad = @($units | Where-Object { $_.Status -in $script:ValidationBad })
    $badGroups = @($bad | Where-Object { $_.Parent })
    $badSteps = @($bad | Where-Object { -not $_.Parent })
    if ($bad.Count) {
        ''
        "FAILED ($($bad.Count)): $($badGroups.Count) test group(s), $($badSteps.Count) build or setup step(s)"
        foreach ($section in @(@('Build or setup steps', $badSteps), @('Test groups', $badGroups))) {
            if (-not $section[1].Count) { continue }
            "  $($section[0]) ($($section[1].Count))"
            foreach ($step in $section[1]) {
                $note = if ($step.Detail) { " - $($step.Detail)" } else { '' }
                $where = if ($step.Parent) { "[$($step.Group)] " } else { '' }
                "  $where$($step.Name): $($step.Status.ToUpperInvariant())$note ($(Format-ValidationDuration $step.Seconds))"
                Get-ValidationErrorText $step $Shown
                "    Log: $($step.Log)"
            }
        }
    }
    $blocked = @($units | Where-Object { $_.Status -eq 'blocked' })
    if ($blocked.Count) {
        ''
        "BLOCKED ($($blocked.Count))"
        foreach ($step in $blocked) { "  $(if ($step.Parent) { "[$($step.Group)] " })$($step.Name): $($step.Detail)" }
    }
    $skipped = @($units | Where-Object { $_.Status -in 'skipped', 'not run' })
    if ($skipped.Count) {
        ''
        "SKIPPED ($($skipped.Count))"
        foreach ($step in $skipped) { "  $($step.Name): $($step.Detail)" }
    }
    $done = @($v.Results | Where-Object { -not $_.Parent } | ForEach-Object { $_.Name })
    $pending = @($v.Plan | Where-Object { $done -notcontains $_ })
    if ($pending.Count -and $State -ne 'RUNNING') { ''; "Never started: $($pending -join ', ')" }
    $ran = @($units | Where-Object { $_.Parent -and $_.Status -in 'passed', 'failed', 'crashed', 'timeout' -and $_.Seconds -gt 0 } | Sort-Object -Property Seconds -Descending)
    if ($ran.Count) {
        ''
        'Slowest groups'
        $rank = 1
        foreach ($step in @($ran | Select-Object -First 5)) {
            '  {0}. {1,-44} {2}' -f $rank, $step.Name, (Format-ValidationDuration $step.Seconds)
            $rank++
        }
    }
    if ($Full) {
        ''
        'ALL GROUPS'
        foreach ($result in @($v.Results | Where-Object { $_.Parent })) {
            $label = @{ passed = 'PASS'; cached = 'CACHED PASS'; failed = 'FAIL'; crashed = 'CRASH'; timeout = 'TIMEOUT'; blocked = 'BLOCKED'; skipped = 'SKIPPED'; 'not run' = 'NOT RUN'; interrupted = 'INTERRUPTED' }[$result.Status]
            $note = if ($result.Status -ne 'passed' -and $result.Detail) { " - $($result.Detail)" } else { '' }
            '  {0,-9} {1,-52} {2,-11} {3,8}{4}' -f $result.Group, $result.Name, $label, (Format-ValidationDuration $result.Seconds), $note
        }
    }
    ''
    "Run folder: $($v.Directory) (summary.txt, validation.log)"
    Get-ValidationShareLines
}

# A child that counts its own build output reports the compiler and linker warnings as facts; they replace the counted ones.
function Get-ValidationDiagnostics {
    $v = $script:Validation
    $counts = [ordered]@{ compiler = $v.Diagnostics.compiler; linker = $v.Diagnostics.linker; benchmark = $v.Diagnostics.benchmark; runtime = $v.Diagnostics.runtime }
    if ($v.Facts.ContainsKey('warnings')) { $counts.compiler = [int]$v.Facts['warnings'] }
    if ($v.Facts.ContainsKey('linker_warnings')) { $counts.linker = [int]$v.Facts['linker_warnings'] }
    return [pscustomobject]$counts
}

function Write-ValidationFiles([string]$State) {
    $v = $script:Validation
    $utf8 = New-Object Text.UTF8Encoding($false)
    [IO.File]::WriteAllLines((Join-Path $v.Directory 'summary.txt'), [string[]]@(Get-ValidationReport $State 100 $true), $utf8)
    $json = [ordered]@{
        title = $v.Title; command = $v.Command; commit = $v.Commit; result = $State; plan = @($v.Plan); meta = @($v.Meta); notes = @($v.Notes)
        facts = $v.Facts; diagnostics = (Get-ValidationDiagnostics); seconds = [Math]::Round($v.Clock.Elapsed.TotalSeconds, 1); directory = $v.Directory
        log = (Join-Path $v.Directory 'validation.log'); share = $v.SharePath; totals = (Get-ValidationTotals)
        steps = @($v.Results | ForEach-Object {
            [ordered]@{ name = $_.Name; stage = $_.Group; parent = $_.Parent; status = $_.Status; exitCode = $_.Code; seconds = $_.Seconds
                        command = $(if ($_.PSObject.Properties['Command']) { $_.Command } else { '' })
                        detail = $_.Detail; info = @($_.Info); log = $_.Log; failures = @($_.Failures) } })
    }
    [IO.File]::WriteAllText((Join-Path $v.Directory 'summary.json'), (ConvertTo-Json $json -Depth 6), $utf8)
    foreach ($name in 'summary.txt', 'summary.json', 'validation.log') {
        try { [IO.File]::WriteAllText((Join-Path $v.Latest $name), (Read-ValidationText (Join-Path $v.Directory $name)), $utf8) } catch { $null = $_ }
    }
}

function Write-ValidationReportLines([string]$State) {
    $paint = $script:Validation.Interactive -and $script:Validation.Color
    $escape = [char]27
    $lines = @(Get-ValidationReport $State 8 $false)
    for ($index = 0; $index -lt $lines.Count; $index++) {
        $line = $lines[$index]
        if ($paint) {
            if ($index -eq 0) {
                $code = switch ($State) { 'PASSED' { '32' } 'INCOMPLETE' { '33' } default { '31' } }
                $line = "$escape[1;$($code)m$line$escape[0m"
            } elseif ($line -match '^(FAILED|BLOCKED|SKIPPED) \(') {
                $code = if ($Matches[1] -eq 'FAILED') { '31' } else { '33' }
                $line = "$escape[$($code)m$line$escape[0m"
            } elseif ($line -like 'WARNING:*' -or $line -like 'COMPROMISED:*') { $line = "$escape[33m$line$escape[0m" }
        }
        [Console]::WriteLine($line)
    }
}

# Ends the run, also from a finally block after Ctrl+C: stops only this run's processes and returns 0 passed, 1 failed or
# interrupted, 2 blocked or incomplete.
function Complete-Validation([switch]$Interrupted) {
    $v = $script:Validation
    if ($v.Job) {
        Stop-NativeTree $v.Job.Process
        $null = $v.Job.Process.WaitForExit(10000)
        if ($v.Current) { Read-ValidationOutput $v.Job $v.Current }
        $v.Job = $null
    }
    if ($v.Current) {
        $step = $v.Current
        $v.Current = $null
        Complete-ValidationStep $step 'interrupted' 'the run was stopped before it ended'
    }
    $units = @(Get-ValidationUnits)
    $done = @($v.Results | Where-Object { -not $_.Parent } | ForEach-Object { $_.Name })
    $state = if ($Interrupted) { 'INTERRUPTED' }
             elseif (Get-ValidationCount $units $script:ValidationBad) { 'FAILED' }
             elseif (Get-ValidationCount $units 'blocked') { 'BLOCKED' }
             elseif (@($v.Plan | Where-Object { $done -notcontains $_ }).Count -or (Get-ValidationCount $units 'not run')) { 'INCOMPLETE' }
             else { 'PASSED' }
    $v.Closed = $true
    Write-ValidationProgress -Force
    if ($v.Interactive -and $v.Drawn) {
        $escape = [char]27
        [Console]::Out.Write("$escape[$($v.Drawn)A`r$escape[0J")
        $v.Drawn = 0
    }
    $v.Log.Dispose()
    Write-ValidationFiles $state
    New-ValidationShare $state
    if (-not $v.Verbose) {
        [Console]::WriteLine('')
        Write-ValidationReportLines $state
    } else {
        foreach ($line in @(Get-ValidationShareLines)) { [Console]::WriteLine($line) }
    }
    try { [Console]::OutputEncoding = $v.Encoding } catch { $null = $_ }
    return @{ PASSED = 0; FAILED = 1; INTERRUPTED = 1; BLOCKED = 2; INCOMPLETE = 2 }[$state]
}

function ConvertTo-ScriptArguments($Bound) {
    foreach ($key in $Bound.Keys) {
        if ($key -in 'Verbose', 'Debug') { continue }
        $value = $Bound[$key]
        if ($value -is [switch]) { if ($value) { "-$key" } continue }
        # powershell -File binds one value per name, so a list travels as one value.
        "-$key"
        @($value) -join ','
    }
}

# A test run that exits 2 reports blocked groups, not a failure of the script itself.
function Get-DefaultValidationJudge {
    return {
        param($Step, [string]$Status)
        if ($Step.Code -eq 2 -and @($script:Validation.Results | Where-Object { $_.Parent -eq $Step.Name -and $_.Status -eq 'blocked' }).Count) {
            return @{ Status = 'passed'; Detail = '' }
        }
    }
}

# A script that exits 78 after a BLOCKED: line could not run at all (missing workspace, not configured), which is not a failure.
function Get-BlockedValidationJudge {
    return {
        param($Step, [string]$Status)
        if ($Step.Code -ne 78) { return }
        $line = @(Get-Content -LiteralPath $Step.Log -Encoding UTF8 | Where-Object { $_ -like 'BLOCKED:*' } | Select-Object -First 1)
        return @{ Status = 'blocked'; Detail = $(if ($line) { $line[0] -replace '^BLOCKED:\s*', '' } else { 'the run cannot be made here' }) }
    }
}

# A test run that reports blocked groups and a script that cannot start at all are both blocked, not failed.
function Get-TestsValidationJudge {
    $groups = Get-DefaultValidationJudge
    $script = Get-BlockedValidationJudge
    return {
        param($Step, [string]$Status)
        $verdict = & $groups $Step $Status
        if ($verdict) { return $verdict }
        return (& $script $Step $Status)
    }.GetNewClosure()
}

# Runs a script of this repository as one captured step with its own run folder. Returns the run's exit code. $Finish runs
# after the step, before the run closes, so what it adds (a comparison, extra files for the share file) is part of the run.
function Invoke-CompactScript([string]$Script, $Bound, [string]$Title, [string]$Name, [string]$Group, [string]$LogName,
    [bool]$ShowVerbose = $false, [scriptblock]$Judge = $null, [string]$Root = '', [int]$Seconds = 28800, [scriptblock]$Finish = $null) {
    $shell = (Get-Process -Id $PID).Path
    $arguments = @('-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File', $Script) + @(ConvertTo-ScriptArguments $Bound)
    $command = ((@(Split-Path $Script -Leaf) + @(ConvertTo-ScriptArguments $Bound)) -join ' ')
    if (-not $Judge) { $Judge = Get-DefaultValidationJudge }
    Start-Validation $Title $command @($Name) $ShowVerbose $Root
    try {
        $step = Invoke-ValidationStep $Name $Group $shell $arguments $Seconds $LogName $Judge
        if ($Finish) {
            try { & $Finish $step } catch { $script:Validation.Log.WriteLine("[finish] $($_.Exception.Message)") }
        }
        return (Complete-Validation)
    } finally {
        if (-not $script:Validation.Closed) { $null = Complete-Validation -Interrupted }
    }
}

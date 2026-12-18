# What a benchmark run needs to say about the machine and the build it measured, so that two runs are compared only when
# they were made under the same conditions. Dot-sourced by tools\_benchmark.ps1 and tests\sdk_benchmark_environment_tests.ps1.
# Nothing here changes the machine: the affinity of this process and its children is set for the run and restored.

$script:BenchmarkEnvironmentSchema = 1

if (-not ('Crackdown.BenchmarkNative' -as [type])) {
    Add-Type -Namespace Crackdown -Name BenchmarkNative -MemberDefinition @'
[System.Runtime.InteropServices.DllImport("kernel32.dll", SetLastError = true)]
public static extern bool GetLogicalProcessorInformationEx(int relationship, System.IntPtr buffer, ref int length);
'@
}

# Reads the cores of a SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX buffer of RelationProcessorCore: the efficiency class and
# the logical processors of each core. Class 0 is the efficient one on a hybrid CPU.
function ConvertFrom-BenchmarkProcessorBuffer([byte[]]$Buffer) {
    $cores = [Collections.Generic.List[object]]::new()
    $offset = 0
    while ($offset + 8 -le $Buffer.Length) {
        $relationship = [BitConverter]::ToInt32($Buffer, $offset)
        $size = [BitConverter]::ToInt32($Buffer, $offset + 4)
        if ($size -le 0) { break }
        if ($relationship -eq 0) {
            $groups = [BitConverter]::ToUInt16($Buffer, $offset + 30)
            for ($i = 0; $i -lt $groups; $i++) {
                $at = $offset + 32 + 16 * $i
                $cores.Add([pscustomobject]@{
                        EfficiencyClass = [int]$Buffer[$offset + 9]
                        Mask = [BitConverter]::ToUInt64($Buffer, $at)
                        Group = [int][BitConverter]::ToUInt16($Buffer, $at + 8)
                    })
            }
        }
        $offset += $size
    }
    return $cores.ToArray()
}

function Get-BenchmarkProcessorBuffer {
    $length = 0
    $null = [Crackdown.BenchmarkNative]::GetLogicalProcessorInformationEx(0, [IntPtr]::Zero, [ref]$length)
    if ($length -le 0) { return [byte[]]@() }
    $memory = [Runtime.InteropServices.Marshal]::AllocHGlobal($length)
    try {
        if (-not [Crackdown.BenchmarkNative]::GetLogicalProcessorInformationEx(0, $memory, [ref]$length)) { return [byte[]]@() }
        $bytes = New-Object byte[] $length
        [Runtime.InteropServices.Marshal]::Copy($memory, $bytes, 0, $length)
        return , $bytes
    } finally { [Runtime.InteropServices.Marshal]::FreeHGlobal($memory) }
}

function Get-BenchmarkBitCount([UInt64]$Mask) {
    $count = 0
    while ($Mask) { $count += [int]($Mask -band 1); $Mask = $Mask -shr 1 }
    return $count
}

# The cores of the machine by efficiency class. Hybrid when more than one class exists; PerformanceMask then holds the
# logical processors of the highest class in processor group 0, the only group a process affinity mask can address.
function Get-BenchmarkTopology($Cores = $null) {
    if ($null -eq $Cores) { $Cores = @(ConvertFrom-BenchmarkProcessorBuffer (Get-BenchmarkProcessorBuffer)) }
    $classes = [ordered]@{}
    foreach ($core in @($Cores | Sort-Object { - $_.EfficiencyClass })) {
        $key = "$($core.EfficiencyClass)"
        if (-not $classes.Contains($key)) { $classes[$key] = [pscustomobject]@{ Cores = 0; Logical = 0 } }
        $classes[$key].Cores++
        $classes[$key].Logical += Get-BenchmarkBitCount $core.Mask
    }
    $top = @($Cores | Sort-Object { - $_.EfficiencyClass } | Select-Object -First 1)
    $performance = [UInt64]0
    if ($top.Count) {
        foreach ($core in @($Cores | Where-Object { $_.EfficiencyClass -eq $top[0].EfficiencyClass -and $_.Group -eq 0 })) { $performance = $performance -bor $core.Mask }
    }
    $groups = @($Cores | ForEach-Object { $_.Group } | Sort-Object -Unique).Count
    $logical = 0
    foreach ($class in $classes.Values) { $logical += $class.Logical }
    $parts = @($classes.Keys | ForEach-Object { 'class {0}: {1} cores, {2} threads' -f $_, $classes[$_].Cores, $classes[$_].Logical })
    return [pscustomobject]@{
        Cores = @($Cores).Count
        Logical = $logical
        Hybrid = ($classes.Count -gt 1)
        PerformanceMask = $performance
        Groups = $groups
        Description = $(if ($parts.Count) { $parts -join '; ' } else { 'unknown' })
    }
}

# What -Affinity means on this machine. Auto pins a hybrid CPU to its performance cores and leaves any other alone;
# PCores asks for it and says so when there is nothing to pin; None never pins.
function Get-BenchmarkAffinityPlan([string]$Mode, $Topology) {
    $plan = [pscustomobject]@{ Mode = $Mode; Mask = [UInt64]0; Apply = $false; Reason = '' }
    if ($Mode -eq 'None') { $plan.Reason = 'not requested'; return $plan }
    if (-not $Topology.Hybrid) { $plan.Reason = 'the CPU has one kind of core'; return $plan }
    if ($Topology.Groups -gt 1) { $plan.Reason = 'more than one processor group'; return $plan }
    if (-not $Topology.PerformanceMask) { $plan.Reason = 'no performance cores found'; return $plan }
    $plan.Mask = $Topology.PerformanceMask
    $plan.Apply = $true
    $plan.Reason = 'performance cores'
    return $plan
}

function Format-BenchmarkAffinity($Plan, $Applied) {
    if ($Applied) { return ('performance cores 0x{0:X}' -f $Plan.Mask) }
    return 'none'
}

# Pins this process, and so the tools it starts, to $Mask. Returns what to give Restore-BenchmarkAffinity.
function Set-BenchmarkAffinity([UInt64]$Mask) {
    $process = [Diagnostics.Process]::GetCurrentProcess()
    $previous = $process.ProcessorAffinity
    $process.ProcessorAffinity = [IntPtr][BitConverter]::ToInt64([BitConverter]::GetBytes($Mask), 0)
    return $previous
}

function Restore-BenchmarkAffinity($Previous) {
    if ($null -ne $Previous) { [Diagnostics.Process]::GetCurrentProcess().ProcessorAffinity = $Previous }
}

# --- The build ---------------------------------------------------------------------------------------------------

$script:BenchmarkOptimizationToken = '^(-O[0-3sgz]?|/O\w+|-DNDEBUG|-g|-march=\S+|-mtune=\S+|-ffp-model=\S+|-flto\S*|-fsanitize\S*|-fno-omit-frame-pointer|-fprofile\S*)$'
$script:BenchmarkInstrumentation = 'TRACY_ENABLE|REXGLUE_ENABLE_PROFILING|REXGLUE_ENABLE_PERF_COUNTERS|REXGLUE_ENABLE_SANITIZERS|_DEBUG'
$script:BenchmarkCopyDefinitions = '^-D(REX_BUILDING_\w+|STB_IMAGE_STATIC)$'

# A compile flag text without what depends on the build folder: the path prefix map and the precompiled header files.
function ConvertTo-BenchmarkFlags([string]$Flags) {
    $text = $Flags -replace '-ffile-prefix-map=\S+', '' -replace '-Xclang -include-pch -Xclang \S+', '' -replace '-Xclang -include -Xclang \S+', '' `
        -replace '-fprofile-use=\S*[/\\]([^/\\\s]+)', '-fprofile-use=$1'
    return (($text -split '\s+' | Where-Object { $_ }) -join ' ')
}

# What a copy's flags add (+) and lose (-) against its original, one entry per flag; a pure reordering is shown as such.
function Get-BenchmarkFlagDifference([string]$Original, [string]$Copy) {
    $before = $Original -split ' '
    $after = $Copy -split ' '
    $added = @($after | Where-Object { $before -notcontains $_ } | ForEach-Object { "+$_" })
    $lost = @($before | Where-Object { $after -notcontains $_ } | ForEach-Object { "-$_" })
    $changes = $added + $lost
    if ($changes.Count) { return ($changes -join ' ') }
    return 'same flags in another order'
}

# The compile commands of one configuration, from the lines of its ninja file: one entry per object file with the target it
# belongs to, its flags and its definitions. The objects of a precompiled header are not part of the code.
function Read-BenchmarkCompileCommands([string[]]$Lines, [string]$Config) {
    $commands = [Collections.Generic.List[object]]::new()
    $current = $null
    foreach ($line in $Lines) {
        if ($line -match '^build (?<out>\S+): CXX_COMPILER__(?<target>.+?)_unscanned_(?<config>\w+) (?<source>\S+)') {
            $current = $null
            if ($Matches['config'] -ne $Config -or $Matches['out'] -like '*.pch') { continue }
            $current = [pscustomobject]@{ Target = $Matches['target']; Source = $Matches['source']; Flags = ''; Defines = '' }
            $commands.Add($current)
        } elseif ($line -match '^build ') { $current = $null }
        elseif ($current -and $line -match '^  FLAGS = (?<value>.*)$') { $current.Flags = ConvertTo-BenchmarkFlags $Matches['value'] }
        elseif ($current -and $line -match '^  DEFINES = (?<value>.*)$') { $current.Defines = (($Matches['value'] -split '\s+' | Where-Object { $_ }) -join ' ') }
        elseif (-not $line) { $current = $null }
    }
    return $commands.ToArray()
}

# What the compile of a run was, from the lines of the configuration's ninja file: the optimisation tokens, a hash of every
# distinct (target, flags, definitions), the instrumentation switched on, and whether each copy of an object library
# (<name>-monolithic) is compiled like its original, apart from the macros that make it the owner of its imports.
function Get-BenchmarkBuildIdentity([string[]]$Lines, [string]$Config = 'Release') {
    $commands = @(Read-BenchmarkCompileCommands $Lines $Config)
    $problems = [Collections.Generic.List[string]]::new()
    if ($commands.Count -eq 0) { $problems.Add("no compile commands for $Config were found") }
    $tokens = @($commands | ForEach-Object { $_.Flags -split ' ' } | Where-Object { $_ -match $script:BenchmarkOptimizationToken } | Sort-Object -Unique)
    # Tracy's own library is built with its switch on; the SDK code that calls it is not.
    $everything = @($commands | Where-Object { $_.Target -ne 'TracyClient' } | ForEach-Object { ($_.Flags -split ' ') + ($_.Defines -split ' ') } | Where-Object { $_ })
    $specialized = @($commands | Where-Object { $_.Flags -match '-flto|-fprofile-use' } | ForEach-Object { $_.Target } | Sort-Object -Unique)
    $instrumentation = @($everything | Where-Object { $_ -match "^-D($script:BenchmarkInstrumentation)(=|$)" -or $_ -like '-fsanitize*' } | Sort-Object -Unique)
    $distinct = @($commands | ForEach-Object { "$($_.Target)|$($_.Flags)|$($_.Defines)" } | Sort-Object -Unique)
    $sha = [Security.Cryptography.SHA256]::Create()
    try { $hash = ([BitConverter]::ToString($sha.ComputeHash([Text.Encoding]::UTF8.GetBytes($distinct -join "`n"))) -replace '-', '').Substring(0, 12) } finally { $sha.Dispose() }

    $byTarget = @{}
    foreach ($command in $commands) {
        if (-not $byTarget.ContainsKey($command.Target)) { $byTarget[$command.Target] = @{} }
        $byTarget[$command.Target][$command.Source] = $command
    }
    $copies = 0
    foreach ($target in @($byTarget.Keys | Where-Object { $_ -like '*-monolithic' } | Sort-Object)) {
        $original = $target.Substring(0, $target.Length - '-monolithic'.Length)
        if (-not $byTarget.ContainsKey($original)) { $problems.Add("$target has no original $original in the build"); continue }
        $copies++
        foreach ($source in $byTarget[$target].Keys) {
            $copy = $byTarget[$target][$source]
            if (-not $byTarget[$original].ContainsKey($source)) { $problems.Add("$target compiles $(Split-Path $source -Leaf), which $original does not"); continue }
            $base = $byTarget[$original][$source]
            if ($copy.Flags -ne $base.Flags) { $problems.Add("$target compiles $(Split-Path $source -Leaf) with other flags than $original ($(Get-BenchmarkFlagDifference $base.Flags $copy.Flags))"); continue }
            $extra = @($copy.Defines -split ' ' | Where-Object { $_ -and (($base.Defines -split ' ') -notcontains $_) })
            $lost = @($base.Defines -split ' ' | Where-Object { $_ -and (($copy.Defines -split ' ') -notcontains $_) })
            $others = @($extra | Where-Object { $_ -notmatch $script:BenchmarkCopyDefinitions })
            if ($others.Count -or $lost.Count) {
                $problems.Add("$target compiles $(Split-Path $source -Leaf) with other definitions than $original ($((@($others) + @($lost | ForEach-Object { "-$_" })) -join ' '))")
            }
        }
        foreach ($source in $byTarget[$original].Keys) {
            if (-not $byTarget[$target].ContainsKey($source) -and $target -notmatch 'rexui') { $problems.Add("$target does not compile $(Split-Path $source -Leaf), which $original does") }
        }
    }
    return [pscustomobject]@{
        Config = $Config
        Optimization = ($tokens -join ' ')
        FlagsHash = $hash
        Instrumentation = ($instrumentation -join ' ')
        Specialized = ($specialized -join ' ')
        Commands = $commands.Count
        Targets = $byTarget.Count
        Copies = $copies
        Equivalent = ($problems.Count -eq 0)
        Problems = $problems.ToArray()
    }
}

# The file that holds the compile commands of a configuration in the SDK build folder (Ninja Multi-Config on Windows, a
# single-configuration Ninja build.ninja on Linux).
function Get-BenchmarkNinjaPath([string]$Tree, [string]$Config) {
    foreach ($candidate in @((Join-Path $Tree "CMakeFiles\impl-$Config.ninja"), (Join-Path $Tree 'build.ninja'))) {
        if (Test-Path -LiteralPath $candidate -PathType Leaf) { return $candidate }
    }
    return ''
}

function Get-BenchmarkBuildIdentityOfTree([string]$Tree, [string]$Config = 'Release') {
    $path = Get-BenchmarkNinjaPath $Tree $Config
    if (-not $path) { return $null }
    return Get-BenchmarkBuildIdentity ([IO.File]::ReadAllLines($path)) $Config
}

# --- The machine -------------------------------------------------------------------------------------------------

function Get-BenchmarkPowerPlan {
    try {
        $line = @(& powercfg /getactivescheme 2>$null | Where-Object { $_ })[0]
        if ($line -match '\((?<name>[^)]+)\)\s*$') { return $Matches['name'] }
        if ($line) { return "$line".Trim() }
    } catch { $null = $_ }
    return 'unknown'
}

function Get-BenchmarkClock {
    try {
        $cpu = @(Get-CimInstance -ClassName Win32_Processor -ErrorAction Stop | Select-Object -First 1)[0]
        return [pscustomobject]@{ Current = [int]$cpu.CurrentClockSpeed; Max = [int]$cpu.MaxClockSpeed; Load = [int]$cpu.LoadPercentage }
    } catch { return [pscustomobject]@{ Current = 0; Max = 0; Load = -1 } }
}

# The programs using the most processor in a second, by their share of one logical processor, without this process tree.
function Get-BenchmarkBusyProcesses([int]$Count = 5) {
    $own = $PID
    $first = @{}
    foreach ($process in [Diagnostics.Process]::GetProcesses()) {
        try { $first[$process.Id] = [pscustomobject]@{ Name = $process.ProcessName; Time = $process.TotalProcessorTime.TotalMilliseconds } } catch { $null = $_ }
    }
    Start-Sleep -Milliseconds 1000
    $busy = foreach ($process in [Diagnostics.Process]::GetProcesses()) {
        try {
            if ($process.Id -eq $own -or -not $first.ContainsKey($process.Id)) { continue }
            $delta = $process.TotalProcessorTime.TotalMilliseconds - $first[$process.Id].Time
            if ($delta -gt 20) { [pscustomobject]@{ Name = $process.ProcessName; Percent = [Math]::Round($delta / 10, 0) } }
        } catch { $null = $_ }
    }
    return @($busy | Sort-Object Percent -Descending | Select-Object -First $Count | ForEach-Object { '{0} {1}%' -f $_.Name, $_.Percent })
}

# Get-ItemProperty fails on this key (a binary value in it cannot be converted), so the one value is read directly.
function Get-BenchmarkCpuName {
    try {
        $name = "$([Microsoft.Win32.Registry]::GetValue('HKEY_LOCAL_MACHINE\HARDWARE\DESCRIPTION\System\CentralProcessor\0', 'ProcessorNameString', ''))" -replace '\s+', ' '
        if ($name.Trim()) { return $name.Trim() }
        return "$(@(Get-CimInstance -ClassName Win32_Processor -ErrorAction Stop | Select-Object -First 1)[0].Name)".Trim() -replace '\s+', ' '
    } catch { return 'unknown' }
}

# The conditions of a run as a flat record, written beside the CSV. The fields the comparison checks are named as it reads
# them (sdk-benchmark-compare.ps1, Get-SdkBenchmarkEnvironmentFindings).
function New-BenchmarkEnvironment($Info, $Topology, $Plan, [bool]$AffinityApplied, $Identity, [string]$Filter, [int]$Repeat) {
    $clock = Get-BenchmarkClock
    $busy = @(Get-BenchmarkBusyProcesses)
    $cache = Join-Path $Info.Tree 'CMakeCache.txt'
    $priority = 'high'
    if (Test-Path -LiteralPath $cache -PathType Leaf) {
        $line = @(Select-String -LiteralPath $cache -Pattern '^REXTEST_BENCHMARK_HIGH_PRIORITY:BOOL=(\w+)' | Select-Object -First 1)
        if ($line.Count -and $line[0].Matches[0].Groups[1].Value -in 'OFF', '0', 'FALSE', 'NO') { $priority = 'normal' }
    }
    return [ordered]@{
        schema = $script:BenchmarkEnvironmentSchema
        started_utc = [datetime]::UtcNow.ToString('o')
        finished_utc = ''
        host = $env:COMPUTERNAME
        os = [Environment]::OSVersion.VersionString
        cpu = Get-BenchmarkCpuName
        logical_cores = [Environment]::ProcessorCount
        topology = $Topology.Description
        affinity = (Format-BenchmarkAffinity $Plan $AffinityApplied)
        affinity_reason = $Plan.Reason
        priority = $priority
        power_plan = Get-BenchmarkPowerPlan
        mhz_start = $clock.Current
        mhz_end = 0
        mhz_max = $clock.Max
        load_percent_start = $clock.Load
        busy_processes_start = $busy
        sdk_version = $Info.SdkVersion
        sdk_commit = $Info.Commit
        patch_fingerprint = $Info.Series
        config = 'Release'
        optimization = $(if ($Identity) { $Identity.Optimization } else { '' })
        flags_hash = $(if ($Identity) { $Identity.FlagsHash } else { '' })
        instrumentation = $(if ($Identity) { $Identity.Instrumentation } else { '' })
        lto_or_pgo_targets = $(if ($Identity) { $Identity.Specialized } else { '' })
        harness_equivalent = $(if ($Identity) { $Identity.Equivalent } else { $null })
        harness_problems = $(if ($Identity) { @($Identity.Problems) } else { @() })
        filter = $Filter
        repeat = $Repeat
        seed = ''
        order = 'random per run (Catch2 seed); the CSV rows follow that order'
        samples = 0
        compiler = ''
        csv = ''
        xml = ''
    }
}

function Complete-BenchmarkEnvironment($Environment, [string]$Csv, [string]$Xml) {
    $clock = Get-BenchmarkClock
    $Environment['finished_utc'] = [datetime]::UtcNow.ToString('o')
    $Environment['mhz_end'] = $clock.Current
    $Environment['csv'] = Split-Path $Csv -Leaf
    if ($Xml -and (Test-Path -LiteralPath $Xml -PathType Leaf)) {
        $Environment['xml'] = Split-Path $Xml -Leaf
        $head = @(Get-Content -LiteralPath $Xml -TotalCount 3 -Encoding UTF8) -join "`n"
        if ($head -match 'rng-seed="(\d+)"') { $Environment['seed'] = $Matches[1] }
    }
    $first = @(Import-Csv -LiteralPath $Csv | Select-Object -First 1)
    if ($first.Count) {
        $Environment['samples'] = [int]$first[0].samples
        $Environment['compiler'] = "$($first[0].compiler)"
    }
}

function Write-BenchmarkEnvironment($Environment, [string]$Path) {
    $json = $Environment | ConvertTo-Json -Depth 4
    [IO.File]::WriteAllText($Path, $json, (New-Object Text.UTF8Encoding($false)))
}

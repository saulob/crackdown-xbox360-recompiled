# Helpers shared by build.ps1, codegen.ps1 and the ReXGlue runtime scripts.

function Get-FileSha256([string]$Path) {
    return (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash
}

function Get-TextSha256([string]$Text) {
    $sha = [Security.Cryptography.SHA256]::Create()
    try { return [BitConverter]::ToString($sha.ComputeHash([Text.Encoding]::UTF8.GetBytes($Text))) -replace '-', '' }
    finally { $sha.Dispose() }
}

function Get-NormalizedPath([string]$Path) {
    return [IO.Path]::GetFullPath($Path).TrimEnd('\')
}

function Test-SamePath([string]$Path, [string]$Other) {
    return [bool]$Path -and [bool]$Other -and ((Get-NormalizedPath $Path) -eq (Get-NormalizedPath $Other))
}

function Test-PathUnder([string]$Path, [string]$Folder) {
    return [bool]$Path -and [bool]$Folder -and
        (Get-NormalizedPath $Path).StartsWith((Get-NormalizedPath $Folder) + '\', [StringComparison]::OrdinalIgnoreCase)
}

function Test-SameFileContent([string]$Path, [string]$Other) {
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf) -or -not (Test-Path -LiteralPath $Other -PathType Leaf)) { return $false }
    if ((Get-Item -LiteralPath $Path).Length -ne (Get-Item -LiteralPath $Other).Length) { return $false }
    return [System.Linq.Enumerable]::SequenceEqual([IO.File]::ReadAllBytes($Path), [IO.File]::ReadAllBytes($Other))
}

# Ensures a replaced file's mtime advances to a later whole second so PCH and Ninja detect the change.
function Get-ChangedFileTime([string]$Existing) {
    $now = [DateTime]::UtcNow
    if (Test-Path -LiteralPath $Existing -PathType Leaf) {
        $previous = (Get-Item -LiteralPath $Existing).LastWriteTimeUtc
        $next = [DateTime]::new($previous.Ticks - ($previous.Ticks % [TimeSpan]::TicksPerSecond), [DateTimeKind]::Utc).AddSeconds(1)
        if ($next -gt $now) { return $next }
    }
    return $now
}

function Copy-IfChanged([string]$Source, [string]$Target) {
    if (Test-SameFileContent $Source $Target) { return $false }
    $time = Get-ChangedFileTime $Target
    $parent = Split-Path -Parent $Target
    if ($parent) { New-Item -ItemType Directory -Force -Path $parent | Out-Null }
    Copy-Item -LiteralPath $Source -Destination $Target -Force
    (Get-Item -LiteralPath $Target).LastWriteTimeUtc = $time
    return $true
}

function Sync-TreeIfChanged([string]$From, [string]$To, [string[]]$Roots) {
    $written = New-Object System.Collections.Generic.List[string]
    $removed = New-Object System.Collections.Generic.List[string]
    foreach ($root in $Roots) {
        $source = Join-Path $From $root
        $target = Join-Path $To $root
        $wanted = @{}
        if (Test-Path -LiteralPath $source -PathType Leaf) {
            $wanted[$root] = $source
        } elseif (Test-Path -LiteralPath $source -PathType Container) {
            $prefix = (Get-NormalizedPath $From) + '\'
            foreach ($file in Get-ChildItem -LiteralPath $source -Recurse -File -Force) { $wanted[$file.FullName.Substring($prefix.Length)] = $file.FullName }
        }
        foreach ($relative in $wanted.Keys) {
            if (Copy-IfChanged $wanted[$relative] (Join-Path $To $relative)) { $written.Add($relative) }
        }
        if (Test-Path -LiteralPath $target -PathType Container) {
            $prefix = (Get-NormalizedPath $To) + '\'
            foreach ($file in Get-ChildItem -LiteralPath $target -Recurse -File -Force) {
                $relative = $file.FullName.Substring($prefix.Length)
                if (-not $wanted.ContainsKey($relative)) { Remove-Item -LiteralPath $file.FullName -Force; $removed.Add($relative) }
            }
        } elseif ((Test-Path -LiteralPath $target -PathType Leaf) -and -not $wanted.ContainsKey($root)) {
            Remove-Item -LiteralPath $target -Force
            $removed.Add($root)
        }
    }
    return [pscustomobject]@{ Written = $written.ToArray(); Removed = $removed.ToArray() }
}

$script:MaxAutoBuildJobs = 8
$script:LowMemoryThresholdMB = 4096
$script:ReserveMemoryMB = 2048
$script:MemoryPerBuildJobMB = 1536

function Get-AvailableMemoryMB {
    try {
        if (-not ('CrackdownNativeMemory' -as [type])) {
            Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class CrackdownNativeMemory {
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Auto)]
    public class MEMORYSTATUSEX {
        public uint dwLength = (uint)Marshal.SizeOf(typeof(MEMORYSTATUSEX));
        public uint dwMemoryLoad;
        public ulong ullTotalPhys;
        public ulong ullAvailPhys;
        public ulong ullTotalPageFile;
        public ulong ullAvailPageFile;
        public ulong ullTotalVirtual;
        public ulong ullAvailVirtual;
        public ulong ullAvailExtendedVirtual;
    }
    [DllImport("kernel32.dll", CharSet = CharSet.Auto, SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    public static extern bool GlobalMemoryStatusEx([In, Out] MEMORYSTATUSEX lpBuffer);
    public static long GetAvailableMB() {
        var status = new MEMORYSTATUSEX();
        if (!GlobalMemoryStatusEx(status)) return -1;
        return (long)(status.ullAvailPhys / (1024UL * 1024UL));
    }
}
'@ -ErrorAction Stop
        }
        $mb = [CrackdownNativeMemory]::GetAvailableMB()
        if ($mb -gt 0) { return [long]$mb }
    } catch { $null = $_ }
    try {
        $os = Get-CimInstance -ClassName Win32_OperatingSystem -ErrorAction Stop
        if ($os -and $os.FreePhysicalMemory -gt 0) { return [long][Math]::Floor($os.FreePhysicalMemory / 1024.0) }
    } catch { $null = $_ }
    return $null
}

function Get-BuildJobLimit(
    [int]$RequestedJobs = 0,
    $AvailableMemoryMB = $null,
    [int]$CpuCount = 0,
    [string]$EnvOverride = '',
    [switch]$Sequential
) {
    if ($CpuCount -le 0) { $CpuCount = [Math]::Max(1, [Environment]::ProcessorCount) }
    if ($Sequential) {
        return [pscustomobject]@{ Jobs = 1; Source = 'sequential'; AvailableMemoryMB = $AvailableMemoryMB; CpuCount = $CpuCount }
    }
    if ($RequestedJobs -gt 0) {
        return [pscustomobject]@{ Jobs = $RequestedJobs; Source = 'cli'; AvailableMemoryMB = $AvailableMemoryMB; CpuCount = $CpuCount }
    }
    if (-not [string]::IsNullOrWhiteSpace($EnvOverride)) {
        $parsed = 0
        if ([int]::TryParse($EnvOverride.Trim(), [ref]$parsed) -and $parsed -gt 0) {
            return [pscustomobject]@{ Jobs = $parsed; Source = 'env'; AvailableMemoryMB = $AvailableMemoryMB; CpuCount = $CpuCount }
        }
    }
    if ($null -eq $AvailableMemoryMB -or [double]$AvailableMemoryMB -le 0) {
        $fallback = [Math]::Max(1, [Math]::Min(2, $CpuCount))
        return [pscustomobject]@{ Jobs = $fallback; Source = 'fallback'; AvailableMemoryMB = $null; CpuCount = $CpuCount }
    }
    $avail = [double]$AvailableMemoryMB
    if ($avail -lt $script:LowMemoryThresholdMB) {
        return [pscustomobject]@{ Jobs = 1; Source = 'low-memory'; AvailableMemoryMB = [long]$avail; CpuCount = $CpuCount }
    }
    $cpuCap = [Math]::Max(1, [Math]::Min($script:MaxAutoBuildJobs, [int][Math]::Floor($CpuCount / 2)))
    $memJobs = [Math]::Max(1, [int][Math]::Floor(($avail - $script:ReserveMemoryMB) / $script:MemoryPerBuildJobMB))
    $jobs = [Math]::Max(1, [Math]::Min($cpuCap, $memJobs))
    return [pscustomobject]@{ Jobs = $jobs; Source = 'memory-aware'; AvailableMemoryMB = [long]$avail; CpuCount = $CpuCount }
}

# NNNN-name.patch applies on every platform, NNNN-name.windows.patch only on Windows and NNNN-name.linux.patch only
# on Linux. The numbers are unique, so the order is unambiguous.
$PatchNamePattern = '^(?<number>[0-9]{4})-[a-z0-9]+(-[a-z0-9]+)*(\.(?<platform>windows|linux))?\.patch$'

# The patches in $PatchDir that apply on $Platform, in ordinal name order. The folder holds only baseline.env and
# *.patch files.
function Get-PlatformPatches([string]$PatchDir, [string]$Platform) {
    $stack = Split-Path $PatchDir -Leaf
    $entries = @(Get-ChildItem -LiteralPath $PatchDir -Force)
    $unexpected = @($entries | Where-Object { $_.PSIsContainer -or ($_.Name -ne 'baseline.env' -and $_.Extension -ne '.patch') })
    if ($unexpected.Count) {
        throw "patches\$stack may hold only baseline.env and *.patch files: $(($unexpected | ForEach-Object { $_.Name }) -join ', ')"
    }
    $selected = @{}
    $numbers = @{}
    foreach ($file in @($entries | Where-Object { $_.Extension -eq '.patch' })) {
        if ($file.Name -notmatch $PatchNamePattern) { throw "patches\$stack\$($file.Name) is not named NNNN-name[.windows|.linux].patch" }
        $number = $Matches['number']
        if ($numbers.ContainsKey($number)) { throw "patches\$stack\$($file.Name) and $($numbers[$number]) share the number $number" }
        $numbers[$number] = $file.Name
        if ($Matches['platform'] -and $Matches['platform'] -ne $Platform) { continue }
        $selected[$file.Name] = $file
    }
    $names = [string[]]@($selected.Keys)
    [Array]::Sort($names, [StringComparer]::Ordinal)
    return @($names | ForEach-Object { [pscustomobject]@{ Name = $_; Path = $selected[$_].FullName } })
}


# KEY=VALUE lines in file order.
function Read-KeyValueFile([string]$Path) {
    $values = [ordered]@{}
    foreach ($line in [IO.File]::ReadAllLines($Path)) {
        if ($line -match '^\s*([A-Za-z0-9_./-]+)\s*=\s*(.*?)\s*$') { $values[$Matches[1]] = $Matches[2] }
    }
    return $values
}

# The keys added, changed or removed between two name/value sets.
function Get-ValueChanges($Old, $New) {
    $changes = @()
    foreach ($key in $New.Keys) {
        if (-not $Old.Contains($key)) { $changes += "$key added" }
        elseif ($Old[$key] -ne $New[$key]) { $changes += "$key changed" }
    }
    foreach ($key in $Old.Keys) {
        if (-not $New.Contains($key)) { $changes += "$key removed" }
    }
    return $changes
}

$MinimumWindowsClangMajor = 22

# The major version in a 'clang version X.Y.Z' banner, or 0 when there is none.
function Get-ClangMajorVersion([string]$Banner) {
    if ($Banner -match 'clang version (\d+)\.') { return [int]$Matches[1] }
    return 0
}

function Get-BuildToolchain {
    if (($env:PATHEXT -split ';') -notcontains '.EXE') {
        $env:PATHEXT = ".EXE;$env:PATHEXT"
        Write-Host 'Windows build environment: restored .EXE in PATHEXT.'
    }
    if ($script:BuildToolchain) { return $script:BuildToolchain }
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (-not (Test-Path -LiteralPath $vswhere)) { throw 'Visual Studio Installer (vswhere.exe) not found.' }
    $query = @('-latest', '-products', '*', '-requires', 'Microsoft.VisualStudio.Component.VC.Tools.x86.x64',
        'Microsoft.VisualStudio.Component.VC.Llvm.Clang')
    $vsRoot = "$(& $vswhere @query -property installationPath)".Trim()
    if (-not $vsRoot) { throw 'Visual Studio with the C++ x64 tools and C++ Clang tools is required.' }
    $vsVersion = "$(& $vswhere @query -property installationVersion)".Trim()
    $llvm = Join-Path $vsRoot 'VC\Tools\Llvm\x64\bin'
    $toolchain = @{
        VsDevCmd = Join-Path $vsRoot 'Common7\Tools\VsDevCmd.bat'
        LlvmBin  = $llvm
        Clang    = Join-Path $llvm 'clang.exe'
        ClangXX  = Join-Path $llvm 'clang++.exe'
        LldLink  = Join-Path $llvm 'lld-link.exe'
        CMake    = Join-Path $vsRoot 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
        Ninja    = Join-Path $vsRoot 'Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe'
    }
    foreach ($tool in @($toolchain.VsDevCmd, $toolchain.Clang, $toolchain.ClangXX, $toolchain.LldLink, $toolchain.CMake, $toolchain.Ninja)) {
        if (-not (Test-Path -LiteralPath $tool)) { throw "Required tool not found: $tool" }
    }
    $clangVersion = "$(& $toolchain.ClangXX --version | Select-Object -First 1)".Trim()
    $clangMajor = Get-ClangMajorVersion $clangVersion
    if ($clangMajor -lt $MinimumWindowsClangMajor) {
        throw "ReXGlue needs Clang $MinimumWindowsClangMajor or newer on Windows; Visual Studio's C++ Clang tools report '$clangVersion'. Update them in the Visual Studio Installer."
    }
    $lldVersion = "$(& $toolchain.LldLink --version | Select-Object -First 1)".Trim()
    $toolchain.Id = "Visual Studio $vsVersion; $clangVersion; $lldVersion"
    $script:BuildToolchain = $toolchain
    return $toolchain
}

function Save-BuildEnvironment {
    return [Environment]::GetEnvironmentVariables()
}

function Restore-BuildEnvironment($Saved) {
    foreach ($name in @([Environment]::GetEnvironmentVariables().Keys)) {
        if (-not $Saved.Contains($name)) { Remove-Item -LiteralPath "Env:$name" -ErrorAction SilentlyContinue }
    }
    foreach ($name in $Saved.Keys) { Set-Item -LiteralPath "Env:$name" -Value $Saved[$name] }
}

function Join-PathEntries([string[]]$Lists) {
    $seen = [System.Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    $kept = foreach ($entry in ($Lists -join ';') -split ';') {
        if ($entry -and $seen.Add($entry.TrimEnd('\'))) { $entry }
    }
    return $kept -join ';'
}

function Import-BuildEnvironment($Toolchain) {
    # Keep MSYS2's gcc, cmake and ninja out of the build.
    $userPath = (($env:PATH -split ';') | Where-Object { $_ -and $_ -notmatch '\\msys64\\' -and $_ -notmatch '^C:\\msys64' }) -join ';'
    # VsDevCmd prepends to PATH inside one cmd line, which cmd rejects ("The input line is too long") once PATH is long,
    # and it calls vswhere.exe by bare name. It runs with a minimal PATH and the caller's entries are appended after it.
    $system32 = Join-Path $env:SystemRoot 'System32'
    $env:PATH = "$system32;$env:SystemRoot;$(Join-Path $system32 'Wbem');$(Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer')"
    foreach ($line in (cmd.exe /c "`"$($Toolchain.VsDevCmd)`" -arch=x64 -host_arch=x64 -no_logo >nul && set")) {
        if ($line -match '^([^=]+)=(.*)$') { Set-Item -Path "Env:$($Matches[1])" -Value $Matches[2] }
    }
    $env:PATH = Join-PathEntries @($env:PATH, $userPath)
    if (-not $env:VCToolsVersion) { throw 'VsDevCmd.bat did not set up the x64 environment' }
    $env:PATH = "$($Toolchain.LlvmBin);$(Split-Path $Toolchain.CMake);$(Split-Path $Toolchain.Ninja);$env:PATH"
    $env:CC = $Toolchain.Clang
    $env:CXX = $Toolchain.ClangXX
}

# rc.exe finds the Windows SDK headers only through INCLUDE (RC1015 otherwise); empty means Import-BuildEnvironment ran.
function Get-ResourceCompilerEnvironmentProblems {
    $folders = @("$env:INCLUDE" -split ';' | Where-Object { $_ })
    if (-not $folders.Count) { return @('INCLUDE is empty: the Visual Studio environment is not loaded') }
    $problems = @()
    if (-not ($folders | Where-Object { Test-Path -LiteralPath (Join-Path $_ 'winresrc.h') -PathType Leaf })) {
        $problems += 'no folder in INCLUDE holds winresrc.h (the Windows SDK um headers)'
    }
    if (-not (Get-Command rc.exe -CommandType Application -ErrorAction SilentlyContinue)) { $problems += 'rc.exe is not on PATH' }
    return $problems
}

# Tools a configure took from MSYS2 because it ran without Import-BuildEnvironment.
function Get-CMakeCacheMsysEntries($Cache) {
    return @($Cache.Keys | Sort-Object | Where-Object { "$($Cache[$_])" -match '(?i)[\\/]msys(32|64)[\\/]' } | ForEach-Object { "$_=$($Cache[$_])" })
}

function Read-CMakeCache([string]$BuildDir) {
    $entries = @{}
    $path = Join-Path $BuildDir 'CMakeCache.txt'
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { return $entries }
    foreach ($line in [IO.File]::ReadAllLines($path)) {
        if ($line -match '^([^/#:=]+):[A-Z]+=(.*)$') { $entries[$Matches[1]] = $Matches[2] }
    }
    return $entries
}

# Why an existing CMake cache cannot be reused for this configuration and SDK; an empty list means it can.
function Get-CMakeCacheProblems($Cache, [string]$Config, $Toolchain, [string]$SdkRoot) {
    $problems = @()
    if ($Cache['CMAKE_BUILD_TYPE'] -ne $Config) { $problems += "CMAKE_BUILD_TYPE is '$($Cache['CMAKE_BUILD_TYPE'])', not $Config" }
    if (-not (Test-SamePath $Cache['CMAKE_CXX_COMPILER'] $Toolchain.ClangXX)) { $problems += "CMAKE_CXX_COMPILER is '$($Cache['CMAKE_CXX_COMPILER'])'" }
    if (-not (Test-SamePath $Cache['CMAKE_LINKER'] $Toolchain.LldLink)) { $problems += "CMAKE_LINKER is '$($Cache['CMAKE_LINKER'])'" }
    foreach ($name in 'rexglue_DIR', 'fmt_DIR', 'spdlog_DIR', 'SDL3_DIR', 'utf8cpp_DIR') {
        if ($Cache.ContainsKey($name) -and -not (Test-PathUnder $Cache[$name] $SdkRoot)) {
            $problems += "$name is outside tools\rexglue: $($Cache[$name])"
        }
    }
    return $problems
}

# The folder -Clean may empty: strictly inside the repository, reached without a link, and a CMake build tree or empty.
function Assert-CleanableBuildDir([string]$BuildDir, [string]$RepoRoot) {
    if (-not $BuildDir -or -not $BuildDir.Trim()) { throw 'Refusing to clean an empty path' }
    $full = Get-NormalizedPath $BuildDir
    if (-not (Test-PathUnder $full $RepoRoot)) { throw "Refusing to clean $full`: it is not a folder inside the repository" }
    $top = $full.Substring((Get-NormalizedPath $RepoRoot).Length + 1).Split('\')[0]
    if ($top -in '.git', '.claude') { throw "Refusing to clean $full`: $top is protected" }
    for ($dir = $full; (Test-PathUnder $dir $RepoRoot); $dir = [IO.Path]::GetDirectoryName($dir)) {
        $item = Get-Item -LiteralPath $dir -Force -ErrorAction SilentlyContinue
        if ($item -and ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw "Refusing to clean $full`: $dir is a link" }
    }
    $left = @(Get-ChildItem -LiteralPath $full -Force | Where-Object { $_.Name -ne 'user_data' })
    if ($left.Count -and -not (@($left.Name) -match '^(CMakeCache\.txt|CMakeFiles|build\.ninja)$')) { throw "Refusing to clean $full`: it is not a CMake build folder" }
    return $full
}

# True when the generated Ninja graph runs ReXGlue codegen.
function Test-BuildGraphRunsCodegen([string]$BuildDir) {
    $ninja = Join-Path $BuildDir 'build.ninja'
    return (Test-Path -LiteralPath $ninja -PathType Leaf) -and
        [bool](Select-String -LiteralPath $ninja -Pattern 'rexglue(\.exe)?["'']?\s+codegen\b' -Quiet)
}

. (Join-Path $PSScriptRoot 'sdk-workspace.ps1')

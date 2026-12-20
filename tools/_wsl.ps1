# Runs the repository's Bash scripts in a WSL distribution that fits them, so no command needs wsl.exe, a distribution name,
# a user, a Linux path or an environment variable. The Bash scripts keep all the Linux logic; this file only chooses the
# distribution, converts the checkout path and passes arguments through unchanged.
#
# CRACKDOWN_WSL_DISTRO (optional) names the distribution to use; it must still pass the checks below.

$script:WslRequiredTools = @('clang-20', 'clang++-20', 'ld.lld-20', 'cmake', 'ninja', 'git', 'rsync', 'sha256sum', 'strip', 'readelf', 'objdump', 'ldd')
# The packaged AppImage bundles what the build machine's glibc provides, so packaging needs the oldest supported one.
$script:WslPackagingMaxGlibc = [version]'2.31'
$script:WslExecutable = 'wsl.exe'

function Get-WslDistroNames {
    if (-not (Get-Command wsl.exe -ErrorAction SilentlyContinue)) { return @() }
    $previous = [Console]::OutputEncoding
    try {
        [Console]::OutputEncoding = [Text.Encoding]::Unicode
        $names = @(& wsl.exe -l -q 2>$null)
    } catch { $names = @() } finally { [Console]::OutputEncoding = $previous }
    return @($names | ForEach-Object { ("$_" -replace "[\x00\uFEFF]", '').Trim() } | Where-Object { $_ })
}

# One distribution's facts: its glibc version and the tools it lacks. Unreachable distributions come back as Usable = $false.
function Get-WslDistroFacts([string]$Name) {
    $script = 'getconf GNU_LIBC_VERSION; for t in ' + ($script:WslRequiredTools -join ' ') + '; do command -v $t >/dev/null || echo missing:$t; done; test -x /opt/ubuntu-build/bin/ub-run && echo shared-runner'
    $lines = @()
    try { $lines = @(& wsl.exe -d $Name --exec bash -c $script 2>$null) } catch { $lines = @() }
    $glibc = $null
    $missing = @()
    $shared = $false
    foreach ($line in $lines) {
        $text = ("$line" -replace "[\x00\r]", '').Trim()
        if ($text -match '^glibc\s+(\d+\.\d+)') { $glibc = [version]$Matches[1] }
        elseif ($text -match '^missing:(.+)$') { $missing += $Matches[1] }
        elseif ($text -eq 'shared-runner') { $shared = $true }
    }
    return [pscustomobject]@{ Name = $Name; Glibc = $glibc; Missing = $missing; SharedRunner = $shared; Usable = ($null -ne $glibc -and $missing.Count -eq 0) }
}

# $Facts are the objects Get-WslDistroFacts returns. Packaging takes only a distribution at or below glibc 2.31; the other
# commands take the oldest glibc available so the build matches what ships; a distribution with the shared build runner
# (ub-run, which gives each project its own work folder and job limit) comes first among equals. Returns the facts of the choice, or $null with
# the reason in $Reason.
function Select-WslDistro($Facts, [switch]$Packaging, [string]$Override = '', [ref]$Reason = ([ref]$null)) {
    $all = @($Facts)
    if (-not $all.Count) { $Reason.Value = 'no WSL distribution is installed'; return $null }
    $fits = @($all | Where-Object { $_.Usable -and (-not $Packaging -or $_.Glibc -le $script:WslPackagingMaxGlibc) })
    if ($Override) {
        $match = @($all | Where-Object { $_.Name -eq $Override })
        if (-not $match.Count) { $Reason.Value = "CRACKDOWN_WSL_DISTRO names '$Override', which is not an installed WSL distribution"; return $null }
        if ($fits.Name -notcontains $Override) { $Reason.Value = "CRACKDOWN_WSL_DISTRO '$Override' cannot be used: $(Get-WslDistroProblem $match[0] $Packaging)"; return $null }
        return $match[0]
    }
    if (-not $fits.Count) {
        $why = @($all | ForEach-Object { "$($_.Name): $(Get-WslDistroProblem $_ $Packaging)" })
        $Reason.Value = "no installed WSL distribution can $(if ($Packaging) { 'package the AppImage (needs glibc 2.31 or older)' } else { 'build and test' }) ($($why -join '; '))"
        return $null
    }
    return @($fits | Sort-Object @{ Expression = { $_.Glibc } }, @{ Expression = { -not $_.SharedRunner } }, @{ Expression = { $_.Name } })[0]
}

function Get-WslDistroProblem($Facts, [bool]$Packaging) {
    if ($null -eq $Facts.Glibc) { return 'does not start or has no glibc' }
    if ($Facts.Missing.Count) { return "missing $($Facts.Missing -join ', ')" }
    if ($Packaging -and $Facts.Glibc -gt $script:WslPackagingMaxGlibc) { return "glibc $($Facts.Glibc) is newer than 2.31" }
    return 'usable'
}

# A script that cannot run because the platform is missing exits 78 after a BLOCKED: line, which a run reports as blocked
# and never as a success.
function Stop-WslBlocked([string]$Reason) {
    Write-Host "BLOCKED: Linux is unavailable: $Reason"
    Write-Host 'Install a WSL distribution with the Linux build tools (see docs\linux.md), then run the command again.'
    exit 78
}

function Get-WslSelection([switch]$Packaging) {
    $names = @(Get-WslDistroNames)
    if (-not $names.Count) { Stop-WslBlocked 'WSL is not installed or has no distribution' }
    $facts = @($names | ForEach-Object { Get-WslDistroFacts $_ })
    $reason = $null
    $choice = Select-WslDistro $facts -Packaging:$Packaging -Override "$($env:CRACKDOWN_WSL_DISTRO)" -Reason ([ref]$reason)
    if (-not $choice) { Stop-WslBlocked $reason }
    return $choice
}

function ConvertTo-WslPath([string]$Distro, [string]$Path) {
    $full = [IO.Path]::GetFullPath($Path)
    $out = @(& wsl.exe -d $Distro --exec wslpath -a -u $full 2>$null)
    if ($LASTEXITCODE -or -not $out.Count -or -not "$($out[0])".StartsWith('/')) { throw "WSL could not convert '$full' to a Linux path" }
    return "$($out[0])".Trim()
}

# Builds the wsl.exe argument list: no shell sees the arguments, so spaces, pipes and quotes arrive as they are.
function Get-WslCommandLine([string]$Distro, [string]$LinuxRoot, [string]$Script, [string[]]$Arguments = @(), [hashtable]$Environment = @{}) {
    $line = @('-d', $Distro, '--exec', 'env')
    foreach ($key in ($Environment.Keys | Sort-Object)) { $line += "$key=$($Environment[$key])" }
    $line += @('bash', "$LinuxRoot/tools/$Script")
    return $line + @($Arguments)
}

# Runs tools/<Script> of this checkout in the chosen distribution and returns its exit code. In a compact run the markers and
# the run folder travel with it, so the Linux steps appear in the same report and ZIP.
function Invoke-WslScript([string]$Root, [string]$Script, [string[]]$Arguments = @(), [switch]$Packaging) {
    $choice = Get-WslSelection -Packaging:$Packaging
    try { $linuxRoot = ConvertTo-WslPath $choice.Name $Root } catch { Stop-WslBlocked $_.Exception.Message }
    $environment = @{}
    if ($env:CRACKDOWN_VALIDATION_CHILD) {
        $environment['CRACKDOWN_VALIDATION_CHILD'] = '1'
        if ($env:CRACKDOWN_VALIDATION_SUITES) {
            try { $environment['CRACKDOWN_VALIDATION_SUITES'] = ConvertTo-WslPath $choice.Name $env:CRACKDOWN_VALIDATION_SUITES }
            catch { Stop-WslBlocked $_.Exception.Message }
        }
    }
    foreach ($name in 'CI', 'NO_COLOR', 'CRACKDOWN_BUILD_JOBS', 'CRACKDOWN_TEST_TIMEOUT_SECONDS', 'CRACKDOWN_PROGRESS') {
        $value = [Environment]::GetEnvironmentVariable($name)
        if ($value) { $environment[$name] = $value }
    }
    Write-Host "==> Linux: $Script in WSL $($choice.Name) (glibc $($choice.Glibc))"
    $line = Get-WslCommandLine $choice.Name $linuxRoot $Script $Arguments $environment
    return [int](Invoke-WslProcess $line)
}

# The output goes to the host as it arrives. Returned as a value it would be swallowed with the exit code and a compact run
# would see no progress markers from Linux at all.
function Invoke-WslProcess([string[]]$Line) {
    $previous = [Console]::OutputEncoding
    try {
        [Console]::OutputEncoding = New-Object Text.UTF8Encoding $false
        & $script:WslExecutable @Line | ForEach-Object { [Console]::Out.WriteLine("$_"); [Console]::Out.Flush() }
        return $LASTEXITCODE
    } finally { [Console]::OutputEncoding = $previous }
}

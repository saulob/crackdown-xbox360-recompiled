<#
.SYNOPSIS
  Compares the co-op sync trace of two players' session logs (temporary DEBUG_SAULO diagnostic).

.EXAMPLE
  .\tools\compare-coop-sync.ps1 build\logs\crackdown_130.log build\logs\crackdown_131.log
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string]$HostLog,
    [Parameter(Mandatory = $true)][string]$GuestLog
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Read-SyncTicks([string]$Path) {
    $ticks = @{}
    foreach ($line in Get-Content -LiteralPath $Path) {
        if ($line -match '\[DEBUG_SAULO\] sync (tick=(\d+) .*?) \|') {
            $ticks[[uint32]$Matches[2]] = $Matches[1]
        }
    }
    return $ticks
}

function Show-Mismatches([string]$Path) {
    Get-Content -LiteralPath $Path | Where-Object { $_ -match '\[DEBUG_SAULO\] sync entry .* MISMATCH' } |
        Select-Object -First 3 | ForEach-Object { "  $_" }
}

$hostTicks = Read-SyncTicks $HostLog
$guestTicks = Read-SyncTicks $GuestLog
if ($hostTicks.Count -eq 0 -or $guestTicks.Count -eq 0) {
    Write-Output "No sync trace in $(if ($hostTicks.Count -eq 0) { $HostLog } else { $GuestLog }): the trace is logged at the first network error 8."
    exit 1
}

$lastEqual = $null
$firstDivergent = $null
$compared = 0
foreach ($tick in ($hostTicks.Keys | Sort-Object)) {
    if (-not $guestTicks.ContainsKey($tick)) { continue }
    $compared++
    if ($hostTicks[$tick] -ne $guestTicks[$tick]) {
        $firstDivergent = $tick
        break
    }
    $lastEqual = $tick
}

Write-Output "Compared $compared common ticks."
Write-Output "Last equal tick: $(if ($null -ne $lastEqual) { $lastEqual } else { 'none' })"
if ($null -eq $firstDivergent) {
    Write-Output 'First divergent tick: none in the common window'
} else {
    Write-Output "First divergent tick: $firstDivergent"
    Write-Output "  host:  $($hostTicks[$firstDivergent])"
    Write-Output "  guest: $($guestTicks[$firstDivergent])"
}
function Split-Fields([string]$Text) {
    $fields = [ordered]@{}
    foreach ($token in $Text -split ' ') {
        $pair = $token -split '=', 2
        if ($pair.Count -eq 2) { $fields[$pair[0]] = $pair[1] }
    }
    return $fields
}

# The water field missing on one side is reported too: the ocean exists on one player only.
$firstByField = [ordered]@{}
foreach ($tick in ($hostTicks.Keys | Sort-Object)) {
    if (-not $guestTicks.ContainsKey($tick)) { continue }
    $h = Split-Fields $hostTicks[$tick]
    $g = Split-Fields $guestTicks[$tick]
    foreach ($name in @($h.Keys) + @($g.Keys) | Select-Object -Unique) {
        if ($firstByField.Contains($name)) { continue }
        $hv = if ($h.Contains($name)) { $h[$name] } else { '-' }
        $gv = if ($g.Contains($name)) { $g[$name] } else { '-' }
        if ($hv -ne $gv) { $firstByField[$name] = "tick $tick host=$hv guest=$gv" }
    }
}
Write-Output 'First divergent tick per field:'
if ($firstByField.Count -eq 0) { Write-Output '  none' }
foreach ($name in $firstByField.Keys) { Write-Output "  ${name}: $($firstByField[$name])" }

Write-Output 'The game''s own first mismatching frames:'
Show-Mismatches $HostLog
Show-Mismatches $GuestLog

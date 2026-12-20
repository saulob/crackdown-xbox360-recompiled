<#
.SYNOPSIS
  Builds the Linux x86_64 Release and packages dist\CrackdownRecompiled-v<version>-x86_64.AppImage with its .sha256.
  Runs tools/package-linux.sh in the WSL distribution that has glibc 2.31 or older, which the AppImage needs; nothing needs
  to be installed or named by hand beyond that distribution (docs\linux.md). Nothing is published, tagged or uploaded.

  The terminal shows one progress area and a report; the whole output is under out\logs\validation\run_NNN with one ZIP to
  share, also after a failure. -Verbose and CI=1 print every line instead.

.EXAMPLE
  .\tools\package-linux.ps1          # incremental Release build, then the AppImage
  .\tools\package-linux.ps1 -Clean   # clean Release build first

Exit codes: 0 success, 1 failure, 2 blocked (no WSL distribution can package; the report says why).
#>
[CmdletBinding()]
param(
    [switch]$Clean
)
$ErrorActionPreference = 'Stop'

$showVerbose = [bool]($PSBoundParameters.ContainsKey('Verbose') -and $PSBoundParameters['Verbose'])
$VerbosePreference = 'SilentlyContinue'
if (-not $env:CRACKDOWN_VALIDATION_CHILD) {
    . (Join-Path $PSScriptRoot '_validation.ps1')
    exit (Invoke-CompactScript $PSCommandPath $PSBoundParameters 'Linux package' 'Linux release package' 'LINUX' 'linux-package.log' ($showVerbose -or [bool]$env:CI) (Get-BlockedValidationJudge))
}

. (Join-Path $PSScriptRoot '_wsl.ps1')
exit (Invoke-WslScript (Split-Path $PSScriptRoot -Parent) 'package-linux.sh' (@(if ($Clean) { '--clean' }) + @(if ($showVerbose) { '--verbose' })) -Packaging)

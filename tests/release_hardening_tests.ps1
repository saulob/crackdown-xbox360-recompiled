# The release path that is checked from the sources: no temporary diagnostics in anything that is built or shipped, the
# permanent crash and bug report telemetry still there, and the Linux scripts wired to reuse the Release build.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path

$failures = 0
$checks = 0
function Check([bool]$Condition, [string]$Name) {
    $script:checks++
    if (-not $Condition) { $script:failures++; Write-Host "FAIL $Name" }
}
function Read-Repo([string]$Relative) { [IO.File]::ReadAllText((Join-Path $repoRoot $Relative)) }

# What is compiled into a binary or copied into a package. Tests, tools and docs may name the marker to look for it.
$shipped = @('src', 'cmake', 'config', 'packaging', 'localization', 'assets', 'server')
$files = @(Join-Path $repoRoot 'CMakeLists.txt') + @(foreach ($folder in $shipped) {
    $path = Join-Path $repoRoot $folder
    if (Test-Path -LiteralPath $path) {
        Get-ChildItem -LiteralPath $path -Recurse -File |
            Where-Object { $_.FullName -notmatch '\\node_modules\\' -and $_.Length -lt 8MB } | ForEach-Object FullName
    }
})
$marked = @($files | Where-Object { [IO.File]::ReadAllText($_).Contains('DEBUG_SAULO') })
Check ($marked.Count -eq 0) ("no source that is built or packaged names DEBUG_SAULO: " + ($marked -join ', '))

$patchMarked = @(Get-ChildItem -LiteralPath (Join-Path $repoRoot 'patches') -Recurse -Filter '*.patch' |
    Where-Object { (Get-Content -LiteralPath $_.FullName | Where-Object { $_ -match '^\+.*DEBUG_SAULO' }) })
Check ($patchMarked.Count -eq 0) ('no SDK patch adds DEBUG_SAULO: ' + (@($patchMarked | ForEach-Object Name) -join ', '))

Check (-not (Test-Path -LiteralPath (Join-Path $repoRoot 'src\coop_sync_trace.cpp'))) 'the temporary co-op desync trace is gone'
$cmake = Read-Repo 'CMakeLists.txt'
Check (-not $cmake.Contains('coop_sync_trace')) 'the build does not compile the trace'
Check (-not (Read-Repo 'src\frame_pacing.cpp').Contains('SyncTick')) 'the frame loop records nothing per tick for it'

# Permanent telemetry stays.
Check ((Read-Repo 'src\guest_fault_log.cpp').Contains('[GUEST_FAULT]')) 'the guest fault log keeps its permanent tag'
Check (Test-Path -LiteralPath (Join-Path $repoRoot 'src\crash_report.cpp')) 'the crash report writer is kept'
Check (Test-Path -LiteralPath (Join-Path $repoRoot 'src\launcher_bug_report_client.cpp')) 'the bug report client is kept'
Check ((Read-Repo 'src\online_net_hooks.cpp').Contains('FormatSyncChecksum')) 'the network error 8 checksum dump is kept'
Check ((Read-Repo 'src\online_net_hooks.cpp').Contains('game network error mode=')) 'the network error event line is kept'

# The Linux packaging reuses the build and builds one configuration.
$package = Read-Repo 'tools\package-linux.sh'
Check (-not $package.Contains('RelWithDebInfo')) 'the AppImage script builds no other configuration'
Check ($package.Contains('tools/build.sh" release')) 'the AppImage is made from the build tools/build.sh makes'
Check ($package.Contains('SDK="$ROOT/tools/rexglue/linux-amd64"')) 'the AppImage script uses the SDK folder build.sh uses'
Check ($package -notmatch 'rsync|git clone|rexglue_prepare_linux_sdk') 'the AppImage script copies, clones and prepares nothing itself'
Check ($package.Contains('check-appdir-files.sh')) 'the AppDir goes through the scan script'
Check ((Read-Repo 'tools\build.sh').Contains('--config "$CONFIG"')) 'build.sh asks for the runtime of its own configuration'

$runtime = Read-Repo 'tools\build-patched-rexruntime.sh'
Check ($runtime.Contains('BUILD_CONFIGS=(RelWithDebInfo Release)')) 'the runtime fingerprint still names the full layout, so a current runtime stays current'
Check ($runtime -notmatch 'for config in "\$\{BUILD_CONFIGS\[@\]\}"') 'the runtime build does not loop over every configuration'
Check ($runtime -notmatch 'Wno-dev|Wno-deprecated' -and (Read-Repo 'tools\rexglue-stack.sh') -notmatch 'Wno-dev|Wno-deprecated') 'no warning is switched off globally'

# The runners.
Check ((Read-Repo 'tools\test.sh').Contains('release_hardening_sh_tests')) 'tools/test.sh runs the Linux release hardening tests'
Check ((Read-Repo 'tools\test.ps1').Contains("tests\release_hardening_tests.ps1")) 'tools\test.ps1 runs these tests'

if ($failures) { Write-Host "release hardening tests: $checks checks, $failures failed"; exit 1 }
Write-Host "release hardening tests: $checks checks, 0 failed"

<#
.SYNOPSIS
  Builds and runs Crackdown's headless test suites incrementally with memory-aware concurrency,
  live progress, ETA and persistent timing history.

.EXAMPLE
  .\tools\test.ps1                          # every automated headless test (pure + patches + runner + runtime); graphical tests are reported SKIPPED
  .\tools\test.ps1 -Group pure              # only the pure-logic tests
  .\tools\test.ps1 -Cheats                  # cheat menu, FPS counter, grenade and jump hooks, ImGui font, native UI resolution
  .\tools\test.ps1 -Online                  # online client, the Worker, loopback integration and instance tool (no network)
  .\tools\test.ps1 -Lote1                   # focused Lote 1 regression suite (pure + patches + headless runtime)
  .\tools\test.ps1 -Lote2                   # focused Lote 2 GPU hardening regression suite (pure + patches + runtime)
  .\tools\test.ps1 -Lote3                   # focused Lote 3 audio, XMA and mixer hardening suite (pure + patches + runtime)
  .\tools\test.ps1 -RuntimeTests            # headless runtime-linked tests against the patched ReXGlue runtime
  .\tools\test.ps1 -Group patches           # SDK patch guards and Windows/Linux patch series + fingerprint checks
  .\tools\test.ps1 -Group runner            # test infrastructure self-tests
  .\tools\test.ps1 -Filter user_data        # only tests whose name matches the regex
  .\tools\test.ps1 -Filter 'crash_report_tests,crackdown_log_abi_runtime_tests'   # words or commas are alternatives: no pipe needed
  .\tools\test.ps1 -Incremental            # groups whose program, tree and settings are unchanged since they passed are CACHED PASS, not run
  .\tools\test.ps1 -Linux -Incremental     # the same on Linux
  .\tools\test.ps1 -Fresh                  # every group runs, nothing is reused
  .\tools\test.ps1 -ListGroups              # list available test groups and member tests without building
  .\tools\test.ps1 -Benchmark               # the SDK's headless CPU benchmarks (tools\run-sdk-benchmarks.ps1), outside every group
  .\tools\test.ps1 -Benchmark -BenchmarkBaseline before.csv   # run, then compare with an earlier CSV
  .\tools\test.ps1 -Benchmark -BenchmarkCompare a.csv,b.csv   # compare two benchmark CSV files
  .\tools\test.ps1 -Benchmark -BenchmarkRepeat 3 -BenchmarkAffinity PCores   # three runs, pinned to the performance cores
  .\tools\test.ps1 -Group all -Verbose     # every build and test line in the terminal, as before the compact run

.DESCRIPTION
  By default the terminal shows one progress area (phase, bar, percent, groups done, running group, PASS/FAIL/SKIPPED/BLOCKED,
  elapsed, ETA and predicted finish) and, at the end, a compact report. Failures are printed above the area as they happen. The
  whole output is kept under out\logs\validation\run_NNN (tests.log for the script, suites\windows\<group>.log for each group,
  validation.log, summary.txt, summary.json; latest\ holds a copy of the last run). Every run gets its own folder and old
  folders are never touched. -Verbose, CI=1 and -ListGroups print everything as plain lines instead.
  CRACKDOWN_PROGRESS=0 forces plain lines and CRACKDOWN_PROGRESS=1 the animated area; NO_COLOR=1 removes colors;
  CRACKDOWN_TEST_TIMEOUT_SECONDS stops a group that runs longer (default: four times its expected time, at least 30 minutes).
  The runner prepares what the selected tests need: the patched ReXGlue runtime and the SDK source workspace are built when
  they are not current (not with -NoBuild). A group whose input it cannot prepare (the local codegen output, which
  tools\codegen.ps1 makes from the game's Default.xex) is BLOCKED, and a run with a BLOCKED group is never a success.
#>
[CmdletBinding()]
param(
    [string]$Filter = '',
    [string]$BuildDir = '',
    [switch]$RuntimeTests,
    [ValidateSet('Debug', 'RelWithDebInfo', 'Release')]
    [string]$RuntimeConfig = 'Release',
    [string]$Group = '',
    [switch]$Lote1,
    [switch]$Lote2,
    [switch]$Lote3,
    [switch]$Lote4,
    [switch]$Lote5,
    [switch]$Lote6,
    [switch]$Lote7,
    [switch]$Lote8,
    [switch]$Lote9,
    [switch]$Lote10,
    [switch]$Lote11,
    [switch]$Lote12,
    [switch]$Lote13,
    [switch]$Lote14,
    [switch]$Lote15,
    [switch]$Lote16,
    [switch]$Lote17_5,
    [switch]$Patches,
    [switch]$Cheats,
    [switch]$Online,
    [switch]$ListGroups,
    [int]$Jobs = 0,
    [switch]$Sequential,
    [switch]$NoBuild,
    [switch]$Incremental,  # reuse the passing result of a group whose inputs have not changed (CACHED PASS); other groups run
    [switch]$Fresh,        # run every group and ignore earlier results (the default; the passing results are still recorded)
    [switch]$Linux,  # the Linux tests (tools/test.sh in a compatible WSL distribution); takes only -Filter
    [switch]$Benchmark,
    [string]$BenchmarkFilter = '',
    [string[]]$BenchmarkCompare = @(),
    [string]$BenchmarkBaseline = '',
    [ValidateRange(1, 20)]
    [int]$BenchmarkRepeat = 1,
    [ValidateSet('Auto', 'PCores', 'None')]
    [string]$BenchmarkAffinity = 'Auto'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$script:Clock = [Diagnostics.Stopwatch]::StartNew()
$script:StartClock = [datetime]::Now
$script:RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path

if ($Incremental -and $Fresh) { Write-Host 'ERROR: -Incremental and -Fresh exclude each other.' -ForegroundColor Red; exit 1 }
if ($Linux) {
    $unsupported = @($PSBoundParameters.Keys | Where-Object { $_ -notin 'Linux', 'Filter', 'Incremental', 'Fresh', 'Verbose', 'Debug' })
    if ($unsupported) { Write-Host "ERROR: -Linux takes only -Filter, -Incremental and -Fresh; not -$($unsupported -join ', -')." -ForegroundColor Red; exit 1 }
}

if ($Benchmark) {
    $benchVerbose = [bool]($PSBoundParameters.ContainsKey('Verbose') -and $PSBoundParameters['Verbose'])
    & (Join-Path $PSScriptRoot 'run-sdk-benchmarks.ps1') -Filter $BenchmarkFilter -Compare $BenchmarkCompare -Baseline $BenchmarkBaseline -Jobs $Jobs `
        -Repeat $BenchmarkRepeat -Affinity $BenchmarkAffinity -Verbose:$benchVerbose
    exit $LASTEXITCODE
}

$showVerbose = [bool]($PSBoundParameters.ContainsKey('Verbose') -and $PSBoundParameters['Verbose'])
$VerbosePreference = 'SilentlyContinue'
# Every run that is not itself a step of a compact run is one, so each leaves its logs and its share file in a run folder;
# -Verbose and CI only add the lines to the terminal.
if (-not ($ListGroups -or $env:CRACKDOWN_VALIDATION_CHILD)) {
    . (Join-Path $PSScriptRoot '_validation.ps1')
    $platform = if ($Linux) { @('Linux tests', 'LINUX', 'linux-tests.log') } else { @('Tests', 'WINDOWS', 'tests.log') }
    exit (Invoke-CompactScript $PSCommandPath $PSBoundParameters 'Crackdown tests' $platform[0] $platform[1] $platform[2] ($showVerbose -or [bool]$env:CI) (Get-TestsValidationJudge))
}

if ($Linux) {
    . (Join-Path $PSScriptRoot '_wsl.ps1')
    # The tree is hashed here: over the Windows file system the Linux side needs minutes to list what changed.
    . (Join-Path $PSScriptRoot '_test_runner.ps1')
    $linuxTree = Get-CacheTreeManifest $script:RepoRoot
    $treeArgument = if ($linuxTree.Problem) { @() } else { @("--tree-digest=$($linuxTree.Digest)") }
    exit (Invoke-WslScript $script:RepoRoot 'test.sh' (@(if ($Filter) { $Filter }) + @(if ($Incremental) { '--incremental' }) + @(if ($Fresh) { '--fresh' }) + $treeArgument + @(if ($showVerbose) { '--verbose' })))
}

. (Join-Path $PSScriptRoot 'build-common.ps1')
. (Join-Path $PSScriptRoot '_diagnostics.ps1')
$script:BuildToolchain = $null
. (Join-Path $PSScriptRoot 'rexruntime-patch.ps1')
. (Join-Path $PSScriptRoot 'codegen-inputs.ps1')
. (Join-Path $PSScriptRoot '_test_history.ps1')
. (Join-Path $PSScriptRoot '_progress.ps1')
. (Join-Path $PSScriptRoot '_test_runner.ps1')

# Only this run reports to the compact run that started it: a test that starts its own test runner does not.
if ($env:CRACKDOWN_VALIDATION_SUITES) {
    Enable-ValidationMarkers $env:CRACKDOWN_VALIDATION_SUITES
    Remove-Item Env:\CRACKDOWN_VALIDATION_SUITES
    $env:CRACKDOWN_TEST_ANIMATE = '0'
}

$script:ValidGroups = @('all', 'pure', 'runtime', 'lote1', 'lote2', 'lote3', 'lote4', 'lote5', 'lote6', 'lote7', 'lote8', 'lote9', 'lote10', 'lote11', 'lote12', 'lote13', 'lote14', 'lote15', 'lote16', 'lote17_5', 'cheats', 'cpu', 'gpu', 'display', 'timing', 'diagnostics', 'patches', 'runner', 'save', 'input', 'launcher', 'audio', 'graphics', 'guest', 'content', 'localization', 'updater', 'worker', 'online', 'manual', 'logging', 'issue39', 'issue41', 'issue43', 'issue45')

# Resolves the effective group from shorthand switches and -Group.
$requestedGroup = $Group
$switchCount = @($RuntimeTests, $Lote1, $Lote2, $Lote3, $Lote4, $Lote5, $Lote6, $Lote7, $Lote8, $Lote9, $Lote10, $Lote11, $Lote12, $Lote13, $Lote14, $Lote15, $Lote16, $Lote17_5, $Patches) | Where-Object { $_ } | Measure-Object | Select-Object -ExpandProperty Count
if ($requestedGroup -and $switchCount -gt 0) {
    Write-Host 'ERROR: Specify either -Group or one of -RuntimeTests, -Lote1..-Lote16, -Lote17_5, -Patches, not both.' -ForegroundColor Red
    exit 1
}
if ($switchCount -gt 1) {
    Write-Host 'ERROR: Specify only one of -RuntimeTests, -Lote1..-Lote16, -Lote17_5, -Patches.' -ForegroundColor Red
    exit 1
}
if (-not $requestedGroup) {
    if ($RuntimeTests) { $requestedGroup = 'runtime' }
    elseif ($Lote1) { $requestedGroup = 'lote1' }
    elseif ($Lote2) { $requestedGroup = 'lote2' }
    elseif ($Lote3) { $requestedGroup = 'lote3' }
    elseif ($Lote4) { $requestedGroup = 'lote4' }
    elseif ($Lote5) { $requestedGroup = 'lote5' }
    elseif ($Lote6) { $requestedGroup = 'lote6' }
    elseif ($Lote7) { $requestedGroup = 'lote7' }
    elseif ($Lote8) { $requestedGroup = 'lote8' }
    elseif ($Lote9) { $requestedGroup = 'lote9' }
    elseif ($Lote10) { $requestedGroup = 'lote10' }
    elseif ($Lote11) { $requestedGroup = 'lote11' }
    elseif ($Lote12) { $requestedGroup = 'lote12' }
    elseif ($Lote13) { $requestedGroup = 'lote13' }
    elseif ($Lote14) { $requestedGroup = 'lote14' }
    elseif ($Lote15) { $requestedGroup = 'lote15' }
    elseif ($Lote16) { $requestedGroup = 'lote16' }
    elseif ($Lote17_5) { $requestedGroup = 'lote17_5' }
    elseif ($Patches) { $requestedGroup = 'patches' }
    elseif ($Cheats) { $requestedGroup = 'cheats' }
    elseif ($Online) { $requestedGroup = 'online' }
    else { $requestedGroup = 'all' }
}

# Pure-logic test catalog mapped to logical groups.
$pureGroupMap = @{
    launcher_achievements_tests      = @('pure', 'launcher', 'lote1', 'lote9', 'lote11')
    launcher_pages_tests             = @('pure', 'launcher', 'online', 'lote8', 'lote9', 'lote10')
    online_protocol_tests            = @('pure', 'online')
    online_identity_tests            = @('pure', 'online', 'save')
    online_service_tests             = @('pure', 'online')
    sync_checksum_dump_tests         = @('pure', 'online')
    online_rendezvous_tests          = @('pure', 'online')
    online_connection_tests          = @('pure', 'online')
    online_peer_ping_tests           = @('pure', 'online')
    online_telemetry_tests           = @('pure', 'online', 'diagnostics')
    online_match_session_tests       = @('pure', 'online')
    online_wire_parity_tests         = @('pure', 'online', 'worker')
    online_player_match_tests        = @('pure', 'online', 'localization')
    online_content_match_tests       = @('pure', 'online', 'localization')
    online_log_tests                 = @('pure', 'online', 'diagnostics')
    online_title_storage_tests       = @('pure', 'online')
    online_live_calls_tests          = @('pure', 'online')
    connection_persistence_tests     = @('pure', 'online', 'launcher')
    startup_guest_base_tests         = @('pure', 'online', 'save')
    startup_guest_tu6_tests          = @('pure', 'online', 'save')
    coop_guest_base_tests            = @('pure', 'online')
    coop_guest_tu6_tests             = @('pure', 'online')
    join_guest_base_tests            = @('pure', 'online')
    invite_guest_base_tests          = @('pure', 'online')
    invite_guest_tu6_tests           = @('pure', 'online')
    friend_refresh_guest_base_tests  = @('pure', 'online')
    friend_refresh_guest_tu6_tests   = @('pure', 'online')
    join_guest_tu6_tests             = @('pure', 'online')
    sync_guest_base_tests            = @('pure', 'online')
    sync_guest_tu6_tests             = @('pure', 'online')
    ocean_guest_base_tests           = @('pure', 'online', 'guest')
    ocean_guest_tu6_tests            = @('pure', 'online', 'guest')
    abort_guest_base_tests           = @('pure', 'online', 'guest')
    abort_guest_tu6_tests            = @('pure', 'online', 'guest')
    session_exit_guest_base_tests    = @('pure', 'online', 'guest')
    session_exit_guest_tu6_tests     = @('pure', 'online', 'guest')
    netplay_online_game_socket_tests = @('pure', 'online')
    netplay_guest_sockets_tests      = @('pure', 'online')
    netplay_lan_session_tests        = @('pure', 'online')
    achievements_overlay_rules_tests = @('pure', 'launcher', 'input', 'lote1', 'lote8', 'lote11')
    aspect_ratio_tests               = @('pure', 'graphics', 'gpu', 'display', 'lote6', 'lote7')
    d3d12_async_submission_tests     = @('pure', 'graphics', 'gpu', 'lote2', 'lote5', 'lote6', 'lote7')
    audio_pcm_firewall_tests         = @('pure', 'audio', 'lote3')
    audio_wave_timeout_tests         = @('pure', 'audio', 'lote3')
    button_glyph_plan_tests          = @('pure', 'graphics', 'input', 'lote8')
    character_step_fixes_tests       = @('pure', 'guest', 'timing', 'lote7')
    coop_fps_tests                   = @('pure', 'guest', 'timing', 'online', 'lote7')
    crowd_move_step_tests            = @('pure', 'guest', 'timing', 'lote7')
    crowd_guest_base_tests           = @('pure', 'guest', 'timing', 'lote7')
    crowd_guest_tu6_tests            = @('pure', 'guest', 'timing', 'lote7')
    cheat_menu_tests                 = @('pure', 'input', 'cheats', 'online', 'lote1', 'lote8')
    compensated_step_clock_tests     = @('pure', 'guest', 'cpu', 'timing', 'lote5', 'lote7')
    sha1_tests                       = @('pure', 'content')
    getting_busy_tests               = @('pure', 'content', 'launcher')
    content_policy_tests             = @('pure', 'content')
    stfs_tests                       = @('pure', 'content')
    dlc_tests                        = @('pure', 'content')
    title_update_tests               = @('pure', 'content')
    content_state_tests              = @('pure', 'content')
    save_compat_tests                = @('pure', 'save', 'lote11')
    save_generation_tests            = @('pure', 'save', 'lote11')
    packaging_tests                  = @('pure', 'content', 'lote15', 'lote16')
    cursor_hider_tests               = @('pure', 'input', 'lote8', 'lote10')
    entity_registry_tests            = @('pure', 'guest')
    expected_miss_tests              = @('pure', 'guest')
    font_atlas_tests                 = @('pure', 'graphics', 'issue45')
    field_of_view_tests              = @('pure', 'graphics', 'display', 'launcher', 'localization', 'issue43')
    field_of_view_guest_base_tests   = @('pure', 'graphics', 'display', 'guest', 'issue43')
    field_of_view_guest_tu6_tests    = @('pure', 'graphics', 'display', 'guest', 'issue43')
    frame_timing_tests               = @('pure', 'graphics', 'gpu', 'cpu', 'timing', 'lote5', 'lote6', 'lote7', 'lote10')
    internal_render_scale_tests      = @('pure', 'graphics', 'gpu', 'display', 'cheats', 'lote6', 'lote7', 'lote15')
    multisampling_tests              = @('pure', 'graphics', 'gpu', 'launcher', 'display', 'lote6', 'lote7', 'lote9', 'lote15')
    renderer_setting_tests           = @('pure', 'graphics', 'launcher', 'lote9', 'lote10')
    sdk_developer_overlays_tests     = @('pure', 'input', 'launcher', 'patches', 'lote8', 'lote9')
    render_target_host_sampling_tests = @('pure', 'graphics', 'gpu', 'patches', 'lote6', 'lote7', 'lote15')
    launcher_handoff_tests           = @('pure', 'launcher', 'lote9', 'lote10')
    graphics_adapter_tests           = @('pure', 'graphics', 'display', 'lote4', 'lote7', 'lote9', 'lote10', 'lote15')
    guest_fault_region_tests         = @('pure', 'guest', 'diagnostics', 'lote1', 'lote4')
    guest_function_lookup_tests      = @('pure', 'guest', 'diagnostics', 'lote4')
    character_proxy_guest_base_tests = @('pure', 'guest', 'diagnostics')
    character_proxy_guest_tu6_tests  = @('pure', 'guest', 'diagnostics')
    guest_isolation_tests            = @('pure', 'guest', 'cpu', 'lote5')
    guest_layout_tests               = @('pure', 'guest', 'cpu', 'cheats', 'lote5')
    installer_sha256_tests           = @('pure', 'updater', 'lote12')
    installer_tests                  = @('pure', 'updater', 'lote12')
    lote13_build_diagnostics_tests   = @('pure', 'content', 'updater', 'diagnostics', 'lote13')
    test_isolation_tests             = @('pure', 'runner', 'lote13')
    lote13_ppc_locator_tests         = @('pure', 'guest', 'diagnostics', 'lote13')
    lote13_install_ownership_tests   = @('pure', 'content', 'updater', 'lote13')
    lote14_bug_report_client_tests   = @('pure', 'launcher', 'diagnostics', 'lote14', 'lote15')
    lote15_linux_vulkan_parity_tests = @('pure', 'graphics', 'gpu', 'display', 'launcher', 'patches', 'lote15')
    lote16_cpu_compat_tests          = @('pure', 'cpu', 'guest', 'lote16', 'lote17_5')
    windows_build_fixes_tests        = @('pure', 'patches', 'launcher', 'lote17_5')
    lote16_shader_cache_tests        = @('pure', 'graphics', 'gpu', 'patches', 'lote16', 'lote17_5')
    keyboard_tests                   = @('pure', 'input', 'lote8', 'lote9', 'lote10')
    language_setting_tests           = @('pure', 'launcher', 'content', 'localization', 'lote9', 'lote11')
    language_guest_base_tests        = @('pure', 'guest', 'content', 'localization')
    language_guest_tu6_tests         = @('pure', 'guest', 'content', 'localization')
    localization_tests               = @('pure', 'launcher', 'content', 'localization')
    launcher_assets_tests            = @('pure', 'launcher', 'lote9', 'lote10')
    launcher_quit_tests              = @('pure', 'launcher', 'diagnostics', 'lote4', 'lote8', 'lote9', 'lote10')
    lifecycle_tests                  = @('pure', 'launcher', 'diagnostics', 'lote4', 'lote8', 'lote10')
    dpi_tests                        = @('pure', 'launcher', 'display', 'lote7', 'lote9', 'lote10')
    lote2_gpu_hardening_tests        = @('pure', 'graphics', 'gpu', 'patches', 'lote2', 'lote4', 'lote6', 'lote7')
    lote3_audio_hardening_tests      = @('pure', 'audio', 'patches', 'lote3')
    lote4_diagnostics_tests          = @('pure', 'diagnostics', 'lote4', 'lote10')
    lote4_retention_tests            = @('pure', 'diagnostics', 'lote4')
    lote5_cpu_runtime_tests          = @('pure', 'cpu', 'patches', 'lote5', 'lote6', 'lote7')
    lote6_gpu_performance_tests      = @('pure', 'graphics', 'gpu', 'patches', 'lote6', 'lote7')
    gpu_performance_summary_tests    = @('pure', 'graphics', 'gpu', 'patches', 'lote6')
    lote7_display_rendering_timing_tests = @('pure', 'graphics', 'gpu', 'display', 'timing', 'patches', 'lote7')
    lote8_input_controller_qol_tests = @('pure', 'input', 'patches', 'lote8', 'lote10')
    lote9_launcher_parity_tests      = @('pure', 'launcher', 'lote9', 'lote10', 'lote14')
    lote10_launcher_robustness_tests = @('pure', 'launcher', 'display', 'timing', 'input', 'diagnostics', 'lote10')
    lote11_saves_profiles_achievements_tests = @('pure', 'save', 'content', 'launcher', 'patches', 'lote11')
    log_path_tests                   = @('pure', 'updater', 'diagnostics', 'lote4')
    crash_report_tests               = @('pure', 'updater', 'diagnostics', 'lote4', 'lote15', 'issue39')
    hang_report_tests                = @('pure', 'diagnostics', 'lote4', 'lote15', 'lote17_5')
    massive_server_guard_tests       = @('pure', 'guest')
    mouse_look_tests                 = @('pure', 'input', 'lote1', 'lote8')
    nan_guard_rules_tests            = @('pure', 'graphics', 'gpu', 'lote6')
    orb_map_rules_tests              = @('pure', 'guest')
    pc_controls_tests                = @('pure', 'input', 'guest', 'lote8')
    wheel_pulse_tests                = @('pure', 'input', 'patches', 'lote8')
    free_aim_tests                  = @('pure', 'guest', 'input', 'launcher', 'patches')
    presentation_setting_tests       = @('pure', 'launcher', 'display', 'lote7', 'lote9', 'lote10', 'lote15')
    relaunch_tests                   = @('pure', 'launcher', 'diagnostics', 'lote4', 'lote10', 'lote15')
    save_recovery_tests              = @('pure', 'save', 'lote1', 'lote11')
    settings_apply_closure_tests     = @('pure', 'launcher', 'logging', 'diagnostics', 'issue43')
    sdk_patch_guards_tests           = @('pure', 'patches', 'cheats', 'lote1', 'lote2', 'lote3', 'lote4', 'lote5', 'lote6', 'lote7', 'lote8', 'lote11', 'lote15')
    settings_file_tests              = @('pure', 'launcher', 'lote4', 'lote8', 'lote9', 'lote10', 'lote11')
    retired_settings_tests           = @('pure', 'launcher', 'lote9', 'lote10')
    stored_settings_tests            = @('pure', 'launcher', 'lote9', 'lote10')
    packet_cancellation_tests        = @('pure', 'patches', 'lote2')
    readback_eviction_tests          = @('pure', 'graphics', 'gpu', 'patches', 'lote2')
    native_ui_layers_tests           = @('pure', 'graphics', 'display', 'guest')
    splash_backdrop_tests            = @('pure', 'graphics', 'display', 'guest')
    texture_sampling_tests           = @('pure', 'graphics', 'gpu', 'issue41')
    ui_fit_tests                     = @('pure', 'graphics', 'gpu', 'display', 'guest', 'lote6', 'lote7')
    update_check_tests               = @('pure', 'updater')
    update_tests                     = @('pure', 'updater', 'lote12')
    update_helper_tests              = @('pure', 'updater', 'lote12')
    user_data_tests                  = @('pure', 'content', 'save', 'lote4', 'lote11')
    vehicle_action_step_tests        = @('pure', 'guest', 'timing', 'lote7')
    visibility_grid_guard_tests      = @('pure', 'graphics', 'lote7')
    window_placement_tests           = @('pure', 'launcher', 'display', 'lote7', 'lote9', 'lote10')
    window_size_tests                = @('pure', 'launcher', 'display', 'lote7', 'lote9', 'lote10')
    window_title_tests               = @('pure', 'launcher', 'lote9')
    xaudio_barrier_tests             = @('pure', 'audio', 'lote3')
}

# Conditional pure-logic tests whose CMake target requires files of the pinned SDK source workspace.
$conditionalHeaders = @{
    save_recovery_tests         = 'include\rex\kernel\guest_page_recovery.h'
    guest_fault_region_tests    = 'include\rex\kernel\guest_fault_region.h'
    expected_miss_tests         = 'include\rex\filesystem\expected_miss.h'
    lote2_gpu_hardening_tests   = 'src\gpu\xenos\device_loss.h'
    lote6_gpu_performance_tests = 'include\rex\bit.h'
    gpu_performance_summary_tests = 'src\gpu\xenos\performance_summary.h'
    render_target_host_sampling_tests = 'src\gpu\xenos\render_target_sampling.h'
    wheel_pulse_tests           = 'src\hid\wheel_pulse.h'
    texture_sampling_tests      = 'src\gpu\xenos\pipeline\shader\title_lod_bias.h'
}

$script:SdkSourceDir = ''
$script:SdkSourceLayout = Get-RexglueLayout $script:RepoRoot 'Release'
$sdkSourceWorkspace = Get-ReadySdkWorkspace $script:RepoRoot $script:SdkSourceLayout.Baseline
if ($sdkSourceWorkspace) { $script:SdkSourceDir = $sdkSourceWorkspace.Path }

# The tests read this workspace as the Windows patch series leaves it. Another platform's build or a manual change may have
# left it otherwise, and a test that reads such a tree fails on code that is right, so the series is put back first (not with
# -NoBuild, which stops instead).
if ($script:SdkSourceDir -and -not $ListGroups) {
    $sdkSeriesProblem = if ($NoBuild) { Get-SdkWorkspaceSeriesProblem $script:SdkSourceLayout $sdkSourceWorkspace }
                        else { Update-SdkWorkspaceSeries $script:SdkSourceLayout $sdkSourceWorkspace }
    if ($sdkSeriesProblem) {
        Write-Host "ERROR: $sdkSeriesProblem$(if ($NoBuild) { '. Run without -NoBuild so the runner prepares it' })" -ForegroundColor Red
        exit 1
    }
}

function Test-SdkSourceCacheCurrent($Cache) {
    $configured = if ($Cache.ContainsKey('CRACKDOWN_SDK_SRC_DIR')) { $Cache['CRACKDOWN_SDK_SRC_DIR'] } else { '' }
    if (-not $script:SdkSourceDir) { return $true }
    return Test-SamePath $configured $script:SdkSourceDir
}

function Get-DiscoveredPureTargets {
    $found = New-Object System.Collections.Generic.List[string]
    foreach ($file in @(Get-ChildItem -LiteralPath (Join-Path $script:RepoRoot 'tests\cmake') -Filter '*.cmake' -File | Sort-Object Name)) {
        foreach ($line in [IO.File]::ReadAllLines($file.FullName)) {
            if ($line -match 'crackdown_add_test\(\s*([^\s\)]+)') {
                $name = $Matches[1]
                if (-not $found.Contains($name)) { $found.Add($name) }
            }
        }
    }
    return $found.ToArray()
}

# Defender quarantines update_helper_tests.exe (Trojan:Win32/Bearfoos.A!ml): a fresh unsigned program that copies and
# relaunches itself. A manual step is neither built nor run.
$updateHelperManual = 'manual: Windows Defender quarantines this self-restarting test; build target update_helper_tests in out\tests and run it yourself'

function Build-TestCatalog {
    $catalog = New-Object System.Collections.Generic.List[object]

    foreach ($target in (Get-DiscoveredPureTargets)) {
        # Runs below against a local lobby; alone it has nothing to connect to.
        if ($target -eq 'online_integration_tests') { continue }
        $groups = if ($pureGroupMap.ContainsKey($target)) { $pureGroupMap[$target] } else { @('pure') }
        if ($target -eq 'online_websocket_tls_tests') {
            $catalog.Add((Test-Step $target -Target $target -Kind 'skip' -Groups @('online') -Key $target -Nominal 0 `
                -SkipReason 'Linux only: the OpenSSL WebSocket client; run in the Linux test build'))
            continue
        }
        if ($target -match '^(startup|coop|join)_guest_(base|tu6)_tests$') {
            $guestDir = if ($Matches[2] -eq 'base') { 'generated\default' } else { 'generated\tu6' }
            if (-not (Test-Path -LiteralPath (Join-Path $script:RepoRoot "$guestDir\crackdown_pch.h") -PathType Leaf)) {
                $catalog.Add((Test-Step $target -Target $target -Kind 'skip' -Groups $groups -Key $target -Nominal 0 `
                    -BlockedReason "requires the local codegen output in $guestDir (tools\codegen.ps1 makes it from game\assets\Default.xex)"))
                continue
            }
        }
        $reqRel = if ($conditionalHeaders.ContainsKey($target)) { $conditionalHeaders[$target] } else { '' }
        if ($reqRel -and -not ($script:SdkSourceDir -and (Test-Path -LiteralPath (Join-Path $script:SdkSourceDir $reqRel) -PathType Leaf))) {
            $reason = "requires the pinned SDK source workspace ($reqRel); building the patched ReXGlue runtime prepares it"
            $catalog.Add((Test-Step $target -Target $target -Kind 'skip' -Groups $groups -Key $target -BlockedReason $reason -Nominal 0))
            continue
        }
        if ($target -eq 'update_helper_tests') {
            $catalog.Add((Test-Step $target -Target $target -Kind 'manual' -Groups ($groups + 'manual') -Key $target -Manual `
                -ManualReason $updateHelperManual -Nominal 0))
            continue
        }
        $catalog.Add((Test-Step $target -Exe $target -Target $target -Kind 'pure' -Groups $groups -Quiet -Nominal 1))
    }

    $packageRoot = if ($env:CRACKDOWN_DLC_PACKAGES) { $env:CRACKDOWN_DLC_PACKAGES } else { 'E:\Decomp_Downloads\Crackdown' }
    $realPackages = @()
    foreach ($pack in @(@('four-play', 'E4DDBC100F97B6954B84E82ED807E79B5A4314C04D'), @('free-for-all', 'AA10729E62721B4EAF674486684E31CD9B94AC4F4D'))) {
        $found = if (Test-Path -LiteralPath $packageRoot -PathType Container) {
            Get-ChildItem -LiteralPath $packageRoot -Recurse -File -Filter $pack[1] | Select-Object -First 1
        }
        if ($found) { $realPackages += @('--package', $found.FullName, '--expect', $pack[0]) }
    }
    if ($realPackages.Count -gt 0 -and $pureGroupMap.ContainsKey('dlc_tests')) {
        $catalog.Add((Test-Step 'dlc_tests (real Four-Play and Free-For-All packages)' -Exe 'dlc_tests' -Target 'dlc_tests' `
            -Key 'dlc_tests (real packages)' -Arguments $realPackages -Kind 'pure' -Groups $pureGroupMap['dlc_tests'] -Quiet -Nominal 30))
    }

    $releaseUpdater = Join-Path $script:RepoRoot 'build-release\trg-updater-clang64\trg-updater.exe'
    if (Test-Path -LiteralPath $releaseUpdater -PathType Leaf) {
        $catalog.Add((Test-Step 'update_tests (release CLANG64 trg-updater.exe imports)' -Exe 'update_tests' -Target 'update_tests' `
            -Key 'update_tests (release updater)' -Arguments @($releaseUpdater) -Kind 'pure' -Groups @('pure', 'updater', 'lote12') -Quiet -Nominal 1))
        $catalog.Add((Test-Step 'update_helper_tests (release CLANG64 trg-updater.exe)' -Target 'update_helper_tests' `
            -Key 'update_helper_tests (release updater)' -Kind 'manual' -Groups @('pure', 'updater', 'lote12', 'manual') -Manual `
            -ManualReason "$updateHelperManual with $releaseUpdater" -Nominal 0))
    }

    $catalog.Add((Test-Step 'progress and timing history tests (tools\_progress.ps1, tools\_test_history.ps1)' `
        -Script 'tests\progress_script_tests.ps1' -Kind 'script' -Groups @('runner', 'lote16') -Key 'progress_script_tests' -Quiet -Nominal 2))
    $catalog.Add((Test-Step 'test runner infrastructure tests (tools\_test_runner.ps1, memory, filtering, isolation)' `
        -Script 'tests\test_runner_tests.ps1' -Kind 'script' -Groups @('runner', 'lote16') -Key 'test_runner_tests' -Quiet -Nominal 5))
    $catalog.Add((Test-Step 'parallel scheduler tests (tools\_test_scheduler.ps1: workers, resources, exclusive groups, memory, failure propagation)' `
        -Script 'tests\test_scheduler_tests.ps1' -Kind 'script' -Groups @('runner', 'lote16') -Key 'test_scheduler_tests' -Quiet -Nominal 20))
    $catalog.Add((Test-Step 'result cache tests (tools\_test_cache.ps1: eligibility, fingerprints, corrupt entries, concurrent writers, CACHED PASS)' `
        -Script 'tests\test_cache_tests.ps1' -Kind 'script' -Groups @('runner', 'lote16') -Key 'test_cache_tests' -Quiet -Nominal 25))
    $catalog.Add((Test-Step 'compact run tests (tools\_validation.ps1: run folders, logs, progress area, markers, summary, interruption, timeouts)' `
        -Script 'tests\validation_tests.ps1' -Kind 'script' -Groups @('runner', 'lote16') -Key 'validation_tests' -Quiet -Nominal 25))
    $catalog.Add((Test-Step 'Linux front tests (tools\_wsl.ps1, -Linux in build.ps1 and test.ps1, package-linux.ps1: distribution choice, arguments, exit codes)' `
        -Script 'tests\wsl_script_tests.ps1' -Kind 'script' -Groups @('runner', 'lote16') -Key 'wsl_script_tests' -Quiet -Nominal 40))
    $catalog.Add((Test-Step 'SDK benchmark CSV comparison on synthetic runs (tools\sdk-benchmark-compare.ps1)' `
        -Script 'tests\sdk_benchmark_compare_tests.ps1' -Kind 'script' -Groups @('runner', 'patches') -Key 'sdk_benchmark_compare_tests' -Quiet -Nominal 2))
    $catalog.Add((Test-Step 'SDK benchmark runner tests (tools\_benchmark.ps1: monolithic object copies, CSV validation, -Baseline, logs, exit codes)' `
        -Script 'tests\sdk_benchmark_runner_tests.ps1' -Kind 'script' -Groups @('runner', 'patches') -Key 'sdk_benchmark_runner_tests' -Quiet -Nominal 25))
    $catalog.Add((Test-Step 'SDK benchmark environment tests (tools\_benchmark_env.ps1: topology, affinity, build identity, record)' `
        -Script 'tests\sdk_benchmark_environment_tests.ps1' -Kind 'script' -Groups @('runner', 'patches') -Key 'sdk_benchmark_environment_tests' -Quiet -Nominal 4))
    $catalog.Add((Test-Step 'SDK-internal test runner tests (tools\_sdk_internal.ps1: compact output, warnings, exit codes, share file)' `
        -Script 'tests\sdk_internal_runner_tests.ps1' -Kind 'script' -Groups @('runner', 'patches') -Key 'sdk_internal_runner_tests' -Quiet -Nominal 20))
    $catalog.Add((Test-Step 'diagnostic classification tests (tools\_diagnostics.ps1: compiler, linker, benchmark and runtime diagnostics)' `
        -Script 'tests\diagnostics_tests.ps1' -Kind 'script' -Groups @('runner', 'patches') -Key 'diagnostics_tests' -Quiet -Nominal 2))
    $catalog.Add((Test-Step 'build prerequisite and generated guest reuse tests (tools\codegen-inputs.ps1, build.ps1)' `
        -Script 'tests\build_prereq_tests.ps1' -Kind 'script' -Groups @('runner', 'patches', 'lote2', 'lote6', 'lote7', 'lote8', 'lote16') -Key 'build_prereq_tests' -Quiet -Nominal 2))
    $catalog.Add((Test-Step 'Lote 16 incremental CMake/Ninja, PCH, runtime stamp and codegen isolation tests' `
        -Script 'tests\lote16_incremental_build_tests.ps1' -Kind 'script' -Groups @('runner', 'patches', 'lote16') -Key 'lote16_incremental_build_tests' -Quiet -Nominal 12))
    $catalog.Add((Test-Step 'build staging reconciliation tests (Release and RelWithDebInfo in one build folder, stale DLLs, safe cleanup)' `
        -Script 'tests\build_staging_reconcile_tests.ps1' -Kind 'script' -Groups @('runner', 'patches', 'lote16') -Key 'build_staging_reconcile_tests' -Quiet -Nominal 6))
    $catalog.Add((Test-Step 'Lote 16 release scanner, SHA-256 and packaging transaction safety tests' `
        -Script 'tests\lote16_release_hardening_tests.ps1' -Kind 'script' -Groups @('runner', 'content', 'lote16') -Key 'lote16_release_hardening_tests' -Quiet -Nominal 5))
    $catalog.Add((Test-Step 'release hash and VirusTotal gate tests on a synthetic release (tools\stamp-release-hashes.ps1)' `
        -Script 'tests\release_stamp_tests.ps1' -Kind 'script' -Groups @('runner', 'content', 'lote16') -Key 'release_stamp_tests' -Quiet -Nominal 12))
    $catalog.Add((Test-Step 'release audit tests on synthetic programs and ZIP files (tools\release-audit.ps1)' `
        -Script 'tests\release_audit_tests.ps1' -Kind 'script' -Groups @('runner', 'content', 'lote16') -Key 'release_audit_tests' -Quiet -Nominal 5))
    $catalog.Add((Test-Step 'release hardening tests (no temporary diagnostics in shipped sources, permanent telemetry kept, Linux packaging reuses the Release build)' `
        -Script 'tests\release_hardening_tests.ps1' -Kind 'script' -Groups @('runner', 'content', 'lote16') -Key 'release_hardening_tests' -Quiet -Nominal 8))
    $catalog.Add((Test-Step 'SDK source workspace resolution and automatic runtime rebuild selection tests' `
        -Script 'tests\sdk_workspace_tests.ps1' -Kind 'script' -Groups @('runner', 'patches', 'lote17_5') -Key 'sdk_workspace_tests' -Quiet -Nominal 6))
    $catalog.Add((Test-Step 'Windows build environment (resource compiler INCLUDE, MSYS2 tools in CMake caches) and SDK source workspace series tests' `
        -Script 'tests\windows_build_environment_tests.ps1' -Kind 'script' -Groups @('runner', 'patches', 'lote17_5') -Key 'windows_build_environment_tests' -Quiet -Nominal 8))
    $catalog.Add((Test-Step 'ReXGlue SDK patch folder, baseline pins, ledger inventory, fingerprint and codegen identity tests' `
        -Script 'tests\rexglue_sdk_stack_tests.ps1' -Kind 'script' -Groups @('patches', 'lote17_5') -Key 'rexglue_sdk_stack_tests' -Quiet -Nominal 3))
    $catalog.Add((Test-Step 'ReXGlue patch series replay on its pinned commit and final tree checks (Windows + Linux)' -Kind 'script' `
        -Groups @('patches', 'lote1', 'lote2', 'lote3', 'lote4', 'lote5', 'lote6', 'lote7', 'lote8', 'lote11', 'lote15', 'lote16', 'lote17_5') -Key 'rexglue-active-candidate' -Capture -Block {
            Test-RexglueCandidate $script:RepoRoot $script:SdkSourceDir
        } -Nominal 15))
    $catalog.Add((Test-Step 'crackdown Worker tests and tools\worker.ps1 dry run against a stand-in Wrangler (server\crackdown, node --test)' `
        -Script 'tests\worker_tests.ps1' -Kind 'script' -Groups @('worker', 'lote14', 'online') -Key 'worker_tests' -Quiet -Nominal 90))
    $catalog.Add((Test-Step 'online clients against the Worker logic on loopback (friends, invites, sessions, relay; in-memory database)' `
        -Target 'online_integration_tests' -Kind 'pure' -Groups @('online') -Key 'online_integration_tests' -Quiet -Nominal 30 -Command {
            [pscustomobject]@{
                Skip = ''; File = (Get-Process -Id $PID).Path
                Arguments = @('-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File',
                    (Join-Path $script:RepoRoot 'tests\online_integration_loopback.ps1'),
                    (Join-Path $script:PureBuildDir 'online_integration_tests.exe'))
            }
        }))
    $catalog.Add((Test-Step 'online test instances: tools\online-instance.ps1 -PrepareOnly in a temporary folder, settings read by the game and launcher code (starts nothing)' `
        -Target 'stored_settings_tests' -Kind 'pure' -Groups @('online', 'launcher') -Key 'online_instance_script_tests' -Quiet -Nominal 8 -Command {
            [pscustomobject]@{
                Skip = ''; File = (Get-Process -Id $PID).Path
                Arguments = @('-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File',
                    (Join-Path $script:RepoRoot 'tests\online_instance_script_tests.ps1'),
                    '-SettingsReader', (Join-Path $script:PureBuildDir 'stored_settings_tests.exe'))
            }
        }))

    $catalog.Add((Test-Step 'physical heap stress tests (headless runtime)' -Exe 'crackdown_physical_heap_stress' `
        -Target 'crackdown_physical_heap_stress' -Kind 'runtime' -Groups @('runtime', 'lote1') -Quiet -Nominal 10))
    $catalog.Add((Test-Step 'title memory cap refusal and removal on the production heap (headless runtime)' -Exe 'crackdown_title_memory_budget_tests' `
        -Target 'crackdown_title_memory_budget_tests' -Kind 'runtime' -Groups @('runtime', 'content', 'lote1') -Quiet -Nominal 5))
    $catalog.Add((Test-Step 'Infinite Grenades throw attribution and checked guest reads on the production heap (headless runtime)' `
        -Exe 'crackdown_grenade_cheat_tests' -Target 'crackdown_grenade_cheat_tests' -Kind 'runtime' -Groups @('runtime') -Quiet -Nominal 5))
    $catalog.Add((Test-Step 'title thread shutdown tests (headless runtime)' -Exe 'crackdown_title_thread_shutdown_tests' `
        -Target 'crackdown_title_thread_shutdown_tests' -Kind 'runtime' -Groups @('runtime', 'cpu', 'lote1', 'lote3', 'lote4', 'lote5') -Quiet -Nominal 5))
    $catalog.Add((Test-Step 'audio hook guest memory while the runtime shuts down (headless runtime)' -Exe 'crackdown_guest_memory_shutdown_tests' `
        -Target 'crackdown_guest_memory_shutdown_tests' -Kind 'runtime' -Groups @('runtime', 'audio', 'shutdown', 'lote3') -Quiet -Nominal 5))
    $catalog.Add((Test-Step 'game receive wait over the runtime WSA events: index, timeout, failure, pumping (headless runtime)' `
        -Exe 'crackdown_netwait_runtime_tests' -Target 'crackdown_netwait_runtime_tests' -Kind 'runtime' -Groups @('runtime', 'online') -Quiet -Nominal 5))
    $catalog.Add((Test-Step 'logging across the ReXGlue library boundary: "{}" arguments, levels, threads (headless runtime)' `
        -Exe 'crackdown_log_abi_runtime_tests' -Target 'crackdown_log_abi_runtime_tests' -Kind 'runtime' -Groups @('runtime', 'logging', 'issue39') -Quiet -Nominal 5))
    foreach ($guest in @(@('base', 'generated\default'), @('tu6', 'generated\tu6'))) {
        $target = "crackdown_session_$($guest[0])_runtime_tests"
        if (-not (Test-Path -LiteralPath (Join-Path $script:RepoRoot "$($guest[1])\crackdown_pch.h") -PathType Leaf)) {
            $catalog.Add((Test-Step $target -Target $target -Kind 'skip' -Groups @('runtime', 'online') -Key $target -Nominal 0 `
                -BlockedReason "requires the local codegen output in $($guest[1]) (tools\codegen.ps1 makes it from game\assets\Default.xex)"))
            continue
        }
        $catalog.Add((Test-Step "online session lifecycle on the $($guest[0]) guest's own session code (headless runtime)" `
            -Exe $target -Target $target -Kind 'runtime' -Groups @('runtime', 'online') -Quiet -Nominal 15))
    }
    # These two use classes the modules hide, so they link the module objects of the patched SDK build instead.
    $internalTests = @(
        @('Lote 1 runtime hardening tests (patched SDK module objects)', 'crackdown_lote1_runtime_tests', @('runtime', 'lote1', 'lote2', 'lote3', 'lote4', 'lote5', 'lote6', 'lote7')),
        @('Lote 3 audio, XMA and mixer runtime tests (patched SDK module objects)', 'crackdown_lote3_audio_runtime_tests', @('runtime', 'audio', 'lote3', 'lote4')))
    foreach ($entry in $internalTests) {
        $internalName = $entry[1]
        $internalRunner = Join-Path $script:RepoRoot 'tools\run-sdk-internal-test.ps1'
        $internalConfig = $RuntimeConfig
        $catalog.Add((Test-Step $entry[0] -Kind 'runtime' -Groups $entry[2] -Key $internalName -Quiet -Nominal 60 -Command {
            [pscustomobject]@{
                Skip = ''; File = (Get-Process -Id $PID).Path
                Arguments = @('-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File',
                    $internalRunner, '-Name', $internalName, '-Config', $internalConfig)
            }
        }.GetNewClosure()))
    }
    $catalog.Add((Test-Step 'Lote 5 CPU performance, timers, waits and MMIO runtime tests (patches 0124-0128)' -Exe 'crackdown_lote5_cpu_runtime_tests' `
        -Target 'crackdown_lote5_cpu_runtime_tests' -Kind 'runtime' -Groups @('runtime', 'cpu', 'lote5', 'lote6', 'lote7') -Quiet -Nominal 6))
    $catalog.Add((Test-Step 'Lote 8 SDL3 controller DB and InputSystem runtime tests (patches 0147, 0179)' -Exe 'crackdown_lote8_sdl_input_tests' `
        -Target 'crackdown_lote8_sdl_input_tests' -Kind 'runtime' -Groups @('runtime', 'input', 'lote8') -Quiet -Nominal 5))
    $catalog.Add((Test-Step 'terrain LOD bias and stacked layer filter in the DXBC and SPIR-V translators (patches 0192, 0193)' `
        -Exe 'crackdown_texture_translation_tests' -Target 'crackdown_texture_translation_tests' -Kind 'runtime' `
        -Groups @('runtime', 'graphics', 'gpu', 'issue41') -Quiet -Nominal 3))
    $catalog.Add((Test-Step 'Lote 11 XDBF, AchievementManager and UserProfile runtime tests (patches 0148-0152)' -Exe 'crackdown_lote11_runtime_tests' `
        -Target 'crackdown_lote11_runtime_tests' -Kind 'runtime' -Groups @('runtime', 'save', 'content', 'lote11') -Quiet -Nominal 5))
    $catalog.Add((Test-Step 'cache device, legacy save layout and filesystem containment (headless runtime)' -Exe 'crackdown_cache_device_tests' `
        -Target 'crackdown_cache_device_tests' -Kind 'runtime' -Groups @('runtime', 'save', 'content', 'lote11', 'lote17_5') -Quiet -Nominal 5))
    $catalog.Add((Test-Step 'Brazilian Portuguese folders and Free-For-All routing on the SDK file system (headless runtime)' `
        -Exe 'crackdown_localization_runtime_tests' -Target 'crackdown_localization_runtime_tests' -Kind 'runtime' `
        -Groups @('runtime', 'content', 'localization') -Quiet -Nominal 30))
    $catalog.Add((Test-Step 'file links across mounts, overlays and unmounts on the SDK file system (headless runtime)' `
        -Exe 'crackdown_filesystem_link_tests' -Target 'crackdown_filesystem_link_tests' -Kind 'runtime' `
        -Groups @('runtime', 'content', 'localization', 'save') -Quiet -Nominal 5))
    $catalog.Add((Test-Step 'guest stop request reaches a thread waiting in a hook (headless runtime)' -Exe 'crackdown_guest_stop_tests' `
        -Target 'crackdown_guest_stop_tests' -Kind 'runtime' -Groups @('runtime', 'shutdown', 'lote17_5') -Quiet -Nominal 3))
    $catalog.Add((Test-Step 'stored setting names on the SDK settings registry and the shipped config (headless runtime)' `
        -Exe 'crackdown_settings_migration_tests' -Target 'crackdown_settings_migration_tests' -Kind 'runtime' `
        -Groups @('runtime', 'lote17_5') -Quiet -Nominal 3))
    $catalog.Add((Test-Step 'active log resolution tests (headless runtime)' -Exe 'crackdown_active_log_tests' `
        -Target 'crackdown_active_log_tests' -Kind 'runtime' -Groups @('runtime', 'diagnostics', 'lote4') -Quiet -Nominal 3))
    $catalog.Add((Test-Step 'detailed logging and session handoff tests (headless runtime)' -Exe 'crackdown_log_filter_tests' `
        -Target 'crackdown_log_filter_tests' -Kind 'runtime' -Groups @('runtime', 'diagnostics', 'lote4') -Quiet -Nominal 8))
    $catalog.Add((Test-Step 'frame rate title before a title runtime exists (headless runtime)' -Exe 'crackdown_frame_rate_prelaunch_tests' `
        -Target 'crackdown_frame_rate_prelaunch_tests' -Kind 'runtime' -Groups @('runtime', 'launcher', 'lote17_5') -Quiet -Nominal 3))
    $catalog.Add((Test-Step 'Bug Report ImGui frames and present effect compatibility (headless runtime)' `
        -Exe 'crackdown_bug_report_imgui_tests' -Target 'crackdown_bug_report_imgui_tests' -Kind 'runtime' `
        -Groups @('runtime', 'launcher', 'display', 'lote14') -Quiet -Nominal 3))
    $catalog.Add((Test-Step 'Overlay blue palette, launcher style isolation and 100/150/225% frames (headless ImGui)' `
        -Exe 'crackdown_overlay_theme_tests' -Target 'crackdown_overlay_theme_tests' -Kind 'runtime' `
        -Groups @('runtime', 'launcher', 'display', 'theme') -Quiet -Nominal 3))
    $catalog.Add((Test-Step 'Controls binding rows at 100/150/225% display scaling (headless ImGui)' `
        -Exe 'crackdown_binding_editor_layout_tests' -Target 'crackdown_binding_editor_layout_tests' -Kind 'runtime' `
        -Groups @('runtime', 'launcher', 'display', 'input', 'lote8') -Quiet -Nominal 3))

    $catalog.Add((Test-Step 'shutdown order tests, headless (SDL offscreen driver, no visible window)' -Exe 'crackdown_shutdown_order_headless_tests' `
        -Target 'crackdown_shutdown_order_headless_tests' -Kind 'runtime' -Groups @('runtime', 'lote1') -Quiet -Nominal 60))
    $catalog.Add((Test-Step 'shutdown order tests (SDL window teardown)' -Exe 'crackdown_shutdown_order_tests' `
        -Target 'crackdown_shutdown_order_tests' -Kind 'manual' -Groups @('runtime', 'lote1', 'manual') -Manual `
        -ManualReason 'manual/graphical: creates an SDL window; build with tools\build.ps1 -Target crackdown_shutdown_order_tests and run manually' -Nominal 15))

    return $catalog.ToArray()
}

$catalog = Build-TestCatalog

if ($ListGroups) {
    Write-Host 'Available test groups:' -ForegroundColor Cyan
    foreach ($g in $script:ValidGroups) {
        $members = if ($g -eq 'all') { @($catalog) } else { @($catalog | Where-Object { $_.Groups -contains $g }) }
        $autoCount = @($members | Where-Object { -not $_.Manual }).Count
        $manualCount = @($members | Where-Object { $_.Manual }).Count
        $suffix = if ($manualCount -gt 0) { " ($autoCount headless, $manualCount manual/graphical)" } else { " ($autoCount headless)" }
        Write-Host ("  {0,-12} {1}" -f $g, $suffix) -ForegroundColor Green
        if ($g -ne 'all') {
            $names = @($members | ForEach-Object { $n = Get-TestName $_; if ($_.Manual) { "$n [MANUAL]" } else { $n } })
            Write-Host ("    " + ($names -join ', ')) -ForegroundColor DarkGray
        }
    }
    exit 0
}

try {
    $selected = @(Select-TestSteps $catalog $script:ValidGroups $requestedGroup $Filter)
} catch {
    Write-Host "ERROR: $($_.Exception.Message)" -ForegroundColor Red
    exit 1
}

if ($selected.Count -eq 0) {
    Write-Host "ERROR: No tests matched group '$requestedGroup'$(if ($Filter) { " and filter '$Filter'" })." -ForegroundColor Red
    exit 1
}

# The runtime and the SDK source workspace are what the runtime and patch-aware tests are built on: prepare them once, then
# select again, so the groups that were blocked only for the missing workspace can run.
$needsRuntime = @($selected | Where-Object { $_.Kind -eq 'runtime' -and $_.Target }).Count -gt 0
$needsWorkspace = @($selected | Where-Object { $_.BlockedReason -like '*SDK source workspace*' }).Count -gt 0
if (-not $NoBuild -and ($needsRuntime -or $needsWorkspace)) {
    try {
        $preparedLayout = Get-RexglueLayout $script:RepoRoot $RuntimeConfig
        $null = Initialize-RexglueSdk $script:RepoRoot $preparedLayout.Baseline
        Update-RexglueRuntime $preparedLayout $Jobs
        $preparedWorkspace = Get-ReadySdkWorkspace $script:RepoRoot $preparedLayout.Baseline
        if ($preparedWorkspace) { $script:SdkSourceDir = $preparedWorkspace.Path }
        $catalog = Build-TestCatalog
        $selected = @(Select-TestSteps $catalog $script:ValidGroups $requestedGroup $Filter)
    } catch {
        Write-Host "ERROR: $($_.Exception.Message)" -ForegroundColor Red
        exit 1
    }
}

# Separate default build directories prevent pure-logic and runtime CMake configs from invalidating each other.
if ($BuildDir) {
    $resolvedBuildDir = if ([IO.Path]::IsPathRooted($BuildDir)) { $BuildDir } else { Join-Path $script:RepoRoot $BuildDir }
    $script:PureBuildDir = $resolvedBuildDir
    $script:RuntimeBuildDir = $resolvedBuildDir
} else {
    $script:PureBuildDir = Join-Path $script:RepoRoot 'out\tests'
    $script:RuntimeBuildDir = Join-Path $script:RepoRoot "out\tests-runtime-$($RuntimeConfig.ToLowerInvariant())"
}

$pureTargets = @($selected | Where-Object { $_.Kind -eq 'pure' -and $_.Target } | ForEach-Object { $_.Target } | Select-Object -Unique)
$runtimeTargets = @($selected | Where-Object { $_.Kind -eq 'runtime' -and $_.Target } | ForEach-Object { $_.Target } | Select-Object -Unique)

$availMemMB = Get-AvailableMemoryMB
$jobPlan = Get-BuildJobLimit -RequestedJobs $Jobs -AvailableMemoryMB $availMemMB -EnvOverride "$($env:CRACKDOWN_TEST_JOBS)" -Sequential:$Sequential
$memLabel = if ($null -ne $jobPlan.AvailableMemoryMB) { "$($jobPlan.AvailableMemoryMB) MiB free" } else { 'memory unavailable' }
$testWorkerPolicy = Get-TestWorkerPolicy $Jobs "$($env:CRACKDOWN_TEST_WORKERS)" ([bool]$Sequential) ([Environment]::ProcessorCount) $availMemMB
Write-Host "Concurrency: $($jobPlan.Jobs) compile job(s) ($($jobPlan.Source); $memLabel, $($jobPlan.CpuCount) logical CPUs), $($testWorkerPolicy.Workers) test worker(s) ($($testWorkerPolicy.From))" -ForegroundColor DarkGray
Write-Marker "@@crackdown-meta|Selection: group $requestedGroup$(if ($Filter) { ", filter '$Filter'" }), $($selected.Count) groups, runtime config $RuntimeConfig$(if ($NoBuild) { ', no build' })"
Write-Marker "@@crackdown-meta|Test workers: $($testWorkerPolicy.Workers) ($($testWorkerPolicy.From))"
Write-Marker "@@crackdown-meta|Build jobs: $($jobPlan.Jobs) ($($jobPlan.Source); $memLabel, $($jobPlan.CpuCount) logical CPUs)"

$script:BuildWarnings = 0
$script:BuildLinkerWarnings = 0

function Invoke-CMakeConfigureIfNeeded([string]$Dir, [string]$BuildType, [bool]$EnableRuntime, $Toolchain) {
    $cache = Read-CMakeCache $Dir
    $ninjaFile = Join-Path $Dir 'build.ninja'
    $runtimeWant = if ($EnableRuntime) { 'ON' } else { 'OFF' }
    $cacheRuntime = if ($cache.ContainsKey('CRACKDOWN_BUILD_RUNTIME_TESTS')) { $cache['CRACKDOWN_BUILD_RUNTIME_TESTS'] } else { 'OFF' }
    $needsConfigure = -not (Test-Path -LiteralPath $ninjaFile -PathType Leaf) -or
        $cache['CMAKE_BUILD_TYPE'] -ne $BuildType -or
        $cacheRuntime -ne $runtimeWant -or
        -not (Test-SdkSourceCacheCurrent $cache) -or
        -not (Test-SamePath $cache['CMAKE_CXX_COMPILER'] $Toolchain.ClangXX) -or
        -not (Test-SamePath $cache['CMAKE_LINKER'] $Toolchain.LldLink)
    if (-not $needsConfigure) { return }
    Write-Step "Configuring CMake ($BuildType, runtime=$runtimeWant) in $Dir"
    $cmakeArgs = @(
        '-S', (Join-Path $script:RepoRoot 'tests'),
        '-B', $Dir,
        '-G', 'Ninja',
        "-DCMAKE_BUILD_TYPE=$BuildType",
        "-DCMAKE_CXX_COMPILER:FILEPATH=$($Toolchain.ClangXX)",
        "-DCMAKE_LINKER:FILEPATH=$($Toolchain.LldLink)",
        "-DCMAKE_MAKE_PROGRAM:FILEPATH=$($Toolchain.Ninja)",
        "-DCRACKDOWN_BUILD_RUNTIME_TESTS=$runtimeWant"
    )
    if ($script:SdkSourceDir) { $cmakeArgs += "-DCRACKDOWN_SDK_SRC_DIR=$($script:SdkSourceDir.Replace('\', '/'))" }
    & $Toolchain.CMake @cmakeArgs | Out-Host
    if ($LASTEXITCODE) { throw "CMake configure failed ($LASTEXITCODE)" }
}

function Invoke-CMakeBuildTargets([string]$Dir, [string[]]$Targets, [int]$ParallelJobs, $Toolchain) {
    if ($Targets.Count -eq 0) { return }
    Write-Step "Building $($Targets.Count) test target(s) in $Dir (-j $ParallelJobs)"
    $buildArgs = @('--build', $Dir, '--target') + $Targets + @('--parallel', "$ParallelJobs")
    # Lines are passed on as they arrive, so a compact run can follow the compile; ninja's own noise stays out of the way.
    $code = Invoke-StreamedTool $Toolchain.CMake $buildArgs {
        param([string]$Line)
        if ($script:SuiteLogDir -and $Line.StartsWith('@@crackdown-')) { $Line = " $Line" }
        $kind = Get-DiagnosticKind $Line 'Compile'
        if ($kind) {
            if ($kind -eq 'linker') { $script:BuildLinkerWarnings++ } else { $script:BuildWarnings++ }
            Write-Host $Line -ForegroundColor Yellow
        } elseif ($Line -match '(?i)\berror:|ninja: build stopped|FAILED:') {
            Write-Host $Line -ForegroundColor Red
        } elseif ($Line -notmatch '^ninja: no work to do\.$') {
            Write-Host $Line
        }
    }
    if ($code -ne 0) { throw "Test build failed ($code)" }
}

$SavedEnv = $null
$BuildFailure = $null
try {
    if ($runtimeTargets.Count -gt 0) {
        $runtimeLayout = Get-RexglueLayout $script:RepoRoot $RuntimeConfig
        $runtimeProblems = @(Get-RexglueInstallProblems $runtimeLayout)
        if ($runtimeProblems.Count -gt 0) {
            throw "Installed ReXGlue runtime ($RuntimeConfig) is not current with patches\rexglue-sdk: $($runtimeProblems -join '; '). Run without -NoBuild to rebuild it"
        }
        Write-Host "ReXGlue runtime ($RuntimeConfig): current ($(Get-RexglueSummary $runtimeLayout))" -ForegroundColor DarkGray
        Write-Marker "@@crackdown-meta|ReXGlue $($runtimeLayout.Baseline['SDK_VERSION']) at $($runtimeLayout.Baseline['SDK_COMMIT'].Substring(0, 12)), runtime ${RuntimeConfig}: $(Get-RexglueSummary $runtimeLayout)"
    }

    if (-not $NoBuild -and ($pureTargets.Count -gt 0 -or $runtimeTargets.Count -gt 0)) {
        $Toolchain = Get-BuildToolchain
        $SavedEnv = Save-BuildEnvironment
        Import-BuildEnvironment $Toolchain
        if ($pureTargets.Count -gt 0) {
            Invoke-CMakeConfigureIfNeeded $script:PureBuildDir 'RelWithDebInfo' $false $Toolchain
            Invoke-CMakeBuildTargets $script:PureBuildDir $pureTargets $jobPlan.Jobs $Toolchain
        }
        if ($runtimeTargets.Count -gt 0) {
            Invoke-CMakeConfigureIfNeeded $script:RuntimeBuildDir $RuntimeConfig $true $Toolchain
            Invoke-CMakeBuildTargets $script:RuntimeBuildDir $runtimeTargets $jobPlan.Jobs $Toolchain
        }
    }

    if ($runtimeTargets.Count -gt 0) {
        Sync-TestRuntimeDll $runtimeLayout $script:RuntimeBuildDir
    }
} catch {
    $BuildFailure = $_.Exception.Message
} finally {
    if ($null -ne $SavedEnv) { Restore-BuildEnvironment $SavedEnv }
}

if ($BuildFailure) {
    Write-Host "ERROR: $BuildFailure" -ForegroundColor Red
    exit 1
}

$script:BuildSeconds = $script:Clock.Elapsed.TotalSeconds
$script:failed = New-Object System.Collections.Generic.List[string]
$script:captured = @{}
$script:skipped = @{}
$script:blocked = @{}
$script:exitCodes = @{}
$script:mode = if ($Filter) { "$requestedGroup|filter=$Filter" } else { $requestedGroup }
$finishedRun = $false

$cacheMode = Initialize-ResultCache ([bool]$Incremental) ([bool]$Fresh)
Remove-StaleCacheTemps
Write-Marker "@@crackdown-meta|Result cache: $cacheMode"
$historyPath = Join-Path $script:RepoRoot 'out\test-history\timings.json'
$script:History = New-TestHistory $historyPath
$interactive = Test-InteractiveConsole
$workerPolicy = Get-TestWorkerPolicy $Jobs "$($env:CRACKDOWN_TEST_WORKERS)" ([bool]$Sequential) ([Environment]::ProcessorCount) $availMemMB
$script:TestWorkers = $workerPolicy.Workers
$script:TestFreeMemoryMB = if ($null -ne $availMemMB) { [Math]::Max(1024, [int]$availMemMB - $script:ReserveMemoryMB) } else { $null }
$groups = @($selected | ForEach-Object {
    $name = Get-TestName $_
    if ($_.Manual -or $_.SkipReason -or $_.BlockedReason) {
        New-ProgressGroup $name $_.Platform 'main' 0 0.0 $true $null
    } else {
        $estimate = Get-DurationEstimate $script:History $_.Platform $script:mode $name $_.Nominal
        if ($cacheMode -eq 'incremental' -and (Resolve-GroupCache $_ (Get-GroupSchedule $_ $name)).Cached) { $estimate = [pscustomobject]@{ Seconds = 0.0; Known = $true; Previous = $null } }
        $phase = if ($workerPolicy.Parallel -and (Get-GroupSchedule $_ $name).Alone) { 1 } else { 0 }
        New-ProgressGroup $name $_.Platform 'main' $phase $estimate.Seconds $estimate.Known $estimate.Previous
    }
})
$script:Progress = New-ProgressReporter $groups $script:Clock.Elapsed.TotalSeconds $interactive {
    param([string]$Text, [bool]$NoNewline)
    if ($NoNewline) { Write-Host $Text -NoNewline } else { Write-Host $Text }
} 0 $script:StartClock

$script:Progress.Workers = $script:TestWorkers
if ($script:SuiteLogDir) { $script:Progress.EtaSink = { param([string]$Line) Write-Marker $Line } }
Write-Host $(if ($interactive) {
    'Progress: animated line (set CRACKDOWN_TEST_ANIMATE=0 for plain lines)'
} else {
    'Progress: plain RUNNING lines every 30 s (set CRACKDOWN_TEST_ANIMATE=1 to force the animated line)'
}) -ForegroundColor DarkGray

try {
    Invoke-TestList $selected
    $finishedRun = $true
    Complete-ProgressRun $script:Progress $script:Clock.Elapsed.TotalSeconds
} finally {
    Stop-LiveNative
    Clear-ProgressLine $script:Progress
    Write-Host ''
    Write-RunReport $finishedRun
}

$treeStable = Confirm-ResultCacheSession
if (-not $treeStable) { Write-Host 'NOTE: the working tree changed while the tests ran; the results of this run were not kept for -Incremental.' -ForegroundColor Yellow }
$ranCount = $selected.Count - $script:skipped.Count
$passCount = $ranCount - $script:failed.Count - $script:blocked.Count
$manualSkipped = @($selected | Where-Object { $_.Manual } | ForEach-Object { Get-TestName $_ })
Write-Host ''
if ($script:cached.Count) { Write-Host ('Executed in this run: {0} PASS | CACHED PASS (not run now): {1}' -f ($passCount - $script:cached.Count), $script:cached.Count) -ForegroundColor Cyan }
Write-Host ('Result: {0} PASS, {1} FAIL, {2} SKIPPED, {3} BLOCKED | Compiler warnings: {4} | Linker warnings: {5}' -f $passCount, $script:failed.Count, $script:skipped.Count, $script:blocked.Count, $script:BuildWarnings, $script:BuildLinkerWarnings) -ForegroundColor Cyan
foreach ($name in $script:skipped.Keys) {
    $tag = if ($manualSkipped -contains $name) { 'MANUAL/SKIPPED' } else { 'SKIPPED' }
    Write-Host "  ${tag}: $name ($($script:skipped[$name]))" -ForegroundColor Yellow
}
foreach ($name in $script:blocked.Keys) {
    Write-Host "  BLOCKED: $name ($($script:blocked[$name]))" -ForegroundColor Yellow
}
if ($script:failed.Count -gt 0) {
    Write-Host ('FAILED: ' + ($script:failed -join ', ')) -ForegroundColor Red
    exit 1
}
if ($script:blocked.Count -gt 0) {
    Write-Host ('BLOCKED: ' + (($script:blocked.Keys | Sort-Object) -join ', ')) -ForegroundColor Yellow
    exit 2
}
Write-Host 'All selected headless tests passed.' -ForegroundColor Green
exit 0

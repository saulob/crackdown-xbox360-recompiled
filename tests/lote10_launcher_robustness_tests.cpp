// Lote 10 regression tests: 60 Hz launcher pacing, minimized/idle policy, present stall diagnostics,
// hidden startup reveal, async GPU cache preservation, startup recovery, window placement & DPI,
// F11 gating, XInput/SDL3 controller policy, single Play transition, and relaunch loop protection.

#include <climits>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "check.h"
#include "dpi.h"
#include "frame_timing.h"
#include "graphics_adapters.h"
#include "launcher_gamepad_policy.h"
#include "launcher_pacing.h"
#include "launcher_pages.h"
#include "launcher_startup.h"
#include "launcher_transition.h"
#include "lifecycle.h"
#include "relaunch_command.h"
#include "window_placement.h"

using namespace crackdown;

namespace {

// 14.1 Launcher 60 Hz pacing on 60/120/144/165/240/360 Hz displays, stalls, discontinuities, independence.
void TestLauncherPacing60Hz() {
  for (const int display_hz : {60, 120, 144, 165, 240, 360}) {
    LauncherFramePacer pacer;
    const int64_t step_ns = kLauncherNsPerSecond / display_hz;
    int draws = 0;
    for (int64_t t = 0; t < kLauncherNsPerSecond; t += step_ns) {
      const LauncherFrameWait w = pacer.Next(t);
      if (w.draw) {
        ++draws;
      } else {
        CHECK(w.wait_ns > 0 && w.wait_ns <= kLauncherFrameNs);
      }
    }
    CHECK(draws >= 58 && draws <= 61);
  }

  // Long stall must not accumulate frame debt or cause a catch-up burst.
  {
    LauncherFramePacer pacer;
    CHECK(pacer.Next(0).draw);
    CHECK(!pacer.Next(5 * kLauncherNsPerMs).draw);
    // 5-second stall
    CHECK(pacer.Next(5 * kLauncherNsPerSecond).draw);
    // Immediately after recovery, next frame must wait a full interval (no catch-up burst).
    const LauncherFrameWait after = pacer.Next(5 * kLauncherNsPerSecond + 1 * kLauncherNsPerMs);
    CHECK(!after.draw);
    CHECK(after.wait_ns >= kLauncherFrameNs - 2 * kLauncherNsPerMs);
  }

  // Backward clock discontinuity recovers cleanly without hanging.
  {
    LauncherFramePacer pacer;
    CHECK(pacer.Next(10 * kLauncherNsPerSecond).draw);
    CHECK(pacer.Next(2 * kLauncherNsPerSecond).draw);
    const LauncherFrameWait w = pacer.Next(2 * kLauncherNsPerSecond + 5 * kLauncherNsPerMs);
    CHECK(!w.draw && w.wait_ns <= kLauncherFrameNs);
  }

  // WakeUp and Shutdown interrupt waiting immediately.
  {
    LauncherFramePacer pacer;
    CHECK(pacer.Next(0).draw);
    CHECK(!pacer.Next(2 * kLauncherNsPerMs).draw);
    pacer.WakeUp();
    CHECK(pacer.Next(3 * kLauncherNsPerMs).draw);
    CHECK(!pacer.Next(4 * kLauncherNsPerMs).draw);
    pacer.RequestShutdown();
    CHECK(pacer.Next(5 * kLauncherNsPerMs).draw);
  }

  // Launcher pacing is completely independent of gameplay FramePacer rates (30/60/120/Unlimited).
  {
    FramePacer game_pacer;
    const auto f120 = game_pacer.Next(120, 0);
    CHECK(std::fabs(f120.step.seconds - (1.0 / 120.0)) < 1e-6);
    const auto f_unlim = game_pacer.Next(kFrameRateUnlimited, 1'000'000);
    CHECK(f_unlim.release_ns == 1'000'000);
  }
}

// 14.2 Minimized and occluded window behavior.
void TestMinimizedAndIdlePolicy() {
  const auto visible = EvaluateLauncherIdle({true, false, false, true, false, false});
  CHECK(visible.build_ui && visible.present && visible.poll_controllers && visible.poll_background);
  CHECK(visible.frame_interval_ns == kLauncherFrameNs);

  const auto unfocused = EvaluateLauncherIdle({true, false, false, false, false, false});
  CHECK(unfocused.build_ui && unfocused.present && !unfocused.poll_controllers && unfocused.poll_background);

  const auto minimized = EvaluateLauncherIdle({true, true, false, false, true, false});
  CHECK(!minimized.build_ui && !minimized.present && !minimized.poll_controllers && minimized.poll_background);
  CHECK(minimized.frame_interval_ns == kLauncherMinimizedIntervalNs);

  const auto occluded = EvaluateLauncherIdle({true, false, true, false, false, false});
  CHECK(!occluded.build_ui && !occluded.present && !occluded.poll_controllers && occluded.poll_background);
  CHECK(occluded.frame_interval_ns == kLauncherOccludedIntervalNs);

  const auto shutdown = EvaluateLauncherIdle({true, true, false, false, true, true});
  CHECK(!shutdown.build_ui && !shutdown.present && shutdown.frame_interval_ns == 0);
}

// 14.3 Present stall diagnostics & CPU time vs blocked waiting.
void TestPresentStallAndCpuDiagnostics() {
  PresentStallTracker tracker;
  const int64_t t0 = 1'000'000'000;

  // Normal present does not trigger stall.
  CHECK(!tracker.Observe(t0, {"launcher_interactive", "play", "d3d12", "windowed", 16 * kLauncherNsPerMs, false, false})
             .should_log);

  // Slow present triggers stall report with context.
  const auto r1 =
      tracker.Observe(t0 + kLauncherNsPerSecond,
                      {"launcher_interactive", "graphics", "d3d12", "windowed", 120 * kLauncherNsPerMs, false, false});
  CHECK(r1.should_log);
  CHECK(r1.line.find("backend=d3d12") != std::string::npos);
  CHECK(r1.line.find("page=graphics") != std::string::npos);

  // Repeated stall within rate-limit interval is suppressed.
  CHECK(!tracker
             .Observe(t0 + 2 * kLauncherNsPerSecond,
                      {"launcher_interactive", "graphics", "d3d12", "windowed", 120 * kLauncherNsPerMs, false, false})
             .should_log);
  CHECK(tracker.suppressed_count() == 1);

  // Resize stall below resize threshold (250ms) is ignored.
  CHECK(!tracker
             .Observe(t0 + 20 * kLauncherNsPerSecond,
                      {"launcher_interactive", "display", "d3d12", "windowed", 150 * kLauncherNsPerMs, true, false})
             .should_log);

  // Device loss bypasses rate-limit.
  const auto loss = tracker.Observe(
      t0 + 2 * kLauncherNsPerSecond + kLauncherNsPerMs,
      {"launcher_interactive", "play", "d3d12", "windowed", 10 * kLauncherNsPerMs, false, true});
  CHECK(loss.should_log);
  CHECK(loss.line.find("device_lost=1") != std::string::npos);
  CHECK(loss.suppressed_since_last == 1);

  // Loop monitor distinguishes active UI CPU time from blocked waiting.
  LauncherLoopMonitor monitor;
  int64_t now = 0;
  int64_t cpu = 0;
  // Warmup (3s)
  for (int i = 0; i < 200; ++i) {
    now += kLauncherFrameNs;
    cpu += 500'000;  // 0.5 ms active CPU per 16.6 ms frame (~3%)
    monitor.RecordFrame(now, {400'000, 100'000, 16'000'000}, cpu);
  }
  // Measurement window (5s): 300 frames, ~3% CPU, ~95% wait
  std::optional<LauncherLoopSample> sample;
  for (int i = 0; i < 310 && !sample; ++i) {
    now += kLauncherFrameNs;
    cpu += 500'000;
    monitor.RecordWait(15'000'000);
    sample = monitor.RecordFrame(now, {400'000, 100'000, 1'000'000}, cpu);
  }
  CHECK(sample.has_value());
  CHECK(sample->first);
  CHECK(sample->hz >= 58.0 && sample->hz <= 62.0);
  CHECK(sample->ui_thread_cpu_pct >= 1 && sample->ui_thread_cpu_pct <= 6);
  CHECK(!sample->excessive_rate);
  CHECK(!sample->present_stall);

  // Missing CPU timing (-1) reports -1 cleanly.
  LauncherLoopMonitor no_cpu;
  int64_t t = 0;
  std::optional<LauncherLoopSample> s2;
  for (int i = 0; i < 600 && !s2; ++i) {
    t += kLauncherFrameNs;
    s2 = no_cpu.RecordFrame(t, {200'000, 0, 1'000'000}, -1);
  }
  CHECK(s2.has_value() && s2->ui_thread_cpu_pct == -1);
  CHECK(NowMonotonicNs() > 0);
}

// 14.4 & 14.5 Startup stages, window reveal, GPU plugin check, recovery state machine & error report.
void TestStartupRevealAndRecovery() {
  StartupStageTracker stages;
  stages.Start(100 * kLauncherNsPerMs);
  stages.Mark(StartupStage::kSettingsReady, 120 * kLauncherNsPerMs);
  stages.Mark(StartupStage::kWindowCreated, 150 * kLauncherNsPerMs);
  stages.Fail(StartupStage::kRendererInitStarted, 200 * kLauncherNsPerMs, "D3D12 device init failed");
  CHECK(stages.last_successful_stage() == StartupStage::kWindowCreated);
  CHECK(stages.failed_stage() == StartupStage::kRendererInitStarted);
  CHECK(stages.Record(StartupStage::kWindowCreated).elapsed_ms == 50);

  // Hidden -> FirstFrameSubmitted -> FirstFramePresented -> Revealed
  WindowRevealController reveal;
  reveal.Begin(1'000'000'000);
  CHECK(!reveal.revealed());
  reveal.OnFrameSubmitted();
  CHECK(reveal.state() == WindowRevealState::kFirstFrameSubmitted);
  CHECK(reveal.OnFramePresented());
  CHECK(reveal.revealed());
  CHECK(!reveal.OnFramePresented());  // idempotent

  // Safety timeout prevents process from staying invisibly stuck.
  WindowRevealController timeout_reveal;
  timeout_reveal.Begin(1'000'000'000);
  CHECK(!timeout_reveal.CheckTimeout(2'000'000'000));
  CHECK(timeout_reveal.CheckTimeout(1'000'000'000 + WindowRevealController::kRevealSafetyTimeoutNs));
  CHECK(timeout_reveal.revealed() && timeout_reveal.timed_out());

  // Failure / cancellation prevents accidental reveal.
  WindowRevealController fail_reveal;
  fail_reveal.Begin(0);
  fail_reveal.OnFailure();
  CHECK(!fail_reveal.CheckTimeout(10 * kLauncherNsPerSecond));
  CHECK(!fail_reveal.revealed());

  // Recovery state machine
  CHECK(StartupRecoveryStateMachine::Evaluate({false, true, true, true, false, false, true, 0}) ==
        StartupOutcome::kLauncherReady);
  CHECK(StartupRecoveryStateMachine::Evaluate({false, true, true, true, false, true, true, 0}) ==
        StartupOutcome::kLauncherReadyRecoverableGraphics);
  CHECK(StartupRecoveryStateMachine::Evaluate({false, true, true, false, true, false, false, 0}) ==
        StartupOutcome::kLauncherFallbackAvailable);
  CHECK(StartupRecoveryStateMachine::Evaluate({false, true, false, false, false, false, true, 0}) ==
        StartupOutcome::kIndependentErrorUiRequired);
  CHECK(StartupRecoveryStateMachine::Evaluate({false, false, true, false, false, false, false, 0}) ==
        StartupOutcome::kHeadlessErrorReportingRequired);
  CHECK(StartupRecoveryStateMachine::Evaluate({true, true, true, false, false, false, false, 0}) ==
        StartupOutcome::kStartupCancelled);
  CHECK(StartupRecoveryStateMachine::CanRetryGraphicsInit(0, true, true));
  CHECK(!StartupRecoveryStateMachine::CanRetryGraphicsInit(StartupRecoveryStateMachine::kMaxGraphicsInitRetries, true,
                                                           true));
  CHECK(!StartupRecoveryStateMachine::CanRetryGraphicsInit(0, false, true));

  // GPU plugin config validation in isolated temporary directory
  check::TempDir temp;
  const std::filesystem::path missing_toml = temp.path() / "crackdown.toml";
  CHECK(CheckGpuPluginConfig("rexgpu-xenos.dll", missing_toml).empty());
  CHECK(CheckGpuPluginConfig("", missing_toml).find("not found") != std::string::npos);
  check::WriteText(missing_toml, "[General]\nfullscreen = false\n");
  CHECK(CheckGpuPluginConfig("", missing_toml).find("gpu_plugin") != std::string::npos);

  // Actionable error report never advises deleting user_data.
  const std::string report = FormatStartupErrorReport(
      {"Renderer failed", "Direct3D 12", "2", true, false, {}, "<local-path>/logs"});
  CHECK(report.find("Direct3D 12") != std::string::npos);
  CHECK(report.find("Compatible GPU detected: Yes") != std::string::npos);
  CHECK(report.find("delete") == std::string::npos);
  CHECK(report.find("user_data") == std::string::npos);
}

// 14.6 Valid cache preservation & configured vs effective GPU separation.
void TestHardwareCachePreservation() {
  HardwareDiscoveryCache cache("d3d12");
  CHECK(cache.Snapshot().state == HardwareCacheState::kNoDataYet);

  const uint64_t g1 = cache.BeginRefresh("d3d12");
  CHECK(cache.Snapshot().state == HardwareCacheState::kLoading);
  CHECK(cache.Snapshot().loading);

  std::vector<GraphicsAdapter> gpus = {
      {0, "GPU Alpha", 0x10DE, 0x2000, 8ULL << 30, 7ULL << 30, "1.0.0.0"},
      {1, "GPU Beta", 0x1002, 0x3000, 12ULL << 30, 10ULL << 30, "2.0.0.0"},
  };
  CHECK(cache.PublishResult(g1, "d3d12", gpus, true, false));
  CHECK(cache.Snapshot().state == HardwareCacheState::kFresh);
  CHECK(cache.Snapshot().adapters.size() == 2);

  // Refresh in progress preserves valid cached data.
  const uint64_t g2 = cache.BeginRefresh("d3d12");
  CHECK(cache.Snapshot().state == HardwareCacheState::kValidCached);
  CHECK(cache.Snapshot().adapters.size() == 2);

  // Stale generation and cancelled results are rejected without clearing cache.
  CHECK(!cache.PublishResult(g1, "d3d12", {}, false, false, false, "stale"));
  CHECK(!cache.PublishResult(g2, "d3d12", {}, false, true, false, "cancelled"));
  CHECK(!cache.PublishResult(g2, "vulkan", {}, true, false, false, "wrong backend"));
  CHECK(cache.Snapshot().adapters.size() == 2);

  // Failed / empty refresh preserves last known valid cache.
  CHECK(!cache.PublishResult(g2, "d3d12", {}, false, false, false, "enum failed"));
  CHECK(cache.Snapshot().state == HardwareCacheState::kValidCached);
  CHECK(cache.Snapshot().adapters.size() == 2);

  // Configured GPU missing preserves configured setting while identifying fallback.
  const EffectiveGpuSelection eff = ResolveEffectiveGpu("5", cache.Snapshot().adapters);
  CHECK(eff.configured == "5");
  CHECK(eff.effective_index == 0);
  CHECK(eff.effective_name == "GPU Alpha");
  CHECK(eff.fallback_active);
  CHECK(eff.any_compatible);

  // Confirmed unavailable clears cache explicitly.
  const uint64_t g3 = cache.BeginRefresh("d3d12");
  CHECK(cache.PublishResult(g3, "d3d12", {}, false, false, true, "no d3d12"));
  CHECK(cache.Snapshot().state == HardwareCacheState::kConfirmedUnavailable);
  CHECK(!cache.Snapshot().has_valid_data);
}

// 14.7 & 14.8 Window placement overflow, negative coordinates, disconnected monitor recovery & DPI.
void TestWindowPlacementAndDpi() {
  const std::vector<Rect> two_monitors = {{-1920, 0, 0, 1040}, {0, 0, 1920, 1040}};
  const std::vector<Rect> primary_only = {{0, 0, 1920, 1040}};

  // Negative coordinate monitor visible when connected, recovered cleanly when disconnected.
  const WindowPlacement on_left{{-1700, 100, -420, 820}, false};
  CHECK(PlacementIsVisible(on_left, two_monitors));
  const auto untouched = RecoverDisconnectedPlacement(on_left, two_monitors);
  CHECK(untouched.has_value() && *untouched == on_left.normal);

  const auto recovered = RecoverDisconnectedPlacement(on_left, primary_only);
  CHECK(recovered.has_value());
  CHECK(recovered->left >= 0 && recovered->top >= 0);
  CHECK(recovered->width() == 1280 && recovered->height() == 720);

  // Signed overflow guard in ReadPlacement.
  struct OverflowSettings {
    int GetInt(const char* key, int) const {
      if (std::string(key) == kLauncherXKey) return INT_MAX - 10;
      if (std::string(key) == kLauncherWidthKey) return 1280;
      if (std::string(key) == kLauncherHeightKey) return 720;
      return 0;
    }
    bool GetBool(const char*, bool) const { return false; }
  };
  CHECK(!PlacementIsSet(ReadPlacement(OverflowSettings{})));

  // DPI 100%, 150%, 225% without double scaling.
  CHECK(ScaleLogicalToPhysical(1280, 1.0f) == 1280);
  CHECK(ScaleLogicalToPhysical(1280, 1.5f) == 1920);
  CHECK(ScaleLogicalToPhysical(1280, 2.25f) == 2880);
  CHECK(ScalePhysicalToLogical(1920, 1.5f) == 1280);
  CHECK(ScalePhysicalToLogical(2880, 2.25f) == 1280);
  const auto fitted = FitClientToWorkArea({2560, 1440}, {1920, 1040}, {16, 39});
  CHECK(fitted.width <= 1904 && fitted.height <= 1001);
}

// 14.10 & 14.11 F11 gating and controller polling policy.
void TestF11AndGamepadPolicy() {
  CHECK(CanToggleLauncherFullscreen(false, true, false, true, false, false, false));
  CHECK(!CanToggleLauncherFullscreen(true, true, false, true, false, false, false));   // starting
  CHECK(!CanToggleLauncherFullscreen(false, true, true, true, false, false, false));   // autorepeat
  CHECK(!CanToggleLauncherFullscreen(false, true, false, false, false, false, false)); // unfocused
  CHECK(!CanToggleLauncherFullscreen(false, true, false, true, true, false, false));   // modal open
  CHECK(!CanToggleLauncherFullscreen(false, true, false, true, false, true, false));   // binding capture
  CHECK(!CanToggleLauncherFullscreen(false, true, false, true, false, false, true));   // gate pending

  // XInput PadSlotScan: empty slots rescanned once per second, connected slots polled every frame.
  PadSlotScan scan;
  int reads = 0;
  scan.Poll(0.0, [&](int slot) {
    ++reads;
    return slot == 0;
  });
  CHECK(reads == 4 && scan.connected(0) && !scan.connected(1) && scan.connected_count() == 1);

  reads = 0;
  scan.Poll(0.5, [&](int slot) {
    ++reads;
    return slot == 0;
  });
  CHECK(reads == 1);  // only connected slot 0 polled

  reads = 0;
  scan.Poll(1.0, [&](int slot) {
    ++reads;
    return slot == 0 || slot == 2;
  });
  CHECK(reads == 4 && scan.connected_count() == 2);

  // Duplicate input prevention: XInput handles Xbox pads, SDL handles PlayStation/generic pads.
  CHECK(!ShouldReadSdlPadWithXInput(true, true));
  CHECK(ShouldReadSdlPadWithXInput(true, false));
  CHECK(ShouldReadSdlPadWithXInput(false, true));
  CHECK(SelectLauncherGamepadBackend(true, true, true) == LauncherGamepadBackend::kHybridXInputAndSdl);
  CHECK(SelectLauncherGamepadBackend(true, true, false) == LauncherGamepadBackend::kXInput);
  CHECK(SelectLauncherGamepadBackend(false, false, true) == LauncherGamepadBackend::kSdl);
  CHECK(SelectLauncherGamepadBackend(true, false, false) == LauncherGamepadBackend::kNone);

  // Verify imgui_gamepad.cpp never calls SDL_PollEvent (avoids competing with ReXGlue event loop).
  const std::string gamepad_src = check::ReadText(std::filesystem::path(CRACKDOWN_SRC_DIR) / "imgui_gamepad.cpp");
  CHECK(gamepad_src.find("SDL_PollEvent(") == std::string::npos);
  CHECK(gamepad_src.find("SDL_PeepEvents(") != std::string::npos);

  // Slow poll diagnostics rate-limiting.
  GamepadPollDiagnostics diag;
  CHECK(!diag.ShouldWarnSlowPoll(1'000'000'000, 5'000'000));
  CHECK(diag.ShouldWarnSlowPoll(2'000'000'000, 20'000'000));
  CHECK(!diag.ShouldWarnSlowPoll(3'000'000'000, 25'000'000));
  CHECK(diag.TakeSuppressed() == 1);
}

// 14.12, 14.13 & 14.14 Play transition guard, relaunch loop prevention & lifecycle classification.
void TestTransitionAndRelaunchLoopGuard() {
  PlayTransitionGuard play;
  CHECK(play.BeginPlay());
  CHECK(!play.BeginPlay());  // duplicate Play rejected
  play.AbortToIdle();
  CHECK(play.BeginPlay());
  CHECK(play.BeginLaunch());
  play.Complete();
  CHECK(!play.BeginPlay());  // cannot re-enter after completion

  RelaunchLoopGuard relaunch(0);
  CHECK(relaunch.TryReserveRelaunch());
  CHECK(!relaunch.TryReserveRelaunch());  // duplicate in-flight rejected
  relaunch.CancelFailedRelaunch();
  CHECK(relaunch.TryReserveRelaunch());
  relaunch.CancelFailedRelaunch();
  CHECK(!relaunch.CanRelaunch());  // reached kMaxRelaunchAttempts (2)
  relaunch.MarkSessionSucceeded();
  CHECK(relaunch.CanRelaunch() && relaunch.attempt() == 0);

  CHECK(RelaunchLoopGuard::ParseAttemptFromArgs({"crackdown.exe", "--crackdown_relaunch_attempt=2"}) == 2);
  CHECK(RelaunchLoopGuard::FormatAttemptArg(1) == "--crackdown_relaunch_attempt=1");
  CHECK(ShowCommandMinimizes(2) && ShowCommandMinimizes(6) && !ShowCommandMinimizes(kHandoffShowCommand));

  // Intentional settings relaunch is normal exit (not crash), while unhandled exception is failure.
  CHECK(IsNormalExit(ExitClassification::kSettingsRelaunch));
  CHECK(!IsFailureExit(ExitClassification::kSettingsRelaunch));
  CHECK(IsFailureExit(ExitClassification::kUnhandledNativeException));

  // Lote 9 header artwork and page order preserved.
  CHECK(kLauncherPageOrder.size() == 11);
  CHECK(std::filesystem::is_regular_file(
      std::filesystem::path(CRACKDOWN_SRC_DIR) / ".." / "assets" / "launcher" / "header-art.png"));
}

}  // namespace

int main() {
  TestLauncherPacing60Hz();
  TestMinimizedAndIdlePolicy();
  TestPresentStallAndCpuDiagnostics();
  TestStartupRevealAndRecovery();
  TestHardwareCachePreservation();
  TestWindowPlacementAndDpi();
  TestF11AndGamepadPolicy();
  TestTransitionAndRelaunchLoopGuard();
  return check::Finish("lote10_launcher_robustness_tests");
}

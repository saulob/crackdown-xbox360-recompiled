// Shared co-op frame rate: the host/guest cap matrix, the fixed agreement for one session, and the production wiring
// that uses the single-player 30/60 pacing instead of a per-peer presentation rate.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "coop_fps.h"
#include "frame_timing.h"

namespace {

int g_checks = 0;
int g_failures = 0;

void Check(bool condition, const char* text) {
  ++g_checks;
  if (!condition) {
    ++g_failures;
    std::printf("FAIL: %s\n", text);
  }
}

std::string ReadFile(const std::string& path) {
  std::ifstream file(path, std::ios::binary);
  std::ostringstream text;
  text << file.rdbuf();
  return text.str();
}

bool Contains(const std::string& text, const std::string& needle) {
  return text.find(needle) != std::string::npos;
}

void TestSettingsCap() {
  std::printf("co-op settings become 30 or 60\n");
  Check(crackdown::coop::RateForSetting(30) == 30, "30 keeps the compatibility rate");
  for (const int rate : {60, 90, 120, 144, 165, 240, 0}) {
    Check(crackdown::coop::RateForSetting(rate) == 60, "every other choice is capped at 60");
  }
  Check(crackdown::coop::RateForSetting(45) == 60, "an unknown saved value is the default 60");
}

void TestAgreementMatrix() {
  std::printf("host and guest agreement matrix\n");
  Check(crackdown::coop::Agree(30, 30) == 30, "host 30 + guest 30 = 30");
  Check(crackdown::coop::Agree(60, 60) == 60, "host 60 + guest 60 = 60");
  Check(crackdown::coop::Agree(240, 60) == 60, "host 240 + guest 60 = 60");
  Check(crackdown::coop::Agree(60, 30) == 30, "host 60 + guest 30 = 30");
  Check(crackdown::coop::Agree(30, 240) == 30, "host 30 + guest 240 = 30");
  Check(crackdown::coop::Agree(0, 0) == 60, "host Unlimited + guest Unlimited = 60");
}

void TestSessionLock() {
  std::printf("one rate per session, no step before the peer\n");
  crackdown::coop::Agreement agreement;
  Check(agreement.Update(7, 240, 0) == 0 && !agreement.agreed(), "no rate before the peer announces one");
  for (int i = 0; i < 120; ++i) Check(agreement.Update(7, 240, 0) == 0, "delayed packets keep the world waiting");
  Check(agreement.Update(7, 240, 30) == 30, "a late guest cap lowers the session before the first step");
  Check(agreement.Update(7, 30, 60) == 30, "the agreed rate does not change during the session");
  Check(agreement.Update(7, 240, 60) == 30, "a local change does not change the session");
  Check(agreement.Update(8, 30, 60) == 30, "a new session negotiates again");
  Check(agreement.Update(8, 240, 60) == 30, "the new session keeps its own rate");
  Check(agreement.Update(0, 240, 60) == 0 && !agreement.agreed(), "leaving co-op clears the agreement");
  Check(agreement.Update(9, 240, 0) == 0, "the next session starts without a stale peer cap");
  Check(agreement.Update(9, 240, 60) == 60, "and negotiates 60 when both allow it");
}

void TestSharedSteps() {
  std::printf("the shared simulation step follows the title rates\n");
  const crackdown::FrameStep thirty = crackdown::FixedFrameStep(30);
  const crackdown::FrameStep sixty = crackdown::FixedFrameStep(60);
  Check(std::fabs(thirty.seconds - 1.0 / 30.0) < 1e-12 && thirty.original_steps == 1.0, "30 uses the shipped step");
  Check(std::fabs(sixty.seconds - 1.0 / 60.0) < 1e-12 && sixty.original_steps == 0.5, "60 uses the title's half step");
  Check(crackdown::LimiterFrameRateFor(30) == 32 && crackdown::LimiterFrameRateFor(60) == 64,
        "each co-op rate uses its single-player limiter");
  Check(crackdown::PresentIntervalFor(30) == 2 && crackdown::PresentIntervalFor(60) == 1,
        "each co-op rate presents at the guest vblank");
  uint32_t total = 0;
  for (uint32_t tick = 0; tick < 300; ++tick) {
    const uint32_t ms = crackdown::coop::FrameMsForTick(tick);
    Check(ms == 16 || ms == 17, "the shared 60 Hz frame time is 16 or 17 ms");
    total += ms;
  }
  Check(total == 5000, "300 shared ticks publish exactly five seconds of frame time");
  Check(crackdown::coop::FrameMsForTick(0) == crackdown::coop::FrameMsForTick(3),
        "the frame time repeats from the shared tick, not a local clock");
}


void TestPacingWindow() {
  std::printf("the pacing report separates a slow session from a healthy one\n");
  crackdown::coop::PacingWindow window;
  Check(!window.Take(60, 1.0 / 60.0, 0.0), "the first frame only starts the window");
  for (int i = 0; i < 600; ++i) {
    window.Frame(1.0 / 60.0);
    window.Update();
    window.Tick();
  }
  const auto healthy = window.Take(60, 1.0 / 60.0, 10.0);
  Check(healthy.has_value(), "ten seconds make a report");
  if (healthy) {
    Check(std::fabs(healthy->RenderRate() - 60.0) < 0.1, "the report has the rendered rate");
    Check(std::fabs(healthy->TickRate() - 60.0) < 0.1, "the report has the tick rate");
    Check(std::fabs(healthy->Speed() - 1.0) < 0.01, "a healthy session reports real time");
    Check(Contains(crackdown::coop::PacingText(*healthy), "speed 1.000x"), "and says so in the line");
  }
  for (int i = 0; i < 600; ++i) {
    window.Frame(1.0 / 60.0);
    if (i % 2 == 0) {
      window.Update();
      window.Tick();
    } else {
      window.Held();
    }
  }
  const auto slow = window.Take(60, 1.0 / 60.0, 20.0);
  Check(slow.has_value(), "the next window reports again");
  if (slow) {
    Check(std::fabs(slow->RenderRate() - 60.0) < 0.1, "a slow session renders at 60 FPS");
    Check(std::fabs(slow->Speed() - 0.5) < 0.01, "and its game time is half of real time");
    Check(Contains(crackdown::coop::PacingText(*slow), "speed 0.500x"), "the line tells it apart");
    Check(Contains(crackdown::coop::PacingText(*slow), "held frames 300"), "the held frames are counted");
    Check(!Contains(crackdown::coop::PacingText(*slow), "extra"), "the line has no catch-up count");
  }
  window.Stop();
  Check(!window.Take(60, 1.0 / 60.0, 30.0), "leaving co-op restarts the window");
}

void TestWiring() {
  std::printf("production wiring\n");
#ifdef CRACKDOWN_SRC_DIR
  const std::string src = CRACKDOWN_SRC_DIR;
#else
  const std::string src = "src";
#endif
#ifdef CRACKDOWN_REPO_ROOT
  const std::string repo = CRACKDOWN_REPO_ROOT;
#else
  const std::string repo = ".";
#endif
  const std::string pacing = ReadFile(src + "/frame_pacing.cpp");
  const std::string lockstep = ReadFile(src + "/lockstep_timing.h");
  const std::string base = ReadFile(src + "/guest_bindings_base.cpp");
  const std::string tu6 = ReadFile(src + "/guest_bindings_tu6.cpp");
  const std::string hooks = ReadFile(src + "/guest_hooks.h");
  const std::string protocol = ReadFile(src + "/online/protocol.h");
  const std::string match = ReadFile(src + "/online/match_session.cpp");
  const std::string script = ReadFile(repo + "/tools/test.ps1");

  Check(Contains(pacing, "coop::Agreement g_agreement"), "the frame loop owns one session agreement");
  Check(Contains(pacing, "g_agreement.Update(session, selected_rate, peer_rate)"), "the agreement sees the peer cap");
  Check(Contains(pacing, "PeerCoopFrameRate"), "the peer cap comes from the online probe");
  Check(Contains(pacing, "CoopPeerPresent"), "the gate only waits while another player is in the party");
  Check(Contains(pacing, "crackdown::FixedFrameStep(rate)"), "co-op uses a fixed step, not measured frames");
  Check(Contains(pacing, "const double step = double(float(ctx.f1.f64 * g_step.original_steps));"),
        "the co-op simulation applies the shared half step at 60");
  Check(Contains(pacing, "ApplyCoopTiming"), "the negotiated rate drives the title timing");
  Check(Contains(pacing, "ApplyShippedTiming"), "leaving a 60 session restores the shipped 30 timing");
  Check(Contains(lockstep, "inline void ApplyShippedTiming"), "the shipped timing helper exists");
  Check(Contains(pacing, "g_session_ready"), "the simulation waits for the agreement");
  Check(Contains(lockstep, "inline void ApplyCoopTiming"), "the timing helper exists");
  Check(Contains(lockstep, "session_rate != kOriginalFrameRate"), "60 advances the logical tick itself");
  Check(Contains(pacing, "lockstep::CoopSimulationUpdate(base, layout, g_session_ready"),
        "co-op runs the production single-update rule");
  Check(Contains(lockstep, "Hold(base, layout);"), "a frame waiting for the rate is held like the title's own wait");
  Check(!Contains(pacing, "RunCatchUp") && !Contains(pacing, "StepDebt") && !Contains(pacing, "g_extra_ticks"),
        "no frame runs extra simulation updates");
  Check(!Contains(lockstep, "StoreLogicalTick"), "nothing moves the shared tick outside the timing update");
  Check(Contains(pacing, "g_pacing.Tick()"), "the report counts completed ticks");
  Check(Contains(pacing, "g_pacing.Update()"), "the report counts the updates");
  Check(Contains(pacing, "Co-op pacing: {}"), "the frame loop logs the pacing every window");
  Check(!Contains(pacing, "SyncTick") && !Contains(pacing, "DEBUG_SAULO"), "no temporary desync trace runs in the frame loop");
  Check(Contains(lockstep, "inline bool Suspended"), "the hold is read from the title's timing object");
  Check(!Contains(pacing, "coop_frame"), "the interpolating implementation is gone");
  Check(!Contains(pacing, "RenderWindow"), "the render-window hook is gone");
  Check(!Contains(base, "RenderWindow") && !Contains(tu6, "RenderWindow") && !Contains(hooks, "RenderWindow"),
        "no render-window binding remains");
  Check(Contains(protocol, "kOnlineBuild = 3"), "a new online build separates the implementations");
  Check(Contains(match, "ping_.peer_frame_rate(link.slot)"), "the peer cap comes from the round-trip probe");
  Check(Contains(script, "coop_fps_tests"), "the headless test is registered");
}

void TestDocs() {
  std::printf("documentation matches the shared session rate\n");
#ifdef CRACKDOWN_REPO_ROOT
  const std::string repo = CRACKDOWN_REPO_ROOT;
#else
  const std::string repo = ".";
#endif
  const std::string online = ReadFile(repo + "/docs/online.md");
  Check(Contains(online, "shared simulation rate"), "the co-op section names the shared rate");
  Check(Contains(online, "60 FPS"), "60 FPS is documented");
  Check(Contains(online, "30 FPS"), "30 FPS compatibility is documented");
  Check(Contains(online, "never runs above 60"), "the co-op ceiling is documented");
  Check(!Contains(online, "extra shared steps"), "the removed catch-up is no longer documented");
  Check(Contains(online, "slower player"), "the slower player setting the pace is documented");
  Check(Contains(online, "Co-op pacing"), "the pacing log line is documented");
  Check(!Contains(online, "presentation is independent"), "the independent presentation text is gone");
}

}  // namespace

int main() {
  TestSettingsCap();
  TestAgreementMatrix();
  TestSessionLock();
  TestSharedSteps();
  TestPacingWindow();
  TestWiring();
  TestDocs();
  std::printf("%d checks, %d failures\n", g_checks, g_failures);
  if (g_failures != 0) {
    std::printf("co-op shared FPS tests failed\n");
    return 1;
  }
  std::printf("co-op shared FPS tests passed\n");
  return 0;
}

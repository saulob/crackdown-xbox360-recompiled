// Frame rate: above 30 the title runs its variable-step mode (its 1/60 s, 16 ms frame path) with a step of one
// frame of the selected rate instead of the fixed 1/30 s step it ships with. Co-op runs both peers at one negotiated
// rate, 30 or 60, on the ordinary single-player path for that rate and never faster.

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <random>
#include <string>
#include <thread>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include <rex/ppc/hook.h>
#include <rex/logging/log_category.h>

#include "coop_fps.h"
#include "coop_sync_trace.h"
#include "crowd_move_step.h"
#include "crowd_timing.h"
#include "frame_pacing.h"
#include "frame_timing.h"
#include "glyph_overlay.h"
#include "guest_hooks.h"
#include "guest_image.h"
#include "guest_layout.h"
#include "guest_memory.h"
#include "hang_watchdog.h"
#include "lifecycle.h"
#include "lockstep_timing.h"
#include "mouse_look.h"
#include "online_bridge.h"
#include "online_log.h"
#include "online_refusal_text.h"
#include "session_exit.h"
#include "settings.h"
#include "system_link.h"

namespace {

using crackdown::FrameStep;

constexpr uint32_t kOriginalPresentInterval = crackdown::PresentIntervalFor(crackdown::kOriginalFrameRate);

constexpr uint32_t kDevicePresentIntervalOffset = 13220;
// The swap word: front buffer | present interval << 8 | immediate threshold. A swap whose vblank has passed is
// released at once below the threshold percentage of a frame.
constexpr uint32_t kSwapImmediateThresholdMask = 0xFF;
constexpr uint32_t kSwapPresentIntervalMask = 0xF00;
constexpr uint32_t kSwapImmediateAlways = 100;
// The variable-step frame time the title's inline sites use without the replay branch. The frame timer publishes a
// frame as a byte set once it has measured one and that frame's milliseconds; with the fixed step off, the inline sites
// read `[valid] ? [ms] : 16`.
constexpr uint32_t kVariableStepFrameMs = 16;

std::atomic<uint32_t> g_step_bits{std::bit_cast<uint32_t>(1.0f / 60.0f)};
std::atomic<uint32_t> g_frame_ms{kVariableStepFrameMs};
std::atomic<double> g_original_steps{crackdown::FixedFrameStep(crackdown::kDefaultFrameRate).original_steps};

// Only the main thread runs frames.
FrameStep g_step = crackdown::FixedFrameStep(crackdown::kDefaultFrameRate);
crackdown::FramePacer g_pacer;
crackdown::CompensatedStepClock g_console_clock;
int g_console_rate = 0;
int64_t g_console_last_ns = 0;
double g_logical_tick_fraction = 0.0;
double g_frame_ms_fraction = 0.0;
int g_logged_rate = -1;
bool g_logged_lockstep = false;
bool g_logged_agreed = false;
uint32_t g_seen_session = 0;
uint64_t g_seen_partner = 0;
bool g_was_lockstep = false;
std::atomic<bool> g_lockstep{false};
crackdown::coop::Agreement g_agreement;
int g_session_rate = crackdown::coop::kSharedRate;
bool g_session_ready = false;
crackdown::CrowdTiming g_crowd;

crackdown::coop::PacingWindow g_pacing;
int64_t g_frame_ns = 0;
double g_frame_interval = 0.0;
bool g_paced_lockstep = false;

// 30 and 60 both present at the guest vblank (no host pacing), so a slow frame already shows up as a longer
// measured interval here; resets the clock on a rate change so switching rates never carries over stale debt.
crackdown::FrameStep ConsolePacedStep(int rate, double interval) {
  if (rate != g_console_rate || interval < 0.0) {
    g_console_rate = rate;
    g_console_clock.Reset();
    return crackdown::FixedFrameStep(rate);
  }
  return crackdown::StepFromSeconds(g_console_clock.Take(interval, 1.0 / rate).seconds);
}

// Set by the launcher before the title starts.
int SelectedFrameRate() {
  return crackdown::NormalizeFrameRate(crackdown::Settings().frame_rate.Get());
}

bool RefreshLockstep(uint8_t* base) {
  const bool active = crackdown::lockstep::Active(base, crackdown::Layout());
  g_lockstep.store(active, std::memory_order_relaxed);
  g_crowd.SetLockstep(active);
  crackdown::mouse_look::SetLockstep(active);
  return active;
}

int SimulationFrameRate() {
  return g_lockstep.load(std::memory_order_relaxed) ? g_session_rate : SelectedFrameRate();
}

int PresentationFrameRate() { return SimulationFrameRate(); }

bool HighFrameRate(int rate) {
  return rate != crackdown::kOriginalFrameRate;
}

uint32_t LoadGuest32(uint8_t* base, uint32_t addr) {
  uint32_t value = 0;
  std::memcpy(&value, rex::memory::GuestPtr<const uint8_t*>(base, addr), sizeof(value));
  return std::byteswap(value);
}

void StoreGuest32(uint8_t* base, uint32_t addr, uint32_t value) {
  value = std::byteswap(value);
  std::memcpy(rex::memory::GuestPtr<uint8_t*>(base, addr), &value, sizeof(value));
}

float LoadBEFloat(uint8_t* base, uint32_t addr) {
  return std::bit_cast<float>(LoadGuest32(base, addr));
}

float FrameDeltaSeconds(uint8_t* base) {
  return LoadBEFloat(base, crackdown::Layout().time_scale) *
         std::bit_cast<float>(g_step_bits.load(std::memory_order_relaxed));
}

uint8_t* GuestByte(uint8_t* base, uint32_t addr) {
  return rex::memory::GuestPtr<uint8_t*>(base, addr);
}

int64_t NowNs() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

void WaitUntil(int64_t deadline_ns) {
  crackdown::WaitUntilDeadline(
      deadline_ns, NowNs,
      [](int64_t sleep_ns) {
#if defined(_WIN32)
        thread_local HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                                           TIMER_ALL_ACCESS);
        LARGE_INTEGER due;
        due.QuadPart = -sleep_ns / 100;
        if (timer && SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) {
          WaitForSingleObject(timer, INFINITE);
        } else {
          Sleep(DWORD(std::max<int64_t>(1, sleep_ns / 1'000'000)));
        }
#else
        std::this_thread::sleep_for(std::chrono::nanoseconds(sleep_ns));
#endif
      },
      [] { std::this_thread::yield(); },
      [] { return crackdown::GlobalLifecycle().startup_phase() == crackdown::StartupPhase::kShutdown; });
}

// The timing object can be replaced while the title runs, and every new one starts in fixed-step mode.
void SelectVariableStep(uint8_t* base, int rate) {
  if (const uint32_t timing = LoadGuest32(base, crackdown::Layout().timing_object)) {
    *GuestByte(base, timing + crackdown::lockstep::kFixedStepOffset) = 0;
  }
  const uint32_t limiter = crackdown::LimiterFrameRateFor(rate);
  if (LoadGuest32(base, crackdown::Layout().limiter_frame_rate) != limiter) {
    StoreGuest32(base, crackdown::Layout().limiter_frame_rate, limiter);
  }
}

// crackdown_debug_frame_dips: delays the frame's start, so the pacing below measures it as a late frame exactly like
// one the GPU could not finish in time.
void DebugFrameDip() {
  const int max_ms = crackdown::Settings().debug_frame_dips.Get();
  static int logged_ms = 0;
  if (max_ms != logged_ms) {
    logged_ms = max_ms;
    if (max_ms > 0) {
      REXLOG_WARN("Debug frame dips: up to {} ms extra per frame", std::min(max_ms, crackdown::kMaxDebugDipMs));
    }
  }
  if (max_ms <= 0) {
    return;
  }
  static std::mt19937 random{std::random_device{}()};
  static const int64_t start_ns = NowNs();
  std::uniform_real_distribution<double> unit(0.0, 1.0);
  const int64_t now = NowNs();
  const double delay =
      crackdown::DebugFrameDipSeconds(max_ms, double(now - start_ns) * 1e-9, unit(random), unit(random));
  if (delay > 0.0) {
    WaitUntil(now + int64_t(delay * 1e9));
  }
}

// Picks this frame's step. Co-op uses the fixed step of the negotiated session rate on both peers, so a slow frame can
// never change the simulated time; 30 and 60 are paced by the guest vblank, above 60 by the host.
void BeginFrame(int rate, bool lockstep) {
  DebugFrameDip();
  const int64_t now = NowNs();
  if (lockstep != g_paced_lockstep) {
    g_paced_lockstep = lockstep;
    g_frame_ns = 0;
  }
  g_frame_interval = g_frame_ns ? double(now - g_frame_ns) * 1e-9 : 0.0;
  g_frame_ns = now;
  if (lockstep) {
    g_step = crackdown::FixedFrameStep(rate);
    g_console_rate = 0;
  } else if (crackdown::HostPacedFrameRate(rate)) {
    const crackdown::FramePacer::Frame frame = g_pacer.Next(rate, now);
    WaitUntil(frame.release_ns);
    g_step = frame.step;
  } else {
    const double interval = g_console_last_ns ? double(now - g_console_last_ns) * 1e-9 : 0.0;
    g_console_last_ns = now;
    g_step = ConsolePacedStep(rate, interval);
  }
  g_frame_ms_fraction += g_step.seconds * 1000.0;
  g_frame_ms.store(crackdown::TakeFrameMs(g_frame_ms_fraction), std::memory_order_relaxed);
  g_step_bits.store(std::bit_cast<uint32_t>(g_step.seconds_f), std::memory_order_relaxed);
  g_original_steps.store(g_step.original_steps, std::memory_order_relaxed);
}

uint32_t TitlePresentInterval(uint32_t interval) {
  return HighFrameRate(PresentationFrameRate()) && interval == kOriginalPresentInterval ? 1 : interval;
}

std::string RateLabel(int rate) {
  return rate == crackdown::kFrameRateUnlimited ? std::string("unlimited") : std::to_string(rate) + " FPS";
}

void LogFrameRate(bool lockstep, int selected_rate, int session_rate, bool agreed) {
  if (lockstep == g_logged_lockstep && selected_rate == g_logged_rate && agreed == g_logged_agreed) return;
  g_logged_lockstep = lockstep;
  g_logged_rate = selected_rate;
  g_logged_agreed = agreed;
  if (lockstep) {
    if (agreed) {
      REXLOG_INFO("Frame rate: {} co-op session ({}), {} simulation and presentation", RateLabel(session_rate),
                  crackdown::MultiplayerModeName(), session_rate);
    } else {
      REXLOG_INFO("Frame rate: {} selected, {} co-op waiting for the other player's frame rate", RateLabel(selected_rate),
                  crackdown::MultiplayerModeName());
    }
  } else if (selected_rate == crackdown::kFrameRateUnlimited) {
    REXLOG_INFO("Frame rate: unlimited, game time follows the measured frame time");
  } else if (crackdown::HostPacedFrameRate(selected_rate)) {
    REXLOG_INFO("Frame rate: {} FPS, paced on the host", selected_rate);
  } else {
    REXLOG_INFO("Frame rate: {} FPS, {} vblank(s) per frame", selected_rate,
                crackdown::PresentIntervalFor(selected_rate));
  }
}

void LeaveFailedSession(PPCContext& ctx, uint8_t* base) {
  static crackdown::SessionExit session_exit;
  const crackdown::GuestLayout& layout = crackdown::Layout();
  const auto step = session_exit.Run(ctx, base, layout, *crackdown::SelectedGuest().calls, double(NowNs()) * 1e-9);
  if (step == crackdown::SessionExit::Step::kNone) return;
  CRACKDOWN_ONLINE_EVENT("[XSESSION]", "leaving the failed network game mode={} step={} frame={}",
                         crackdown::MultiplayerModeName(),
                         step == crackdown::SessionExit::Step::kAccept ? "dialog ok" : "main menu",
                         crackdown::lockstep::LogicalTick(base, layout));
  if (step == crackdown::SessionExit::Step::kAccept) crackdown::ShowOnlineRefusal("network_game_ended");
}

}  // namespace

// One main-loop frame. It reads the fixed-step byte for the frame time, the frame limiter and the logical tick.
void crackdown::hooks::FrameLoop(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const uint32_t session = crackdown::lockstep::Session(base, crackdown::Layout());
  const bool lockstep = RefreshLockstep(base);
  if (session != g_seen_session) {
    g_seen_session = session;
    g_logged_agreed = false;
    g_agreement.Reset();
  }
  // A different System Link partner in the same session agrees its own rate.
  if (const uint64_t partner = lockstep ? crackdown::SystemLinkPartner() : 0; partner && partner != g_seen_partner) {
    if (g_seen_partner) g_agreement.Reset();
    g_seen_partner = partner;
  }
  const int selected_rate = SelectedFrameRate();
  const bool peer_present = lockstep && !g_agreement.agreed() && crackdown::CoopPeerPresent();
  const int peer_rate = peer_present ? crackdown::PeerCoopFrameRate() : 0;
  const int agreed = g_agreement.Update(session, selected_rate, peer_rate);
  g_session_ready = !lockstep || !peer_present || agreed != 0;
  g_session_rate = lockstep ? (agreed ? agreed : crackdown::coop::RateForSetting(selected_rate)) : selected_rate;
  LogFrameRate(lockstep, selected_rate, g_session_rate, g_session_ready);
  BeginFrame(g_session_rate, lockstep);
  if (lockstep) {
    crackdown::lockstep::ApplyCoopTiming(base, crackdown::Layout(), g_session_rate);
  } else if (HighFrameRate(g_session_rate)) {
    SelectVariableStep(base, g_session_rate);
  } else if (g_was_lockstep) {
    crackdown::lockstep::ApplyShippedTiming(base, crackdown::Layout());
  }
  g_was_lockstep = lockstep;
  crackdown::UpdateButtonGlyphs(base);
  crackdown::NoteGuestFrame();
  crackdown::PumpOnlineNetwork();
  crackdown::NoteLockstepFrame(lockstep, crackdown::lockstep::LogicalTick(base, crackdown::Layout()));
  LeaveFailedSession(ctx, base);
  original(ctx, base);
  if (!lockstep) {
    g_pacing.Stop();
    return;
  }
  g_pacing.Frame(g_frame_interval);
  const double now_seconds = double(NowNs()) * 1e-9;
  if (const auto sample = g_pacing.Take(g_session_rate, g_step.seconds, now_seconds)) {
    REXLOG_INFO("Co-op pacing: {}", crackdown::coop::PacingText(*sample));
  }
}

// The simulation update. Its only caller passes 1/30 s times the time scale; g_step.original_steps is 1.0 at 30 and
// 0.5 at 60, so this is a no-op multiply unless a single-player frame ran long or short of its target.
void crackdown::hooks::SimulationUpdate(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const bool lockstep = RefreshLockstep(base);
  const double step = double(float(ctx.f1.f64 * g_step.original_steps));
  ctx.f1.f64 = step;
  if (!lockstep) {
    original(ctx, base);
    return;
  }
  const crackdown::GuestLayout& layout = crackdown::Layout();
  const uint32_t tick = crackdown::lockstep::LogicalTick(base, layout);
  crackdown::lockstep::CoopSimulationUpdate(base, layout, g_session_ready, [&] { original(ctx, base); });
  if (crackdown::lockstep::Suspended(base, layout)) {
    g_pacing.Held();
    crackdown::coop::NoteHeldFrame();
    return;
  }
  g_pacing.Update();
  crackdown::coop::RecordSyncTick(ctx, base, tick, float(step), FrameDeltaSeconds(base));
}

// The frame delta getter. With the fixed step on (30), the original always returns timescale/30, the same value
// g_step gives on an on-time frame, so this can replace it outright instead of only overriding the variable-step
// rates; it is what keeps camera and animation on the same compensated clock as the simulation update. The time scale
// is a float, 1.0 unless the game scales time.
void crackdown::hooks::FrameDelta(PPCContext& ctx, uint8_t* base) {
  ctx.f1.f64 = double(FrameDeltaSeconds(base));
}

void crackdown::hooks::TimingUpdate(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const bool lockstep = RefreshLockstep(base);
  const uint32_t before = lockstep ? crackdown::lockstep::LogicalTick(base, crackdown::Layout()) : 0;
  crackdown::lockstep::UpdateLogicalTick(base, crackdown::Layout(), g_step.original_steps, g_logical_tick_fraction,
                                         g_session_rate, [&] { original(ctx, base); });
  if (lockstep && crackdown::lockstep::LogicalTick(base, crackdown::Layout()) != before) {
    g_pacing.Tick();
  }
}

// The title's frame timer (slot 0x2C of the timing object's vtable) keeps the fixed step's 30 or 33 ms minimum frame, so
// with the fixed step off a shorter frame is published as 0 ms. The camera divides by its time step, and a ragdoll on a
// 0 ms frame turned the camera, the player and the audio listener NaN. With the fixed step off the published frame is
// the port's own frame time, never 0; at 30 the sites use the fixed 33 ms.
void crackdown::hooks::FrameTimer(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  original(ctx, base);
  if (HighFrameRate(SimulationFrameRate()) && *GuestByte(base, crackdown::Layout().measured_frame_valid)) {
    const uint32_t frame_ms =
        g_lockstep.load(std::memory_order_relaxed)
            ? crackdown::coop::FrameMsForTick(crackdown::lockstep::LogicalTick(base, crackdown::Layout()))
            : g_frame_ms.load(std::memory_order_relaxed);
    StoreGuest32(base, crackdown::Layout().measured_frame_ms, frame_ms);
  }
}

// D3D present interval setter: r3 = device, r4 = D3DPRESENT_INTERVAL value.
void crackdown::hooks::PresentInterval(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  ctx.r4.u64 = TitlePresentInterval(ctx.r4.u32);
  original(ctx, base);
}

// Builds the swap packet from the device's interval; the interval from device creation never goes through the setter.
void crackdown::hooks::SwapPacket(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const uint32_t field = ctx.r3.u32 + kDevicePresentIntervalOffset;
  const uint32_t interval = LoadGuest32(base, field);
  if (const uint32_t wanted = TitlePresentInterval(interval); wanted != interval) {
    StoreGuest32(base, field, wanted);
  }
  original(ctx, base);
}

// The XDK swap callback: r3 = the swap word. The title passes threshold 0, so a frame finished just after its vblank
// waited a whole extra vblank; the host presents without tearing either way. Host-paced rates take interval 0.
void crackdown::hooks::SwapCallback(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const int rate = PresentationFrameRate();
  if (crackdown::HostPacedFrameRate(rate)) {
    ctx.r3.u64 = ctx.r3.u32 & ~kSwapPresentIntervalMask;
  } else if (HighFrameRate(rate)) {
    ctx.r3.u64 = (ctx.r3.u32 & ~kSwapImmediateThresholdMask) | kSwapImmediateAlways;
  }
  original(ctx, base);
}

// Codegen midasm hook after each inline `li rN,16`: the 16 ms frame time of the title's variable-step sites.
void crackdown_variable_step_frame_ms(PPCRegister& frame_ms) {
  if (crackdown::HostPacedFrameRate(PresentationFrameRate())) {
    frame_ms.u64 = g_frame_ms.load(std::memory_order_relaxed);
  }
}

// Codegen midasm hooks after the loads of per-update constants that ignore the frame time: the 1/30 of the crowd
// animation (time += rate * step) and the 0.033 of a cosmetic timer.
void crackdown_crowd_anim_step(PPCRegister& step) {
  step.f64 = double(crackdown::ScalePerOriginalStep(float(step.f64), g_original_steps.load(std::memory_order_relaxed)));
}

// Codegen midasm hook after the `fmuls f0,f0,f13` of the ambient crowd update: f0 is the pedestrian's per-update move.
void crackdown_crowd_move_step(PPCRegister& move) {
  crackdown::ApplyCrowdMoveStep(move.f64, g_original_steps.load(std::memory_order_relaxed));
}

namespace {

struct CrowdGuestMemory {
  uint8_t* base;
  uint32_t Load32(uint32_t at) const { return crackdown::guest::Load32(base, at); }
  void Store32(uint32_t at, uint32_t value) const { crackdown::guest::Store32(base, at, value); }
  float LoadFloat(uint32_t at) const { return crackdown::guest::LoadFloat(base, at); }
  void StoreFloat(uint32_t at, float value) const { crackdown::guest::StoreFloat(base, at, value); }
};

}  // namespace

// Codegen midasm hook after the crowd pool hands out a pedestrian (r3).
void crackdown_crowd_ped_spawn(PPCRegister& ped) {
  g_crowd.Spawned(ped);
}

// Codegen midasm hook before the crowd integrator loads a pedestrian's velocity (r31 is the pedestrian).
void crackdown_crowd_integrate_step(PPCContext& ctx) {
  uint8_t* base = crackdown::guest::Membase();
  if (!base) return;
  g_crowd.Integrate(ctx, CrowdGuestMemory{base}, crackdown::Layout().crowd_velocity,
                    crackdown::Layout().crowd_arrival_count, g_original_steps.load(std::memory_order_relaxed));
}

// Codegen midasm hook after the crowd update splats its 0.05 velocity smoothing factor into v13 (r31 is the pedestrian).
void crackdown_crowd_smoothing_step(PPCContext& ctx) {
  g_crowd.Smooth(ctx, g_original_steps.load(std::memory_order_relaxed));
}

void crackdown_cosmetic_timer_step(PPCRegister& step) {
  step.f64 = double(crackdown::ScalePerOriginalStep(float(step.f64), g_original_steps.load(std::memory_order_relaxed)));
}

// Title Update 6 only, after the 1/30 load of an update that counts down a timer with it and passes it on as the dt.
void crackdown_tu6_update_step(PPCRegister& step) {
  step.f64 = double(crackdown::ScalePerOriginalStep(float(step.f64), g_original_steps.load(std::memory_order_relaxed)));
}

// Title Update 6 only, before the `cmpwi r11,30` of a height fade over 30 ticks: r11 = ticks since it began, f0 = its
// 0.0 end. True skips the title's 1 - ticks/30.
bool crackdown_tu6_tick_fade(PPCRegister& elapsed, PPCRegister& fade) {
  constexpr int32_t kWindow = 30;
  const double steps = g_original_steps.load(std::memory_order_relaxed);
  if (steps == 1.0) {
    return false;
  }
  if (const std::optional<float> value = crackdown::FadeOverOriginalTicks(int32_t(elapsed.u32), steps, kWindow)) {
    fade.f64 = double(*value);
  }
  return true;
}

double crackdown::OriginalStepsPerUpdate() {
  return g_original_steps.load(std::memory_order_relaxed);
}

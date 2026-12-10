#include "mouse_look.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>

#include <rex/hid/input_system.h>
#include <rex/logging/log_category.h>
#include <rex/ppc/context.h>
#include <rex/ui/ui_event.h>
#include <rex/ui/ui_system.h>

#include "guest_layout.h"
#include "guest_memory.h"
#include "window_host.h"

namespace crackdown::mouse_look {

namespace {

constexpr uint32_t kPitchMinOffset = 80;
constexpr uint32_t kPitchMaxOffset = 84;
constexpr double kTwoPi = 6.283185307179586;
constexpr auto kStaleAfter = std::chrono::milliseconds(250);

std::atomic<bool> g_mnk_mode{false};
std::atomic<bool> g_mnk_mouse{false};
std::atomic<bool> g_stick_suppressed{true};
std::atomic<bool> g_focused{false};
std::atomic<bool> g_blocked{true};
std::atomic<bool> g_captured{true};
std::atomic<bool> g_lockstep{false};
std::atomic<double> g_dpi_scale{1.0};

// Set by Install and cleared by Uninstall, both on the UI thread; the camera hooks read it on the guest thread.
std::atomic<rex::hid::IInputSystem*> g_input{nullptr};
rex::ui::IUISystem* g_ui = nullptr;
rex::ScopeGuard g_listener_guard;
std::mutex g_mutex;
std::chrono::steady_clock::time_point g_last_update{};
bool g_seen_update = false;
bool g_logged = false;

bool DirectEnabled() {
  return g_stick_suppressed.load(std::memory_order_relaxed) && g_mnk_mode.load(std::memory_order_relaxed) &&
         g_mnk_mouse.load(std::memory_order_relaxed);
}

bool Active() {
  return DirectLookAllowed(DirectEnabled(), g_focused.load(std::memory_order_relaxed),
                           g_blocked.load(std::memory_order_relaxed), g_captured.load(std::memory_order_relaxed));
}

// hid.mnk_mouse locks the pointer in the SDK; a release hands the pointer back until the next capture.
void SuspendPointerLock(bool suspended) {
  if (rex::hid::IInputSystem* input = g_input.load(std::memory_order_relaxed)) {
    input->SetMouseLockSuspended(suspended);
  }
}

void DiscardMotion() {
  if (rex::hid::IInputSystem* input = g_input.load(std::memory_order_relaxed)) {
    (void)input->TakeMotion();
  }
}

void ResetTiming() {
  std::lock_guard lock(g_mutex);
  g_last_update = {};
  g_seen_update = false;
}

bool MarkUpdate(std::chrono::steady_clock::time_point now) {
  std::lock_guard lock(g_mutex);
  const bool stale = g_seen_update && now - g_last_update > kStaleAfter;
  g_last_update = now;
  g_seen_update = true;
  return stale;
}

double DpiScale() {
  const double scale = g_dpi_scale.load(std::memory_order_relaxed);
  return scale > 0.25 && std::isfinite(scale) ? scale : 1.0;
}

void RefreshDpi() {
  if (g_ui) {
    const double scale = WindowContentScale(*g_ui);
    g_dpi_scale.store(scale > 0.25 ? scale : 1.0, std::memory_order_relaxed);
  }
}

class Listener final : public rex::ui::IUIEventListener {
 public:
  void OnUIEvent(const rex::ui::UIEvent& event) override {
    using Type = rex::ui::UIEvent::Type;
    switch (event.GetType()) {
      case Type::kFocus:
        g_focused.store(g_ui && g_ui->IsFocused(), std::memory_order_relaxed);
        DiscardMotion();
        ResetTiming();
        break;
      case Type::kDPIChanged:
      case Type::kMonitorUpdate:
        RefreshDpi();
        break;
      default:
        break;
    }
  }

  void OnInputEvent(rex::InputEvent&) override {}
};

Listener g_listener;

void ClampPitchToCameraLimits(float& pitch) {
  uint8_t* base = crackdown::guest::Membase();
  if (!base) {
    return;
  }
  const uint32_t block = crackdown::guest::Load32(base, crackdown::Layout().camera_tuning);
  if (!block) {
    return;
  }
  const float a = crackdown::guest::LoadFloat(base, block + kPitchMinOffset);
  const float b = crackdown::guest::LoadFloat(base, block + kPitchMaxOffset);
  if (!std::isfinite(a) || !std::isfinite(b)) {
    return;
  }
  pitch = std::clamp(pitch, std::min(a, b), std::max(a, b));
}

}  // namespace

void Install(rex::ui::IUISystem& ui, rex::hid::IInputSystem& input) {
  if (g_ui) {
    return;
  }
  g_ui = &ui;
  g_input.store(&input, std::memory_order_relaxed);
  g_focused.store(ui.IsFocused(), std::memory_order_relaxed);
  g_captured.store(true, std::memory_order_relaxed);
  RefreshDpi();
  g_listener_guard = ui.AddEventListener(g_listener);
  ResetTiming();
}

void Uninstall() {
  if (!g_ui) {
    return;
  }
  g_listener_guard = {};
  DiscardMotion();
  SuspendPointerLock(false);
  g_input.store(nullptr, std::memory_order_relaxed);
  g_ui = nullptr;
  g_mnk_mode.store(false, std::memory_order_relaxed);
  g_mnk_mouse.store(false, std::memory_order_relaxed);
  g_stick_suppressed.store(true, std::memory_order_relaxed);
  g_focused.store(false, std::memory_order_relaxed);
  g_blocked.store(true, std::memory_order_relaxed);
  g_captured.store(true, std::memory_order_relaxed);
  ResetTiming();
}

void Configure() {
  rex::hid::IInputSystem* input = g_input.load(std::memory_order_relaxed);
  if (!input) {
    return;
  }
  rex::hid::InputSettings& settings = input->GetSettings();
  const bool mnk_mode = settings.mnk_mode.Get();
  const bool mnk_mouse = settings.mnk_mouse.Get();
  const bool direct = mnk_mode && mnk_mouse;
  const bool stick = MouseDrivesStick(direct, g_lockstep.load(std::memory_order_relaxed));
  const bool suppressed = settings.mnk_mouse_stick.SetText(rex::SettingLayer::kRuntime, stick ? "true" : "false").has_value();
  g_mnk_mode.store(mnk_mode, std::memory_order_relaxed);
  g_mnk_mouse.store(mnk_mouse, std::memory_order_relaxed);
  g_stick_suppressed.store(suppressed, std::memory_order_relaxed);
  DiscardMotion();
  ResetTiming();
  if (!direct) {
    return;
  }
  if (!suppressed) {
    REXLOG_WARN("Direct mouse look is unavailable: hid.mnk_mouse_stick could not be turned off");
    return;
  }
  if (!g_logged) {
    g_logged = true;
    REXLOG_INFO("Direct mouse look: {:.2f}x, {:.5f} rad per count", ClampSensitivity(settings.mnk_sensitivity.Get()),
                kRadiansPerCount);
  }
}

void SetLockstep(bool active) {
  if (g_lockstep.exchange(active, std::memory_order_relaxed) != active) {
    Configure();
  }
}

bool IsActive() { return Active(); }

void SetCaptured(bool captured) {
  if (g_captured.exchange(captured, std::memory_order_relaxed) == captured) {
    return;
  }
  SuspendPointerLock(!captured);
  DiscardMotion();
  ResetTiming();
}

bool TryCapture() {
  if (g_captured.load(std::memory_order_relaxed) ||
      !CanAcquireCapture(DirectEnabled(), g_focused.load(std::memory_order_relaxed),
                         g_blocked.load(std::memory_order_relaxed))) {
    return false;
  }
  SetCaptured(true);
  return true;
}

void ReleaseCapture() { SetCaptured(false); }

void SetBlocked(bool blocked) {
  if (g_blocked.exchange(blocked, std::memory_order_relaxed) != blocked) {
    DiscardMotion();
    ResetTiming();
    if (!blocked && g_focused.load(std::memory_order_relaxed)) {
      SetCaptured(true);
    }
  }
}

bool ApplyTurn(float& yaw, float& pitch) {
  rex::hid::IInputSystem* input = g_input.load(std::memory_order_relaxed);
  if (!input) {
    return false;
  }
  const bool stale = MarkUpdate(std::chrono::steady_clock::now());
  const rex::PointerDelta motion = input->TakeMotion();
  if (!Active() || stale || g_lockstep.load(std::memory_order_relaxed)) {
    return false;
  }

  const Turn turn = TurnFor({motion.dx, motion.dy}, input->GetSettings().mnk_sensitivity.Get(), DpiScale(), false);
  if (!turn.any()) {
    return false;
  }

  const double wrapped = std::remainder(double(yaw) + turn.yaw, kTwoPi);
  if (std::isfinite(wrapped)) {
    yaw = float(wrapped);
  }
  pitch = float(double(pitch) + turn.pitch);
  ClampPitchToCameraLimits(pitch);
  return true;
}

}  // namespace crackdown::mouse_look

void crackdown_mouse_look_camera_a(PPCRegister& yaw, PPCRegister& pitch) {
  float y = float(yaw.f64);
  float p = float(pitch.f64);
  if (!crackdown::mouse_look::ApplyTurn(y, p)) {
    return;
  }
  yaw.f64 = double(y);
  pitch.f64 = double(p);
}

void crackdown_mouse_look_camera_b(PPCRegister& yaw, PPCRegister& pitch) {
  crackdown_mouse_look_camera_a(yaw, pitch);
}

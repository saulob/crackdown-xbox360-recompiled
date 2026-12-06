#include "window_host.h"

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cstdint>
#include <cstring>
#include <functional>
#include <mutex>
#include <optional>
#include <unordered_map>

#include <imgui.h>
#include <SDL3/SDL.h>

#include <rex/hid/input_system.h>
#include <rex/input_keys.h>
#include <rex/logging/log_category.h>
#include <rex/ui/ui_event.h>
#include <rex/ui/ui_system.h>

#include "cursor_hider.h"
#include "input_focus.h"
#include "keybinds.h"
#include "launcher.h"
#include "mouse_look.h"
#include "platform.h"
#include "setting_access.h"
#include "settings.h"

#if defined(_WIN32)
#include <windows.h>
#endif

namespace {

crackdown::InputFocus g_input_focus;

// SDL's repeat flag follows its own key bookkeeping, which a fullscreen change can reset.
bool IsF11PhysicallyDown() {
#if defined(_WIN32)
  return (GetAsyncKeyState(VK_F11) & 0x8000) != 0;
#else
  return false;
#endif
}

crackdown::KeyModifiers HeldModifiers(rex::KeyModifiers modifiers) {
  return {rex::HasFlags(modifiers, rex::KeyModifiers::kShift), rex::HasFlags(modifiers, rex::KeyModifiers::kCtrl),
          rex::HasFlags(modifiers, rex::KeyModifiers::kAlt)};
}

bool IsMenuKey(const rex::InputEvent& e) {
  return crackdown::IsMenuIntentKey(
      e.key, HeldModifiers(e.modifiers), [](const char* name) { return crackdown::SettingText(name); },
      [](std::string_view name) { return rex::ParseVirtualKey(name); });
}

bool IsGameplayKey(const rex::InputEvent& e) {
  switch (e.key) {
    case rex::VirtualKey::kNone:
    case rex::VirtualKey::kPacket:
    case rex::VirtualKey::kProcessKey:
    case rex::VirtualKey::kEscape:
    case rex::VirtualKey::kF2:
    case rex::VirtualKey::kF3:
    case rex::VirtualKey::kF4:
    case rex::VirtualKey::kF7:
    case rex::VirtualKey::kF10:
    case rex::VirtualKey::kF11:
    case rex::VirtualKey::kF12:
    case rex::VirtualKey::kOem3:
      return false;
    default:
      return true;
  }
}

#if defined(_WIN32)
HWND NativeHandle(rex::ui::IUISystem& ui) {
  const auto native = ui.GetNativeWindow();
  return native && native->type == rex::NativeWindow::Type::kWin32 ? static_cast<HWND>(native->window) : nullptr;
}

// SDL's borderless fullscreen is a popup without a caption; a windowed window always has one.
bool IsDecorated(HWND hwnd) {
  return (GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_CAPTION) == WS_CAPTION;
}

// Centers a window of the given outer size on the work area of the monitor it is on now (supports a monitor at
// negative coordinates, since it only ever adds a non-negative offset to work.left/top).
RECT CenterOnCurrentMonitor(HWND hwnd, int width, int height) {
  MONITORINFO monitor{};
  monitor.cbSize = sizeof(monitor);
  GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor);
  const RECT& work = monitor.rcWork;
  width = (std::min)(width, int(work.right - work.left));
  height = (std::min)(height, int(work.bottom - work.top));
  const int left = work.left + (work.right - work.left - width) / 2;
  const int top = work.top + (work.bottom - work.top - height) / 2;
  return {left, top, left + width, top + height};
}

// The windowed rectangle to restore on leaving fullscreen: the one captured on entering it while it is still on a
// display, else that size centered on the current monitor. With none captured it is the configured client size,
// which is physical pixels, plus the frame at the window's DPI.
RECT RestoredWindowedRect(rex::ui::IUISystem& ui, HWND hwnd, const std::optional<RECT>& captured) {
  if (captured) {
    const crackdown::WindowPlacement placement{{captured->left, captured->top, captured->right, captured->bottom}};
    if (crackdown::PlacementIsVisible(placement, crackdown::WorkAreas())) {
      return *captured;
    }
    return CenterOnCurrentMonitor(hwnd, int(captured->right - captured->left), int(captured->bottom - captured->top));
  }
  const rex::ui::UISettings& settings = ui.GetSettings();
  const rex::VideoMode mode = ui.GetVideoMode();
  const int width = settings.window_width.Get() > 0 ? settings.window_width.Get() : int(mode.width);
  const int height = settings.window_height.Get() > 0 ? settings.window_height.Get() : int(mode.height);
  RECT frame{0, 0, width, height};
  AdjustWindowRectExForDpi(&frame, WS_OVERLAPPEDWINDOW, FALSE, 0, GetDpiForWindow(hwnd));
  return CenterOnCurrentMonitor(hwnd, int(frame.right - frame.left), int(frame.bottom - frame.top));
}
#endif

class WindowHost final : public rex::ui::IUIEventListener {
 public:
  void Attach(rex::ui::IUISystem& ui, rex::hid::IInputSystem& input, std::function<void()> toggle_window_mode) {
    ui_ = &ui;
    input_ = &input;
    toggle_window_mode_ = std::move(toggle_window_mode);
    cursor_ = crackdown::CursorHider{};
    g_input_focus.Update(ui.IsFocused());
    cursor_.SetFocused(ui.IsFocused());
    {
      std::lock_guard lock(filters_mutex_);
      filters_.clear();
    }
    active_.store(true, std::memory_order_relaxed);
    listener_guard_ = ui.AddEventListener(*this);
    rex::hid::SetInputActivityCallback([this](rex::hid::PadDeviceID device, bool synthetic,
                                              const rex::hid::PadState& state) {
      HandleControllerActivity(device, synthetic, state);
    });
    UpdateInputBlock();
    UpdateCursor();
  }

  bool Minimized() const { return ui_ && ui_->IsMinimized(); }

  void Detach() {
    if (!ui_) {
      return;
    }
    rex::hid::SetInputActivityCallback(nullptr);
    active_.store(false, std::memory_order_relaxed);
    RestoreCursor();
    ReleaseInputBlock();
    {
      std::lock_guard lock(filters_mutex_);
      filters_.clear();
    }
    listener_guard_ = {};
    ui_ = nullptr;
    input_ = nullptr;
    toggle_window_mode_ = nullptr;
  }

  void SetOverlayOpen(bool open) {
    if (!active_.load(std::memory_order_relaxed)) {
      return;
    }
    cursor_.SetOverlayOpen(open);
    crackdown::mouse_look::SetBlocked(cursor_.overlay_open());
    UpdateCursor();
  }

  void PushOverlay() {
    if (!active_.load(std::memory_order_relaxed)) {
      return;
    }
    cursor_.PushOverlay();
    crackdown::mouse_look::SetBlocked(cursor_.overlay_open());
    UpdateCursor();
  }

  void PopOverlay() {
    if (!active_.load(std::memory_order_relaxed)) {
      return;
    }
    cursor_.PopOverlay();
    crackdown::mouse_look::SetBlocked(cursor_.overlay_open());
    UpdateCursor();
  }

  void SetLauncherOpen(bool open) {
    launcher_open_ = open;
    UpdateInputBlock();
  }

  void OnUIEvent(const rex::ui::UIEvent& event) override {
    using Type = rex::ui::UIEvent::Type;
    switch (event.GetType()) {
      case Type::kClosing:
        rex::hid::SetInputActivityCallback(nullptr);
        active_.store(false, std::memory_order_relaxed);
        RestoreCursor();
        break;
      case Type::kResize:
        ApplyPendingWindowedRect();
        crackdown::NotifyLauncherWindowResized();
        break;
      case Type::kFocus:
        OnFocus(ui_->IsFocused());
        break;
      case Type::kMinimized:
        crackdown::NotifyLauncherWindowMinimized(true);
        break;
      case Type::kRestored:
        crackdown::NotifyLauncherWindowMinimized(false);
        break;
      case Type::kFileDrop:
        if (const auto* drop = event.As<rex::ui::FileDropEvent>()) {
          crackdown::LauncherFileDropped(drop->GetFilename());
        }
        break;
      default:
        break;
    }
  }

  void OnInputEvent(rex::InputEvent& e) override {
    using Type = rex::InputEvent::Type;
    switch (e.type) {
      case Type::kKeyDown:
        OnKeyDown(e);
        break;
      case Type::kKeyUp:
        if (e.key == rex::VirtualKey::kF11) {
          e.handled = true;
          ReleaseLatchIfPhysicallyUp();
        }
        break;
      case Type::kMotion: {
        const float dx = e.dx != 0.0f ? e.dx : (has_position_ ? e.x - last_x_ : 0.0f);
        const float dy = e.dy != 0.0f ? e.dy : (has_position_ ? e.y - last_y_ : 0.0f);
        last_x_ = e.x;
        last_y_ = e.y;
        has_position_ = true;
        if (crackdown::MouseMotionIsActivity(dx, dy)) {
          NoteMouse();
        }
        break;
      }
      case Type::kButtonDown:
        if (crackdown::mouse_look::TryCapture()) {
          e.handled = true;
        }
        NoteMouse();
        break;
      case Type::kWheel:
        NoteMouse();
        break;
      default:
        break;
    }
  }

  void HandleControllerActivity(rex::hid::PadDeviceID device, bool synthetic, const rex::hid::PadState& state) {
    if (!active_.load(std::memory_order_relaxed) || synthetic || !g_input_focus.accepted()) {
      return;
    }
    bool started = false;
    {
      std::lock_guard lock(filters_mutex_);
      started = filters_[device.value].Update(state);
    }
    if (!started) {
      return;
    }
    crackdown::mouse_look::ReleaseCapture();
    rex::ui::IUISystem* ui = ui_;
    if (!ui) {
      return;
    }
    ui->PostTask([this] {
      if (!active_.load(std::memory_order_relaxed)) {
        return;
      }
      cursor_.ControllerInput();
      UpdateCursor();
    });
  }

  void UpdateCursor() {
    if (!ui_ || !input_ || !active_.load(std::memory_order_relaxed)) {
      return;
    }
    const bool ui_wants_mouse = ui_->GetImGuiIO().WantCaptureMouse;
    crackdown::mouse_look::SetBlocked(cursor_.overlay_open() || ui_wants_mouse);
    const rex::hid::InputSettings& settings = input_->GetSettings();
    const bool mouse_look_owns = crackdown::MouseLookOwnsCursor(
        ui_->IsFocused(), cursor_.overlay_open(), ui_wants_mouse, settings.mnk_mode.Get(), settings.mnk_mouse.Get(),
        crackdown::mouse_look::IsActive());
    const bool visible = !mouse_look_owns && (cursor_.last_device() == crackdown::CursorInputDevice::kMouse
                                                  ? (cursor_.visible() || ui_wants_mouse)
                                                  : cursor_.visible());
    const rex::PointerMode wanted = visible ? rex::PointerMode::kFree : rex::PointerMode::kHidden;
    if (wanted != applied_mode_) {
      applied_mode_ = wanted;
      input_->SetPointerMode(wanted);
    }
  }

 private:
  void OnKeyDown(rex::InputEvent& e) {
    if (IsMenuKey(e)) {
      crackdown::mouse_look::ReleaseCapture();
    }
    if (e.key == rex::VirtualKey::kF11) {
      e.handled = true;
      const bool physical_down = IsF11PhysicallyDown();
      if (e.repeat || (latched_ && physical_down)) {
        return;
      }
      latched_ = true;
      ToggleFullscreen();
      return;
    }
    if (!IsGameplayKey(e) || e.repeat || cursor_.overlay_open()) {
      return;
    }
    cursor_.KeyboardInput();
    UpdateCursor();
  }

  void OnFocus(bool focused) {
    g_input_focus.Update(focused);
    ReleaseLatchIfPhysicallyUp();
    cursor_.SetFocused(focused);
    if (!focused) {
      crackdown::mouse_look::ReleaseCapture();
    }
    UpdateInputBlock();
    UpdateCursor();
  }

  void NoteMouse() {
    if (!ui_ || !ui_->IsFocused()) {
      return;
    }
    cursor_.MouseMoved();
    UpdateCursor();
  }

  void UpdateInputBlock() {
    if (!input_) {
      return;
    }
    const bool want = !g_input_focus.accepted() || launcher_open_;
    if (want && !block_held_) {
      input_->AcquireUIBlock();
      block_held_ = true;
    } else if (!want && block_held_) {
      ReleaseInputBlock();
    }
  }

  void ReleaseInputBlock() {
    if (block_held_ && input_) {
      input_->ReleaseUIBlock();
    }
    block_held_ = false;
  }

  void ToggleFullscreen() {
    crackdown::mouse_look::ReleaseCapture();
    const bool fullscreen = !WindowIsFullscreen(*ui_);
#if defined(_WIN32)
    if (fullscreen) {
      CaptureWindowedRect();
    }
#endif
    pending_windowed_rect_ = !fullscreen;
    if (toggle_window_mode_) {
      toggle_window_mode_();
    } else {
      SetWindowFullscreen(fullscreen);
    }
    ApplyPendingWindowedRect();
    UpdateCursor();
    REXLOG_INFO("Window mode: {}", fullscreen ? "borderless fullscreen" : "windowed");
  }

  // SDL restores its own windowed rectangle when fullscreen ends, which can be the desktop size. The stored
  // rectangle is applied once the native window is decorated again, so the window is never left at that size.
  void ApplyPendingWindowedRect() {
#if defined(_WIN32)
    if (!ui_ || !pending_windowed_rect_ || WindowIsFullscreen(*ui_)) {
      return;
    }
    HWND hwnd = NativeHandle(*ui_);
    if (!hwnd || !IsDecorated(hwnd)) {
      return;
    }
    const RECT rect = RestoredWindowedRect(*ui_, hwnd, windowed_rect_);
    SetWindowPos(hwnd, nullptr, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    windowed_rect_ = rect;
    pending_windowed_rect_ = false;
#endif
  }

#if defined(_WIN32)
  void CaptureWindowedRect() {
    HWND hwnd = NativeHandle(*ui_);
    RECT rect{};
    if (!hwnd || !IsDecorated(hwnd) || IsZoomed(hwnd) || IsIconic(hwnd) || !GetWindowRect(hwnd, &rect)) {
      return;
    }
    windowed_rect_ = rect;
  }
#endif

  void ReleaseLatchIfPhysicallyUp() {
    if (latched_ && !IsF11PhysicallyDown()) {
      latched_ = false;
    }
  }

  void RestoreCursor() {
    if (input_) {
      applied_mode_ = rex::PointerMode::kFree;
      input_->SetPointerMode(rex::PointerMode::kFree);
    }
  }

  rex::ui::IUISystem* ui_ = nullptr;
  rex::hid::IInputSystem* input_ = nullptr;
  rex::ScopeGuard listener_guard_;
  std::function<void()> toggle_window_mode_;
  bool latched_ = false;
  bool pending_windowed_rect_ = false;
#if defined(_WIN32)
  std::optional<RECT> windowed_rect_;
#endif
  crackdown::CursorHider cursor_;
  rex::PointerMode applied_mode_ = rex::PointerMode::kFree;
  float last_x_ = 0.0f;
  float last_y_ = 0.0f;
  bool has_position_ = false;
  bool launcher_open_ = false;
  bool block_held_ = false;
  std::atomic<bool> active_{false};
  std::mutex filters_mutex_;
  std::unordered_map<uint64_t, crackdown::ControllerActivityFilter> filters_;

};

WindowHost window_host;

class CursorSync final : public rex::ui::DialogBase {
 public:
  bool Draw(ImGuiIO&) override {
    window_host.UpdateCursor();
    return true;
  }
};

CursorSync cursor_sync;
rex::ScopeGuard cursor_sync_guard;

}  // namespace

void AttachWindowHost(rex::ui::IUISystem& ui, rex::hid::IInputSystem& input,
                      std::function<void()> toggle_window_mode) {
  window_host.Attach(ui, input, std::move(toggle_window_mode));
  cursor_sync_guard = ui.AddDialog(cursor_sync);
}

void DetachWindowHost() {
  cursor_sync_guard = {};
  window_host.Detach();
}

void SetCursorOverlayOpen(bool open) { window_host.SetOverlayOpen(open); }

void PushCursorOverlay() { window_host.PushOverlay(); }

void PopCursorOverlay() { window_host.PopOverlay(); }

void SetGameInputGate(bool launcher_open) { window_host.SetLauncherOpen(launcher_open); }

bool LocalInputAccepted() { return g_input_focus.accepted(); }

bool WindowMinimized() { return window_host.Minimized(); }

void GateUnfocusedMouse(ImGuiIO& io) {
  if (g_input_focus.accepted()) {
    return;
  }
  std::memset(io.MouseDown, 0, sizeof(io.MouseDown));
  io.MousePos = ImVec2(-FLT_MAX, -FLT_MAX);
  io.MouseWheel = 0.0f;
  io.MouseWheelH = 0.0f;
}

float WindowContentScale(rex::ui::IUISystem& ui) {
  const float scale = ui.GetContentScale();
  return scale > 0.0f ? scale : 1.0f;
}

void* WindowNativeHandle(rex::ui::IUISystem& ui) {
  const auto native = ui.GetNativeWindow();
  return native ? native->window : nullptr;
}

bool WindowIsFullscreen(rex::ui::IUISystem& ui) { return ui.IsFullscreen(); }

void SetWindowFullscreen(bool fullscreen) {
  crackdown::SetSettingText(crackdown::kFullscreenKey, fullscreen ? "true" : "false");
}

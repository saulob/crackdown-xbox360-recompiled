#pragma once

#include <cstdint>
#include <cstdlib>
#include <optional>

#include <rex/hid/pad.h>

namespace crackdown {

enum class CursorInputDevice { kMouse, kKeyboard, kController };

// The last meaningful input device decides the cursor; overlays and focus loss force it visible.
// Nested overlays are refcounted so closing one overlay keeps the cursor visible while another remains open.
class CursorHider {
 public:
  bool visible() const { return visible_; }
  bool overlay_open() const { return overlay_count_ > 0; }
  int overlay_depth() const { return overlay_count_; }
  CursorInputDevice last_device() const { return last_device_; }

  std::optional<bool> MouseMoved() { return Note(CursorInputDevice::kMouse); }
  std::optional<bool> MouseButtonPressed() { return Note(CursorInputDevice::kMouse); }
  std::optional<bool> MouseWheelMoved() { return Note(CursorInputDevice::kMouse); }
  std::optional<bool> KeyboardInput() { return Note(CursorInputDevice::kKeyboard); }
  std::optional<bool> ControllerInput() { return Note(CursorInputDevice::kController); }

  std::optional<bool> PushOverlay() {
    if (overlay_count_ == 0) {
      device_before_overlay_ = last_device_;
    }
    ++overlay_count_;
    return Recalculate();
  }

  std::optional<bool> PopOverlay() {
    if (overlay_count_ == 0) {
      return std::nullopt;
    }
    --overlay_count_;
    if (overlay_count_ == 0) {
      last_device_ = device_before_overlay_;
    }
    return Recalculate();
  }

  std::optional<bool> SetOverlayOpen(bool open) {
    if (open) {
      if (overlay_count_ == 0) {
        device_before_overlay_ = last_device_;
        overlay_count_ = 1;
      }
    } else if (overlay_count_ > 0) {
      overlay_count_ = 0;
      last_device_ = device_before_overlay_;
    }
    return Recalculate();
  }

  std::optional<bool> SetFocused(bool focused) {
    focused_ = focused;
    return Recalculate();
  }

 private:
  std::optional<bool> Note(CursorInputDevice device) {
    if (focused_) {
      last_device_ = device;
    }
    return Recalculate();
  }

  std::optional<bool> Recalculate() {
    const bool visible = !focused_ || overlay_count_ > 0 || last_device_ == CursorInputDevice::kMouse;
    if (visible == visible_) {
      return std::nullopt;
    }
    visible_ = visible;
    return visible;
  }

  CursorInputDevice last_device_ = CursorInputDevice::kMouse;
  CursorInputDevice device_before_overlay_ = CursorInputDevice::kMouse;
  int overlay_count_ = 0;
  bool focused_ = true;
  bool visible_ = true;
};

// Mouse look owns capture and hiding while it is active, and overlays or ImGui capture suspend that ownership.
inline bool MouseLookOwnsCursor(bool focused, bool overlay_open, bool ui_wants_mouse, bool mnk_mode,
                                bool mnk_mouse, bool mouse_look_active) {
  return focused && !overlay_open && !ui_wants_mouse && mnk_mode && mnk_mouse && mouse_look_active;
}

inline bool MouseMotionIsActivity(float dx, float dy) { return dx != 0.0f || dy != 0.0f; }

// XInput's deadzone and trigger threshold.
inline constexpr int32_t kThumbDeadzone = 7849;
inline constexpr uint8_t kTriggerThreshold = 30;

// Hysteresis release thresholds prevent analog drift hovering near the deadzone from repeatedly
// firing activity transitions while the player is using the mouse.
inline constexpr int32_t kThumbReleaseDeadzone = kThumbDeadzone - 1024;
inline constexpr uint8_t kTriggerReleaseThreshold = kTriggerThreshold - 10;

// Reports only the start of meaningful controller input, not a held button, stick, or trigger, so mouse
// movement is not overridden by input already down.
class ControllerActivityFilter {
 public:
  bool Update(const rex::hid::PadState& gamepad);

 private:
  uint16_t buttons_ = 0;
  bool left_trigger_ = false;
  bool right_trigger_ = false;
  bool thumb_lx_ = false;
  bool thumb_ly_ = false;
  bool thumb_rx_ = false;
  bool thumb_ry_ = false;
};

inline bool ControllerActivityFilter::Update(const rex::hid::PadState& gamepad) {
  const uint16_t buttons = gamepad.buttons;
  bool started = (buttons & ~buttons_) != 0;
  buttons_ = buttons;

  const auto trigger_started = [&started](uint8_t value, bool& was_active) {
    const bool active = was_active ? (value >= kTriggerReleaseThreshold) : (value >= kTriggerThreshold);
    started = started || (active && !was_active);
    was_active = active;
  };
  const auto thumb_started = [&started](int16_t value, bool& was_active) {
    const int magnitude = std::abs(static_cast<int>(value));
    const bool active = was_active ? (magnitude >= kThumbReleaseDeadzone) : (magnitude >= kThumbDeadzone);
    started = started || (active && !was_active);
    was_active = active;
  };

  trigger_started(gamepad.left_trigger, left_trigger_);
  trigger_started(gamepad.right_trigger, right_trigger_);
  thumb_started(gamepad.thumb_lx, thumb_lx_);
  thumb_started(gamepad.thumb_ly, thumb_ly_);
  thumb_started(gamepad.thumb_rx, thumb_rx_);
  thumb_started(gamepad.thumb_ry, thumb_ry_);
  return started;
}

}  // namespace crackdown

#pragma once

#include <vector>

#include <SDL3/SDL_gamepad.h>

#include "controller_db.h"
#include "launcher_gamepad_policy.h"

struct ImGuiIO;

namespace crackdown {

// Feeds controllers to Dear ImGui for launcher navigation.
// On Windows, XInput handles Xbox/XInput controllers without competing with the SDL window event queue,
// while SDL3 handles PlayStation, Nintendo, and generic controllers via non-consuming SDL_PeepEvents.
class ImGuiGamepad {
 public:
  ImGuiGamepad() = default;
  ~ImGuiGamepad();
  ImGuiGamepad(const ImGuiGamepad&) = delete;
  ImGuiGamepad& operator=(const ImGuiGamepad&) = delete;

  void Update(ImGuiIO& io, bool focused, bool minimized = false);
  void Release(ImGuiIO& io);
  LauncherGamepadBackend backend() const { return backend_; }

 private:
  void EnsureInitialized();
  void DrainSdlGamepadEvents();
  void CloseAll();

  std::vector<SDL_Gamepad*> pads_;
  UnmappedJoystickTracker unmapped_;
  PadSlotScan xinput_scan_;
  GamepadPollDiagnostics poll_diag_;
  LauncherGamepadBackend backend_ = LauncherGamepadBackend::kNone;
  bool initialized_ = false;
  bool sdl_subsystem_ = false;
  bool xinput_available_ = false;
  bool released_while_idle_ = false;
};

}  // namespace crackdown

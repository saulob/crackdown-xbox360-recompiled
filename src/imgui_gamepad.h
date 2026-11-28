#pragma once

#include <vector>

#include <SDL3/SDL_gamepad.h>

#include "controller_db.h"

struct ImGuiIO;

namespace crackdown {

// Feeds all SDL3-recognized gamepads to Dear ImGui for launcher navigation (Xbox, PlayStation,
// generic USB/BT, Steam Input, and user gamecontrollerdb.txt mappings). Respects window focus so
// unfocused instances never accept controller navigation.
class ImGuiGamepad {
 public:
  ImGuiGamepad() = default;
  ~ImGuiGamepad();
  ImGuiGamepad(const ImGuiGamepad&) = delete;
  ImGuiGamepad& operator=(const ImGuiGamepad&) = delete;

  void Update(ImGuiIO& io, bool focused);
  void Release(ImGuiIO& io);

 private:
  void DrainEvents();
  void CloseAll();

  std::vector<SDL_Gamepad*> pads_;
  UnmappedJoystickTracker unmapped_;
  bool subsystem_ = false;
};

}  // namespace crackdown

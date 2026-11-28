#include "imgui_gamepad.h"

#include <algorithm>
#include <cstddef>
#include <iterator>

#include <imgui.h>
#include <SDL3/SDL.h>

#include <rex/logging.h>

#include "controller_glyphs.h"
#include "input_focus.h"

namespace crackdown {
namespace {

struct ButtonKey {
  ImGuiKey key;
  SDL_GamepadButton button;
};
constexpr ButtonKey kButtons[] = {
    {ImGuiKey_GamepadStart, SDL_GAMEPAD_BUTTON_START},
    {ImGuiKey_GamepadBack, SDL_GAMEPAD_BUTTON_BACK},
    {ImGuiKey_GamepadFaceDown, SDL_GAMEPAD_BUTTON_SOUTH},
    {ImGuiKey_GamepadFaceRight, SDL_GAMEPAD_BUTTON_EAST},
    {ImGuiKey_GamepadFaceLeft, SDL_GAMEPAD_BUTTON_WEST},
    {ImGuiKey_GamepadFaceUp, SDL_GAMEPAD_BUTTON_NORTH},
    {ImGuiKey_GamepadDpadLeft, SDL_GAMEPAD_BUTTON_DPAD_LEFT},
    {ImGuiKey_GamepadDpadRight, SDL_GAMEPAD_BUTTON_DPAD_RIGHT},
    {ImGuiKey_GamepadDpadUp, SDL_GAMEPAD_BUTTON_DPAD_UP},
    {ImGuiKey_GamepadDpadDown, SDL_GAMEPAD_BUTTON_DPAD_DOWN},
};

constexpr int kStickDeadZone = 7849;
struct StickKey {
  ImGuiKey key;
  SDL_GamepadAxis axis;
  int direction;
};
constexpr StickKey kSticks[] = {
    {ImGuiKey_GamepadLStickLeft, SDL_GAMEPAD_AXIS_LEFTX, -1},
    {ImGuiKey_GamepadLStickRight, SDL_GAMEPAD_AXIS_LEFTX, 1},
    {ImGuiKey_GamepadLStickUp, SDL_GAMEPAD_AXIS_LEFTY, -1},
    {ImGuiKey_GamepadLStickDown, SDL_GAMEPAD_AXIS_LEFTY, 1},
};

bool Tracks(const std::vector<SDL_Gamepad*>& pads, SDL_JoystickID id) {
  for (SDL_Gamepad* pad : pads) {
    if (SDL_GetGamepadID(pad) == id) {
      return true;
    }
  }
  return false;
}

void OpenPad(std::vector<SDL_Gamepad*>& pads, SDL_JoystickID id) {
  if (Tracks(pads, id)) {
    return;
  }
  if (SDL_Gamepad* pad = SDL_OpenGamepad(id)) {
    pads.push_back(pad);
  } else {
    REXLOG_WARN("Controller: failed to open SDL gamepad instance {}: {}", static_cast<uint32_t>(id), SDL_GetError());
  }
}

void ClosePad(std::vector<SDL_Gamepad*>& pads, SDL_JoystickID id) {
  for (auto it = pads.begin(); it != pads.end(); ++it) {
    if (SDL_GetGamepadID(*it) == id) {
      SDL_CloseGamepad(*it);
      pads.erase(it);
      return;
    }
  }
}

}  // namespace

ImGuiGamepad::~ImGuiGamepad() {
  CloseAll();
}

void ImGuiGamepad::Update(ImGuiIO& io, bool focused) {
  if (!subsystem_) {
    if (!(subsystem_ = SDL_InitSubSystem(SDL_INIT_GAMEPAD))) {
      return;
    }
    LoadConfiguredControllerDatabaseIntoSdlOnce();
    int count = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&count);
    for (int i = 0; ids && i < count; ++i) {
      OpenPad(pads_, ids[i]);
    }
    SDL_free(ids);
    LogUnmappedSdlJoysticks(unmapped_);
  }
  DrainEvents();
  io.BackendFlags |= ImGuiBackendFlags_HasGamepad;

  const auto input = CombinePads<std::size(kButtons), std::size(kSticks)>(
      focused, pads_,
      [](SDL_Gamepad* pad, size_t i) {
        const bool pressed = SDL_GetGamepadButton(pad, kButtons[i].button);
        if (pressed) {
          const char* name = SDL_GetGamepadName(pad);
          NoteActiveControllerFamily(
              ControllerFamilyFromSdlType(static_cast<int>(SDL_GetGamepadType(pad)), name ? name : ""));
        }
        return pressed;
      },
      [](SDL_Gamepad* pad, size_t i) {
        const int value = kSticks[i].direction * int(SDL_GetGamepadAxis(pad, kSticks[i].axis));
        const float amount = std::clamp(float(value - kStickDeadZone) / float(32767 - kStickDeadZone), 0.0f, 1.0f);
        if (amount > 0.1f) {
          const char* name = SDL_GetGamepadName(pad);
          NoteActiveControllerFamily(
              ControllerFamilyFromSdlType(static_cast<int>(SDL_GetGamepadType(pad)), name ? name : ""));
        }
        return amount;
      });
  for (size_t i = 0; i < std::size(kButtons); ++i) {
    io.AddKeyEvent(kButtons[i].key, input.down[i]);
  }
  for (size_t i = 0; i < std::size(kSticks); ++i) {
    io.AddKeyAnalogEvent(kSticks[i].key, input.amount[i] > 0.1f, input.amount[i]);
  }
}

void ImGuiGamepad::Release(ImGuiIO& io) {
  for (const ButtonKey& b : kButtons) {
    io.AddKeyEvent(b.key, false);
  }
  for (const StickKey& s : kSticks) {
    io.AddKeyAnalogEvent(s.key, false, 0.0f);
  }
  CloseAll();
}

void ImGuiGamepad::DrainEvents() {
  SDL_Event event;
  bool devices_changed = false;
  auto handle = [this, &devices_changed](const SDL_Event& e) {
    if (e.type == SDL_EVENT_GAMEPAD_ADDED) {
      OpenPad(pads_, e.gdevice.which);
      devices_changed = true;
    } else if (e.type == SDL_EVENT_GAMEPAD_REMOVED) {
      ClosePad(pads_, e.gdevice.which);
      devices_changed = true;
    } else if (e.type == SDL_EVENT_JOYSTICK_ADDED || e.type == SDL_EVENT_JOYSTICK_REMOVED) {
      devices_changed = true;
    }
  };
#if defined(_WIN32)
  while (SDL_PollEvent(&event)) {
    handle(event);
  }
#else
  SDL_PumpEvents();
  while (SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_JOYSTICK_AXIS_MOTION, SDL_EVENT_FINGER_DOWN - 1) > 0) {
    handle(event);
  }
#endif
  if (devices_changed) {
    LogUnmappedSdlJoysticks(unmapped_);
  }
}

void ImGuiGamepad::CloseAll() {
  for (SDL_Gamepad* pad : pads_) {
    SDL_CloseGamepad(pad);
  }
  pads_.clear();
  if (subsystem_) {
    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    subsystem_ = false;
  }
}

}  // namespace crackdown

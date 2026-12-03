#include "imgui_gamepad.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <iterator>

#include <imgui.h>
#include <SDL3/SDL.h>

#include <rex/logging/log_category.h>

#include "controller_glyphs.h"
#include "input_focus.h"
#include "launcher_pacing.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <xinput.h>
#endif

namespace crackdown {
namespace {

struct ButtonKey {
  ImGuiKey key;
  SDL_GamepadButton button;
#if defined(_WIN32)
  WORD xinput_mask;
#endif
};

constexpr ButtonKey kButtons[] = {
#if defined(_WIN32)
    {ImGuiKey_GamepadStart, SDL_GAMEPAD_BUTTON_START, XINPUT_GAMEPAD_START},
    {ImGuiKey_GamepadBack, SDL_GAMEPAD_BUTTON_BACK, XINPUT_GAMEPAD_BACK},
    {ImGuiKey_GamepadFaceDown, SDL_GAMEPAD_BUTTON_SOUTH, XINPUT_GAMEPAD_A},
    {ImGuiKey_GamepadFaceRight, SDL_GAMEPAD_BUTTON_EAST, XINPUT_GAMEPAD_B},
    {ImGuiKey_GamepadFaceLeft, SDL_GAMEPAD_BUTTON_WEST, XINPUT_GAMEPAD_X},
    {ImGuiKey_GamepadFaceUp, SDL_GAMEPAD_BUTTON_NORTH, XINPUT_GAMEPAD_Y},
    {ImGuiKey_GamepadDpadLeft, SDL_GAMEPAD_BUTTON_DPAD_LEFT, XINPUT_GAMEPAD_DPAD_LEFT},
    {ImGuiKey_GamepadDpadRight, SDL_GAMEPAD_BUTTON_DPAD_RIGHT, XINPUT_GAMEPAD_DPAD_RIGHT},
    {ImGuiKey_GamepadDpadUp, SDL_GAMEPAD_BUTTON_DPAD_UP, XINPUT_GAMEPAD_DPAD_UP},
    {ImGuiKey_GamepadDpadDown, SDL_GAMEPAD_BUTTON_DPAD_DOWN, XINPUT_GAMEPAD_DPAD_DOWN},
#else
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
#endif
};

constexpr int kStickDeadZone = 7849;

struct StickKey {
  ImGuiKey key;
  SDL_GamepadAxis axis;
  int sdl_direction;
#if defined(_WIN32)
  bool horizontal;
  int xinput_direction;
#endif
};

constexpr StickKey kSticks[] = {
#if defined(_WIN32)
    {ImGuiKey_GamepadLStickLeft, SDL_GAMEPAD_AXIS_LEFTX, -1, true, -1},
    {ImGuiKey_GamepadLStickRight, SDL_GAMEPAD_AXIS_LEFTX, 1, true, 1},
    {ImGuiKey_GamepadLStickUp, SDL_GAMEPAD_AXIS_LEFTY, -1, false, 1},
    {ImGuiKey_GamepadLStickDown, SDL_GAMEPAD_AXIS_LEFTY, 1, false, -1},
#else
    {ImGuiKey_GamepadLStickLeft, SDL_GAMEPAD_AXIS_LEFTX, -1},
    {ImGuiKey_GamepadLStickRight, SDL_GAMEPAD_AXIS_LEFTX, 1},
    {ImGuiKey_GamepadLStickUp, SDL_GAMEPAD_AXIS_LEFTY, -1},
    {ImGuiKey_GamepadLStickDown, SDL_GAMEPAD_AXIS_LEFTY, 1},
#endif
};

float NormalizeStick(int value) {
  return std::clamp(float(value - kStickDeadZone) / float(32767 - kStickDeadZone), 0.0f, 1.0f);
}

#if defined(_WIN32)
using XInputGetStateFn = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);

XInputGetStateFn LoadXInputOnce() {
  static const XInputGetStateFn fn = []() -> XInputGetStateFn {
    for (const wchar_t* name : {L"xinput1_4.dll", L"xinput1_3.dll", L"xinput9_1_0.dll"}) {
      if (HMODULE dll = LoadLibraryExW(name, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {
        if (FARPROC proc = GetProcAddress(dll, "XInputGetState")) {
          return reinterpret_cast<XInputGetStateFn>(reinterpret_cast<void*>(proc));
        }
      }
    }
    return nullptr;
  }();
  return fn;
}

bool IsXInputClassSdlPad(SDL_Gamepad* pad) {
  if (!pad) {
    return false;
  }
  const SDL_GamepadType type = SDL_GetGamepadType(pad);
  return type == SDL_GAMEPAD_TYPE_XBOX360 || type == SDL_GAMEPAD_TYPE_XBOXONE;
}
#endif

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

void ClearImGuiGamepadKeys(ImGuiIO& io) {
  for (const ButtonKey& b : kButtons) {
    io.AddKeyEvent(b.key, false);
  }
  for (const StickKey& s : kSticks) {
    io.AddKeyAnalogEvent(s.key, false, 0.0f);
  }
}

}  // namespace

ImGuiGamepad::~ImGuiGamepad() {
  CloseAll();
}

void ImGuiGamepad::EnsureInitialized() {
  if (initialized_) {
    return;
  }
  initialized_ = true;
#if defined(_WIN32)
  xinput_available_ = LoadXInputOnce() != nullptr;
#else
  xinput_available_ = false;
#endif
  if (SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
    sdl_subsystem_ = true;
    LoadConfiguredControllerDatabaseIntoSdlOnce();
    int count = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&count);
    for (int i = 0; ids && i < count; ++i) {
      OpenPad(pads_, ids[i]);
    }
    SDL_free(ids);
    LogUnmappedSdlJoysticks(unmapped_);
  } else {
    REXLOG_WARN("Launcher controller: SDL gamepad init unavailable ({}); keyboard and mouse remain active",
                SDL_GetError());
  }
#if defined(_WIN32)
  backend_ = SelectLauncherGamepadBackend(true, xinput_available_, sdl_subsystem_);
#else
  backend_ = SelectLauncherGamepadBackend(false, false, sdl_subsystem_);
#endif
  REXLOG_INFO("Launcher controller backend: {}", LauncherGamepadBackendName(backend_));
}

void ImGuiGamepad::Update(ImGuiIO& io, bool focused, bool minimized) {
  if (minimized || !focused) {
    if (!released_while_idle_) {
      ClearImGuiGamepadKeys(io);
      released_while_idle_ = true;
    }
    return;
  }
  released_while_idle_ = false;
  EnsureInitialized();
  if (backend_ == LauncherGamepadBackend::kNone) {
    return;
  }

  const int64_t poll_start = NowMonotonicNs();
  if (sdl_subsystem_) {
    DrainSdlGamepadEvents();
  }
  io.BackendFlags |= ImGuiBackendFlags_HasGamepad;

  std::array<bool, std::size(kButtons)> down{};
  std::array<float, std::size(kSticks)> amount{};

#if defined(_WIN32)
  bool xinput_connected = false;
  if (xinput_available_) {
    const XInputGetStateFn get_state = LoadXInputOnce();
    const double now_sec = double(poll_start) / double(kLauncherNsPerSecond);
    xinput_scan_.Poll(now_sec, [&](int slot) {
      XINPUT_STATE state{};
      if (!get_state || get_state(DWORD(slot), &state) != ERROR_SUCCESS) {
        return false;
      }
      xinput_connected = true;
      const XINPUT_GAMEPAD& pad = state.Gamepad;
      for (size_t i = 0; i < std::size(kButtons); ++i) {
        if ((pad.wButtons & kButtons[i].xinput_mask) != 0) {
          down[i] = true;
          NoteActiveControllerFamily(ControllerFamily::kXbox);
        }
      }
      for (size_t i = 0; i < std::size(kSticks); ++i) {
        const int raw = kSticks[i].xinput_direction * int(kSticks[i].horizontal ? pad.sThumbLX : pad.sThumbLY);
        const float v = NormalizeStick(raw);
        if (v > amount[i]) {
          amount[i] = v;
        }
        if (v > 0.1f) {
          NoteActiveControllerFamily(ControllerFamily::kXbox);
        }
      }
      return true;
    });
  }
#endif

  if (sdl_subsystem_) {
    std::vector<SDL_Gamepad*> active_sdl_pads;
    active_sdl_pads.reserve(pads_.size());
    for (SDL_Gamepad* pad : pads_) {
#if defined(_WIN32)
      if (!ShouldReadSdlPadWithXInput(xinput_connected, IsXInputClassSdlPad(pad))) {
        continue;
      }
#endif
      active_sdl_pads.push_back(pad);
    }
    if (!active_sdl_pads.empty()) {
      const auto sdl_input = CombinePads<std::size(kButtons), std::size(kSticks)>(
          focused, active_sdl_pads,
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
            const int value = kSticks[i].sdl_direction * int(SDL_GetGamepadAxis(pad, kSticks[i].axis));
            const float v = NormalizeStick(value);
            if (v > 0.1f) {
              const char* name = SDL_GetGamepadName(pad);
              NoteActiveControllerFamily(
                  ControllerFamilyFromSdlType(static_cast<int>(SDL_GetGamepadType(pad)), name ? name : ""));
            }
            return v;
          });
      for (size_t i = 0; i < std::size(kButtons); ++i) {
        down[i] = down[i] || sdl_input.down[i];
      }
      for (size_t i = 0; i < std::size(kSticks); ++i) {
        amount[i] = std::max(amount[i], sdl_input.amount[i]);
      }
    }
  }

  for (size_t i = 0; i < std::size(kButtons); ++i) {
    io.AddKeyEvent(kButtons[i].key, down[i]);
  }
  for (size_t i = 0; i < std::size(kSticks); ++i) {
    io.AddKeyAnalogEvent(kSticks[i].key, amount[i] > 0.1f, amount[i]);
  }

  const int64_t poll_end = NowMonotonicNs();
  const int64_t poll_ns = poll_end - poll_start;
  if (poll_diag_.ShouldWarnSlowPoll(poll_end, poll_ns)) {
    const int64_t suppressed = poll_diag_.TakeSuppressed();
    REXLOG_WARN("Launcher controller poll slow: {:.1f} ms (backend={}, suppressed={})",
                double(poll_ns) / double(kLauncherNsPerMs), LauncherGamepadBackendName(backend_), suppressed);
  }
}

void ImGuiGamepad::Release(ImGuiIO& io) {
  ClearImGuiGamepadKeys(io);
  xinput_scan_.Reset();
  poll_diag_.Reset();
  CloseAll();
}

void ImGuiGamepad::DrainSdlGamepadEvents() {
  // Never call SDL_PollEvent here: ReXGlue's WindowedAppContextSDL owns the shared event pump on the UI thread.
  // Peeping only the joystick/gamepad event range avoids stealing window/mouse/keyboard events.
  SDL_UpdateGamepads();
  SDL_Event event;
  bool devices_changed = false;
  while (SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_JOYSTICK_AXIS_MOTION, SDL_EVENT_FINGER_DOWN - 1) > 0) {
    if (event.type == SDL_EVENT_GAMEPAD_ADDED) {
      OpenPad(pads_, event.gdevice.which);
      devices_changed = true;
    } else if (event.type == SDL_EVENT_GAMEPAD_REMOVED) {
      ClosePad(pads_, event.gdevice.which);
      devices_changed = true;
    } else if (event.type == SDL_EVENT_JOYSTICK_ADDED || event.type == SDL_EVENT_JOYSTICK_REMOVED) {
      devices_changed = true;
    }
  }
  if (devices_changed) {
    LogUnmappedSdlJoysticks(unmapped_);
  }
}

void ImGuiGamepad::CloseAll() {
  for (SDL_Gamepad* pad : pads_) {
    SDL_CloseGamepad(pad);
  }
  pads_.clear();
  if (sdl_subsystem_) {
    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    sdl_subsystem_ = false;
  }
  initialized_ = false;
  backend_ = LauncherGamepadBackend::kNone;
}

}  // namespace crackdown

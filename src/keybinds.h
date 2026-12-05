#pragma once

#include <algorithm>
#include <array>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <imgui.h>
#include <rex/input_keys.h>

#include "trg/settings.h"

#include "mouse_look.h"

namespace crackdown {

// One keyboard control: the ReXGlue keybind_* setting, its launcher label and its Crackdown default.
struct KeyboardAction {
  const char* key;
  const char* label;
  const char* default_binding;
  // What the control does in the game.
  const char* hint = nullptr;
};

// keybind_guide is omitted: it is empty by default and the pad ignores it.
inline constexpr std::array<KeyboardAction, 24> kKeyboardActions = {{
    {"keybind_a", "A", "Semicolon,Space", "Jump, handbrake"},
    {"keybind_b", "B", "Quote,Backspace", "Melee, hold to interact, horn"},
    {"keybind_x", "X", "L", "Switch weapon, hold to pick up"},
    {"keybind_y", "Y", "P", "Enter or leave a vehicle"},
    {"keybind_left_shoulder", "Left bumper", "1", "Reload, zoom out"},
    {"keybind_right_shoulder", "Right bumper", "3", "Grenade, detonator, zoom in"},
    {"keybind_left_trigger", "Left trigger", "Q,I,RMB", "Aim and lock on, brake and reverse"},
    {"keybind_right_trigger", "Right trigger", "E,O,LMB", "Fire, accelerate"},
    {"keybind_lstick_up", "Left stick up", "W", "Move forward"},
    {"keybind_lstick_down", "Left stick down", "S", "Move back"},
    {"keybind_lstick_left", "Left stick left", "A", "Move left, steer"},
    {"keybind_lstick_right", "Left stick right", "D", "Move right, steer"},
    {"keybind_lstick_press", "Left stick press", "F", "Jump"},
    {"keybind_rstick_up", "Right stick up", "Up", "Camera"},
    {"keybind_rstick_down", "Right stick down", "Down", "Camera"},
    {"keybind_rstick_left", "Right stick left", "Left", "Camera"},
    {"keybind_rstick_right", "Right stick right", "Right", "Camera"},
    {"keybind_rstick_press", "Right stick press", "K", "Rear view"},
    {"keybind_dpad_up", "D-pad up", "Shift+Up"},
    {"keybind_dpad_down", "D-pad down", "Shift+Down"},
    {"keybind_dpad_left", "D-pad left", "Shift+Left"},
    {"keybind_dpad_right", "D-pad right", "Shift+Right"},
    {"keybind_back", "View / Back", "Z,Tab", "Map"},
    {"keybind_start", "Menu / Start", "X,Return", "Pause"},
}};

inline constexpr char kPcDrivingSetting[] = "crackdown_pc_driving";

// Keys the port adds for gameplay: they act only while the game reads the player's gameplay input.
inline constexpr std::array<KeyboardAction, 1> kGameplayActions = {{
    {"crackdown_keybind_next_weapon", "Next weapon (X)", "WheelUp,WheelDown", "Works only while playing"},
}};

// PC-style driving: they replace their other keyboard bindings while the local player drives.
inline constexpr std::array<KeyboardAction, 4> kDrivingActions = {{
    {"crackdown_keybind_drive_accelerate", "Accelerate (RT)", "W"},
    {"crackdown_keybind_drive_reverse", "Brake / Reverse (LT)", "S"},
    {"crackdown_keybind_drive_left", "Steer left", "A"},
    {"crackdown_keybind_drive_right", "Steer right", "D"},
}};

// An action the player cleared. ReXGlue reads it as no inputs, and unlike an empty value it is not taken as missing.
inline constexpr char kUnboundBinding[] = ",";

struct MouseInput {
  const char* name;
  const char* label;
};

// The ReXGlue mouse inputs; the first five are buttons in left, right, middle, X1, X2 order.
inline constexpr std::array<MouseInput, 7> kMouseInputs = {{
    {"LMB", "Left mouse button"},
    {"RMB", "Right mouse button"},
    {"MMB", "Middle mouse button"},
    {"Mouse4", "Mouse button 4"},
    {"Mouse5", "Mouse button 5"},
    {"WheelUp", "Mouse wheel up"},
    {"WheelDown", "Mouse wheel down"},
}};

inline constexpr int kMouseButtonCount = 5;

inline const MouseInput* FindMouseInput(std::string_view name) {
  const auto found = std::ranges::find(kMouseInputs, name, [](const MouseInput& input) {
    return std::string_view(input.name);
  });
  return found == kMouseInputs.end() ? nullptr : &*found;
}

inline bool IsBindingKey(std::string_view key) {
  const auto named = [key](const auto& actions) {
    return std::ranges::any_of(actions, [key](const KeyboardAction& action) { return key == action.key; });
  };
  return named(kKeyboardActions) || named(kGameplayActions) || named(kDrivingActions);
}

namespace keybind_detail {

inline std::string_view Trim(std::string_view text) {
  while (!text.empty() && text.front() == ' ') {
    text.remove_prefix(1);
  }
  while (!text.empty() && text.back() == ' ') {
    text.remove_suffix(1);
  }
  return text;
}

}  // namespace keybind_detail

// The ReXGlue name for an ImGui key, or nullptr when it cannot be a gameplay binding.
inline const char* KeyboardKeyName(ImGuiKey key) {
  switch (key) {
    case ImGuiKey_Tab:
      return "Tab";
    case ImGuiKey_LeftArrow:
      return "Left";
    case ImGuiKey_RightArrow:
      return "Right";
    case ImGuiKey_UpArrow:
      return "Up";
    case ImGuiKey_DownArrow:
      return "Down";
    case ImGuiKey_PageUp:
      return "PageUp";
    case ImGuiKey_PageDown:
      return "PageDown";
    case ImGuiKey_Home:
      return "Home";
    case ImGuiKey_End:
      return "End";
    case ImGuiKey_Insert:
      return "Insert";
    case ImGuiKey_Delete:
      return "Delete";
    case ImGuiKey_Backspace:
      return "Backspace";
    case ImGuiKey_Space:
      return "Space";
    case ImGuiKey_Enter:
      return "Return";
    case ImGuiKey_Escape:
      return "Escape";
    case ImGuiKey_LeftCtrl:
    case ImGuiKey_RightCtrl:
    case ImGuiKey_LeftShift:
    case ImGuiKey_RightShift:
    case ImGuiKey_LeftAlt:
    case ImGuiKey_RightAlt:
      return nullptr;
    case ImGuiKey_Apostrophe:
      return "Quote";
    case ImGuiKey_Comma:
      return "Comma";
    case ImGuiKey_Minus:
      return "Minus";
    case ImGuiKey_Period:
      return "Period";
    case ImGuiKey_Slash:
      return "Slash";
    case ImGuiKey_Semicolon:
      return "Semicolon";
    case ImGuiKey_Equal:
      return "Plus";
    case ImGuiKey_LeftBracket:
      return "LBracket";
    case ImGuiKey_Backslash:
      return "Backslash";
    case ImGuiKey_RightBracket:
      return "RBracket";
    case ImGuiKey_GraveAccent:
      return "Backtick";
    case ImGuiKey_CapsLock:
      return "CapsLock";
    case ImGuiKey_ScrollLock:
      return "ScrollLock";
    case ImGuiKey_NumLock:
      return "NumLock";
    case ImGuiKey_PrintScreen:
      return "PrintScreen";
    case ImGuiKey_Pause:
      return "Pause";
    case ImGuiKey_KeypadDivide:
      return "NumpadSlash";
    case ImGuiKey_KeypadMultiply:
      return "NumpadStar";
    case ImGuiKey_KeypadSubtract:
      return "NumpadMinus";
    case ImGuiKey_KeypadAdd:
      return "NumpadPlus";
    case ImGuiKey_KeypadEnter:
      return "NumpadEnter";
    default:
      break;
  }
  if (key >= ImGuiKey_0 && key <= ImGuiKey_9) {
    static constexpr const char* kDigits[] = {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9"};
    return kDigits[key - ImGuiKey_0];
  }
  if (key >= ImGuiKey_A && key <= ImGuiKey_Z) {
    static constexpr const char* kLetters[] = {"A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M",
                                               "N", "O", "P", "Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z"};
    return kLetters[key - ImGuiKey_A];
  }
  if (key >= ImGuiKey_F1 && key <= ImGuiKey_F24) {
    static constexpr const char* kFunction[] = {"F1",  "F2",  "F3",  "F4",  "F5",  "F6",  "F7",  "F8",
                                                "F9",  "F10", "F11", "F12", "F13", "F14", "F15", "F16",
                                                "F17", "F18", "F19", "F20", "F21", "F22", "F23", "F24"};
    return kFunction[key - ImGuiKey_F1];
  }
  if (key >= ImGuiKey_Keypad0 && key <= ImGuiKey_Keypad9) {
    static constexpr const char* kNumpad[] = {"Numpad0", "Numpad1", "Numpad2", "Numpad3", "Numpad4",
                                              "Numpad5", "Numpad6", "Numpad7", "Numpad8", "Numpad9"};
    return kNumpad[key - ImGuiKey_Keypad0];
  }
  return nullptr;
}

// Keys the port or SDK already handles while playing, plus Escape and F12.
inline bool KeyboardBindingIsReserved(ImGuiKey key) {
  switch (key) {
    case ImGuiKey_Escape:
    case ImGuiKey_F2:
    case ImGuiKey_F3:
    case ImGuiKey_F4:
    case ImGuiKey_F7:
    case ImGuiKey_F10:
    case ImGuiKey_F11:
    case ImGuiKey_F12:
    case ImGuiKey_GraveAccent:
      return true;
    default:
      return false;
  }
}

struct KeyModifiers {
  bool shift = false;
  bool ctrl = false;
  bool alt = false;
  bool operator==(const KeyModifiers&) const = default;
};

// An input name behind its modifier prefixes, such as "Up" with Shift for "Shift+Up".
inline std::string BindingFor(std::string_view name, KeyModifiers held) {
  std::string binding;
  if (held.shift) {
    binding += "Shift+";
  }
  if (held.ctrl) {
    binding += "Ctrl+";
  }
  if (held.alt) {
    binding += "Alt+";
  }
  binding += name;
  return binding;
}

// The binding to store for a captured key, e.g. "Space" or "Shift+Up".
inline std::string KeyboardBindingFor(ImGuiKey key, bool shift, bool ctrl, bool alt) {
  const char* name = KeyboardKeyName(key);
  if (!name || KeyboardBindingIsReserved(key)) {
    return {};
  }
  return BindingFor(name, {shift, ctrl, alt});
}

struct BindingToken {
  KeyModifiers modifiers;
  std::string_view input;
};

inline BindingToken SplitBindingToken(std::string_view token) {
  BindingToken split{{}, keybind_detail::Trim(token)};
  for (std::size_t plus = split.input.find('+'); plus != std::string_view::npos && plus != 0;
       plus = split.input.find('+')) {
    const std::string_view head = split.input.substr(0, plus);
    if (head == "Shift") {
      split.modifiers.shift = true;
    } else if (head == "Ctrl" || head == "Control") {
      split.modifiers.ctrl = true;
    } else if (head == "Alt") {
      split.modifiers.alt = true;
    } else {
      break;
    }
    split.input.remove_prefix(plus + 1);
  }
  return split;
}

inline bool SameBindingInput(std::string_view a, std::string_view b) {
  const BindingToken left = SplitBindingToken(a);
  const BindingToken right = SplitBindingToken(b);
  return left.input == right.input && left.modifiers == right.modifiers;
}

// The alternatives of a comma separated binding; empty items hold none.
inline std::vector<std::string> BindingTokens(std::string_view binding) {
  std::vector<std::string> tokens;
  while (!binding.empty()) {
    const std::size_t comma = binding.find(',');
    const std::string_view token = keybind_detail::Trim(binding.substr(0, comma));
    if (!token.empty()) {
      tokens.emplace_back(token);
    }
    binding = comma == std::string_view::npos ? std::string_view() : binding.substr(comma + 1);
  }
  return tokens;
}

inline std::string JoinBinding(const std::vector<std::string>& tokens) {
  if (tokens.empty()) {
    return kUnboundBinding;
  }
  std::string binding = tokens.front();
  for (std::size_t i = 1; i < tokens.size(); ++i) {
    binding += ',';
    binding += tokens[i];
  }
  return binding;
}

inline bool BindingContains(const std::vector<std::string>& tokens, std::string_view input) {
  return std::ranges::any_of(tokens, [input](const std::string& token) { return SameBindingInput(token, input); });
}

// Each edit returns whether the binding changed.
inline bool AddBinding(std::string& binding, std::string_view input) {
  std::vector<std::string> tokens = BindingTokens(binding);
  if (input.empty() || BindingContains(tokens, input)) {
    return false;
  }
  tokens.emplace_back(input);
  binding = JoinBinding(tokens);
  return true;
}

inline bool RemoveBinding(std::string& binding, std::size_t index) {
  std::vector<std::string> tokens = BindingTokens(binding);
  if (index >= tokens.size()) {
    return false;
  }
  tokens.erase(tokens.begin() + static_cast<std::ptrdiff_t>(index));
  binding = JoinBinding(tokens);
  return true;
}

// Replacing with an input the action already has drops the replaced one, so no input is listed twice.
inline bool ReplaceBinding(std::string& binding, std::size_t index, std::string_view input) {
  std::vector<std::string> tokens = BindingTokens(binding);
  if (index >= tokens.size() || input.empty() || SameBindingInput(tokens[index], input)) {
    return false;
  }
  if (BindingContains(tokens, input)) {
    return RemoveBinding(binding, index);
  }
  tokens[index] = input;
  binding = JoinBinding(tokens);
  return true;
}

// "Semicolon,Space" -> "Semicolon or Space".
inline std::string KeyboardBindingLabel(std::string_view binding) {
  std::string label;
  for (const std::string& token : BindingTokens(binding)) {
    if (!label.empty()) {
      label += " or ";
    }
    label += token;
  }
  return label.empty() ? "None" : label;
}

namespace keybind_detail {

inline bool NameIsBindable(std::string_view name) {
  if (FindMouseInput(name)) {
    return true;
  }
  for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_GamepadStart; ++k) {
    const ImGuiKey key = static_cast<ImGuiKey>(k);
    const char* known = KeyboardKeyName(key);
    if (known && name == known) {
      return !KeyboardBindingIsReserved(key);
    }
  }
  return false;
}

inline bool BindingPartIsValid(std::string_view part) {
  for (;;) {
    const std::size_t plus = part.find('+');
    if (plus == std::string_view::npos || plus == 0) {
      break;
    }
    const std::string_view head = part.substr(0, plus);
    if (head != "Shift" && head != "Ctrl" && head != "Control" && head != "Alt") {
      break;
    }
    part.remove_prefix(plus + 1);
  }
  return NameIsBindable(part);
}

}  // namespace keybind_detail

inline bool IsUnboundBinding(std::string_view binding) {
  return binding.find(',') != std::string_view::npos && binding.find_first_not_of(", ") == std::string_view::npos;
}

inline bool KeyboardBindingIsValid(std::string_view binding) {
  if (IsUnboundBinding(binding)) {
    return true;
  }
  bool any = false;
  std::size_t start = 0;
  for (;;) {
    const std::string_view rest = binding.substr(start);
    const std::size_t comma = rest.find(',');
    const std::string_view part = keybind_detail::Trim(rest.substr(0, comma));
    if (part.empty() || !keybind_detail::BindingPartIsValid(part)) {
      return false;
    }
    any = true;
    if (comma == std::string_view::npos) {
      break;
    }
    start += comma + 1;
  }
  return any;
}

// A missing or unreadable value shows the default; a cleared action stays cleared.
inline std::string SavedKeyboardBinding(const trg::SettingsStore& settings, const KeyboardAction& action) {
  const std::string saved = settings.Get(action.key);
  return KeyboardBindingIsValid(saved) ? saved : std::string(action.default_binding);
}

inline void ResetBindings(trg::SettingsStore& settings, std::span<const KeyboardAction> actions) {
  for (const KeyboardAction& action : actions) {
    settings.Set(action.key, action.default_binding);
  }
}

inline void ResetKeyboardDefaults(trg::SettingsStore& settings) { ResetBindings(settings, kKeyboardActions); }

inline void ResetKeyboardAndMouseDefaults(trg::SettingsStore& settings) {
  ResetKeyboardDefaults(settings);
  ResetBindings(settings, kGameplayActions);
  ResetBindings(settings, kDrivingActions);
  settings.SetBool(kPcDrivingSetting, false);
  settings.Set("mnk_sensitivity", std::to_string(mouse_look::kDefaultSensitivity));
}

// The labels of the other actions in use at the same time that already have `input`. Driving keys deliberately reuse
// on-foot keys, so the two groups never conflict with each other.
inline std::vector<const char*> BindingConflicts(const trg::SettingsStore& settings, std::string_view target_key,
                                                 std::string_view input) {
  std::vector<const char*> labels;
  if (input.empty()) {
    return labels;
  }
  const auto scan = [&](std::span<const KeyboardAction> actions) {
    for (const KeyboardAction& other : actions) {
      if (target_key != other.key && BindingContains(BindingTokens(SavedKeyboardBinding(settings, other)), input)) {
        labels.push_back(other.label);
      }
    }
  };
  const bool driving = std::ranges::any_of(kDrivingActions, [target_key](const KeyboardAction& action) {
    return target_key == action.key;
  });
  if (driving) {
    scan(kDrivingActions);
  } else {
    scan(kKeyboardActions);
    scan(kGameplayActions);
  }
  return labels;
}

// Returns the label of another action that already uses `candidate_binding`, or nullptr if none.
inline const char* FindConflictingKeyboardAction(const trg::SettingsStore& settings, std::string_view target_key,
                                                 std::string_view candidate_binding) {
  const std::vector<const char*> labels = BindingConflicts(settings, target_key, candidate_binding);
  return labels.empty() ? nullptr : labels.front();
}

// The MnK driver's rule: a token fires only when its modifier prefixes equal the held modifiers exactly.
template <typename Parse>
bool BindingHasKey(std::string_view binding, rex::VirtualKey key, KeyModifiers held, Parse parse) {
  return std::ranges::any_of(BindingTokens(binding), [&](const std::string& text) {
    const BindingToken token = SplitBindingToken(text);
    return token.modifiers == held && !token.input.empty() && parse(token.input) == key;
  });
}

// Escape, or a key bound to the pad's Start or Back: the player is heading for a menu, not playing.
template <typename Value, typename Parse>
bool IsMenuIntentKey(rex::VirtualKey key, KeyModifiers held, Value binding_of, Parse parse) {
  return key == rex::VirtualKey::kEscape || BindingHasKey(binding_of("keybind_start"), key, held, parse) ||
         BindingHasKey(binding_of("keybind_back"), key, held, parse);
}

}  // namespace crackdown

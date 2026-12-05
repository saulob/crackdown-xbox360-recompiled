#include <cstdint>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <string_view>

#include <imgui.h>

#include "binding_capture.h"
#include "check.h"
#include "keybinds.h"

using namespace crackdown;

namespace {

std::string ReadSource(const char* name) {
  std::ifstream in(std::string(CRACKDOWN_SRC_DIR) + "/" + name, std::ios::binary);
  std::ostringstream text;
  text << in.rdbuf();
  return text.str();
}

bool Has(const std::string& text, const char* needle) {
  return text.find(needle) != std::string::npos;
}

const KeyboardAction* Find(std::string_view key) {
  for (const KeyboardAction& action : kKeyboardActions) {
    if (action.key == key) {
      return &action;
    }
  }
  return nullptr;
}

struct PendingStore : trg::SettingsStore {
  std::map<std::string, std::string, std::less<>> saved;
  std::map<std::string, std::string, std::less<>> pending;

  PendingStore() {
    true_value = "true";
    false_value = "false";
  }

  std::string Get(std::string_view key, std::string_view def = {}) const override {
    const auto it = pending.find(key);
    return it == pending.end() || it->second.empty() ? std::string(def) : it->second;
  }
  void Set(std::string_view key, std::string value) override { pending[std::string(key)] = std::move(value); }
  bool Save() override {
    saved = pending;
    return true;
  }
};

void TestTable() {
  CHECK(kKeyboardActions.size() == 24);
  for (const KeyboardAction& action : kKeyboardActions) {
    CHECK(std::string_view(action.key).starts_with("keybind_"));
    CHECK(action.label[0] != '\0');
    CHECK(action.default_binding[0] != '\0');
    CHECK(KeyboardBindingIsValid(action.default_binding));
  }
  CHECK(!Find("keybind_guide"));
}

void TestMapping() {
  const struct {
    const char* key;
    const char* label;
    const char* default_binding;
  } kExpected[] = {
      {"keybind_a", "A", "Semicolon,Space"},
      {"keybind_b", "B", "Quote,Backspace"},
      {"keybind_x", "X", "L"},
      {"keybind_y", "Y", "P"},
      {"keybind_left_shoulder", "Left bumper", "1"},
      {"keybind_right_shoulder", "Right bumper", "3"},
      {"keybind_left_trigger", "Left trigger", "Q,I,RMB"},
      {"keybind_right_trigger", "Right trigger", "E,O,LMB"},
      {"keybind_lstick_up", "Left stick up", "W"},
      {"keybind_lstick_down", "Left stick down", "S"},
      {"keybind_lstick_left", "Left stick left", "A"},
      {"keybind_lstick_right", "Left stick right", "D"},
      {"keybind_lstick_press", "Left stick press", "F"},
      {"keybind_rstick_up", "Right stick up", "Up"},
      {"keybind_rstick_down", "Right stick down", "Down"},
      {"keybind_rstick_left", "Right stick left", "Left"},
      {"keybind_rstick_right", "Right stick right", "Right"},
      {"keybind_rstick_press", "Right stick press", "K"},
      {"keybind_dpad_up", "D-pad up", "Shift+Up"},
      {"keybind_dpad_down", "D-pad down", "Shift+Down"},
      {"keybind_dpad_left", "D-pad left", "Shift+Left"},
      {"keybind_dpad_right", "D-pad right", "Shift+Right"},
      {"keybind_back", "View / Back", "Z,Tab"},
      {"keybind_start", "Menu / Start", "X,Return"},
  };
  CHECK(sizeof(kExpected) / sizeof(kExpected[0]) == kKeyboardActions.size());
  for (const auto& expected : kExpected) {
    const KeyboardAction* action = Find(expected.key);
    CHECK(action != nullptr);
    if (action) {
      CHECK(std::string_view(action->label) == expected.label);
      CHECK(std::string_view(action->default_binding) == expected.default_binding);
    }
  }
}

void TestCapture() {
  CHECK(KeyboardBindingFor(ImGuiKey_D, false, false, false) == "D");
  CHECK(KeyboardBindingFor(ImGuiKey_Space, false, false, false) == "Space");
  CHECK(KeyboardBindingFor(ImGuiKey_UpArrow, true, false, false) == "Shift+Up");
  CHECK(KeyboardBindingFor(ImGuiKey_A, false, true, false) == "Ctrl+A");
  CHECK(KeyboardBindingFor(ImGuiKey_S, false, false, true) == "Alt+S");
  CHECK(KeyboardBindingFor(ImGuiKey_F5, true, true, true) == "Shift+Ctrl+Alt+F5");
  CHECK(KeyboardBindingFor(ImGuiKey_Keypad0, false, false, false) == "Numpad0");
  CHECK(KeyboardBindingFor(ImGuiKey_Equal, false, false, false) == "Plus");
  CHECK(KeyboardBindingFor(ImGuiKey_Semicolon, false, false, false) == "Semicolon");

  for (ImGuiKey key : {ImGuiKey_A, ImGuiKey_UpArrow, ImGuiKey_Space, ImGuiKey_F1, ImGuiKey_KeypadAdd}) {
    for (bool shift : {false, true}) {
      for (bool ctrl : {false, true}) {
        for (bool alt : {false, true}) {
          CHECK(KeyboardBindingIsValid(KeyboardBindingFor(key, shift, ctrl, alt)));
        }
      }
    }
  }
}

void TestRejection() {
  for (ImGuiKey key : {ImGuiKey_LeftShift, ImGuiKey_RightShift, ImGuiKey_LeftCtrl, ImGuiKey_RightCtrl,
                       ImGuiKey_LeftAlt, ImGuiKey_RightAlt}) {
    CHECK(KeyboardBindingFor(key, false, false, false).empty());
  }
  for (ImGuiKey key : {ImGuiKey_F2, ImGuiKey_F3, ImGuiKey_F4, ImGuiKey_F7, ImGuiKey_F10, ImGuiKey_F11,
                       ImGuiKey_F12, ImGuiKey_Escape, ImGuiKey_GraveAccent}) {
    CHECK(KeyboardBindingIsReserved(key));
    CHECK(KeyboardBindingFor(key, false, false, false).empty());
    CHECK(KeyboardBindingFor(key, true, false, false).empty());
  }
  for (ImGuiKey key : {ImGuiKey_GamepadFaceDown, ImGuiKey_MouseLeft, ImGuiKey_KeypadDecimal, ImGuiKey_Oem102,
                       ImGuiKey_Menu}) {
    CHECK(KeyboardKeyName(key) == nullptr);
    CHECK(KeyboardBindingFor(key, false, false, false).empty());
  }
  CHECK(!KeyboardBindingIsValid("Escape"));
  CHECK(!KeyboardBindingIsValid("F12"));
  CHECK(!KeyboardBindingIsValid("Backtick"));
}

void TestEscapeCancelsCapture() {
  CHECK(KeyboardBindingIsReserved(ImGuiKey_Escape));
  const std::string captured = KeyboardBindingFor(ImGuiKey_Escape, false, false, false);
  CHECK(captured.empty());

  BindingCapture capture;
  capture.Start();
  capture.Frame(false);
  capture.Cancel();
  CHECK(!capture.Frame(true).finished);
  const BindingCapture::Result cancelled = capture.Frame(false);
  CHECK(cancelled.finished && !cancelled.input);
  CHECK(!capture.active());
}

void TestCaptureWaitsForReleases() {
  BindingCapture capture;
  capture.Start();
  // The click that opened the capture is still down.
  capture.MouseDown(0, {});
  CHECK(!capture.Frame(true).finished);
  CHECK(!capture.listening());
  capture.Frame(false);
  CHECK(capture.listening());

  capture.MouseDown(0, {});
  capture.Key("G");
  CHECK(!capture.Frame(true).finished);
  const BindingCapture::Result taken = capture.Frame(false);
  CHECK(taken.finished && taken.input == "LMB");
  CHECK(!capture.active());
  CHECK(!capture.Frame(false).finished);

  const struct {
    int button;
    const char* name;
  } kButtons[] = {{0, "LMB"}, {1, "RMB"}, {2, "MMB"}, {3, "Mouse4"}, {4, "Mouse5"}};
  for (const auto& button : kButtons) {
    capture.Start();
    capture.Frame(false);
    capture.MouseDown(button.button, {});
    CHECK(capture.Frame(false).input == button.name);
  }
  for (const auto& [turn, name] : {std::pair{1.0f, "WheelUp"}, std::pair{-0.25f, "WheelDown"}}) {
    capture.Start();
    capture.Frame(false);
    capture.Wheel(turn, {});
    CHECK(capture.Frame(false).input == name);
  }

  capture.Start();
  capture.Frame(false);
  capture.MouseDown(-1, {});
  capture.MouseDown(kMouseButtonCount, {});
  capture.Wheel(0.0f, {});
  capture.Key("");
  CHECK(capture.listening());
  capture.Wheel(1.0f, {.shift = true, .alt = true});
  CHECK(capture.Frame(false).input == "Shift+Alt+WheelUp");

  capture.Start();
  capture.Frame(false);
  capture.Key("Shift+Up");
  capture.Cancel();
  const BindingCapture::Result late = capture.Frame(false);
  CHECK(late.finished && !late.input);
}

void TestEditing() {
  std::string binding = "E,O,LMB";
  CHECK(AddBinding(binding, "Shift+Up"));
  CHECK(binding == "E,O,LMB,Shift+Up");
  CHECK(!AddBinding(binding, "LMB"));
  CHECK(!AddBinding(binding, "Shift+Up"));
  CHECK(!AddBinding(binding, ""));
  CHECK(AddBinding(binding, "Ctrl+LMB"));
  CHECK(!AddBinding(binding, "Control+LMB"));
  CHECK(binding == "E,O,LMB,Shift+Up,Ctrl+LMB");

  CHECK(ReplaceBinding(binding, 1, "MMB"));
  CHECK(binding == "E,MMB,LMB,Shift+Up,Ctrl+LMB");
  CHECK(!ReplaceBinding(binding, 1, "MMB"));
  CHECK(!ReplaceBinding(binding, 9, "G"));
  CHECK(ReplaceBinding(binding, 0, "LMB"));
  CHECK(binding == "MMB,LMB,Shift+Up,Ctrl+LMB");

  CHECK(RemoveBinding(binding, 2));
  CHECK(binding == "MMB,LMB,Ctrl+LMB");
  CHECK(!RemoveBinding(binding, 3));
  while (!BindingTokens(binding).empty()) {
    CHECK(RemoveBinding(binding, 0));
  }
  CHECK(binding == kUnboundBinding);
  CHECK(IsUnboundBinding(binding));
  CHECK(KeyboardBindingIsValid(binding));
  CHECK(AddBinding(binding, "Mouse4"));
  CHECK(binding == "Mouse4");

  std::string spaced = " Z , Tab ";
  CHECK(AddBinding(spaced, "WheelDown"));
  CHECK(spaced == "Z,Tab,WheelDown");
}

void TestUnboundPersists() {
  PendingStore store;
  store.Set("keybind_x", kUnboundBinding);
  store.Set("keybind_right_trigger", "E,O,LMB,WheelUp");
  CHECK(store.Save());
  PendingStore reopened;
  reopened.saved = reopened.pending = store.saved;
  CHECK(SavedKeyboardBinding(reopened, *Find("keybind_x")) == kUnboundBinding);
  CHECK(KeyboardBindingLabel(SavedKeyboardBinding(reopened, *Find("keybind_x"))) == "None");
  CHECK(SavedKeyboardBinding(reopened, *Find("keybind_right_trigger")) == "E,O,LMB,WheelUp");
  CHECK(SavedKeyboardBinding(reopened, *Find("keybind_y")) == "P");
  reopened.Set("keybind_x", "Foo");
  CHECK(SavedKeyboardBinding(reopened, *Find("keybind_x")) == "L");
}

void TestGameplayAndDrivingActions() {
  CHECK(std::string_view(kPcDrivingSetting) == "crackdown_pc_driving");
  CHECK(std::string_view(kGameplayActions[0].default_binding) == "WheelUp,WheelDown");
  const char* driving[] = {"W", "S", "A", "D"};
  for (std::size_t i = 0; i < kDrivingActions.size(); ++i) {
    CHECK(std::string_view(kDrivingActions[i].default_binding) == driving[i]);
    CHECK(IsBindingKey(kDrivingActions[i].key));
  }
  CHECK(IsBindingKey("keybind_a") && IsBindingKey(kGameplayActions[0].key));
  CHECK(!IsBindingKey("mnk_mode") && !IsBindingKey(kPcDrivingSetting));
  for (const MouseInput& input : kMouseInputs) {
    CHECK(KeyboardBindingIsValid(input.name));
    CHECK(KeyboardBindingIsValid(BindingFor(input.name, {true, true, true})));
  }

  PendingStore store;
  for (const KeyboardAction& action : kDrivingActions) {
    store.Set(action.key, kUnboundBinding);
  }
  store.Set(kGameplayActions[0].key, "MMB");
  store.Set("keybind_b", kUnboundBinding);
  store.SetBool(kPcDrivingSetting, true);
  ResetKeyboardAndMouseDefaults(store);
  CHECK(store.Get(kPcDrivingSetting) == "false");
  CHECK(store.Get("keybind_b") == "Quote,Backspace");
  CHECK(store.Get(kGameplayActions[0].key) == "WheelUp,WheelDown");
  for (const KeyboardAction& action : kDrivingActions) {
    CHECK(store.Get(action.key) == action.default_binding);
  }
}

void TestConflicts() {
  const auto labels = [](const trg::SettingsStore& store, const char* key, const char* input) {
    std::string joined;
    for (const char* label : BindingConflicts(store, key, input)) {
      joined += label;
      joined += ';';
    }
    return joined;
  };
  PendingStore store;
  CHECK(labels(store, "keybind_a", "W") == "Left stick up;");
  CHECK(labels(store, "keybind_a", "WheelUp") == "Next weapon (X);");
  CHECK(labels(store, "keybind_a", "Shift+W").empty());
  CHECK(labels(store, kDrivingActions[0].key, "W").empty());
  CHECK(labels(store, kDrivingActions[1].key, "W") == "Accelerate (RT);");
  CHECK(labels(store, kDrivingActions[0].key, "LMB").empty());
  store.Set("keybind_lstick_up", kUnboundBinding);
  CHECK(labels(store, "keybind_a", "W").empty());
}

void TestValidity() {
  for (const char* good : {"Space", "Semicolon,Space", "Shift+Up", "Ctrl+Shift+W", "NumpadPlus", "F1",
                           "Shift+Up,Shift+Down", " Z , Tab ", "Q,I,RMB", "E,O,LMB", "LMB", ",", " , ", "MMB,Mouse4,Mouse5",
                           "WheelUp,Shift+WheelDown"}) {
    CHECK(KeyboardBindingIsValid(good));
  }
  for (const char* bad : {"", "NotAKey", "Shift", "Shift+", "Foo+Up", "Up,", ",Up", "Up,,Down", "Shift+Escape",
                          "Ctrl+F3", "Control+", "Return+", "MouseMove"}) {
    CHECK(!KeyboardBindingIsValid(bad));
  }
}

void TestLabel() {
  CHECK(KeyboardBindingLabel("Semicolon,Space") == "Semicolon or Space");
  CHECK(KeyboardBindingLabel("Shift+Up") == "Shift+Up");
  CHECK(KeyboardBindingLabel("Z,Tab") == "Z or Tab");
  CHECK(KeyboardBindingLabel("Q,I,RMB") == "Q or I or RMB");
  CHECK(KeyboardBindingLabel("") == "None");
}

void TestSaved() {
  PendingStore store;
  for (const KeyboardAction& action : kKeyboardActions) {
    CHECK(SavedKeyboardBinding(store, action) == action.default_binding);
  }
  store.Set("keybind_a", "Shift+Up");
  CHECK(SavedKeyboardBinding(store, *Find("keybind_a")) == "Shift+Up");
  CHECK(KeyboardBindingLabel(SavedKeyboardBinding(store, *Find("keybind_a"))) == "Shift+Up");
  store.Set("keybind_b", "NotAKey");
  CHECK(SavedKeyboardBinding(store, *Find("keybind_b")) == "Quote,Backspace");
  store.Set("keybind_start", "F12");
  CHECK(SavedKeyboardBinding(store, *Find("keybind_start")) == "X,Return");
  CHECK(KeyboardBindingLabel(SavedKeyboardBinding(store, *Find("keybind_back"))) == "Z or Tab");
  CHECK(SavedKeyboardBinding(store, *Find("keybind_right_trigger")) == "E,O,LMB");
}

void TestPendingAndReset() {
  PendingStore store;
  for (const KeyboardAction& action : kKeyboardActions) {
    store.pending[action.key] = action.default_binding;
    store.saved[action.key] = action.default_binding;
  }
  store.saved["crackdown_show_fps"] = "true";
  store.pending["crackdown_show_fps"] = "true";

  store.Set("keybind_a", "G");
  CHECK(SavedKeyboardBinding(store, *Find("keybind_a")) == "G");
  CHECK(store.saved["keybind_a"] == "Semicolon,Space");
  CHECK(store.Save());
  CHECK(store.saved["keybind_a"] == "G");

  ResetKeyboardDefaults(store);
  for (const KeyboardAction& action : kKeyboardActions) {
    CHECK(store.Get(action.key) == action.default_binding);
    CHECK(SavedKeyboardBinding(store, action) == action.default_binding);
  }
  CHECK(store.Get("crackdown_show_fps") == "true");
  CHECK(store.saved["keybind_a"] == "G");
  CHECK(store.Save());
  CHECK(store.saved["keybind_a"] == "Semicolon,Space");
  CHECK(store.Get("keybind_right_trigger") == "E,O,LMB");
  CHECK(store.Get("keybind_left_trigger") == "Q,I,RMB");
}

void TestKeyboardAndMouseReset() {
  PendingStore store;
  store.Set("keybind_a", "G");
  store.Set("mnk_sensitivity", "2.89");
  store.Set("mnk_mode", "false");
  store.Set("crackdown_show_fps", "false");
  store.Set("resolution_scale", "2");

  ResetKeyboardAndMouseDefaults(store);

  for (const KeyboardAction& action : kKeyboardActions) {
    CHECK(store.Get(action.key) == action.default_binding);
  }
  CHECK(store.Get("mnk_sensitivity") == std::to_string(mouse_look::kDefaultSensitivity));
  CHECK(store.Get("mnk_mode") == "false");
  CHECK(store.Get("crackdown_show_fps") == "false");
  CHECK(store.Get("resolution_scale") == "2");
}

void TestSerialization() {
  const auto safe = [](std::string_view value) {
    return value.find('"') == std::string_view::npos && value.find('\\') == std::string_view::npos &&
           value.find('\n') == std::string_view::npos && value.find('\r') == std::string_view::npos;
  };
  for (const KeyboardAction& action : kKeyboardActions) {
    CHECK(safe(action.key));
    CHECK(safe(action.default_binding));
  }
  for (ImGuiKey key : {ImGuiKey_A, ImGuiKey_Apostrophe, ImGuiKey_Backslash, ImGuiKey_UpArrow, ImGuiKey_KeypadAdd}) {
    CHECK(safe(KeyboardBindingFor(key, true, true, true)));
  }
}

void TestSources() {
  const std::string settings = ReadSource("settings.cpp");
  CHECK(Has(settings, "#include \"keybinds.h\""));
  CHECK(Has(settings, "for (const KeyboardAction& action : kKeyboardActions)"));
  CHECK(Has(settings, "const std::vector<std::string> kGameSettingKeys"));
  CHECK(Has(settings, "SetSettingText(key, key == \"mnk_sensitivity\" ? ClampedSensitivity(value) : value)"));

  CHECK(Has(settings, "for (const KeyboardAction& action : kGameplayActions)"));
  CHECK(Has(settings, "for (const KeyboardAction& action : kDrivingActions)"));
  CHECK(Has(settings, "keys.emplace_back(kPcDrivingSetting);"));

  const std::string editor = ReadSource("binding_editor.cpp");
  CHECK(Has(editor, "SavedKeyboardBinding(settings, action)"));
  CHECK(Has(editor, "KeyboardBindingFor(key, io.KeyShift, io.KeyCtrl, io.KeyAlt)"));
  CHECK(Has(editor, "KeyboardBindingIsReserved(key)"));
  CHECK(Has(editor, "SDL_MOUSEWHEEL_FLIPPED"));
  CHECK(Has(editor, "ImGuiWindowFlags_NoNav"));

  const std::string launcher = ReadSource("launcher.cpp");
  CHECK(Has(launcher, "binding_editor_.Row(ui, action, action.hint)"));
  CHECK(Has(launcher, "BindingRows(ui, kKeyboardActions)"));
  CHECK(Has(launcher, "BindingRows(ui, kDrivingActions)"));
  CHECK(Has(launcher, "binding_editor_.DrawCapture(ui)"));
  CHECK(Has(launcher, "ui.Toggle(\"PC-style driving\","));
  CHECK(Has(launcher, "kPcDrivingSetting, false, \"Off\", \"On\""));
  CHECK(Has(launcher, "ResetKeyboardAndMouseDefaults(ui.settings())"));
  CHECK(Has(launcher, "\"Keyboard and mouse defaults\""));
  CHECK(Has(launcher, "Restores the default keyboard controls and mouse sensitivity."));
  CHECK(Has(launcher, "ui.Toggle(\"Keyboard and mouse\","));
  CHECK(Has(launcher, "Use keyboard and mouse for gameplay controls together with the controller."));
  CHECK(Has(launcher, "\"mnk_mode\", false,"));
  CHECK(Has(launcher, "\"Off\", \"On\""));
  CHECK(Has(launcher, "ui.settings().GetBool(\"mnk_mode\", false)"));
  CHECK(Has(launcher, "ImGui::BeginDisabled(!keyboard)"));

  const std::string app = ReadSource("crackdown_app.h");
  CHECK(Has(app, "SetDeviceAssignment(std::make_unique<rex::input::SharedAssignment>())"));
}

void TestKeyboardToggle() {
  const std::string config = check::ReadText(std::string(CRACKDOWN_SRC_DIR) + "/../config/crackdown.toml");
  CHECK(Has(config, "mnk_mouse = true"));
  CHECK(Has(config, "keybind_right_trigger = \"E,O,LMB\""));
  CHECK(Has(config, "keybind_left_trigger = \"Q,I,RMB\""));

  PendingStore store;
  CHECK(store.Get("mnk_mode", "false") == "false");
  store.SetBool("mnk_mode", true);
  CHECK(store.Get("mnk_mode") == "true");
  CHECK(store.Save());
  CHECK(store.saved["mnk_mode"] == "true");

  store.Set("keybind_a", "G");
  store.Set("mnk_mode", "false");
  CHECK(store.Save());
  ResetKeyboardDefaults(store);
  CHECK(store.Get("mnk_mode") == "false");
  CHECK(store.Get("keybind_a") == "Semicolon,Space");

  store.Set("keybind_b", "H");
  store.Set("mnk_mode", "false");
  CHECK(store.Save());
  PendingStore reopened;
  reopened.saved = store.saved;
  reopened.pending = store.saved;
  CHECK(reopened.Get("mnk_mode") == "false");
  CHECK(SavedKeyboardBinding(reopened, *Find("keybind_b")) == "H");
  reopened.Set("mnk_mode", "true");
  CHECK(reopened.Save());
  CHECK(SavedKeyboardBinding(reopened, *Find("keybind_b")) == "H");
}

void TestHotkeySeparation() {
  CHECK(Has(ReadSource("frame_counter.cpp"), "RegisterBind(\"bind_crackdown_frame_counter\", \"F2\""));
  CHECK(Has(ReadSource("cheat_menu_key.h"), "VirtualKey::kF10"));
  CHECK(Has(ReadSource("window_host.cpp"), "VirtualKey::kF11"));
  CHECK(Has(ReadSource("crackdown_app.h"), "CreateAchievementsOverlay"));
  for (const char* file : {"frame_counter.cpp", "cheat_menu_key.h", "achievements_overlay.cpp", "crackdown_app.h"}) {
    CHECK(!Has(ReadSource(file), "mnk_mode"));
  }
}

}  // namespace

using rex::VirtualKey;

VirtualKey ParseTestKey(std::string_view name) {
  static const std::map<std::string_view, VirtualKey> kKeys = {
      {"X", VirtualKey::kX},     {"Z", VirtualKey::kZ},   {"P", VirtualKey::kP},
      {"Tab", VirtualKey::kTab}, {"Up", VirtualKey::kUp}, {"Return", VirtualKey::kReturn}};
  const auto found = kKeys.find(name);
  return found == kKeys.end() ? VirtualKey::kNone : found->second;
}

bool ReleasesCapture(VirtualKey key, const std::map<std::string, std::string>& binds, KeyModifiers held = {}) {
  return IsMenuIntentKey(
      key, held, [&](std::string_view name) { return binds.at(std::string(name)); }, ParseTestKey);
}

// Capture follows the Start and Back bindings, not fixed physical keys.
void TestMenuIntentFollowsBindings() {
  const std::map<std::string, std::string> defaults = {{"keybind_start", Find("keybind_start")->default_binding},
                                                       {"keybind_back", Find("keybind_back")->default_binding}};
  for (const VirtualKey key : {VirtualKey::kEscape, VirtualKey::kX, VirtualKey::kReturn, VirtualKey::kZ,
                               VirtualKey::kTab}) {
    CHECK(ReleasesCapture(key, defaults));
  }
  CHECK(!ReleasesCapture(VirtualKey::kP, defaults));
  CHECK(!ReleasesCapture(VirtualKey::kX, defaults, {.shift = true}));

  const std::map<std::string, std::string> remapped = {{"keybind_start", "P"}, {"keybind_back", "Shift+Up"}};
  CHECK(!ReleasesCapture(VirtualKey::kX, remapped));
  CHECK(!ReleasesCapture(VirtualKey::kZ, remapped));
  CHECK(ReleasesCapture(VirtualKey::kP, remapped));
  CHECK(ReleasesCapture(VirtualKey::kUp, remapped, {.shift = true}));
  CHECK(!ReleasesCapture(VirtualKey::kUp, remapped));
  CHECK(ReleasesCapture(VirtualKey::kEscape, remapped));

  const std::map<std::string, std::string> unbound = {{"keybind_start", ""}, {"keybind_back", ""}};
  CHECK(ReleasesCapture(VirtualKey::kEscape, unbound));
  CHECK(!ReleasesCapture(VirtualKey::kX, unbound));

  const std::string host = ReadSource("window_host.cpp");
  CHECK(Has(host, "crackdown::IsMenuIntentKey("));
  CHECK(!Has(host, "case rex::ui::VirtualKey::kX:"));
}

void TestLauncherCtrlSSave() {
  std::printf("Ctrl+S saves through the launcher Save path, also with text input focused\n");
  const std::string patch = ReadSource("../patches/trg-launcher/0012-launcher-ctrl-s-runtime.patch");
  CHECK(Has(patch, "+  if (capturing_key() || ImGui::IsPopupOpen(\"\", ImGuiPopupFlags_AnyPopupId)) return;"));
  CHECK(Has(patch, "+  const bool ctrl = ImGui::IsKeyDown(ImGuiKey_LeftCtrl) || ImGui::IsKeyDown(ImGuiKey_RightCtrl);"));
  CHECK(Has(patch, "+  if (ctrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) {"));
  CHECK(Has(patch, "     Save();"));
  CHECK(Has(patch, "+  if (io.WantTextInput) return;"));
  CHECK(Has(patch, "-  if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) {"));
  CHECK(!Has(patch, "+  if (io.KeyCtrl"));
  CHECK(!Has(patch, "DEBUG_SAULO"));
  CHECK(!Has(patch, "status_"));
  const std::string cmake = ReadSource("../CMakeLists.txt");
  CHECK(Has(cmake, "include(cmake/crackdown_launcher.cmake)"));
  const std::string launcher_cmake = ReadSource("../cmake/crackdown_launcher.cmake");
  CHECK(Has(launcher_cmake, "does not handle Ctrl+S before the text-input guard"));
  const std::string sdk = ReadSource("../third_party/trg-launcher/src/launcher.cpp");
  CHECK(Has(sdk, "SetStatus(ok ? \"Settings saved.\""));
  CHECK(Has(sdk, "if (ImGui::Button(\"Save\", ImVec2(bw, bh))) Save();"));
  CHECK(Has(sdk, "ImGui::IsKeyPressed(ImGuiKey_Enter, false)"));
}

int main() {
  TestMenuIntentFollowsBindings();
  TestTable();
  TestMapping();
  TestCapture();
  TestRejection();
  TestEscapeCancelsCapture();
  TestCaptureWaitsForReleases();
  TestEditing();
  TestUnboundPersists();
  TestGameplayAndDrivingActions();
  TestConflicts();
  TestValidity();
  TestLabel();
  TestSaved();
  TestPendingAndReset();
  TestKeyboardAndMouseReset();
  TestSerialization();
  TestSources();
  TestKeyboardToggle();
  TestHotkeySeparation();
  TestLauncherCtrlSSave();
  return check::Finish("keyboard_tests");
}

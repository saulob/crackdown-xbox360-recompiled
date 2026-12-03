// Pure-logic regression tests for Lote 8:
// keyboard conflict detection, controller DB precedence & diagnostics, focus isolation,
// multi-instance independence, button prompt resolution, overlay cursor override, and patch 0147 guards.

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include <rex/xam/input.h>

#include "achievements_overlay_rules.h"
#include "check.h"
#include "cheat_menu_rules.h"
#include "controller_db.h"
#include "controller_glyphs.h"
#include "cursor_hider.h"
#include "input_focus.h"
#include "keybinds.h"
#include "test_isolation.h"

using namespace crackdown;

namespace {

class MemorySettings final : public trg::SettingsStore {
 public:
  std::string Get(std::string_view key, std::string_view def = "") const override {
    const auto it = values_.find(std::string(key));
    return it == values_.end() ? std::string(def) : it->second;
  }
  void Set(std::string_view key, std::string value) override { values_[std::string(key)] = std::move(value); }
  bool Save() override { return true; }

 private:
  std::map<std::string, std::string> values_;
};

void TestKeyboardConflictAndPersistence() {
  MemorySettings settings;
  ResetKeyboardAndMouseDefaults(settings);
  // Default W is bound to Left stick up; binding A to W detects conflict with Left stick up.
  const char* conflict = FindConflictingKeyboardAction(settings, "keybind_a", "W");
  CHECK(conflict != nullptr && std::string_view(conflict) == "Left stick up");
  // Rebinding Left stick up to W does not conflict with itself.
  CHECK(FindConflictingKeyboardAction(settings, "keybind_lstick_up", "W") == nullptr);
  // Unbound / unique key has no conflict.
  CHECK(FindConflictingKeyboardAction(settings, "keybind_a", "G") == nullptr);
  CHECK(FindConflictingKeyboardAction(settings, "keybind_a", "") == nullptr);

  // Invalid persisted binding falls back to default.
  settings.Set("keybind_a", "Escape");
  CHECK(SavedKeyboardBinding(settings, kKeyboardActions[0]) == kKeyboardActions[0].default_binding);
  settings.Set("keybind_a", "NotARealKey");
  CHECK(SavedKeyboardBinding(settings, kKeyboardActions[0]) == kKeyboardActions[0].default_binding);
  // Valid custom binding persists.
  settings.Set("keybind_a", "Shift+G");
  CHECK(SavedKeyboardBinding(settings, kKeyboardActions[0]) == "Shift+G");
}

void TestGuestInputAbiLayout() {
  static_assert(sizeof(rex::xam::X_INPUT_GAMEPAD) == 12);
  static_assert(sizeof(rex::xam::X_INPUT_STATE) == 16);
  static_assert(sizeof(rex::xam::X_INPUT_VIBRATION) == 4);
  static_assert(sizeof(rex::xam::X_INPUT_CAPABILITIES) == 20);
  static_assert(sizeof(rex::xam::X_INPUT_KEYSTROKE) == 8);
  CHECK(rex::xam::kXInputGamepadA == 0x1000);
  CHECK(rex::xam::kXInputGamepadB == 0x2000);
  CHECK(rex::xam::kXInputGamepadX == 0x4000);
  CHECK(rex::xam::kXInputGamepadY == 0x8000);
  CHECK(rex::xam::kXInputGamepadLeftShoulder == 0x0100);
  CHECK(rex::xam::kXInputGamepadRightShoulder == 0x0200);
  CHECK(rex::xam::kXInputGamepadStart == 0x0010);
  CHECK(rex::xam::kXInputGamepadBack == 0x0020);
  CHECK(rex::xam::kXInputGamepadLeftThumb == 0x0040);
  CHECK(rex::xam::kXInputGamepadRightThumb == 0x0080);
}

void TestControllerDbDiscoveryAndPrecedence() {
  auto temp = test_isolation::IsolatedTempDir::Create("crackdown_lote8_db");
  CHECK(temp.ok());
  const std::filesystem::path user_dir = temp.ChildPath("user_data");
  const std::filesystem::path port_dir = temp.ChildPath("port");
  std::filesystem::create_directories(user_dir);
  std::filesystem::create_directories(port_dir);

  const auto candidates = ResolveControllerDbCandidates(user_dir, port_dir);
  CHECK(candidates.size() == 2);
  CHECK(candidates[0] == (user_dir / "gamecontrollerdb.txt").lexically_normal());
  CHECK(candidates[1] == (port_dir / "gamecontrollerdb.txt").lexically_normal());

  // Neither exists -> nullopt.
  CHECK(!FindFirstExistingControllerDb(candidates).has_value());

  // Only port_dir exists -> selects port_dir.
  {
    std::ofstream out(port_dir / "gamecontrollerdb.txt");
    out << "# port db\n";
  }
  auto chosen = FindFirstExistingControllerDb(candidates);
  CHECK(chosen.has_value() && *chosen == candidates[1]);

  // Both exist -> user_data takes precedence.
  {
    std::ofstream out(user_dir / "gamecontrollerdb.txt");
    out << "# user db\n";
  }
  chosen = FindFirstExistingControllerDb(candidates);
  CHECK(chosen.has_value() && *chosen == candidates[0]);

  // Identical directories deduplicate to 1 candidate.
  const auto same = ResolveControllerDbCandidates(user_dir, user_dir);
  CHECK(same.size() == 1);

  // Directory named gamecontrollerdb.txt is rejected (must be regular file).
  const std::filesystem::path bad_dir = temp.ChildPath("bad_user");
  std::filesystem::create_directories(bad_dir / "gamecontrollerdb.txt");
  CHECK(!FindFirstExistingControllerDb(ResolveControllerDbCandidates(bad_dir, {})).has_value());

  CHECK(temp.SafeCleanup());
}

void TestUnmappedJoystickDiagnostics() {
  UnmappedJoystickTracker tracker;
  CHECK(tracker.FirstSight(10));
  CHECK(!tracker.FirstSight(10));  // deduplicated
  CHECK(tracker.FirstSight(20));
  CHECK(tracker.count() == 2);

  // Disconnecting 10 forgets it so reconnecting logs once again.
  const uint32_t present[] = {20};
  tracker.ForgetAbsent(present, 1);
  CHECK(tracker.count() == 1);
  CHECK(!tracker.FirstSight(20));
  CHECK(tracker.FirstSight(10));

  // Ring cap: never grows past kMaxTracked.
  for (uint32_t i = 100; i < 150; ++i) {
    CHECK(tracker.FirstSight(i));
  }
  CHECK(tracker.count() == UnmappedJoystickTracker::kMaxTracked);

  // Diagnostic formatting: sanitizes control chars, handles zero VID:PID, omits serial numbers.
  const std::string line = FormatUnmappedJoystickDiagnostic("Weird\tPad\x01", "03000000c82d00000100000000000000",
                                                            0x2dc8, 0x3010, 42);
  CHECK(line.find("unmapped joystick") != std::string::npos);
  CHECK(line.find("Weird Pad ") != std::string::npos);
  CHECK(line.find("guid 03000000c82d00000100000000000000") != std::string::npos);
  CHECK(line.find("2dc8:3010") != std::string::npos);
  CHECK(line.find("instance 42") != std::string::npos);

  const std::string zero_vid = FormatUnmappedJoystickDiagnostic("", "", 0, 0, 0);
  CHECK(zero_vid.find("guid unknown") != std::string::npos);
  CHECK(zero_vid.find("0000:0000") == std::string::npos);
}

void TestFocusAndIndependentInstances() {
  InputFocus instance_a;
  InputFocus instance_b;
  // Both start unfocused.
  CHECK(!instance_a.accepted());
  CHECK(!instance_b.accepted());

  // Focusing instance A does not affect instance B.
  CHECK(instance_a.Update(true));
  CHECK(!instance_a.Update(true));  // unchanged
  CHECK(instance_a.accepted());
  CHECK(!instance_b.accepted());

  CHECK(GameReadsInput(instance_a.accepted(), false));
  CHECK(!GameReadsInput(instance_a.accepted(), true));
  CHECK(!GameReadsInput(instance_b.accepted(), false));
  CHECK(GameReadsInput(instance_b.accepted(), false, /*allow_background_input=*/true));

  // Mouse gating: unfocused blocks move/down/wheel, allows up so held buttons cannot stick.
  CHECK(MouseReachesUi(true, MouseAction::kMove));
  CHECK(MouseReachesUi(true, MouseAction::kDown));
  CHECK(MouseReachesUi(true, MouseAction::kUp));
  CHECK(MouseReachesUi(true, MouseAction::kWheel));
  CHECK(!MouseReachesUi(false, MouseAction::kMove));
  CHECK(!MouseReachesUi(false, MouseAction::kDown));
  CHECK(!MouseReachesUi(false, MouseAction::kWheel));
  CHECK(MouseReachesUi(false, MouseAction::kUp));

  // CombinePads: union of multiple pads when focused; neutral when unfocused or empty.
  struct FakePad {
    std::array<bool, 2> buttons{};
    std::array<float, 2> sticks{};
  };
  const std::vector<FakePad> pads = {
      {{true, false}, {0.8f, 0.0f}},
      {{false, true}, {0.2f, 0.9f}},
  };
  auto read_btn = [](const FakePad& p, size_t i) { return p.buttons[i]; };
  auto read_stk = [](const FakePad& p, size_t i) { return p.sticks[i]; };

  const auto focused_nav = CombinePads<2, 2>(true, pads, read_btn, read_stk);
  CHECK(focused_nav.down[0] && focused_nav.down[1]);
  CHECK(focused_nav.amount[0] > 0.79f && focused_nav.amount[1] > 0.89f);

  const auto unfocused_nav = CombinePads<2, 2>(false, pads, read_btn, read_stk);
  CHECK(!unfocused_nav.down[0] && !unfocused_nav.down[1]);
  CHECK(unfocused_nav.amount[0] == 0.0f && unfocused_nav.amount[1] == 0.0f);
}

void TestControllerGlyphsAndPrompts() {
  // Parsing preferences (including invalid/legacy values).
  CHECK(ParseButtonPromptPreference("auto") == ButtonPromptPreference::kAuto);
  CHECK(ParseButtonPromptPreference("xbox") == ButtonPromptPreference::kXbox);
  CHECK(ParseButtonPromptPreference("playstation") == ButtonPromptPreference::kPlayStation);
  CHECK(ParseButtonPromptPreference("PS") == ButtonPromptPreference::kPlayStation);
  CHECK(ParseButtonPromptPreference("invalid_value") == ButtonPromptPreference::kAuto);
  CHECK(ParseButtonPromptPreference("") == ButtonPromptPreference::kAuto);

  // SDL3 gamepad type mapping.
  CHECK(ControllerFamilyFromSdlType(kSdlGamepadTypeXbox360) == ControllerFamily::kXbox);
  CHECK(ControllerFamilyFromSdlType(kSdlGamepadTypeXboxOne) == ControllerFamily::kXbox);
  CHECK(ControllerFamilyFromSdlType(kSdlGamepadTypePS3) == ControllerFamily::kPlayStation);
  CHECK(ControllerFamilyFromSdlType(kSdlGamepadTypePS4) == ControllerFamily::kPlayStation);
  CHECK(ControllerFamilyFromSdlType(kSdlGamepadTypePS5) == ControllerFamily::kPlayStation);
  CHECK(ControllerFamilyFromSdlType(kSdlGamepadTypeNintendoSwitchPro) == ControllerFamily::kGeneric);
  CHECK(ControllerFamilyFromSdlType(kSdlGamepadTypeStandard, "Generic USB Pad") == ControllerFamily::kGeneric);
  CHECK(ControllerFamilyFromSdlType(kSdlGamepadTypeUnknown, "DualSense Wireless Controller") ==
        ControllerFamily::kPlayStation);
  CHECK(ControllerFamilyFromSdlType(kSdlGamepadTypeUnknown, "") == ControllerFamily::kUnknown);

  // Automatic vs manual resolution.
  ButtonPromptResolver resolver;
  CHECK(resolver.Resolve() == ButtonPromptStyle::kXbox);  // safe default fallback
  resolver.NoteActiveController(ControllerFamily::kPlayStation);
  CHECK(resolver.Resolve() == ButtonPromptStyle::kPlayStation);
  // Unknown does not clobber active style.
  resolver.NoteActiveController(ControllerFamily::kUnknown);
  CHECK(resolver.Resolve() == ButtonPromptStyle::kPlayStation);
  // Switching to Xbox controller in Auto mode switches prompts.
  resolver.NoteActiveController(ControllerFamily::kXbox);
  CHECK(resolver.Resolve() == ButtonPromptStyle::kXbox);
  // Manual PlayStation overrides Xbox controller activity.
  resolver.SetPreference(ButtonPromptPreference::kPlayStation);
  resolver.NoteActiveController(ControllerFamily::kXbox);
  CHECK(resolver.Resolve() == ButtonPromptStyle::kPlayStation);
  // Manual Xbox overrides PlayStation controller activity.
  resolver.SetPreference(ButtonPromptPreference::kXbox);
  resolver.NoteActiveController(ControllerFamily::kPlayStation);
  CHECK(resolver.Resolve() == ButtonPromptStyle::kXbox);

  // Complete Xbox <-> PlayStation prompt labels.
  CHECK(std::string_view(PromptButtonLabel(PromptButton::kA, ButtonPromptStyle::kXbox)) == "A");
  CHECK(std::string_view(PromptButtonLabel(PromptButton::kB, ButtonPromptStyle::kXbox)) == "B");
  CHECK(std::string_view(PromptButtonLabel(PromptButton::kX, ButtonPromptStyle::kXbox)) == "X");
  CHECK(std::string_view(PromptButtonLabel(PromptButton::kY, ButtonPromptStyle::kXbox)) == "Y");
  CHECK(std::string_view(PromptButtonLabel(PromptButton::kLB, ButtonPromptStyle::kXbox)) == "LB");
  CHECK(std::string_view(PromptButtonLabel(PromptButton::kRB, ButtonPromptStyle::kXbox)) == "RB");
  CHECK(std::string_view(PromptButtonLabel(PromptButton::kLT, ButtonPromptStyle::kXbox)) == "LT");
  CHECK(std::string_view(PromptButtonLabel(PromptButton::kRT, ButtonPromptStyle::kXbox)) == "RT");
  CHECK(std::string_view(PromptButtonLabel(PromptButton::kLStick, ButtonPromptStyle::kXbox)) == "LS");
  CHECK(std::string_view(PromptButtonLabel(PromptButton::kRStick, ButtonPromptStyle::kXbox)) == "RS");
  CHECK(std::string_view(PromptButtonLabel(PromptButton::kStart, ButtonPromptStyle::kXbox)) == "Start");
  CHECK(std::string_view(PromptButtonLabel(PromptButton::kBack, ButtonPromptStyle::kXbox)) == "Back");

  CHECK(std::string_view(PromptButtonLabel(PromptButton::kA, ButtonPromptStyle::kPlayStation)) == "Cross");
  CHECK(std::string_view(PromptButtonLabel(PromptButton::kB, ButtonPromptStyle::kPlayStation)) == "Circle");
  CHECK(std::string_view(PromptButtonLabel(PromptButton::kX, ButtonPromptStyle::kPlayStation)) == "Square");
  CHECK(std::string_view(PromptButtonLabel(PromptButton::kY, ButtonPromptStyle::kPlayStation)) == "Triangle");
  CHECK(std::string_view(PromptButtonLabel(PromptButton::kLB, ButtonPromptStyle::kPlayStation)) == "L1");
  CHECK(std::string_view(PromptButtonLabel(PromptButton::kRB, ButtonPromptStyle::kPlayStation)) == "R1");
  CHECK(std::string_view(PromptButtonLabel(PromptButton::kLT, ButtonPromptStyle::kPlayStation)) == "L2");
  CHECK(std::string_view(PromptButtonLabel(PromptButton::kRT, ButtonPromptStyle::kPlayStation)) == "R2");
  CHECK(std::string_view(PromptButtonLabel(PromptButton::kLStick, ButtonPromptStyle::kPlayStation)) == "L3");
  CHECK(std::string_view(PromptButtonLabel(PromptButton::kRStick, ButtonPromptStyle::kPlayStation)) == "R3");
  CHECK(std::string_view(PromptButtonLabel(PromptButton::kStart, ButtonPromptStyle::kPlayStation)) == "Options");
  CHECK(std::string_view(PromptButtonLabel(PromptButton::kBack, ButtonPromptStyle::kPlayStation)) == "Share");
}

void TestOverlayNavigationGates() {
  // Achievements overlay suppresses gameplay input and swallows held B on close.
  AchievementsOverlayGate ach;
  ach.SetOpen(true);
  auto v = ach.Poll(0, kXinputDpadDown, 0);
  CHECK(v.hide_input && v.scroll > 0.0f && !v.close);
  v = ach.Poll(0, kXinputButtonB, 0);
  CHECK(v.hide_input && v.close);
  ach.SetOpen(false);
  v = ach.Poll(0, kXinputButtonB, 0);
  CHECK(!v.hide_input && v.clear_b);
  v = ach.Poll(0, 0, 0);
  CHECK(!v.hide_input && !v.clear_b);

  // Cheat menu gate suppresses gameplay input and handles close-release wait.
  cheats::CloseGate close;
  close.Request();
  CHECK(!close.Step(true, 1.0));
  CHECK(close.Step(false, 1.1));
}

void TestPatch0147Guards() {
  const std::filesystem::path patch_path =
      std::filesystem::path(CRACKDOWN_PATCH_DIR) / "0147-sdl-input-hotplug-and-rumble-safety.patch";
  const std::string text = check::ReadText(patch_path);
  CHECK(!text.empty());
  CHECK(text.find("src/hid/sdl3/sdl3_input_driver.cpp") != std::string::npos);
  CHECK(text.find("if (FindByInstance(event.gdevice.which))") != std::string::npos);
  CHECK(text.find("SDL_RumbleGamepad(controller->sdl, 0, 0, 0);") != std::string::npos);
  CHECK(text.find("want_active ? kRumbleDurationMs : 0") != std::string::npos);
  CHECK(text.find("const bool want_active = vibration.left_motor != 0 || vibration.right_motor != 0;") !=
        std::string::npos);

  const std::string driver = check::ReadText(std::filesystem::path(CRACKDOWN_SDK_SRC_DIR) / "src" / "hid" /
                                             "sdl3" / "sdl3_input_driver.cpp");
  CHECK(driver.find("SDL: cannot open gamepad: {}") != std::string::npos);
  CHECK(driver.find("the pad refused the vibration") != std::string::npos);
}

}  // namespace

int main() {
  TestKeyboardConflictAndPersistence();
  TestGuestInputAbiLayout();
  TestControllerDbDiscoveryAndPrecedence();
  TestUnmappedJoystickDiagnostics();
  TestFocusAndIndependentInstances();
  TestControllerGlyphsAndPrompts();
  TestOverlayNavigationGates();
  TestPatch0147Guards();
  return check::Finish("lote8_input_controller_qol_tests");
}

// Headless SDL3 + ReXGlue InputSystem integration tests for Lote 8.
// Opens NO windows, moves NO cursor, vibrates NO physical controllers.

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <string>
#include <vector>

#include <SDL3/SDL.h>

#include <rex/hid/input_driver.h>
#include <rex/hid/input_system.h>
#include <rex/hid/pad.h>
#include <rex/input_keys.h>
#include <rex/result.h>
#include <rex/settings_registry.h>

#include "hid/input_system.h"

#include "controller_db.h"
#include "input_activity.h"
#include "input_context_rules.h"
#include "keybinds.h"
#include "test_isolation.h"

namespace {

int g_failures = 0;

void Expect(bool cond, const char* expr, int line) {
  if (!cond) {
    std::printf("  FAIL line %d: %s\n", line, expr);
    std::fflush(stdout);
    ++g_failures;
  }
}

#define EXPECT(expr) Expect(static_cast<bool>(expr), #expr, __LINE__)

struct MockDevice {
  rex::hid::PadDeviceID id = rex::hid::kInvalidPadDeviceID;
  std::string name;
  std::string guid;
  bool connected = true;
  bool supports_rumble = true;
  rex::hid::PadState state{};
  uint16_t last_left_motor = 0;
  uint16_t last_right_motor = 0;
  int rumble_calls = 0;
};

class MockInputDriver final : public rex::hid::IInputDriver {
 public:
  std::string_view GetName() const override { return "mock"; }
  rex::Result<void> Initialize(rex::IDriverContext&) override { return {}; }
  void Shutdown() override {}

  uint64_t GetDeviceRevision() const override { return revision; }

  void EnumerateDevices(std::vector<rex::hid::PadDevice>& out) override {
    for (const auto& d : devices) {
      if (!d.connected) continue;
      rex::hid::PadDevice info;
      info.id = d.id;
      info.name = d.name;
      out.push_back(info);
    }
  }

  rex::Result<rex::hid::PadState> GetDeviceState(rex::hid::PadDeviceID id) override {
    MockDevice* d = Find(id);
    if (!d || !d->connected) return std::unexpected(NotConnected());
    return d->state;
  }

  rex::Result<rex::hid::PadCapabilities> GetDeviceCapabilities(rex::hid::PadDeviceID id) override {
    MockDevice* d = Find(id);
    if (!d || !d->connected) return std::unexpected(NotConnected());
    return rex::hid::PadCapabilities{};
  }

  rex::Result<void> SetDeviceVibration(rex::hid::PadDeviceID id, const rex::hid::PadVibration& vibration) override {
    MockDevice* d = Find(id);
    if (!d || !d->connected) return std::unexpected(NotConnected());
    if (!d->supports_rumble) return std::unexpected(rex::Error(rex::ErrorCategory::kPlatform, "no rumble"));
    if (d->rumble_calls == 0 || vibration.left_motor != d->last_left_motor ||
        vibration.right_motor != d->last_right_motor) {
      d->last_left_motor = vibration.left_motor;
      d->last_right_motor = vibration.right_motor;
      ++d->rumble_calls;
    }
    return {};
  }

  MockDevice* Find(rex::hid::PadDeviceID id) {
    for (auto& d : devices) {
      if (d.id == id) return &d;
    }
    return nullptr;
  }

  void Changed() { ++revision; }

  std::vector<MockDevice> devices;
  uint64_t revision = 1;

 private:
  static rex::Error NotConnected() { return rex::Error(rex::ErrorCategory::kNotFound, "not connected"); }
};

void TestSdlGameControllerDbHeadless() {
  std::printf("[1] Headless SDL3 gamecontrollerdb.txt loading and precedence\n");
  EXPECT(SDL_InitSubSystem(SDL_INIT_GAMEPAD));

  auto temp = crackdown::test_isolation::IsolatedTempDir::Create("crackdown_lote8_sdl_db");
  EXPECT(temp.ok());
  const std::filesystem::path user_dir = temp.ChildPath("user_data");
  const std::filesystem::path port_dir = temp.ChildPath("port");
  std::filesystem::create_directories(user_dir);
  std::filesystem::create_directories(port_dir);

  // 1. Missing file -> not attempted, startup unaffected.
  auto missing = crackdown::LoadUserControllerDatabaseIntoSdl(user_dir, port_dir);
  EXPECT(!missing.attempted);
  EXPECT(!missing.succeeded);

  // 2. Empty file -> attempted, succeeds with 0 mappings.
  {
    std::ofstream out(user_dir / "gamecontrollerdb.txt");
  }
  auto empty = crackdown::LoadUserControllerDatabaseIntoSdl(user_dir, port_dir);
  EXPECT(empty.attempted);
  EXPECT(empty.succeeded);
  EXPECT(empty.mappings_added == 0);

  // 3. Valid + malformed + duplicate mixed mappings in user_data.
  // Use a unique synthetic GUID so we never collide with built-in SDL mappings.
  const char* kTestGuid = "03000000feeb0000cafe000001000000";
#if defined(_WIN32)
  const char* kPlatform = "platform:Windows,";
#else
  const char* kPlatform = "platform:Linux,";
#endif
  {
    std::ofstream out(user_dir / "gamecontrollerdb.txt");
    out << "# Comment line\n";
    out << "this_is_malformed_and_should_be_ignored\n";
    out << kTestGuid << ",Crackdown Test Pad,a:b0,b:b1,x:b2,y:b3,start:b7,back:b6," << kPlatform << "\n";
    out << kTestGuid << ",Crackdown Test Pad,a:b0,b:b1,x:b2,y:b3,start:b7,back:b6," << kPlatform << "\n";
  }
  auto mixed = crackdown::LoadUserControllerDatabaseIntoSdl(user_dir, port_dir);
  EXPECT(mixed.attempted);
  EXPECT(mixed.succeeded);
  EXPECT(mixed.mappings_added >= 1);

  const SDL_GUID guid = SDL_StringToGUID(kTestGuid);
  char* resolved = SDL_GetGamepadMappingForGUID(guid);
  EXPECT(resolved != nullptr);
  if (resolved) {
    EXPECT(std::string(resolved).find("Crackdown Test Pad") != std::string::npos);
    SDL_free(resolved);
  }

  // 4. Precedence: user_data beats port_dir.
  {
    std::ofstream out(port_dir / "gamecontrollerdb.txt");
    out << "03000000feeb0000beef000001000000,Port Fallback Pad,a:b0,b:b1,\n";
  }
  auto prec = crackdown::LoadUserControllerDatabaseIntoSdl(user_dir, port_dir);
  EXPECT(prec.attempted && prec.succeeded);
  EXPECT(prec.path == (user_dir / "gamecontrollerdb.txt").lexically_normal());

  EXPECT(temp.SafeCleanup());
  SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
}

void TestInputSystemSharedAndSlotAssignmentHotplugRumbleFocus() {
  std::printf("[2] ReXGlue InputSystem shared/slot assignment, identical GUIDs, hotplug, rumble & focus\n");
  using rex::hid::PadDeviceID;
  rex::hid::InputSystem input;
  MockInputDriver driver;

  MockDevice pad1;
  pad1.id = PadDeviceID{1};
  pad1.name = "Xbox Wireless Controller";
  pad1.guid = "030000005e040000120b000000000000";
  pad1.state.buttons = rex::hid::kPadA;

  MockDevice pad2;
  pad2.id = PadDeviceID{2};
  pad2.name = "Xbox Wireless Controller";
  pad2.guid = "030000005e040000120b000000000000";  // identical GUID, different device id
  pad2.state.buttons = rex::hid::kPadB;

  driver.devices = {pad1, pad2};

  rex::hid::IInputDriver* sources[] = {&driver};
  EXPECT(input.GetSettings().shared_pads.Set(true).has_value());
  EXPECT(input.Start(sources).has_value());

  // shared_pads: all pads feed user 0; users 1..3 and out-of-range users report no pad.
  auto st = input.GetState(0);
  EXPECT(st.has_value());
  if (st) {
    EXPECT((st->state.buttons & rex::hid::kPadA) != 0);
    EXPECT((st->state.buttons & rex::hid::kPadB) != 0);
  }
  EXPECT(!input.GetState(1).has_value());
  EXPECT(!input.GetState(4).has_value());

  // The SDK gates only the keyboard and mouse source on capture; physical pads keep flowing and the
  // title-side GameReadsInput gate owns pad suppression.
  input.SetInputCaptured(false);
  st = input.GetState(0);
  EXPECT(st.has_value() && (st->state.buttons & rex::hid::kPadA) != 0);
  input.SetInputCaptured(true);

  // A UI block neutralizes the guest state without disconnecting.
  input.AcquireUIBlock();
  st = input.GetState(0);
  EXPECT(st.has_value() && st->state.buttons == 0);
  input.ReleaseUIBlock();
  // Buttons held when the block ends stay consumed until they are released, so a press that closed the UI does not
  // reach the title.
  st = input.GetState(0);
  EXPECT(st.has_value() && st->state.buttons == 0);
  driver.devices[0].state.buttons = 0;
  driver.devices[1].state.buttons = 0;
  st = input.GetState(0);
  EXPECT(st.has_value() && st->state.buttons == 0);
  driver.devices[0].state.buttons = rex::hid::kPadA;
  driver.devices[1].state.buttons = rex::hid::kPadB;
  st = input.GetState(0);
  EXPECT(st.has_value() && (st->state.buttons & rex::hid::kPadA) != 0);
  EXPECT(st.has_value() && (st->state.buttons & rex::hid::kPadB) != 0);

  // Rumble reaches every physical pad of the user and the vibration setting zeroes it.
  rex::hid::PadVibration vib;
  vib.left_motor = 32000;
  vib.right_motor = 16000;
  EXPECT(input.SetVibration(0, vib).has_value());
  EXPECT(driver.devices[0].last_left_motor == 32000 && driver.devices[0].last_right_motor == 16000);
  EXPECT(driver.devices[1].last_left_motor == 32000 && driver.devices[1].last_right_motor == 16000);
  EXPECT(input.GetSettings().vibration.Set(false).has_value());
  EXPECT(input.SetVibration(0, vib).has_value());
  EXPECT(driver.devices[0].last_left_motor == 0 && driver.devices[0].last_right_motor == 0);
  EXPECT(driver.devices[1].last_left_motor == 0 && driver.devices[1].last_right_motor == 0);
  EXPECT(input.GetSettings().vibration.Set(true).has_value());
  EXPECT(!input.SetVibration(1, vib).has_value());

  // Hotplug: disconnect pad 1 while pad 2 stays connected; pad 2 still drives user 0 without stuck pad 1 buttons.
  driver.devices[0].connected = false;
  driver.Changed();
  st = input.GetState(0);
  EXPECT(st.has_value());
  if (st) {
    EXPECT((st->state.buttons & rex::hid::kPadA) == 0);
    EXPECT((st->state.buttons & rex::hid::kPadB) != 0);
  }

  // Slot assignment stability without shared_pads: pad 2 keeps user 1 when pad 1 disconnects, and the
  // returning pad 1 reuses user 0.
  input.Stop();
  driver.devices[0].connected = true;
  driver.Changed();
  EXPECT(input.GetSettings().shared_pads.Set(false).has_value());
  EXPECT(input.Start(sources).has_value());
  st = input.GetState(0);
  EXPECT(st.has_value() && (st->state.buttons & rex::hid::kPadA) != 0);
  st = input.GetState(1);
  EXPECT(st.has_value() && (st->state.buttons & rex::hid::kPadB) != 0);

  driver.devices[0].connected = false;
  driver.Changed();
  st = input.GetState(1);
  EXPECT(st.has_value() && (st->state.buttons & rex::hid::kPadB) != 0);
  EXPECT(!input.GetState(0).has_value() || (input.GetState(0)->state.buttons & rex::hid::kPadA) == 0);

  driver.devices[0].connected = true;
  driver.Changed();
  st = input.GetState(0);
  EXPECT(st.has_value() && (st->state.buttons & rex::hid::kPadA) != 0);

  // Clean stop clears all devices safely.
  input.Stop();
  EXPECT(!input.GetState(0).has_value());
}

std::vector<rex::hid::KeyboardLayerBind> LayerFor(const rex::hid::InputSystem& input,
                                                  const crackdown::input_context::Context& context) {
  using namespace crackdown;
  const input_context::PortBindings bindings{true,
                                             kGameplayActions[0].default_binding,
                                             kDrivingActions[0].default_binding,
                                             kDrivingActions[1].default_binding,
                                             kDrivingActions[2].default_binding,
                                             kDrivingActions[3].default_binding};
  std::vector<rex::hid::KeyboardLayerBind> binds;
  for (const input_context::LayerEntry& entry : input_context::ComposeLayer(context, bindings)) {
    rex::hid::KeyboardLayerBind bind{entry.output, {}, entry.exclusive};
    for (const std::string& token : BindingTokens(entry.binding)) {
      const auto source = input.ParseInputSource(token);
      EXPECT(source.has_value());
      if (source) bind.sources.push_back(*source);
    }
    binds.push_back(std::move(bind));
  }
  return binds;
}

void Key(rex::hid::InputSystem& input, rex::VirtualKey key, bool down) {
  rex::InputEvent event;
  event.type = down ? rex::InputEvent::Type::kKeyDown : rex::InputEvent::Type::kKeyUp;
  event.key = key;
  input.OnInputEvent(event);
}

void Button(rex::hid::InputSystem& input, rex::MouseButton button, bool down) {
  rex::InputEvent event;
  event.type = down ? rex::InputEvent::Type::kButtonDown : rex::InputEvent::Type::kButtonUp;
  event.button = button;
  input.OnInputEvent(event);
}

void Wheel(rex::hid::InputSystem& input, float detents, bool flipped = false) {
  rex::InputEvent event;
  event.type = rex::InputEvent::Type::kWheel;
  event.scroll_y = detents;
  event.scroll_flipped = flipped;
  input.OnInputEvent(event);
}

void Focus(rex::hid::InputSystem& input, bool focused) {
  rex::InputEvent event;
  event.type = focused ? rex::InputEvent::Type::kFocusGained : rex::InputEvent::Type::kFocusLost;
  input.OnInputEvent(event);
}

rex::hid::PadState Read(rex::hid::InputSystem& input) {
  const auto state = input.GetState(0);
  EXPECT(state.has_value());
  return state ? state->state : rex::hid::PadState{};
}

bool Neutral(const rex::hid::PadState& s) {
  return s.buttons == 0 && s.left_trigger == 0 && s.right_trigger == 0 && s.thumb_lx == 0 && s.thumb_ly == 0;
}

// Reads like a title for `ms` and counts the presses of `button`.
int CountPresses(rex::hid::InputSystem& input, uint16_t button, int ms) {
  int presses = 0;
  bool held = false;
  for (const uint64_t end = SDL_GetTicks() + uint64_t(ms); SDL_GetTicks() < end; SDL_Delay(8)) {
    const bool down = (Read(input).buttons & button) != 0;
    presses += down && !held;
    held = down;
  }
  EXPECT(!held);
  return presses;
}

void DrainKeystrokes(rex::hid::InputSystem& input) {
  for (int i = 0; i < 32 && input.GetKeystroke(0, rex::hid::KeystrokeSource::kPad).has_value(); ++i) {
  }
}

void TestLauncherBindingsParse(const rex::hid::InputSystem& input) {
  std::printf("[4] Every input the launcher offers is one the runtime reads\n");
  const auto parses = [&input](std::string_view name) {
    const auto source = input.ParseInputSource(name);
    if (!source) std::printf("  unparsed: %.*s\n", int(name.size()), name.data());
    return source.has_value();
  };
  for (const crackdown::MouseInput& mouse : crackdown::kMouseInputs) {
    EXPECT(parses(mouse.name));
    EXPECT(parses(crackdown::BindingFor(mouse.name, {true, true, true})));
  }
  for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_GamepadStart; ++k) {
    const auto key = static_cast<ImGuiKey>(k);
    const char* name = crackdown::KeyboardKeyName(key);
    if (name && !crackdown::KeyboardBindingIsReserved(key)) {
      EXPECT(parses(name));
    }
  }
}

void TestKeyboardMouseBindingsAndContextLayer() {
  std::printf("[3] Multiple bindings, wheel pulses and the driving layer on the InputSystem (patch 0179)\n");
  using rex::VirtualKey;
  rex::hid::InputSystem input;
  MockInputDriver driver;
  MockDevice pad;
  pad.id = rex::hid::PadDeviceID{1};
  pad.name = "Xbox Wireless Controller";
  driver.devices = {pad};

  rex::SettingsRegistry& registry = rex::GetSettingsRegistry();
  EXPECT(input.GetSettings().shared_pads.Set(true).has_value());
  EXPECT(input.GetSettings().mnk_mode.Set(true).has_value());
  EXPECT(input.RegisterBindings(registry).has_value());
  EXPECT(registry.SetText("hid.keybind_right_trigger", "E,LMB,Mouse4").has_value());
  rex::hid::IInputDriver* sources[] = {&driver};
  EXPECT(input.Start(sources).has_value());
  Focus(input, true);

  TestLauncherBindingsParse(input);
  EXPECT(Neutral(Read(input)));

  // Each alternative alone presses the action.
  Key(input, VirtualKey::kE, true);
  EXPECT(Read(input).right_trigger == 0xFF);
  Key(input, VirtualKey::kE, false);
  for (const rex::MouseButton button : {rex::MouseButton::kLeft, rex::MouseButton::kX1}) {
    Button(input, button, true);
    EXPECT(Read(input).right_trigger == 0xFF);
    Button(input, button, false);
    Read(input);
    EXPECT(Neutral(Read(input)));
  }

  // On foot W walks; driving it only accelerates, and switching while it is held leaves nothing behind.
  const auto on_foot = LayerFor(input, {true, false});
  const auto driving = LayerFor(input, {true, true});
  input.SetKeyboardLayer(on_foot);
  Key(input, VirtualKey::kW, true);
  rex::hid::PadState s = Read(input);
  EXPECT(s.thumb_ly > 0 && s.right_trigger == 0);
  input.SetKeyboardLayer(driving);
  s = Read(input);
  EXPECT(s.right_trigger == 0xFF && s.thumb_ly == 0 && s.buttons == 0);
  input.SetKeyboardLayer(on_foot);
  s = Read(input);
  EXPECT(s.thumb_ly > 0 && s.right_trigger == 0);
  input.SetKeyboardLayer(driving);
  Key(input, VirtualKey::kW, false);
  Read(input);
  EXPECT(Neutral(Read(input)));

  Key(input, VirtualKey::kS, true);
  s = Read(input);
  EXPECT(s.left_trigger == 0xFF && s.thumb_ly == 0 && s.right_trigger == 0);
  Key(input, VirtualKey::kS, false);
  Key(input, VirtualKey::kA, true);
  EXPECT(Read(input).thumb_lx < 0);
  Key(input, VirtualKey::kA, false);
  Key(input, VirtualKey::kD, true);
  EXPECT(Read(input).thumb_lx > 0);
  Key(input, VirtualKey::kD, false);
  Button(input, rex::MouseButton::kLeft, true);
  EXPECT(Read(input).right_trigger == 0xFF);
  Button(input, rex::MouseButton::kLeft, false);
  Read(input);

  // The controller reads the same with the layer set.
  driver.devices[0].state.buttons = rex::hid::kPadA;
  driver.devices[0].state.right_trigger = 100;
  driver.devices[0].state.thumb_ly = -20000;
  s = Read(input);
  EXPECT(s.buttons == rex::hid::kPadA && s.right_trigger == 100 && s.left_trigger == 0 && s.thumb_ly == -20000);
  driver.devices[0].state = {};
  Read(input);

  // Menu keystrokes keep the on-foot bindings.
  DrainKeystrokes(input);
  Key(input, VirtualKey::kW, true);
  const auto stroke = input.GetKeystroke(0, rex::hid::KeystrokeSource::kPad);
  EXPECT(stroke.has_value() && stroke->virtual_key == static_cast<uint16_t>(VirtualKey::kXInputPadLThumbUp));
  Key(input, VirtualKey::kW, false);
  DrainKeystrokes(input);
  Read(input);

  // A notch taps X once while playing; two notches tap it twice.
  input.SetKeyboardLayer(on_foot);
  Wheel(input, 1.0f);
  EXPECT(CountPresses(input, rex::hid::kPadX, 450) == 1);
  Wheel(input, -2.0f);
  EXPECT(CountPresses(input, rex::hid::kPadX, 700) == 2);
  input.SetKeyboardLayer({});
  Wheel(input, 1.0f);
  EXPECT(CountPresses(input, rex::hid::kPadX, 300) == 0);

  // The wheel presses its own bindings too, and a reversed system wheel keeps its physical direction.
  EXPECT(registry.SetText("hid.keybind_y", "WheelUp").has_value());
  EXPECT(registry.SetText("hid.keybind_b", "WheelDown").has_value());
  Focus(input, true);
  Wheel(input, 1.0f);
  EXPECT(CountPresses(input, rex::hid::kPadY, 450) == 1);
  Wheel(input, 1.0f, true);
  EXPECT(CountPresses(input, rex::hid::kPadB, 450) == 1);

  // Focus loss releases everything and forgets queued turns.
  input.SetKeyboardLayer(driving);
  Key(input, VirtualKey::kW, true);
  Wheel(input, 3.0f);
  EXPECT(Read(input).right_trigger == 0xFF);
  Focus(input, false);
  EXPECT(Neutral(Read(input)));
  Wheel(input, 1.0f);
  Focus(input, true);
  EXPECT(Neutral(Read(input)));
  EXPECT(CountPresses(input, rex::hid::kPadY, 300) == 0);

  // So does an overlay or menu of the port taking the input.
  Wheel(input, 3.0f);
  input.AcquireUIBlock();
  EXPECT(Neutral(Read(input)));
  input.ReleaseUIBlock();
  EXPECT(CountPresses(input, rex::hid::kPadY, 300) == 0);

  input.Stop();
  input.UnregisterBindings();
}

}  // namespace

int main() {
  TestSdlGameControllerDbHeadless();
  TestInputSystemSharedAndSlotAssignmentHotplugRumbleFocus();
  TestKeyboardMouseBindingsAndContextLayer();
  if (g_failures > 0) {
    std::printf("lote8_sdl_input_tests: %d failure(s)\n", g_failures);
    return 1;
  }
  std::printf("lote8_sdl_input_tests: PASS\n");
  return 0;
}

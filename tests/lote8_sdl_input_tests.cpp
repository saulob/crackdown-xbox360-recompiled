// Headless SDL3 + ReXGlue InputSystem integration tests for Lote 8.
// Opens NO windows, moves NO cursor, vibrates NO physical controllers.

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include <SDL3/SDL.h>

#include <rex/input/device_assignment.h>
#include <rex/input/input.h>
#include <rex/input/input_driver.h>
#include <rex/input/input_system.h>

#include "controller_db.h"
#include "input_activity.h"
#include "test_isolation.h"

namespace {

using rex::X_RESULT;
using rex::X_STATUS;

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
  rex::input::DeviceId id = rex::input::DeviceId::kInvalid;
  std::string name;
  std::string guid;
  bool synthetic = false;
  bool connected = true;
  bool supports_rumble = true;
  rex::input::X_INPUT_STATE state{};
  uint16_t last_left_motor = 0;
  uint16_t last_right_motor = 0;
  int rumble_calls = 0;
};

class MockInputDriver final : public rex::input::InputDriver {
 public:
  MockInputDriver() : InputDriver(nullptr, 0) {}

  rex::X_STATUS Setup() override { return X_STATUS_SUCCESS; }

  void EnumerateDevices(std::vector<rex::input::DeviceInfo>& out) override {
    for (const auto& d : devices) {
      if (!d.connected) continue;
      rex::input::DeviceInfo info;
      info.id = d.id;
      info.name = d.name;
      info.guid = d.guid;
      info.synthetic = d.synthetic;
      out.push_back(info);
    }
  }

  rex::X_RESULT GetDeviceState(rex::input::DeviceId id, rex::input::X_INPUT_STATE* out_state) override {
    MockDevice* d = Find(id);
    if (!d || !d->connected) return X_ERROR_DEVICE_NOT_CONNECTED;
    if (out_state) {
      *out_state = d->state;
      if (!is_active()) {
        std::memset(&out_state->gamepad, 0, sizeof(out_state->gamepad));
      }
    }
    return X_ERROR_SUCCESS;
  }

  rex::X_RESULT GetDeviceCapabilities(rex::input::DeviceId id, uint32_t,
                                      rex::input::X_INPUT_CAPABILITIES* out_caps) override {
    MockDevice* d = Find(id);
    if (!d || !d->connected) return X_ERROR_DEVICE_NOT_CONNECTED;
    if (!out_caps) return X_ERROR_BAD_ARGUMENTS;
    std::memset(out_caps, 0, sizeof(*out_caps));
    out_caps->type = rex::input::XINPUT_DEVTYPE_GAMEPAD;
    out_caps->sub_type = 1;
    out_caps->gamepad.buttons = d->synthetic ? 0xFFFF : 0xF3FF;
    out_caps->gamepad.thumb_lx = d->synthetic ? int16_t(0x7FFF) : int16_t(0xFFFFu);
    return X_ERROR_SUCCESS;
  }

  rex::X_RESULT SetDeviceVibration(rex::input::DeviceId id, rex::input::X_INPUT_VIBRATION* vibration) override {
    MockDevice* d = Find(id);
    if (!d || !d->connected) return X_ERROR_DEVICE_NOT_CONNECTED;
    if (!vibration) return X_ERROR_BAD_ARGUMENTS;
    if (!d->supports_rumble) return X_ERROR_FUNCTION_FAILED;
    const uint16_t left = is_active() ? static_cast<uint16_t>(vibration->left_motor_speed) : 0;
    const uint16_t right = is_active() ? static_cast<uint16_t>(vibration->right_motor_speed) : 0;
    if (d->rumble_calls == 0 || left != d->last_left_motor || right != d->last_right_motor) {
      d->last_left_motor = left;
      d->last_right_motor = right;
      ++d->rumble_calls;
    }
    return X_ERROR_SUCCESS;
  }

  rex::X_RESULT GetDeviceKeystroke(rex::input::DeviceId id, uint32_t, rex::input::X_INPUT_KEYSTROKE*) override {
    MockDevice* d = Find(id);
    return (d && d->connected) ? X_ERROR_EMPTY : X_ERROR_DEVICE_NOT_CONNECTED;
  }

  MockDevice* Find(rex::input::DeviceId id) {
    for (auto& d : devices) {
      if (d.id == id) return &d;
    }
    return nullptr;
  }

  std::vector<MockDevice> devices;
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
  rex::input::InputSystem input(nullptr);
  auto driver_owned = std::make_unique<MockInputDriver>();
  MockInputDriver* driver = driver_owned.get();
  input.AddDriver(std::move(driver_owned));

  // Two identical-GUID physical controllers + 1 synthetic keyboard device.
  MockDevice pad1;
  pad1.id = static_cast<rex::input::DeviceId>(1);
  pad1.name = "Xbox Wireless Controller";
  pad1.guid = "030000005e040000120b000000000000";
  pad1.state.gamepad.buttons = rex::input::X_INPUT_GAMEPAD_A;

  MockDevice pad2;
  pad2.id = static_cast<rex::input::DeviceId>(2);
  pad2.name = "Xbox Wireless Controller";
  pad2.guid = "030000005e040000120b000000000000";  // identical GUID, different DeviceId
  pad2.state.gamepad.buttons = rex::input::X_INPUT_GAMEPAD_B;

  MockDevice kb;
  kb.id = static_cast<rex::input::DeviceId>(100);
  kb.name = "Keyboard";
  kb.guid = "mnk";
  kb.synthetic = true;
  kb.state.gamepad.buttons = rex::input::X_INPUT_GAMEPAD_X;

  driver->devices = {pad1, pad2, kb};

  // Focus gating via SetActiveCallback.
  std::atomic<bool> focused{true};
  input.SetActiveCallback([&focused] { return focused.load(); });

  // Crackdown's SharedAssignment: all devices feed user 0; users 1..3 report not connected.
  input.SetDeviceAssignment(std::make_unique<rex::input::SharedAssignment>());

  rex::input::X_INPUT_STATE st = {};
  EXPECT(input.GetState(0, &st) == X_ERROR_SUCCESS);
  EXPECT((static_cast<uint16_t>(st.gamepad.buttons) & rex::input::X_INPUT_GAMEPAD_A) != 0);
  EXPECT((static_cast<uint16_t>(st.gamepad.buttons) & rex::input::X_INPUT_GAMEPAD_B) != 0);
  EXPECT((static_cast<uint16_t>(st.gamepad.buttons) & rex::input::X_INPUT_GAMEPAD_X) != 0);
  EXPECT(input.GetState(1, &st) == X_ERROR_DEVICE_NOT_CONNECTED);
  EXPECT(input.GetState(4, &st) == X_ERROR_DEVICE_NOT_CONNECTED);

  // Focus loss zeroes guest state without disconnecting.
  focused.store(false);
  EXPECT(input.GetState(0, &st) == X_ERROR_SUCCESS);
  EXPECT(static_cast<uint16_t>(st.gamepad.buttons) == 0);
  focused.store(true);

  // Rumble reaches physical pads, deduplicates identical requests, and stops on zero / focus loss.
  rex::input::X_INPUT_VIBRATION vib = {};
  vib.left_motor_speed = 32000;
  vib.right_motor_speed = 16000;
  EXPECT(input.SetState(0, &vib) == X_ERROR_SUCCESS);
  EXPECT(driver->devices[0].last_left_motor == 32000 && driver->devices[0].last_right_motor == 16000);
  EXPECT(driver->devices[1].last_left_motor == 32000 && driver->devices[1].last_right_motor == 16000);
  const int calls_before = driver->devices[0].rumble_calls;
  EXPECT(input.SetState(0, &vib) == X_ERROR_SUCCESS);
  EXPECT(driver->devices[0].rumble_calls == calls_before);  // deduplicated

  // Focus loss zeroes vibration.
  focused.store(false);
  EXPECT(input.SetState(0, &vib) == X_ERROR_SUCCESS);
  EXPECT(driver->devices[0].last_left_motor == 0 && driver->devices[0].last_right_motor == 0);
  focused.store(true);

  // Hotplug: disconnect pad 1 while pad 2 stays connected; pad 2 still drives user 0 without stuck pad 1 buttons.
  driver->devices[0].connected = false;
  EXPECT(input.GetState(0, &st) == X_ERROR_SUCCESS);
  EXPECT((static_cast<uint16_t>(st.gamepad.buttons) & rex::input::X_INPUT_GAMEPAD_A) == 0);
  EXPECT((static_cast<uint16_t>(st.gamepad.buttons) & rex::input::X_INPUT_GAMEPAD_B) != 0);

  // SlotAssignment stability: pad 2 keeps slot 1 when pad 1 disconnects; reconnecting pad 3 reuses slot 0.
  driver->devices[0].connected = true;
  input.SetDeviceAssignment(std::make_unique<rex::input::SlotAssignment>());
  EXPECT(input.GetState(0, &st) == X_ERROR_SUCCESS);
  EXPECT((static_cast<uint16_t>(st.gamepad.buttons) & rex::input::X_INPUT_GAMEPAD_A) != 0);
  EXPECT(input.GetState(1, &st) == X_ERROR_SUCCESS);
  EXPECT((static_cast<uint16_t>(st.gamepad.buttons) & rex::input::X_INPUT_GAMEPAD_B) != 0);

  driver->devices[0].connected = false;
  EXPECT(input.GetState(1, &st) == X_ERROR_SUCCESS);
  EXPECT((static_cast<uint16_t>(st.gamepad.buttons) & rex::input::X_INPUT_GAMEPAD_B) != 0);

  // Clean shutdown clears all devices safely.
  input.Shutdown();
  EXPECT(input.GetState(0, &st) == X_ERROR_DEVICE_NOT_CONNECTED);
}

}  // namespace

int main() {
  TestSdlGameControllerDbHeadless();
  TestInputSystemSharedAndSlotAssignmentHotplugRumbleFocus();
  if (g_failures > 0) {
    std::printf("lote8_sdl_input_tests: %d failure(s)\n", g_failures);
    return 1;
  }
  std::printf("lote8_sdl_input_tests: PASS\n");
  return 0;
}

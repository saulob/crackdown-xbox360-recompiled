// PC controls: when the player drives, what the keyboard layer holds in each context, and how the game feeds it.

#include <cstdint>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "check.h"
#include "input_context_rules.h"

using namespace crackdown;
using input_context::ComposeLayer;
using input_context::GameplayHeartbeat;
using input_context::LayerEntry;
using input_context::LocalPlayerDriving;
using input_context::PortBindings;

namespace {

constexpr uint32_t kController = 0x40001000;
constexpr uint32_t kCharacter = 0x40100000;
constexpr uint32_t kVehicle = 0x40300000;
constexpr uint8_t kInVehicle = 0x08;

class FakeGuest {
 public:
  uint32_t Load32(uint32_t address) const {
    const auto it = words_.find(address);
    return it == words_.end() ? 0 : it->second;
  }
  uint8_t Load8(uint32_t address) const {
    const auto it = bytes_.find(address);
    return it == bytes_.end() ? 0 : it->second;
  }
  void Store32(uint32_t address, uint32_t value) { words_[address] = value; }
  void Store8(uint32_t address, uint8_t value) { bytes_[address] = value; }

 private:
  std::map<uint32_t, uint32_t> words_;
  std::map<uint32_t, uint8_t> bytes_;
};

FakeGuest Driver(const GuestLayout& layout) {
  FakeGuest guest;
  guest.Store32(layout.player_controller, kController);
  guest.Store32(kController + free_aim::kControllerCharacter, kCharacter + free_aim::kCharacterLinkBias);
  guest.Store8(kCharacter + layout.character_vehicle_flags, input_context::kDriverFlags);
  guest.Store32(kCharacter + layout.character_vehicle, kVehicle);
  return guest;
}

PortBindings DefaultBindings(bool pc_driving) {
  return {pc_driving,
          kGameplayActions[0].default_binding,
          kDrivingActions[0].default_binding,
          kDrivingActions[1].default_binding,
          kDrivingActions[2].default_binding,
          kDrivingActions[3].default_binding};
}

void TestVehicleContext() {
  std::printf("only the local player's character driving a vehicle counts, on both builds\n");
  for (const GuestLayout* layout : {&kLayoutBase, &kLayoutTitleUpdate6}) {
    FakeGuest guest = Driver(*layout);
    CHECK(LocalPlayerDriving(guest, *layout));

    guest.Store8(kCharacter + layout->character_vehicle_flags, kInVehicle);
    CHECK(!LocalPlayerDriving(guest, *layout));  // passenger
    guest.Store8(kCharacter + layout->character_vehicle_flags, 0);
    CHECK(!LocalPlayerDriving(guest, *layout));  // on foot, entering or thrown out

    guest = Driver(*layout);
    guest.Store32(kCharacter + layout->character_vehicle, 0);
    CHECK(!LocalPlayerDriving(guest, *layout));
    guest = Driver(*layout);
    guest.Store32(kController + free_aim::kControllerCharacter, 0);
    CHECK(!LocalPlayerDriving(guest, *layout));  // no character, as after death
    guest = Driver(*layout);
    guest.Store32(layout->player_controller, 0);
    CHECK(!LocalPlayerDriving(guest, *layout));
    CHECK(!LocalPlayerDriving(FakeGuest{}, *layout));
  }
}

void TestHeartbeat() {
  std::printf("gameplay ends once the player's input routine stops running\n");
  GameplayHeartbeat heartbeat;
  CHECK(!heartbeat.TakeRead());
  heartbeat.Beat();
  for (int i = 0; i < input_context::kGameplayGraceReads; ++i) {
    CHECK(heartbeat.TakeRead());
  }
  CHECK(!heartbeat.TakeRead());
  CHECK(!heartbeat.TakeRead());
  heartbeat.Beat();
  CHECK(heartbeat.TakeRead());
  heartbeat.Reset();
  CHECK(!heartbeat.TakeRead());
}

void TestLayer() {
  std::printf("the layer follows the context, so nothing outlives it\n");
  CHECK(ComposeLayer({}, DefaultBindings(true)).empty());
  CHECK(ComposeLayer({.gameplay = false, .driving = true}, DefaultBindings(true)).empty());

  const std::vector<LayerEntry> on_foot = ComposeLayer({.gameplay = true}, DefaultBindings(true));
  CHECK(on_foot.size() == 1);
  CHECK(on_foot[0] == (LayerEntry{rex::PadInput::kX, "WheelUp,WheelDown", false}));

  CHECK(ComposeLayer({true, true}, DefaultBindings(false)) == on_foot);

  const std::vector<LayerEntry> driving = ComposeLayer({true, true}, DefaultBindings(true));
  CHECK(driving == (std::vector<LayerEntry>{{rex::PadInput::kX, "WheelUp,WheelDown", false},
                                            {rex::PadInput::kRightTrigger, "W", true},
                                            {rex::PadInput::kLeftTrigger, "S", true},
                                            {rex::PadInput::kLeftStickLeft, "A", true},
                                            {rex::PadInput::kLeftStickRight, "D", true}}));
  CHECK(ComposeLayer({true, false}, DefaultBindings(true)) == on_foot);  // left the vehicle

  PortBindings cleared = DefaultBindings(true);
  cleared.next_weapon = kUnboundBinding;
  cleared.reverse = kUnboundBinding;
  cleared.accelerate = "Up,Mouse5";
  const std::vector<LayerEntry> partial = ComposeLayer({true, true}, cleared);
  CHECK(partial.size() == 3);
  CHECK(partial[0] == (LayerEntry{rex::PadInput::kRightTrigger, "Up,Mouse5", true}));
  CHECK(ComposeLayer({true, false}, cleared).empty());
}

void TestWiring() {
  std::printf("the layer is set before the title reads pad 0 and cleared with input\n");
  const auto read = [](const char* name) { return check::ReadText(std::string(CRACKDOWN_SRC_DIR) + "/" + name); };
  const std::string input = read("achievements_input.cpp");
  const std::size_t layer = input.find("input_context::BeforeTitlePadRead(base)");
  CHECK(layer != std::string::npos);
  CHECK(input.find("original(", layer) != std::string::npos);
  const std::string app = read("crackdown_app.h");
  CHECK(app.find("input_context::Install(") != std::string::npos);
  CHECK(app.find("input_context::Uninstall();") != std::string::npos);
  CHECK(read("guest_bindings_base.cpp").find("CRACKDOWN_BIND(824F7B58, GameplayInput)") != std::string::npos);
  CHECK(read("guest_bindings_tu6.cpp").find("CRACKDOWN_BIND(825591D0, GameplayInput)") != std::string::npos);
}

}  // namespace

int main() {
  TestVehicleContext();
  TestHeartbeat();
  TestLayer();
  TestWiring();
  return check::Finish("pc_controls_tests");
}

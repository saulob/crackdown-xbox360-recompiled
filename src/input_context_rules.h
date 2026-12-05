#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

#include <rex/input_keys.h>

#include "free_aim_rules.h"
#include "guest_layout.h"
#include "keybinds.h"

namespace crackdown::input_context {

// In a vehicle (0x08) and driving it (0x10): the test the player's input routine makes before it reads the driving
// actions. Passengers lack the driver bit.
inline constexpr uint8_t kDriverFlags = 0x18;
// Pad reads the player's input routine may miss before the game counts as outside gameplay (pause, map, cutscene).
inline constexpr int kGameplayGraceReads = 12;

template <typename Memory>
bool LocalPlayerDriving(const Memory& memory, const GuestLayout& layout) {
  const uint32_t controller = memory.Load32(layout.player_controller);
  if (!free_aim::IsObject(controller)) {
    return false;
  }
  const uint32_t character = free_aim::CharacterOf(memory, controller);
  if (!free_aim::IsObject(character) ||
      (memory.Load8(character + layout.character_vehicle_flags) & kDriverFlags) != kDriverFlags) {
    return false;
  }
  return free_aim::IsObject(memory.Load32(character + layout.character_vehicle));
}

// The player's input routine beats; each pad read spends one beat of grace.
class GameplayHeartbeat {
 public:
  void Beat() { reads_left_.store(kGameplayGraceReads, std::memory_order_relaxed); }

  bool TakeRead() {
    int left = reads_left_.load(std::memory_order_relaxed);
    while (left > 0 && !reads_left_.compare_exchange_weak(left, left - 1, std::memory_order_relaxed)) {
    }
    return left > 0;
  }

  void Reset() { reads_left_.store(0, std::memory_order_relaxed); }

 private:
  std::atomic<int> reads_left_{0};
};

struct Context {
  bool gameplay = false;
  bool driving = false;
};

struct PortBindings {
  bool pc_driving = false;
  std::string next_weapon;
  std::string accelerate;
  std::string reverse;
  std::string steer_left;
  std::string steer_right;
};

// One input of the keyboard layer: the pad control it presses and the binding that presses it.
struct LayerEntry {
  rex::PadInput output;
  std::string binding;
  // Its inputs stop acting as their on-foot bindings.
  bool exclusive;
  bool operator==(const LayerEntry&) const = default;
};

// Driving keys press the pad controls the game itself drives with: RT accelerates, LT brakes and reverses, the left
// stick steers. The next weapon keys press X, whose tap is the game's only equipment cycle.
inline std::vector<LayerEntry> ComposeLayer(const Context& context, const PortBindings& bindings) {
  std::vector<LayerEntry> layer;
  const auto add = [&layer](rex::PadInput output, const std::string& binding, bool exclusive) {
    if (!BindingTokens(binding).empty()) {
      layer.push_back({output, binding, exclusive});
    }
  };
  if (!context.gameplay) {
    return layer;
  }
  add(rex::PadInput::kX, bindings.next_weapon, false);
  if (context.driving && bindings.pc_driving) {
    add(rex::PadInput::kRightTrigger, bindings.accelerate, true);
    add(rex::PadInput::kLeftTrigger, bindings.reverse, true);
    add(rex::PadInput::kLeftStickLeft, bindings.steer_left, true);
    add(rex::PadInput::kLeftStickRight, bindings.steer_right, true);
  }
  return layer;
}

}  // namespace crackdown::input_context

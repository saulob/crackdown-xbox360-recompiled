#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>

namespace crackdown {

// Tracks whether this process owns local physical input (keyboard focus).
// Starts unfocused so a window opened in the background never accepts input early.
class InputFocus {
 public:
  bool accepted() const { return focused_.load(std::memory_order_acquire); }

  bool Update(bool focused) { return focused_.exchange(focused, std::memory_order_acq_rel) != focused; }

 private:
  std::atomic<bool> focused_{false};
};

inline bool GameReadsInput(bool focused, bool overlay_open, bool allow_background_input = false) {
  return (focused || allow_background_input) && !overlay_open;
}

enum class MouseAction { kMove, kDown, kUp, kWheel };

// Releases always pass so a press started while focused cannot remain stuck.
inline bool MouseReachesUi(bool focused, MouseAction action) {
  return focused || action == MouseAction::kUp;
}

template <size_t Buttons, size_t Sticks>
struct NavInput {
  std::array<bool, Buttons> down{};
  std::array<float, Sticks> amount{};
};

// Unions every connected pad so any pad navigates; neutral when unfocused or no pads exist.
template <size_t Buttons, size_t Sticks, typename Pads, typename ReadButton, typename ReadStick>
NavInput<Buttons, Sticks> CombinePads(bool focused, const Pads& pads, ReadButton read_button, ReadStick read_stick) {
  NavInput<Buttons, Sticks> input;
  if (!focused) {
    return input;
  }
  for (const auto& pad : pads) {
    for (size_t i = 0; i < Buttons; ++i) {
      input.down[i] = input.down[i] || read_button(pad, i);
    }
    for (size_t i = 0; i < Sticks; ++i) {
      input.amount[i] = std::max(input.amount[i], read_stick(pad, i));
    }
  }
  return input;
}

}  // namespace crackdown

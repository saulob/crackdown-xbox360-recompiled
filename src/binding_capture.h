#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "keybinds.h"

namespace crackdown {

// Waits for one new input for a binding. It listens only once everything that was down when it started is up, so the
// click or key that opened it is never taken, and finishes only once the taken input is up again, so its release cannot
// reach a launcher control or hotkey.
class BindingCapture {
 public:
  struct Result {
    bool finished = false;
    std::optional<std::string> input;
  };

  void Start() {
    phase_ = Phase::kArming;
    input_.reset();
  }

  bool active() const { return phase_ != Phase::kIdle; }
  bool listening() const { return phase_ == Phase::kListening; }

  // `button` indexes kMouseInputs' buttons.
  void MouseDown(int button, KeyModifiers held) {
    if (button >= 0 && button < kMouseButtonCount) {
      Accept(BindingFor(kMouseInputs[static_cast<std::size_t>(button)].name, held));
    }
  }

  // Positive away from the player.
  void Wheel(float turn, KeyModifiers held) {
    if (turn != 0.0f) {
      Accept(BindingFor(turn > 0.0f ? "WheelUp" : "WheelDown", held));
    }
  }

  void Key(std::string_view binding) {
    if (!binding.empty()) {
      Accept(std::string(binding));
    }
  }

  void Cancel() {
    if (active()) {
      input_.reset();
      phase_ = Phase::kClosing;
    }
  }

  // Once per UI frame. `anything_down` covers the mouse buttons and the keys and controller buttons that can open or
  // answer a capture.
  Result Frame(bool anything_down) {
    if (anything_down) {
      return {};
    }
    if (phase_ == Phase::kArming) {
      phase_ = Phase::kListening;
    } else if (phase_ == Phase::kClosing) {
      phase_ = Phase::kIdle;
      return {true, std::exchange(input_, std::nullopt)};
    }
    return {};
  }

 private:
  enum class Phase { kIdle, kArming, kListening, kClosing };

  void Accept(std::string input) {
    if (listening()) {
      input_ = std::move(input);
      phase_ = Phase::kClosing;
    }
  }

  Phase phase_ = Phase::kIdle;
  std::optional<std::string> input_;
};

}  // namespace crackdown

#pragma once

#include <functional>
#include <utility>

#include <rex/input_keys.h>
#include <rex/ui/ui_system.h>

namespace crackdown {

// A key (F10 for the cheat menu, F7 for achievements) that toggles an overlay. A held key is one press, and the game
// never sees the key.
class CheatMenuKey final : public rex::ui::IUIEventListener {
 public:
  CheatMenuKey(rex::ui::IUISystem& ui, std::function<void()> toggle, rex::VirtualKey key = rex::VirtualKey::kF10)
      : key_(key), toggle_(std::move(toggle)), guard_(ui.AddEventListener(*this)) {}

  CheatMenuKey(const CheatMenuKey&) = delete;
  CheatMenuKey& operator=(const CheatMenuKey&) = delete;

  void OnUIEvent(const rex::ui::UIEvent&) override {}

  void OnInputEvent(rex::InputEvent& event) override {
    if (event.key != key_ ||
        (event.type != rex::InputEvent::Type::kKeyDown && event.type != rex::InputEvent::Type::kKeyUp)) {
      return;
    }
    event.handled = true;
    if (event.type == rex::InputEvent::Type::kKeyDown && !event.repeat) {
      toggle_();
    }
  }

 private:
  rex::VirtualKey key_;
  std::function<void()> toggle_;
  rex::ScopeGuard guard_;
};

}  // namespace crackdown

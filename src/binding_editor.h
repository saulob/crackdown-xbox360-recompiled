#pragma once

#include <cstddef>
#include <mutex>

#include "binding_capture.h"
#include "keybinds.h"

union SDL_Event;

namespace trg {
class Ui;
}  // namespace trg

namespace crackdown {

// The Controls page rows that list an action's inputs one by one, and the prompt that captures a new one.
class BindingEditor {
 public:
  BindingEditor() = default;
  ~BindingEditor();
  BindingEditor(const BindingEditor&) = delete;
  BindingEditor& operator=(const BindingEditor&) = delete;

  void Row(trg::Ui& ui, const KeyboardAction& action, const char* hint);

  // Call once per page draw, outside the rows.
  void DrawCapture(trg::Ui& ui);

  // An SDL event while a capture runs; ImGui receives neither the extra mouse buttons nor the wheel's direction.
  void OnEvent(const SDL_Event& event);

 private:
  static constexpr std::size_t kAppend = static_cast<std::size_t>(-1);

  void Begin(const KeyboardAction& action, std::size_t index);
  void PollKeys(trg::Ui& ui);
  void Apply(trg::Ui& ui, const std::string& input);
  void Watch(bool watch);

  std::mutex mutex_;
  BindingCapture capture_;  // guarded by mutex_
  const KeyboardAction* action_ = nullptr;
  std::size_t index_ = kAppend;
  bool watching_ = false;
};

}  // namespace crackdown

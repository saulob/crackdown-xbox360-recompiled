#include "binding_editor.h"

#include <algorithm>
#include <string>
#include <vector>

#include <SDL3/SDL.h>
#include <imgui.h>

#include "trg/launcher.h"

#include "launcher_l10n.h"

namespace crackdown {
namespace {

constexpr char kCapturePopup[] = "##binding_capture";

KeyModifiers SdlModifiers() {
  const SDL_Keymod mods = SDL_GetModState();
  return {(mods & SDL_KMOD_SHIFT) != 0, (mods & SDL_KMOD_CTRL) != 0, (mods & SDL_KMOD_ALT) != 0};
}

int MouseButtonIndex(Uint8 button) {
  switch (button) {
    case SDL_BUTTON_LEFT:
      return 0;
    case SDL_BUTTON_RIGHT:
      return 1;
    case SDL_BUTTON_MIDDLE:
      return 2;
    case SDL_BUTTON_X1:
      return 3;
    case SDL_BUTTON_X2:
      return 4;
    default:
      return -1;
  }
}

bool SDLCALL WatchCapture(void* editor, SDL_Event* event) {
  static_cast<BindingEditor*>(editor)->OnEvent(*event);
  return true;
}

bool AnythingDown() {
  for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_GamepadStart; ++k) {
    if (KeyboardKeyName(static_cast<ImGuiKey>(k)) && ImGui::IsKeyDown(static_cast<ImGuiKey>(k))) {
      return true;
    }
  }
  float x = 0.0f;
  float y = 0.0f;
  return ImGui::IsKeyDown(ImGuiKey_GamepadFaceDown) || ImGui::IsKeyDown(ImGuiKey_GamepadFaceRight) ||
         SDL_GetMouseState(&x, &y) != 0;
}

std::string InputText(std::string_view token) {
  const BindingToken split = SplitBindingToken(token);
  if (const MouseInput* mouse = FindMouseInput(split.input)) {
    return BindingFor(Tr(mouse->label), split.modifiers);
  }
  return std::string(token);
}

// Keeps the next control of `width` on this line while it fits left of `right`.
void Flow(float width, float right) {
  if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + width <= right) {
    ImGui::SameLine();
  }
}

float ButtonWidth(const char* label) {
  return ImGui::CalcTextSize(label, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2.0f;
}

std::string ConflictText(const trg::SettingsStore& settings, const KeyboardAction& action,
                         const std::vector<std::string>& tokens) {
  std::string text;
  for (const std::string& token : tokens) {
    for (const char* other : BindingConflicts(settings, action.key, token)) {
      if (!text.empty()) {
        text += "; ";
      }
      text += InputText(token) + " " + Tr("also does") + " " + Tr(other);
    }
  }
  return text;
}

}  // namespace

BindingEditor::~BindingEditor() { Watch(false); }

void BindingEditor::Watch(bool watch) {
  if (watch == watching_) {
    return;
  }
  watching_ = watch;
  if (watch) {
    SDL_AddEventWatch(WatchCapture, this);
  } else {
    SDL_RemoveEventWatch(WatchCapture, this);
  }
}

void BindingEditor::Begin(const KeyboardAction& action, std::size_t index) {
  {
    std::lock_guard lock(mutex_);
    capture_.Start();
  }
  action_ = &action;
  index_ = index;
  Watch(true);
}

void BindingEditor::OnEvent(const SDL_Event& event) {
  if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
    const KeyModifiers held = SdlModifiers();
    std::lock_guard lock(mutex_);
    capture_.MouseDown(MouseButtonIndex(event.button.button), held);
  } else if (event.type == SDL_EVENT_MOUSE_WHEEL) {
    const KeyModifiers held = SdlModifiers();
    const float turn = event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -event.wheel.y : event.wheel.y;
    std::lock_guard lock(mutex_);
    capture_.Wheel(turn, held);
  }
}

void BindingEditor::Row(trg::Ui& ui, const KeyboardAction& action, const char* hint) {
  ui.Row(action.label, hint);
  trg::SettingsStore& settings = ui.settings();
  std::string binding = SavedKeyboardBinding(settings, action);
  const std::vector<std::string> tokens = BindingTokens(binding);

  ImGui::PushID(action.key);
  const float column = ImGui::GetContentRegionAvail().x;
  const float right = ImGui::GetCursorScreenPos().x + column;
  const float inner = ImGui::GetStyle().ItemInnerSpacing.x;
  const char* remove = "\xC3\x97";
  const float remove_width = ButtonWidth(remove);
  bool first = true;
  const auto place = [&](float width) {
    if (!first) {
      Flow(width, right);
    }
    first = false;
  };
  if (tokens.empty()) {
    place(ImGui::CalcTextSize(Tr("Unbound")).x);
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%s", Tr("Unbound"));
  }
  for (std::size_t i = 0; i < tokens.size(); ++i) {
    ImGui::PushID(static_cast<int>(i));
    const std::string shown = InputText(tokens[i]);
    // A binding wider than the whole column cannot wrap; its button is capped and clips the label instead.
    const float natural = ButtonWidth(shown.c_str());
    const float width = std::min(natural, std::max(column - inner - remove_width, remove_width));
    place(width + inner + remove_width);
    if (ImGui::Button(shown.c_str(), ImVec2(width, 0.0f))) {
      Begin(action, i);
    }
    if (width < natural) {
      ImGui::SetItemTooltip("%s\n%s", shown.c_str(), Tr("Replace"));
    } else {
      ImGui::SetItemTooltip("%s", Tr("Replace"));
    }
    ImGui::SameLine(0.0f, inner);
    if (ImGui::Button(remove) && RemoveBinding(binding, i)) {
      settings.Set(action.key, binding);
    }
    ImGui::SetItemTooltip("%s", Tr("Remove"));
    ImGui::PopID();
  }
  const auto command = [&](const char* label) {
    place(ButtonWidth(label));
    return ImGui::Button(label);
  };
  if (command(Tr("+ Add"))) {
    Begin(action, kAppend);
  }
  if (!tokens.empty() && command(Tr("Clear"))) {
    settings.Set(action.key, kUnboundBinding);
  }
  if (binding != action.default_binding && command(Tr("Default"))) {
    settings.Set(action.key, action.default_binding);
  }
  const std::string conflicts = ConflictText(settings, action, tokens);
  if (!conflicts.empty()) {
    ImGui::PushStyleColor(ImGuiCol_Text, ui.theme().warn_dot);
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(conflicts.c_str());
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
  }
  ImGui::PopID();
}

void BindingEditor::PollKeys(trg::Ui& ui) {
  if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) {
    std::lock_guard lock(mutex_);
    capture_.Cancel();
    return;
  }
  const ImGuiIO& io = ImGui::GetIO();
  for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_GamepadStart; ++k) {
    const ImGuiKey key = static_cast<ImGuiKey>(k);
    if (!KeyboardKeyName(key) || !ImGui::IsKeyPressed(key, false)) {
      continue;
    }
    std::lock_guard lock(mutex_);
    if (!capture_.listening()) {
      return;
    }
    if (KeyboardBindingIsReserved(key)) {
      ui.SetStatus("That key cannot be used.");
    } else {
      capture_.Key(KeyboardBindingFor(key, io.KeyShift, io.KeyCtrl, io.KeyAlt));
    }
    return;
  }
}

void BindingEditor::Apply(trg::Ui& ui, const std::string& input) {
  std::string binding = SavedKeyboardBinding(ui.settings(), *action_);
  const bool changed =
      index_ == kAppend ? AddBinding(binding, input) : ReplaceBinding(binding, index_, input);
  if (!changed) {
    ui.SetStatus("This action already uses that input.");
    return;
  }
  ui.settings().Set(action_->key, binding);
  if (const char* other = FindConflictingKeyboardAction(ui.settings(), action_->key, input)) {
    ui.SetStatus(InputText(input) + " " + Tr("also does") + " " + Tr(other) + ".");
  }
}

void BindingEditor::DrawCapture(trg::Ui& ui) {
  if (!action_) {
    return;
  }
  if (!ImGui::IsPopupOpen(kCapturePopup)) {
    ImGui::OpenPopup(kCapturePopup);
  }
  const float scale = ui.scale();
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24.0f * scale, 20.0f * scale));
  const bool open = ImGui::BeginPopupModal(kCapturePopup, nullptr,
                                           ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar |
                                               ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav);
  ImGui::PopStyleVar();
  if (!open) {
    return;
  }
  // Text only: a button here would be pressed by the very click being captured.
  ImGui::PushFont(ui.fonts().semibold, 0.0f);
  ImGui::TextUnformatted(Tr(action_->label));
  ImGui::PopFont();
  ImGui::TextUnformatted(Tr("Press a key or mouse button, or turn the wheel."));
  ImGui::TextDisabled("%s", Tr("Esc or controller B cancels."));
  ImGui::Dummy(ImVec2(360.0f * scale, 4.0f * scale));

  PollKeys(ui);
  BindingCapture::Result result;
  {
    const bool down = AnythingDown();
    std::lock_guard lock(mutex_);
    result = capture_.Frame(down);
  }
  if (result.finished) {
    if (result.input) {
      Apply(ui, *result.input);
    }
    action_ = nullptr;
    Watch(false);
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

}  // namespace crackdown

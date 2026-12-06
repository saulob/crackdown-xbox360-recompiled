// The Controls page's binding rows at 100%, 150% and 225% display scaling, in the smallest launcher window each scale
// gets on a 1920x1080 display: long bindings with modifiers, conflict notes and the capture prompt stay inside their
// column and the window, in both launcher languages.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <span>
#include <string>

#include <imgui.h>
#include <imgui_internal.h>

#include "binding_editor.h"
#include "check.h"
#include "keybinds.h"
#include "launcher_l10n.h"
#include "trg/launcher.h"

namespace {

class MemorySettings : public trg::SettingsStore {
 public:
  std::string Get(std::string_view key, std::string_view def) const override {
    const auto it = values_.find(std::string(key));
    return it == values_.end() || it->second.empty() ? std::string(def) : it->second;
  }
  void Set(std::string_view key, std::string value) override { values_[std::string(key)] = std::move(value); }
  bool Save() override { return true; }

 private:
  std::map<std::string, std::string> values_;
};

// Every action bound to four long inputs, so each row wraps and every row conflicts with every other.
constexpr char kLongBinding[] = "Ctrl+Shift+Alt+WheelDown,Ctrl+Shift+Alt+Mouse5,Ctrl+Shift+Alt+Backspace,"
                                "Ctrl+Shift+Alt+PageDown";

struct Layout {
  float scale;
  ImVec2 display;
};

int g_overflows = 0;
int g_rows = 0;

void CheckRowInsideColumn() {
  ImGuiWindow* window = ImGui::GetCurrentWindow();
  ImGuiTable* table = ImGui::GetCurrentTable();
  ++g_rows;
  if (!table) {
    ++g_overflows;
    return;
  }
  const ImGuiTableColumn& column = table->Columns[table->CurrentColumn];
  if (window->DC.CursorMaxPos.x > column.ClipRect.Max.x + 1.0f) {
    ++g_overflows;
    std::printf("  overflow: row %d reaches %.1f, column ends at %.1f\n", g_rows, window->DC.CursorMaxPos.x,
                column.ClipRect.Max.x);
  }
}

void RunLayout(const Layout& layout, const char* language) {
  crackdown::SetLauncherLanguage(language);
  ImGuiContext* context = ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.DisplaySize = layout.display;
  io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
  ImGui::GetStyle().FontScaleDpi = layout.scale;
  context->ErrorCallback = [](ImGuiContext*, void*, const char* message) {
    std::printf("ImGui: %s\n", message);
    ++check::Failures();
  };

  MemorySettings settings;
  settings.SetBool("mnk_mode", true);
  settings.SetBool(crackdown::kPcDrivingSetting, true);
  for (const auto actions : {std::span<const crackdown::KeyboardAction>(crackdown::kKeyboardActions),
                             std::span<const crackdown::KeyboardAction>(crackdown::kGameplayActions),
                             std::span<const crackdown::KeyboardAction>(crackdown::kDrivingActions)}) {
    for (const crackdown::KeyboardAction& action : actions) {
      settings.Set(action.key, kLongBinding);
    }
  }
  crackdown::BindingEditor editor;
  float measured_scale = 0.0f;
  ImVec2 window_max{};
  float prompt_width = 0.0f;

  trg::LauncherConfig config;
  config.branding.title = "Crackdown";
  config.settings = &settings;
  config.pages.push_back({"Controls", "", [&](trg::Ui& ui) {
    measured_scale = ui.scale();
    window_max = ImGui::GetCurrentWindow()->InnerRect.Max;
    if (ui.Section("Keyboard controls", true)) {
      for (const auto actions : {std::span<const crackdown::KeyboardAction>(crackdown::kKeyboardActions),
                                 std::span<const crackdown::KeyboardAction>(crackdown::kGameplayActions)}) {
        for (const crackdown::KeyboardAction& action : actions) {
          editor.Row(ui, action, action.hint);
          CheckRowInsideColumn();
        }
      }
      ui.EndRows();
    }
    if (ui.Section("Vehicle controls", true)) {
      for (const crackdown::KeyboardAction& action : crackdown::kDrivingActions) {
        editor.Row(ui, action, action.hint);
        CheckRowInsideColumn();
      }
      ui.EndRows();
    }
    ui.EndRows();
    editor.DrawCapture(ui);
    // The capture prompt auto-sizes to its widest line and a 360-point spacer, inside 24-point padding.
    const float scale = ui.scale();
    float widest = 360.0f * scale;
    for (const char* line : {"Press a key or mouse button, or turn the wheel.", "Esc or controller B cancels."}) {
      widest = std::max(widest, ImGui::CalcTextSize(crackdown::Tr(line)).x);
    }
    for (const auto actions : {std::span<const crackdown::KeyboardAction>(crackdown::kKeyboardActions),
                               std::span<const crackdown::KeyboardAction>(crackdown::kDrivingActions)}) {
      for (const crackdown::KeyboardAction& action : actions) {
        widest = std::max(widest, ImGui::CalcTextSize(crackdown::Tr(action.label)).x * 1.1f);
      }
    }
    prompt_width = std::max(prompt_width, widest + 48.0f * scale);
  }, {}, {}, {}});

  {
    trg::Launcher launcher(std::move(config));
    for (int frame = 0; frame < 4; ++frame) {
      g_rows = 0;
      ImGui::NewFrame();
      CHECK(launcher.Frame() == trg::Result::kNone);
      ImGui::Render();
    }
  }
  std::printf("  %s at %.0f%% in %.0fx%.0f: scale %.2f, %d rows, %d overflow(s)\n", language, layout.scale * 100.0f,
              layout.display.x, layout.display.y, measured_scale, g_rows, g_overflows);
  // ImGui rounds the realized font size to whole pixels, so the scale is exact to half a pixel of the 18 point base.
  CHECK(std::abs(measured_scale - layout.scale) <= 0.5f / trg::Fonts().size + 0.001f);
  CHECK(g_rows > 20);
  CHECK(window_max.x <= layout.display.x + 1.0f);
  CHECK(prompt_width > 0.0f && prompt_width <= layout.display.x);
  ImGui::DestroyContext(context);
}

}  // namespace

int main() {
  // The launcher's 1280x720 logical size, capped at 90% of a 1920x1080 display's work area at 150% and 225%.
  const Layout layouts[] = {{1.0f, {1280, 720}}, {1.5f, {1728, 972}}, {2.25f, {1728, 972}}};
  for (const char* language : {"en", "pt-BR"}) {
    for (const Layout& layout : layouts) {
      g_overflows = 0;
      RunLayout(layout, language);
      CHECK(g_overflows == 0);
    }
  }
  return check::Finish("binding_editor_layout_tests");
}

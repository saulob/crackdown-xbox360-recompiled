#include "frame_counter.h"

#include <cfloat>
#include <string>

#include <imgui.h>

#include <rex/input_keys.h>
#include <rex/ui/ui_system.h>

#include "setting_access.h"
#include "settings.h"

namespace crackdown {
namespace {

constexpr ImU32 kPanelColor = IM_COL32(8, 14, 24, 190);
constexpr ImU32 kBorderColor = IM_COL32(64, 166, 242, 255);
constexpr ImU32 kTextColor = IM_COL32(255, 255, 255, 255);

class FrameCounterOverlay final : public rex::ui::DialogBase, public rex::ui::IUIEventListener {
 public:
  // Drawn on the foreground list, so it stays above other overlays in the same corner.
  bool Draw(ImGuiIO& io) override {
    const GuestFrameStats stats = GetGuestFrameStats();
    if (!FrameCounterVisible(Settings().show_frame_counter.Get(), stats)) {
      return true;
    }
    const std::string text = FrameCounterText(stats);
    ImFont* font = ImGui::GetFont();
    const float size = ImGui::GetFontSize();
    const ImVec2 text_size = font->CalcTextSizeA(size, FLT_MAX, 0, text.c_str());
    const ImVec2 pad(size * 0.6f, size * 0.3f);
    const ImVec2 p1(io.DisplaySize.x - size, size + text_size.y + pad.y * 2);
    const ImVec2 p0(p1.x - text_size.x - pad.x * 2, size);
    ImDrawList* draw = ImGui::GetForegroundDrawList();
    draw->AddRectFilled(p0, p1, kPanelColor, size * 0.5f);
    draw->AddRect(p0, p1, kBorderColor, size * 0.5f, 0, 1.0f);
    draw->AddText(font, size, ImVec2(p0.x + pad.x, p0.y + pad.y), kTextColor, text.c_str());
    return true;
  }

  void OnUIEvent(const rex::ui::UIEvent&) override {}

  // F2 never reaches the title.
  void OnInputEvent(rex::InputEvent& event) override {
    if (event.type != rex::InputEvent::Type::kKeyDown || event.key != rex::VirtualKey::kF2 ||
        event.modifiers != rex::KeyModifiers::kNone) {
      return;
    }
    event.handled = true;
    if (!event.repeat) {
      SetSettingText("crackdown_show_frame_counter", Settings().show_frame_counter.Get() ? "false" : "true");
    }
  }
};

FrameCounterOverlay g_overlay;
rex::ScopeGuard g_dialog_guard;
rex::ScopeGuard g_listener_guard;

}  // namespace

void CreateFrameCounter(rex::ui::IUISystem& ui) {
  g_dialog_guard = ui.AddDialog(g_overlay);
  g_listener_guard = ui.AddEventListener(g_overlay);
}

void DestroyFrameCounter() {
  g_listener_guard = {};
  g_dialog_guard = {};
}

}  // namespace crackdown

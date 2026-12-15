#include "ping_overlay.h"

#include <cfloat>

#include <imgui.h>

#include <rex/input_keys.h>
#include <rex/ui/ui_system.h>

#include "frame_counter.h"
#include "online_runtime.h"
#include "online_setting.h"
#include "setting_access.h"
#include "settings.h"
#include "system_link.h"

namespace crackdown {
namespace {

constexpr ImU32 kPanelColor = IM_COL32(8, 14, 24, 190);
constexpr ImU32 kBorderColor = IM_COL32(64, 166, 242, 255);
constexpr ImU32 kTextColor = IM_COL32(255, 255, 255, 255);
constexpr float kGapEm = 0.25f;

class PingOverlay final : public rex::ui::DialogBase, public rex::ui::IUIEventListener {
 public:
  // The frame counter's font size and corner, one panel lower while the counter shows; the font is the vector one, so
  // the text stays sharp at any display size.
  bool Draw(ImGuiIO& io) override {
    if (!PingVisible(Multiplayer(), Settings().online_ping_display.Get())) return true;
    const std::string text = PingText(Rtt());
    ImFont* font = ImGui::GetFont();
    const float size = FrameCounterFontSize(io.DisplaySize.y);
    const bool below = FrameCounterVisible(Settings().show_frame_counter.Get(), GetGuestFrameStats());
    const ImVec2 text_size = font->CalcTextSizeA(size, FLT_MAX, 0, text.c_str());
    const float inset = size * kFrameCounterInset;
    const ImVec2 pad(size * kFrameCounterPadX, size * kFrameCounterPadY);
    const float top = below ? FrameCounterBottom(size) + size * kGapEm : inset;
    const ImVec2 p1(io.DisplaySize.x - inset, top + text_size.y + pad.y * 2);
    const ImVec2 p0(p1.x - text_size.x - pad.x * 2, top);
    ImDrawList* draw = ImGui::GetForegroundDrawList();
    draw->AddRectFilled(p0, p1, kPanelColor, size * 0.5f);
    draw->AddRect(p0, p1, kBorderColor, size * 0.5f, 0, 1.0f);
    draw->AddText(font, size, ImVec2(p0.x + pad.x, p0.y + pad.y), kTextColor, text.c_str());
    return true;
  }

  void OnUIEvent(const rex::ui::UIEvent&) override {}

  // F3 never reaches the title, and does nothing with Online play off outside System Link.
  void OnInputEvent(rex::InputEvent& event) override {
    if (event.type != rex::InputEvent::Type::kKeyDown || event.key != rex::VirtualKey::kF3 ||
        event.modifiers != rex::KeyModifiers::kNone) {
      return;
    }
    event.handled = true;
    if (!event.repeat && Multiplayer()) {
      SetSettingText(kOnlinePingSetting, Settings().online_ping_display.Get() ? "false" : "true");
    }
  }

 private:
  static bool Multiplayer() { return Settings().online_enabled.Get() || SystemLinkOpen(); }

  static std::optional<int> Rtt() {
    if (SystemLinkOpen()) return SystemLinkPing() >= 0 ? std::optional<int>(SystemLinkPing()) : std::nullopt;
    return OnlineRunning() ? Online().WorstRtt() : std::nullopt;
  }
};

PingOverlay g_overlay;
rex::ScopeGuard g_dialog_guard;
rex::ScopeGuard g_listener_guard;

}  // namespace

void CreatePingOverlay(rex::ui::IUISystem& ui) {
  g_dialog_guard = ui.AddDialog(g_overlay);
  g_listener_guard = ui.AddEventListener(g_overlay);
}

void DestroyPingOverlay() {
  g_listener_guard = {};
  g_dialog_guard = {};
}

}  // namespace crackdown

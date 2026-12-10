#include "notice_overlay.h"

#include <cfloat>
#include <mutex>

#include <imgui.h>

#include <rex/ui/ui_system.h>

#include "frame_counter.h"

namespace crackdown {
namespace {

constexpr ImU32 kPanelColor = IM_COL32(8, 14, 24, 190);
constexpr ImU32 kBorderColor = IM_COL32(64, 166, 242, 255);
constexpr ImU32 kTextColor = IM_COL32(255, 255, 255, 255);

class NoticeOverlay final : public rex::ui::DialogBase {
 public:
  void Show(const std::string& text) {
    std::lock_guard<std::mutex> lock(mutex_);
    text_ = text;
    until_ = std::chrono::steady_clock::now() + kNoticeDuration;
  }

  bool Draw(ImGuiIO& io) override {
    std::string text;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (!NoticeVisible(std::chrono::steady_clock::now(), until_)) {
        return true;
      }
      text = text_;
    }
    ImFont* font = ImGui::GetFont();
    const float size = FrameCounterFontSize(io.DisplaySize.y);
    const ImVec2 text_size = font->CalcTextSizeA(size, FLT_MAX, 0, text.c_str());
    const ImVec2 pad(size * kFrameCounterPadX, size * kFrameCounterPadY);
    const float top = size * kFrameCounterInset;
    const float left = (io.DisplaySize.x - text_size.x) * 0.5f - pad.x;
    const ImVec2 p0(left, top);
    const ImVec2 p1(left + text_size.x + pad.x * 2, top + text_size.y + pad.y * 2);
    ImDrawList* draw = ImGui::GetForegroundDrawList();
    draw->AddRectFilled(p0, p1, kPanelColor, size * 0.5f);
    draw->AddRect(p0, p1, kBorderColor, size * 0.5f, 0, 1.0f);
    draw->AddText(font, size, ImVec2(p0.x + pad.x, p0.y + pad.y), kTextColor, text.c_str());
    return true;
  }

 private:
  std::mutex mutex_;
  std::string text_;
  std::chrono::steady_clock::time_point until_{};
};

NoticeOverlay g_overlay;
rex::ScopeGuard g_dialog_guard;

}  // namespace

void CreateNoticeOverlay(rex::ui::IUISystem& ui) { g_dialog_guard = ui.AddDialog(g_overlay); }

void DestroyNoticeOverlay() { g_dialog_guard = {}; }

void ShowNotice(const std::string& text) { g_overlay.Show(text); }

}  // namespace crackdown

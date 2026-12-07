#include "achievements_overlay.h"

#include <algorithm>
#include <string>
#include <utility>

#include <imgui.h>

#include <rex/kernel/title_runtime.h>
#include <rex/logging/log_category.h>
#include <rex/ui/style.h>
#include <rex/xam/achievement_manager.h>

#include "achievements_overlay_rules.h"
#include "controller_glyphs.h"
#include "launcher_achievements.h"
#include "launcher_l10n.h"
#include "window_host.h"

namespace crackdown {
namespace {

// 1x measures; the layout scale multiplies each of them.
constexpr float kIconSize = 40.0f;
constexpr float kRowPadding = 4.0f;
constexpr float kProgressHeight = 6.0f;
constexpr float kCloseButtonSize = 22.0f;
constexpr float kScrollPixelsPerSecond = 480.0f;
constexpr float kHintScale = 1.2f;
constexpr float kHintPadding = 6.0f;
constexpr ImGuiWindowFlags kWindowFlags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize |
                                          ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings;

// The SDK's achievements style in ImGui types.
struct RowStyle {
  ImVec4 unlocked_title, unlocked_desc, locked_title, locked_desc, badge_gamerscore, row_unlocked_bg, header_text,
      progress_bar, unlocked_icon_tint, locked_icon_tint;
  ImVec2 window_padding, item_spacing;
  float row_rounding = 4.0f;

  explicit RowStyle(const rex::ui::AchievementsStyle& s)
      : unlocked_title(rex::ui::ToImVec4(s.unlocked_title)),
        unlocked_desc(rex::ui::ToImVec4(s.unlocked_desc)),
        locked_title(rex::ui::ToImVec4(s.locked_title)),
        locked_desc(rex::ui::ToImVec4(s.locked_desc)),
        badge_gamerscore(rex::ui::ToImVec4(s.badge_gamerscore)),
        row_unlocked_bg(rex::ui::ToImVec4(s.row_unlocked_bg)),
        header_text(rex::ui::ToImVec4(s.header_text)),
        progress_bar(rex::ui::ToImVec4(s.progress_bar)),
        unlocked_icon_tint(rex::ui::ToImVec4(s.unlocked_icon_tint)),
        locked_icon_tint(rex::ui::ToImVec4(s.locked_icon_tint)),
        window_padding(s.window_padding.x, s.window_padding.y),
        item_spacing(s.item_spacing.x, s.item_spacing.y) {}
};

void DrawHeader(const RowStyle& style, float scale, int unlocked_count, int total_count, int earned_gs,
                int total_gs) {
  ImGui::PushStyleColor(ImGuiCol_Text, style.header_text);
  ImGui::TextUnformatted(
      TrFormat("%s / %s unlocked", {std::to_string(unlocked_count), std::to_string(total_count)}).c_str());
  ImGui::PopStyleColor();
  ImGui::SameLine();
  ImGui::TextColored(style.badge_gamerscore, "%dG / %dG", earned_gs, total_gs);

  const float fraction = total_count > 0 ? static_cast<float>(unlocked_count) / static_cast<float>(total_count) : 0.0f;
  ImGui::PushStyleColor(ImGuiCol_PlotHistogram, style.progress_bar);
  ImGui::ProgressBar(fraction, ImVec2(-1.0f, kProgressHeight * scale), "");
  ImGui::PopStyleColor();

  ImGui::TextDisabled("%s", Tr("Unlock progress is saved automatically"));
  ImGui::Separator();
  ImGui::Spacing();
}

// Splits the draw list so the row band (channel 0) renders behind the text (channel 1).
void DrawRow(const RowStyle& style, float scale, UiTexture* icon,
             const AchievementEntry& entry, ImDrawList* draw_list) {
  const rex::Achievement& a = entry.info;
  const bool unlocked = entry.unlocked;
  const std::string& description = AchievementDescription(entry);
  const float pad = kRowPadding * scale;

  ImGui::PushID(static_cast<int>(a.id));
  draw_list->ChannelsSplit(2);
  draw_list->ChannelsSetCurrent(1);

  const float row_start_y = ImGui::GetCursorScreenPos().y;
  ImGui::Dummy(ImVec2(0.0f, pad * 0.5f));

  if (icon) {
    const ImVec4 tint = unlocked ? style.unlocked_icon_tint : style.locked_icon_tint;
    ImGui::ImageWithBg(icon->Ref(), ImVec2(kIconSize * scale, kIconSize * scale), ImVec2(0, 0),
                       ImVec2(1, 1), ImVec4(0, 0, 0, 0), tint);
  } else {
    ImGui::Dummy(ImVec2(kIconSize * scale, kIconSize * scale));
  }
  ImGui::SameLine();

  ImGui::BeginGroup();
  const char* marker = unlocked ? "[*]" : "[ ]";
  const ImVec4& title_color = unlocked ? style.unlocked_title : style.locked_title;
  ImGui::TextColored(title_color, "%s", marker);
  ImGui::SameLine();
  ImGui::TextColored(style.badge_gamerscore, "%dG", static_cast<int>(a.gamerscore));
  ImGui::SameLine();
  // A long title wraps inside the row instead of running out of the window.
  ImGui::PushStyleColor(ImGuiCol_Text, title_color);
  ImGui::PushTextWrapPos(0.0f);
  ImGui::TextUnformatted(a.label.c_str());
  ImGui::PopTextWrapPos();
  ImGui::PopStyleColor();
  ImGui::PushStyleColor(ImGuiCol_Text, unlocked ? style.unlocked_desc : style.locked_desc);
  ImGui::TextWrapped("%s", description.c_str());
  ImGui::PopStyleColor();
  ImGui::EndGroup();

  ImGui::Dummy(ImVec2(0.0f, pad * 0.5f));
  const float row_end_y = ImGui::GetCursorScreenPos().y;

  if (unlocked) {
    draw_list->ChannelsSetCurrent(0);
    const float x0 = ImGui::GetWindowPos().x + 2.0f * scale;
    const float x1 = x0 + ImGui::GetWindowSize().x - 4.0f * scale;
    draw_list->AddRectFilled(ImVec2(x0, row_start_y), ImVec2(x1, row_end_y),
                             ImGui::GetColorU32(style.row_unlocked_bg), style.row_rounding);
  }
  draw_list->ChannelsMerge();

  ImGui::Separator();
  ImGui::PopID();
}

// A square X centered on the first header row.
bool DrawCloseButton(const RowStyle& style, float scale, float row_y) {
  const float size = kCloseButtonSize * scale;
  const float button_y = row_y + (ImGui::GetTextLineHeight() - size) * 0.5f - 2.0f * scale;
  const ImVec2 restore = ImGui::GetCursorPos();
  ImGui::SetCursorPos(ImVec2(ImGui::GetWindowWidth() - style.window_padding.x * scale - size, button_y));
  ImGui::PushStyleColor(ImGuiCol_Text, style.progress_bar);
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(style.progress_bar.x, style.progress_bar.y, style.progress_bar.z, 0.30f));
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(style.progress_bar.x, style.progress_bar.y, style.progress_bar.z, 0.50f));
  ImGui::PushStyleColor(ImGuiCol_Border, style.progress_bar);
  ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, std::max(1.0f, scale * 0.5f));
  const bool clicked = ImGui::Button("X##close_achievements", ImVec2(size, size));
  ImGui::PopStyleVar();
  ImGui::PopStyleColor(5);
  ImGui::SetCursorPos(restore);
  return clicked;
}

}  // namespace

AchievementsOverlay::AchievementsOverlay(rex::ui::IUISystem& ui, rex::kernel::TitleRuntime& runtime, Controls controls)
    : ui_(ui), runtime_(runtime), controls_(std::move(controls)) {
  const auto xdbf = runtime_.GetTitleXDBF();
  if (xdbf && xdbf->IsValid()) {
    for (const rex::Achievement& a : runtime_.GetAchievementManager().ListAchievements()) {
      icons_.AddFromXdbf(*xdbf, a.image_id);
    }
  }
}

AchievementsOverlay::~AchievementsOverlay() = default;

bool AchievementsOverlay::Draw(ImGuiIO& io) {
  GateUnfocusedMouse(io);
  if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) controls_.request_close();

  const RowStyle style(ui_.GetStyle().achievements);
  const ImVec2 viewport = io.DisplaySize;
  const AchievementsLayout layout = MakeAchievementsLayout(viewport.x, viewport.y);
  const float scale = layout.scale;
  const float font_size = ImGui::GetStyle().FontSizeBase * scale;
  const std::string title = Tr("Achievements");
  if (layout.scale != logged_scale_ || viewport.x != logged_viewport_.x || viewport.y != logged_viewport_.y) {
    logged_scale_ = layout.scale;
    logged_viewport_ = viewport;
    REXLOG_INFO("ACHIEVEMENTS_OVERLAY title='{}' viewport={}x{} scale={:.2f} font={:.1f} window={:.0f}x{:.0f} icon={:.0f}",
                title, viewport.x, viewport.y, scale, font_size, layout.width, layout.height, kIconSize * scale);
  }
  ImGui::SetNextWindowPos(ImVec2(viewport.x * 0.5f, viewport.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(layout.width, layout.height), ImGuiCond_Always);
  ImGui::SetNextWindowBgAlpha(0.92f);

  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,
                      ImVec2(style.window_padding.x * scale, style.window_padding.y * scale));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(style.item_spacing.x * scale, style.item_spacing.y * scale));
  // The font is set before Begin so the title bar is as tall as the text it holds. The window id is the part after ##,
  // so the translated title does not change it.
  ImGui::PushFont(nullptr, font_size);
  if (ImGui::Begin((title + "##overlay").c_str(), nullptr, kWindowFlags)) {
    rex::xam::IAchievementManager& manager = runtime_.GetAchievementManager();
    const auto achievements = manager.ListAchievements();
    std::vector<AchievementEntry> entries;
    entries.reserve(achievements.size());
    for (const auto& a : achievements) {
      entries.push_back({a, manager.IsUnlocked(a.id)});
    }
    const AchievementTotals totals = TotalAchievements(entries);
    const float header_row_y = ImGui::GetCursorPosY();
    DrawHeader(style, scale, totals.unlocked, totals.total, totals.gamerscore_earned, totals.gamerscore_total);
    if (DrawCloseButton(style, scale, header_row_y)) controls_.request_close();

    const float hint_size = font_size * kHintScale;
    ImGui::BeginChild("##achlist",
                      ImVec2(0.0f, -(hint_size + 2.0f * style.item_spacing.y * scale + kHintPadding * scale * 0.5f)), false);
    if (const float axis = controls_.scroll_axis(); axis != 0.0f) {
      const float target = ImGui::GetScrollY() + axis * kScrollPixelsPerSecond * scale * io.DeltaTime;
      ImGui::SetScrollY(std::clamp(target, 0.0f, ImGui::GetScrollMaxY()));
    }
    ImDrawList* draw_list = ImGui::GetWindowDrawList();
    for (const auto& entry : entries) {
      DrawRow(style, scale, icons_.GetIcon(entry.info), entry, draw_list);
    }
    ImGui::EndChild();

    ImGui::Dummy(ImVec2(0.0f, kHintPadding * scale * 0.5f));
    ImGui::PushFont(nullptr, hint_size);
    ImGui::TextColored(style.header_text, "%s  %s",
                       PromptButtonLabel(PromptButton::kB, CurrentButtonPromptStyle()), Tr("Back"));
    ImGui::PopFont();
  }
  ImGui::End();
  ImGui::PopFont();
  ImGui::PopStyleVar(2);
  return true;
}

}  // namespace crackdown

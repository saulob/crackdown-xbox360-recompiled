#include "achievements_overlay.h"

#include <algorithm>
#include <string>
#include <utility>

#include <imgui.h>

#include <rex/runtime.h>
#include <rex/ui/immediate_drawer.h>
#include <rex/ui/style.h>

#include "achievements_overlay_rules.h"
#include "controller_glyphs.h"
#include "launcher_achievements.h"

namespace crackdown {
namespace {

constexpr float kMinWidth = 420.0f;
constexpr float kMaxWidth = 560.0f;
constexpr float kMinHeight = 320.0f;
constexpr float kMaxHeight = 460.0f;
constexpr float kScrollPixelsPerSecond = 480.0f;
constexpr float kHintScale = 1.2f;
constexpr float kHintPadding = 6.0f;
constexpr ImGuiWindowFlags kWindowFlags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize |
                                          ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings;

void DrawHeader(const rex::ui::AchievementsStyle& style, int unlocked_count, int total_count, int earned_gs,
                int total_gs) {
  ImGui::PushStyleColor(ImGuiCol_Text, style.header_text);
  ImGui::Text("%d / %d unlocked", unlocked_count, total_count);
  ImGui::PopStyleColor();
  ImGui::SameLine();
  ImGui::TextColored(style.badge_gamerscore, "%dG / %dG", earned_gs, total_gs);

  const float fraction = total_count > 0 ? static_cast<float>(unlocked_count) / static_cast<float>(total_count) : 0.0f;
  ImGui::PushStyleColor(ImGuiCol_PlotHistogram, style.progress_bar);
  ImGui::ProgressBar(fraction, ImVec2(-1.0f, 6.0f), "");
  ImGui::PopStyleColor();

  ImGui::TextDisabled("Unlock progress is saved automatically");
  ImGui::Separator();
  ImGui::Spacing();
}

// Splits the draw list so the row band (channel 0) renders behind the text (channel 1).
void DrawRow(const rex::ui::AchievementsStyle& style, rex::ui::ImmediateTexture* icon,
             const AchievementEntry& entry, ImDrawList* draw_list) {
  const rex::system::AchievementInfo& a = entry.info;
  const bool unlocked = entry.unlocked;
  const std::string& description = AchievementDescription(entry);
  const float pad = 4.0f;

  ImGui::PushID(static_cast<int>(a.id));
  draw_list->ChannelsSplit(2);
  draw_list->ChannelsSetCurrent(1);

  const float row_start_y = ImGui::GetCursorScreenPos().y;
  ImGui::Dummy(ImVec2(0.0f, pad * 0.5f));

  if (icon) {
    const ImVec4 tint = unlocked ? style.unlocked_icon_tint : style.locked_icon_tint;
    ImGui::ImageWithBg(reinterpret_cast<ImTextureID>(icon), ImVec2(style.icon_size, style.icon_size), ImVec2(0, 0),
                       ImVec2(1, 1), ImVec4(0, 0, 0, 0), tint);
  } else {
    ImGui::Dummy(ImVec2(style.icon_size, style.icon_size));
  }
  ImGui::SameLine();

  ImGui::BeginGroup();
  const char* marker = unlocked ? "[*]" : "[ ]";
  const ImVec4& title_color = unlocked ? style.unlocked_title : style.locked_title;
  ImGui::TextColored(title_color, "%s", marker);
  ImGui::SameLine();
  ImGui::TextColored(style.badge_gamerscore, "%dG", static_cast<int>(a.gamerscore));
  ImGui::SameLine();
  ImGui::TextColored(title_color, "%s", a.label.c_str());
  ImGui::PushStyleColor(ImGuiCol_Text, unlocked ? style.unlocked_desc : style.locked_desc);
  ImGui::TextWrapped("%s", description.c_str());
  ImGui::PopStyleColor();
  ImGui::EndGroup();

  ImGui::Dummy(ImVec2(0.0f, pad * 0.5f));
  const float row_end_y = ImGui::GetCursorScreenPos().y;

  if (unlocked) {
    draw_list->ChannelsSetCurrent(0);
    const float x0 = ImGui::GetWindowPos().x + 2.0f;
    const float x1 = x0 + ImGui::GetWindowSize().x - 4.0f;
    draw_list->AddRectFilled(ImVec2(x0, row_start_y), ImVec2(x1, row_end_y),
                             ImGui::GetColorU32(style.row_unlocked_bg), style.row_rounding);
  }
  draw_list->ChannelsMerge();

  ImGui::Separator();
  ImGui::PopID();
}

// A square X centered on the first header row.
bool DrawCloseButton(const rex::ui::AchievementsStyle& style, float row_y) {
  constexpr float size = 22.0f;
  const float button_y = row_y + (ImGui::GetTextLineHeight() - size) * 0.5f - 2.0f;
  const ImVec2 restore = ImGui::GetCursorPos();
  ImGui::SetCursorPos(ImVec2(ImGui::GetWindowWidth() - style.window_padding.x - size, button_y));
  ImGui::PushStyleColor(ImGuiCol_Text, style.progress_bar);
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(style.progress_bar.x, style.progress_bar.y, style.progress_bar.z, 0.30f));
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(style.progress_bar.x, style.progress_bar.y, style.progress_bar.z, 0.50f));
  ImGui::PushStyleColor(ImGuiCol_Border, style.progress_bar);
  ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
  const bool clicked = ImGui::Button("X##close_achievements", ImVec2(size, size));
  ImGui::PopStyleVar();
  ImGui::PopStyleColor(5);
  ImGui::SetCursorPos(restore);
  return clicked;
}

}  // namespace

AchievementsOverlay::AchievementsOverlay(rex::ui::ImGuiDrawer* imgui_drawer,
                                         rex::ui::ImmediateDrawer* immediate_drawer, rex::Runtime* runtime,
                                         rex::system::AchievementManager* achievements, Controls controls)
    : ImGuiDialog(imgui_drawer),
      achievements_(achievements),
      icon_cache_(immediate_drawer, runtime),
      controls_(std::move(controls)) {}

void AchievementsOverlay::OnDraw(ImGuiIO& io) {
  if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) controls_.request_close();

  const auto& style = imgui_drawer()->style().achievements;
  const ImVec2 viewport = io.DisplaySize;
  ImGui::SetNextWindowPos(ImVec2(viewport.x * 0.5f, viewport.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(FitWindowExtent(viewport.x, kMinWidth, kMaxWidth),
                                  FitWindowExtent(viewport.y, kMinHeight, kMaxHeight)),
                           ImGuiCond_Always);
  ImGui::SetNextWindowBgAlpha(0.92f);

  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, style.window_padding);
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, style.item_spacing);
  if (ImGui::Begin("Achievements##overlay", nullptr, kWindowFlags)) {
    const auto achievements = achievements_->ListAchievements();
    std::vector<AchievementEntry> entries;
    entries.reserve(achievements.size());
    for (const auto& a : achievements) {
      entries.push_back({a, achievements_->IsUnlocked(a.id)});
    }
    const AchievementTotals totals = TotalAchievements(entries);
    const float header_row_y = ImGui::GetCursorPosY();
    DrawHeader(style, totals.unlocked, totals.total, totals.gamerscore_earned, totals.gamerscore_total);
    if (DrawCloseButton(style, header_row_y)) controls_.request_close();

    const float hint_size = ImGui::GetFontSize() * kHintScale;
    ImGui::BeginChild("##achlist", ImVec2(0.0f, -(hint_size + 2.0f * style.item_spacing.y + kHintPadding * 0.5f)), false);
    if (const float axis = controls_.scroll_axis(); axis != 0.0f) {
      const float target = ImGui::GetScrollY() + axis * kScrollPixelsPerSecond * io.DeltaTime;
      ImGui::SetScrollY(std::clamp(target, 0.0f, ImGui::GetScrollMaxY()));
    }
    ImDrawList* draw_list = ImGui::GetWindowDrawList();
    for (const auto& entry : entries) {
      DrawRow(style, icon_cache_.GetIcon(entry.info), entry, draw_list);
    }
    ImGui::EndChild();

    ImGui::Dummy(ImVec2(0.0f, kHintPadding * 0.5f));
    ImGui::PushFont(nullptr, hint_size);
    ImGui::TextColored(style.header_text, "%s  Back",
                       PromptButtonLabel(PromptButton::kB, CurrentButtonPromptStyle()));
    ImGui::PopFont();
  }
  ImGui::End();
  ImGui::PopStyleVar(2);
}

}  // namespace crackdown

#include <cmath>
#include <cstdio>
#include <string>

#include <imgui.h>
#include <imgui_internal.h>
#include <rex/ui/style.h>
#include <trg/launcher.h>

#include "check.h"
#include "overlay_theme.h"

namespace {

bool GreenDominant(const ImVec4& c) { return c.w > 0.05f && c.y > c.x + 0.08f && c.y > c.z + 0.08f; }

bool GreenDominant(ImU32 packed) {
  const ImVec4 c = ImGui::ColorConvertU32ToFloat4(packed);
  return GreenDominant(c);
}

bool Same(const ImVec4& a, const ImVec4& b) {
  return std::fabs(a.x - b.x) < 1e-6f && std::fabs(a.y - b.y) < 1e-6f && std::fabs(a.z - b.z) < 1e-6f &&
         std::fabs(a.w - b.w) < 1e-6f;
}

ImGuiStyle Applied(const rex::ui::Style& style) {
  ImGuiStyle imgui_style;
  rex::ui::ApplyDefaultStyle(imgui_style, style.palette, style.metrics);
  return imgui_style;
}

int GreenSlots(const ImGuiStyle& style, bool print) {
  int count = 0;
  for (int slot = 0; slot < ImGuiCol_COUNT; ++slot) {
    if (!GreenDominant(style.Colors[slot])) continue;
    ++count;
    if (print) std::printf("green slot %s\n", ImGui::GetStyleColorName(slot));
  }
  return count;
}

bool SameAchievements(const rex::ui::AchievementsStyle& a, const rex::ui::AchievementsStyle& b) {
  return a.unlocked_title == b.unlocked_title && a.unlocked_desc == b.unlocked_desc && a.locked_title == b.locked_title &&
         a.locked_desc == b.locked_desc && a.badge_gamerscore == b.badge_gamerscore &&
         a.row_unlocked_bg == b.row_unlocked_bg && a.header_text == b.header_text && a.progress_bar == b.progress_bar &&
         a.unlocked_icon_tint == b.unlocked_icon_tint && a.locked_icon_tint == b.locked_icon_tint;
}

void TestPalette() {
  const rex::ui::Style sdk{};
  const rex::ui::Style ours = crackdown::CrackdownOverlayStyle(sdk);

  // The check sees the SDK's green, and none of it is left.
  CHECK(GreenSlots(Applied(sdk), false) > 0);
  CHECK(GreenSlots(Applied(ours), true) == 0);
  const rex::ui::AchievementsStyle& a = ours.achievements;
  for (const rex::ui::Color color : {a.unlocked_title, a.unlocked_desc, a.row_unlocked_bg, a.header_text, a.progress_bar}) {
    CHECK(!GreenDominant(rex::ui::ToImVec4(color)));
  }

  // Meaningful colours and every size stay as the SDK has them.
  CHECK(ours.palette.success == sdk.palette.success);
  CHECK(ours.palette.warning == sdk.palette.warning);
  CHECK(ours.palette.error == sdk.palette.error);
  CHECK(ours.palette.info == sdk.palette.info);
  CHECK(ours.palette.highlight == sdk.palette.highlight);
  CHECK(a.badge_gamerscore == sdk.achievements.badge_gamerscore);
  CHECK(a.unlocked_icon_tint == sdk.achievements.unlocked_icon_tint);
  CHECK(a.locked_icon_tint == sdk.achievements.locked_icon_tint);
  CHECK(a.locked_title == sdk.achievements.locked_title);
  CHECK(ours.toast.title == sdk.toast.title);
  CHECK(ours.toast.text == sdk.toast.text);
  CHECK(ours.metrics == sdk.metrics);

  const rex::ui::Style twice = crackdown::CrackdownOverlayStyle(ours);
  CHECK(twice.palette == ours.palette);
  CHECK(SameAchievements(twice.achievements, ours.achievements));

  // One source: the launcher's theme.
  const trg::Theme theme = crackdown::CrackdownTheme();
  CHECK(Same(theme.accent, crackdown::kAgencyAccent));
  CHECK(Same(theme.action, crackdown::kAgencyAction));
  CHECK(Same(theme.link, crackdown::kAgencyLink));
  const ImGuiStyle applied = Applied(ours);
  CHECK(Same(applied.Colors[ImGuiCol_ScrollbarGrab], theme.frame_hot));
  CHECK(Same(applied.Colors[ImGuiCol_Separator], theme.border_row));
  CHECK(Same(applied.Colors[ImGuiCol_PlotHistogram], theme.accent));
  CHECK(Same(applied.Colors[ImGuiCol_NavCursor], theme.link));
  CHECK(Same(applied.Colors[ImGuiCol_ButtonHovered], theme.action_hot));
  CHECK(Same(applied.Colors[ImGuiCol_TitleBgActive], crackdown::kAgencyDeepBlue));
}

// An overlay like the achievements list and the guide: title bar, separator, scrolling list, progress bar, buttons.
void DrawOverlay(const rex::ui::Style& style, float scale) {
  ImGuiContext& g = *ImGui::GetCurrentContext();
  const int colors = g.ColorStack.Size;
  const int vars = g.StyleVarStack.Size;
  ImGui::SetNextWindowSize(ImVec2(700 * scale, 400 * scale), ImGuiCond_Always);
  ImGui::PushFont(nullptr, 17.5f * scale);
  if (ImGui::Begin("Achievements##overlay", nullptr, ImGuiWindowFlags_NoSavedSettings)) {
    ImGui::Text("12 / 50 unlocked");
    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, rex::ui::ToImVec4(style.achievements.progress_bar));
    ImGui::ProgressBar(0.24f, ImVec2(-1.0f, 6 * scale), "");
    ImGui::PopStyleColor();
    ImGui::Separator();
    ImGui::BeginChild("##list", ImVec2(0, 200 * scale));
    for (int row = 0; row < 60; ++row) {
      ImGui::Selectable(("Row " + std::to_string(row)).c_str(), row == 3);
      ImGui::Separator();
    }
    ImGui::EndChild();
    ImGui::Button("X##close");
  }
  ImGui::End();
  ImGui::PopFont();
  CHECK(g.ColorStack.Size == colors);
  CHECK(g.StyleVarStack.Size == vars);
}

int GreenVertices(const ImDrawData* data) {
  int count = 0;
  for (const ImDrawList* list : data->CmdLists) {
    for (const ImDrawVert& vertex : list->VtxBuffer) count += GreenDominant(vertex.col) ? 1 : 0;
  }
  return count;
}

void TestFramesAndLauncherIsolation() {
  ImGuiContext* context = ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
  context->ErrorCallback = [](ImGuiContext*, void*, const char* message) {
    std::printf("ImGui: %s\n", message);
    ++check::Failures();
  };
  const rex::ui::Style ours = crackdown::CrackdownOverlayStyle(rex::ui::Style{});
  const rex::ui::Style sdk{};

  // 100%, 150% and 225% display scaling: the colours hold and the stacks balance at every size.
  for (const float scale : {1.0f, 1.5f, 2.25f}) {
    io.DisplaySize = ImVec2(1280 * scale, 720 * scale);
    ImGui::GetStyle() = Applied(sdk);
    ImGui::NewFrame();
    DrawOverlay(sdk, scale);
    ImGui::Render();
    CHECK(GreenVertices(ImGui::GetDrawData()) > 0);

    ImGui::GetStyle() = Applied(ours);
    ImGui::NewFrame();
    DrawOverlay(ours, scale);
    ImGui::Render();
    CHECK(GreenVertices(ImGui::GetDrawData()) == 0);
  }

  // The launcher draws with its own theme and gives ImGui's style back unchanged.
  io.DisplaySize = ImVec2(1280, 720);
  const ImGuiStyle before = ImGui::GetStyle();
  const trg::Theme theme = crackdown::CrackdownTheme();
  bool page_drawn = false;
  trg::LauncherConfig config;
  config.branding.title = "Crackdown";
  config.theme = theme;
  config.pages.push_back({"Online", "", [&](trg::Ui& ui) {
    page_drawn = true;
    CHECK(Same(ImGui::GetStyle().Colors[ImGuiCol_ScrollbarGrab], theme.frame_hot));
    CHECK(Same(ImGui::GetStyle().Colors[ImGuiCol_WindowBg], theme.bg));
    ui.Paragraph("Online page");
  }, {}, {}, {}});
  {
    trg::Launcher launcher(std::move(config));
    ImGui::NewFrame();
    CHECK(launcher.Frame() == trg::Result::kNone);
    ImGui::Render();
  }
  CHECK(page_drawn);
  for (int slot = 0; slot < ImGuiCol_COUNT; ++slot) CHECK(Same(ImGui::GetStyle().Colors[slot], before.Colors[slot]));
  CHECK(ImGui::GetStyle().WindowPadding.x == before.WindowPadding.x);
  CHECK(ImGui::GetStyle().FrameRounding == before.FrameRounding);
  ImGui::DestroyContext(context);
}

}  // namespace

int main() {
  TestPalette();
  TestFramesAndLauncherIsolation();
  return check::Finish("overlay_theme_tests");
}

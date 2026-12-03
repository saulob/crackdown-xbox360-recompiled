#include <array>
#include <string>

#include "check.h"
#include "launcher_bug_report_ui.h"
#include "setting_access.h"

namespace {

// Stands in for the Xenos settings, which a test without the GPU module does not load.
class PresentSettings : public rex::SettingOwner {
 public:
  PresentSettings() : SettingOwner("gpu.xenos") {}
  REX_SETTING(bool, present_letterbox, true, "Keep the title's aspect ratio when presenting");
};

}  // namespace

int main() {
  check::TempDir temp;
  rex::SettingsRegistry& registry = rex::GetSettingsRegistry();
  PresentSettings presentation;
  CHECK(registry.Register(presentation).has_value());
  crackdown::RegisterSettingAliases(registry);

  // A player file from the v0.10 runtime names present_effect, which v0.12 no longer has. It loads, ignores that line
  // and keeps the rest.
  const auto config_file = temp.path() / "settings.toml";
  check::WriteText(config_file, "present_effect = 'fsr3'\npresent_letterbox = false\n");
  CHECK(registry.Load(config_file, rex::SettingLayer::kFile).has_value());
  CHECK(crackdown::SettingText("present_letterbox") == "false");
  CHECK(!crackdown::FindSetting("present_effect"));
  CHECK(check::ReadText(config_file) == "present_effect = 'fsr3'\npresent_letterbox = false\n");

  const auto bilinear_config = temp.path() / "bilinear_settings.toml";
  check::WriteText(bilinear_config, "present_effect = 'bilinear'\n");
  CHECK(registry.Load(bilinear_config, rex::SettingLayer::kFile).has_value());

  ImGuiContext* context = ImGui::CreateContext();
  auto& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.DisplaySize = ImVec2(1280, 900);
  io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
  context->ErrorCallback = [](ImGuiContext*, void*, const char* message) {
    std::printf("ImGui: %s\n", message);
    ++check::Failures();
  };

  using namespace crackdown;
  using namespace crackdown::report_ui;
  enum Frame { kInitial, kPreview, kSending, kFailed, kSuccess, kDismissed, kDetails, kUpload };
  Frame frame = kInitial;
  TrackedBugReport report;
  report.ticket = "CDN-ABC234";
  report.client_key = "original-client-key";
  report.description = "The game froze on the title screen";
  auto pending = report;
  pending.client_key = "retry-client-key";
  pending.status = "sending";
  trg::LauncherConfig config;
  config.branding.title = "Crackdown";
  config.pages.push_back({"Bug Report", "", [&](trg::Ui& ui) {
    const auto* window = CurrentWindow();
    const int ids = window->IDStack.Size;
    const int windows = context->CurrentWindowStack.Size;
    const int colors = context->ColorStack.Size;
    const int styles = context->StyleVarStack.Size;
    const int fonts = context->FontStack.Size;
    const int disabled = context->DisabledStackSize;
    ui.RowLeft("crackdown_001.log", "Launcher only");
    ui.RowControl();
    ImGui::PushID(0);
    ImGui::RadioButton("Send this log", true);
    ImGui::PopID();
    ui.EndRows();
    if (frame == kPreview) {
      std::array<char, 16> preview{"Log preview"};
      ImGui::InputTextMultiline("##preview", preview.data(), preview.size(), ImVec2(400, 60),
                                ImGuiInputTextFlags_ReadOnly);
    }
    const std::string ticket = (frame == kSuccess || frame == kDetails) ? report.ticket : "";
    DrawSubmissionResult(ui, frame == kUpload, frame == kSending, ticket,
                         frame == kFailed ? "Could not connect" : nullptr, true);
    const auto draw_row = [&](const TrackedBugReport& row, bool open) {
      DrawTrackedReportRow(ui, row, open, frame != kSending && frame != kUpload, [&] {
        DrawDeveloperMessage(ui, "Please try the latest fix.", true);
        ImGui::Button("Yes, fixed");
        ConfirmRemoval(ui);
        ui.ButtonRow("Crash dump", "Resume the crash dump upload.", "Retry upload");
      }, [&] { ui.RowLeft(row.ticket.c_str(), row.description.c_str()); });
    };
    if (frame >= kSending) draw_row(pending, false);
    if (frame >= kSuccess) {
      draw_row(report, frame == kDetails);
      draw_row(pending, false);
    }
    ui.EndRows();
    CHECK(window == CurrentWindow());
    CHECK(window->IDStack.Size == ids);
    CHECK(context->CurrentWindowStack.Size == windows);
    CHECK(context->ColorStack.Size == colors);
    CHECK(context->StyleVarStack.Size == styles);
    CHECK(context->FontStack.Size == fonts);
    CHECK(context->DisabledStackSize == disabled);
  }, {}, {}, {}});
  config.pages.push_back({"Other page", "", [](trg::Ui& ui) { ui.Paragraph("Other page"); }, {}, {}, {}});
  {
    trg::Launcher launcher(std::move(config));
    for (Frame next : {kInitial, kPreview, kSending, kFailed, kSuccess, kDismissed, kDetails, kUpload}) {
      frame = next;
      ImGui::NewFrame();
      CHECK(launcher.Frame() == trg::Result::kNone);
      ImGui::Render();
    }
    launcher.GoToPage(1);
    ImGui::NewFrame();
    CHECK(launcher.Frame() == trg::Result::kNone);
    CHECK(launcher.page() == 1);
    ImGui::Render();
  }
  ImGui::DestroyContext(context);
  return check::Finish("bug_report_imgui_tests");
}

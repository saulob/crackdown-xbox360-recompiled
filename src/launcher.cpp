#include "launcher.h"

#include <cstdlib>

#include "privacy.h"

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <format>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <imgui.h>

#include <rex/logging/log_category.h>
#include <rex/platform/file.h>
#include <rex/ui/ui_system.h>
#include <rex/version.h>

#include "trg/launcher.h"
#include "trg/layout.h"
#include "trg/platform.h"

#include "aspect_ratio.h"
#include "binding_editor.h"
#include "build_diagnostics.h"
#include "cheat_online_lock.h"
#include "cheats.h"
#include "controller_glyphs.h"
#include "decoded_image_probe.h"
#include "dpi.h"
#include "field_of_view_math.h"
#include "frame_timing.h"
#include "free_aim_rules.h"
#include "game_files.h"
#include "graphics_adapters.h"
#include "guest_image.h"
#include "imgui_gamepad.h"
#include "install_ownership.h"
#include "ppc_locator.h"
#include "save_generation.h"
#include "guest_layout.h"
#include "internal_render_scale.h"
#include "keybinds.h"
#include "language_setting.h"
#include "launcher_achievements.h"
#include "launcher_achievements_loader.h"
#include "launcher_achievements_page.h"
#include "title_update.h"
#include "launcher_assets.h"
#include "launcher_bug_report.h"
#include "launcher_bug_report_client.h"
#include "launcher_bug_report_ui.h"
#include "active_log.h"
#include "system_info.h"
#include "launcher_content_page.h"
#include "launcher_header_art.h"
#include "launcher_http.h"
#include "player_name.h"
#include "launcher_l10n.h"
#include "launcher_pacing.h"
#include "launcher_pages.h"
#include "launcher_quit.h"
#include "launcher_startup.h"
#include "launcher_transition.h"
#include "lifecycle.h"
#include "page_icons.h"
#include "session_log.h"
#include "log_filter.h"
#include "mouse_look.h"
#include "online_content.h"
#include "online_page.h"
#include "online_runtime.h"
#include "overlay_theme.h"
#include "platform.h"
#include "window_size.h"
#include "presentation_setting.h"
#include "setting_access.h"
#include "multisampling.h"
#include "updater/update_platform.h"
#include "settings.h"
#include "ui_texture.h"
#include "update_config.h"
#include "updater/json.h"
#include "updater/update_ui.h"
#include "window_host.h"

namespace crackdown {
namespace {

// Logical pixels.
constexpr std::pair<int, int> kLauncherWindowSize = {1280, 720};
// Share of the primary display's work area the launcher may take.
constexpr double kLauncherMaxShare = 0.9;
// How long the saved message stays on screen before the game starts.
constexpr double kPlayFeedbackSeconds = 0.4;

constexpr ImGuiConfigFlags kNavFlags = ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;

constexpr const char* kAuthorUrl = "https://github.com/saulob";
constexpr const char* kRepositoryUrl = "https://github.com/saulob/crackdown-xbox360-recompiled";
constexpr const char* kSponsorUrl = "https://github.com/sponsors/saulob";
constexpr const char* kBugReportUrlSetting = "crackdown_bug_report_url";

const char* TranslateLauncherText(const char* english) { return Tr(english); }

// `art` is the dialog's header texture slot; it stays empty until the first Draw creates the texture.
trg::HeaderPainter LauncherHeader(const std::unique_ptr<UiTexture>* art, float art_aspect) {
  return [art, art_aspect](const trg::HeaderContext& c) {
    c.draw->AddRectFilledMultiColor(c.min, c.max, IM_COL32(6, 15, 36, 255), IM_COL32(10, 34, 62, 255),
                                    IM_COL32(8, 20, 38, 255), IM_COL32(6, 11, 22, 255));
    const ImU32 clear = trg::Col(c.theme.bg, 0.0f);
    const ImU32 solid = trg::Col(c.theme.bg);
    c.draw->AddRectFilledMultiColor(ImVec2(c.min.x, c.max.y - (c.max.y - c.min.y) * kHeaderFade), c.max, clear, clear,
                                    solid, solid);
    if (!art->get()) {
      return;
    }
    const float bottom = c.max.y + trg::layout::kBodyGap * c.scale;
    const HeaderArtDrawPlan plan = ComputeHeaderArtDrawPlan(
        c.min.x, c.min.y, c.max.x, bottom, ImGui::GetMainViewport()->Size.y, c.scale, art_aspect);
    if (plan.draw_max_x <= plan.draw_min_x || plan.draw_max_y <= plan.draw_min_y) {
      return;
    }
    c.draw->PushClipRect(c.min, ImVec2(c.max.x, bottom), false);
    c.draw->AddImage(art->get()->Ref(), ImVec2(plan.draw_min_x, plan.draw_min_y),
                     ImVec2(plan.draw_max_x, plan.draw_max_y), ImVec2(plan.uv_min_x, plan.uv_min_y),
                     ImVec2(plan.uv_max_x, plan.uv_max_y));
    c.draw->PopClipRect();
  };
}

// Decodes a launcher PNG. The texture is created later, inside Draw, where the ImGui context is current.
DecodedImage LoadLauncherImage(const char* file, bool whiten_transparent = false) {
  const std::filesystem::path path = LauncherImagePath(rex::platform::GetExecutableFolder(), file);
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    REXLOG_WARN("Launcher image not found: {}", Utf8(path));
    return {};
  }
  const std::vector<uint8_t> encoded((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  DecodedImage image = DecodePng(encoded.data(), encoded.size());
  if (!image.ok()) {
    REXLOG_WARN("Launcher image could not be decoded: {}", Utf8(path));
    return {};
  }
  if (whiten_transparent) {
    std::vector<uint8_t>& pixels = image.rgba;
    for (size_t i = 0; i + 3 < pixels.size(); i += 4) {
      if (pixels[i + 3] == 0) {
        pixels[i] = pixels[i + 1] = pixels[i + 2] = 255;
      }
    }
  }
  return image;
}

trg::Fonts g_fonts;
float g_font_density = 1.0f;

GameFiles CheckAndLogGameFiles(const std::filesystem::path& game_dir) {
  GameFiles files = CheckGameFiles(game_dir);
  if (files.state != GameFiles::kReady && files.state != GameFiles::kMissing) {
    REXLOG_WARN("Game files in {}: {}", Utf8(game_dir), files.detail);
  }
  return files;
}

// Writes the read-only unknown-build diagnostic into the session log so the Bug Report picks it up.
void LogBuildDiagnostics(const BuildDiagnostics& diagnostics) {
  REXLOG_WARN("Unsupported game build: {}", diagnostics.detail);
  REXLOG_WARN("{}", kDiagnosticBegin);
  REXLOG_WARN("{}", FormatDiagnosticsMarkdown(diagnostics));
  REXLOG_WARN("{}", kDiagnosticEnd);
}

std::string LocatorHex32(uint32_t value) {
  static constexpr char kDigits[] = "0123456789ABCDEF";
  std::string out(8, '0');
  for (int i = 0; i < 8; ++i) {
    out[size_t(7 - i)] = kDigits[value & 0xF];
    value >>= 4;
  }
  return out;
}

const char* LocatorStatusName(ppc::SiteStatus status) {
  switch (status) {
    case ppc::SiteStatus::kExact:
      return "exact";
    case ppc::SiteStatus::kUniqueCandidate:
      return "unique-candidate";
    case ppc::SiteStatus::kAmbiguous:
      return "ambiguous";
    case ppc::SiteStatus::kMissing:
      return "missing";
    case ppc::SiteStatus::kImportMissing:
      return "import-missing";
    case ppc::SiteStatus::kSectionUnavailable:
      return "section-unavailable";
    case ppc::SiteStatus::kNoSignature:
      return "no-signature";
  }
  return "unknown";
}

void AddDiagNote(BuildDiagnostics& diag, const std::string& note) {
  if (diag.notes.size() < 32) {
    diag.notes.push_back(note);
  }
}

// Decodes the selected folder's XEX read-only via the standalone tool-mode decoder, folds the decoded
// PE metadata into the diagnostic and scans it for the production hook sites. Any failure is reported
// as an explicit limitation; the original XEX/XEXP are never modified and the temp image is deleted.
void DiagnoseWithDecodedImage(BuildDiagnostics& diag, const std::filesystem::path& source) {
  namespace fs = std::filesystem;
  std::error_code ec;
  if (!fs::is_directory(source, ec)) {
    AddDiagNote(diag, "decoded PE analysis unavailable (disc images are not decoded read-only)");
    return;
  }
  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  const fs::path temp_root = fs::temp_directory_path() / ("crackdown-decode-" + std::to_string(stamp));
  fs::create_directories(temp_root, ec);
  if (ec) {
    AddDiagNote(diag, "decoded PE analysis unavailable (no temporary directory)");
    return;
  }
  const std::string xex_name = diag.xex_name.empty() ? std::string("default.xex") : diag.xex_name;
  const DecodeProbeResult decoded = DecodeXexForDiagnostics(source, xex_name, {}, temp_root);
  if (!decoded.ok) {
    AddDiagNote(diag, "decoded PE analysis unavailable: " + decoded.error);
    fs::remove_all(temp_root, ec);
    return;
  }
  EnrichWithDecodedImageFile(decoded.decoded_path, 0, diag);

  std::vector<std::string> imported;
  for (const XexImportLibrary& lib : diag.xex.decoded_imports) {
    if (!lib.name.empty()) {
      imported.push_back(lib.name);
    }
  }
  std::ifstream in(decoded.decoded_path, std::ios::binary);
  std::vector<uint8_t> image((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if (!image.empty()) {
    const std::vector<ppc::LocatorDescriptor> inventory = ppc::ProductionLocatorInventory();
    const ppc::ScanRange range{diag.xex.image_base, image.data(), image.size(), true};
    const std::vector<ppc::SiteMatch> matches = ppc::ScanSites(range, inventory, imported);
    size_t exact = 0, unique = 0, missing = 0, ambiguous = 0, import_missing = 0, no_sig = 0, unavailable = 0;
    for (const ppc::SiteMatch& match : matches) {
      switch (match.status) {
        case ppc::SiteStatus::kExact:
          ++exact;
          break;
        case ppc::SiteStatus::kUniqueCandidate:
          ++unique;
          break;
        case ppc::SiteStatus::kMissing:
          ++missing;
          break;
        case ppc::SiteStatus::kAmbiguous:
          ++ambiguous;
          break;
        case ppc::SiteStatus::kImportMissing:
          ++import_missing;
          break;
        case ppc::SiteStatus::kNoSignature:
          ++no_sig;
          break;
        case ppc::SiteStatus::kSectionUnavailable:
          ++unavailable;
          break;
      }
      if (diag.locator_results.size() < 64) {
        std::string line = match.feature + " (" + (match.hook.empty() ? std::string("?") : match.hook) + "): " +
                           LocatorStatusName(match.status);
        if (!match.candidate_addresses.empty()) {
          line += " @ 0x" + LocatorHex32(match.candidate_addresses.front());
        }
        if (match.match_count > 1) {
          line += " (" + std::to_string(match.match_count) + " matches)";
        }
        diag.locator_results.push_back(std::move(line));
      }
    }
    diag.locator_present = true;
    diag.locator_summary = std::to_string(matches.size()) + " sites: " + std::to_string(exact) + " exact, " +
                           std::to_string(unique) + " unique-candidate, " + std::to_string(missing) + " missing, " +
                           std::to_string(ambiguous) + " ambiguous, " + std::to_string(import_missing) +
                           " import-missing, " + std::to_string(no_sig) + " no-signature, " +
                           std::to_string(unavailable) + " section-unavailable";
  }
  fs::remove_all(temp_root, ec);
}

// Written by the install job, read once the Task has finished.
struct InstallOutcome {
  InstallResult result;
  GameFiles files;
  BuildDiagnostics diagnostics;
  bool diagnostics_ready = false;
};

std::string Size(int width, int height) {
  return std::to_string(width) + " \xC3\x97 " + std::to_string(height);
}

std::string DisplayUrl(const char* url) {
  const std::string text = url;
  const size_t scheme = text.find("://");
  return scheme == std::string::npos ? text : text.substr(scheme + 3);
}

std::vector<trg::Option> RenderResolutionOptions(AspectRatio aspect, WindowSize auto_shape) {
  const WindowSize picture = RenderPicture(aspect, auto_shape);
  std::vector<trg::Option> options;
  for (int scale = 1; scale <= 4; ++scale) {
    std::string label = scale == 1 ? Tr("Original") : std::to_string(scale) + "x";
    label += " \xE2\x80\x94 " + std::to_string(picture.width * scale) + "x" + std::to_string(picture.height * scale);
    if (scale == 2) {
      label += std::string(" \xE2\x80\x94 ") + Tr("Recommended for 1440p");
    }
    options.push_back({std::to_string(scale), label});
  }
  return options;
}

std::vector<trg::Option> AspectRatioOptions() {
  std::vector<trg::Option> options;
  for (const AspectRatioInfo& info : kAspectRatios) {
    options.push_back({info.key, info.label});
  }
  return options;
}


class LauncherDialog;
LauncherDialog* g_dialog = nullptr;

class LauncherDialog final : public rex::ui::DialogBase {
 public:
  LauncherDialog(rex::ui::IUISystem& ui, LauncherPaths paths, GameSettings& settings, LauncherGameContext game,
                 LauncherCallbacks callbacks)
      : ui_(ui),
        paths_(std::move(paths)),
        cb_(std::move(callbacks)),
        settings_(settings),
        game_(game),
        game_files_(CheckAndLogGameFiles(paths_.game_dir).state),
        monitors_(ListMonitors()),
        hardware_cache_(GraphicsBackendName()) {
    g_dialog = this;
    const int64_t init_ns = NowMonotonicNs();
    reveal_.Begin(init_ns);
    achievements_loader_ = std::make_unique<LauncherAchievementsLoader>(game_.title);
    SetGameInputGate(true);
    if (SelectedAspectRatio() != AspectRatio::k16x9) {
      SelectWindowSizeForAspect();
    }
    header_image_ = LoadLauncherImage("header-art.png", false);
    sponsor_image_ = LoadLauncherImage("sponsor-heart.png", true);
    cached_licenses_path_ = FindLicensesFile();
    cached_bug_facts_ = CurrentBugReportFacts();
    cached_aspect_options_ = AspectRatioOptions();
    for (const auto& [value, label] : FrameRateOptions()) {
      cached_frame_rate_options_.push_back({value, label});
    }
    ApplyLanguageIfChanged();
    trg::SetTranslator(&TranslateLauncherText);
    content_ = std::make_unique<ContentPage>(
        paths_.user_dir, paths_.game_dir,
        FindGuestImage(content::GuestBuild::kTitleUpdate6) != nullptr, paths_.save_error,
        settings_.GetBool(kGettingBusySetting, true),
        [this](const std::string& text, double seconds) { launcher_->SetStatus(text, seconds); });
    online_page_.SetOwnerWindow(WindowHandle());
    online_page_.SetSaveNow(
        [this](std::string_view key, const std::string& value) { return settings_.SaveNow(key, value); });
    launcher_ = std::make_unique<trg::Launcher>(MakeConfig());
    updater_ = std::make_unique<trg::update::UpdateController>(MakeUpdateConfig(PortFolder()));
    updater_->StartCheck();
    StartHardwareDiscovery();
    if (WindowFullscreen()) {
      restore_when_windowed_ = true;
      RequestFullscreen(false);
    } else {
      StartInSavedState();
    }
  }

  ~LauncherDialog() override {
    StopBackgroundWorkers();
    SetGameInputGate(false);
    achievements_loader_.reset();
    if (g_dialog == this) {
      g_dialog = nullptr;
    }
  }

  void NotifyMinimized(bool minimized) {
    minimized_ = minimized;
    if (!minimized) {
      pacer_.WakeUp();
      loop_monitor_.Reset();
    }
  }

  void NotifyResized() {
    last_resize_ns_ = NowMonotonicNs();
    pacer_.WakeUp();
  }

  // The window is closing from its title bar or Alt+F4, before the last move or resize has settled.
  void FlushPlacementOnClose() {
    if (done_ || skip_finish_save_ || !startup_) {
      return;
    }
    if (!WindowFullscreen() && !fullscreen_gate_.Pending()) {
      if (const auto state = QueryWindowState(WindowHandle())) {
        placement_.Observe(*state, false, ImGui::GetTime());
      }
    }
    SavePlacement(placement_.Flush());
  }

  void FileDropped(const std::filesystem::path& path) {
    if (play_guard_.active() || install_.running() || content_->Busy()) {
      return;
    }
    if (PeekPackageKind(path) != PackageKind::kNotPackage) {
      launcher_->GoToPage(PageIndex(LauncherPage::kDlc));
      content_->InstallPackage(path);
      return;
    }
    StartInstall(path);
  }

  // Runs on the UI thread every frame the dialog is open. Returns false once the launcher is finished: the UI system
  // then destroys it. The play and quit callbacks run inside the last frame that returns true; they must only record the
  // choice, because the app starts the title after the dialog is gone.
  bool Draw(ImGuiIO& io) override {
    if (done_) {
      if (!closed_) {
        closed_ = true;
        CloseLauncher(io);
      }
      return false;
    }
    GateUnfocusedMouse(io);
    EnsureTextures();
    DrawLauncherFrame(io);
    return true;
  }

 private:
  void DrawLauncherFrame(ImGuiIO& io) {
    const int64_t frame_start_ns = NowMonotonicNs();
    const int64_t present_gap_ns = last_frame_end_ns_ > 0 && frame_start_ns >= last_frame_end_ns_
                                       ? (frame_start_ns - last_frame_end_ns_)
                                       : 0;

    // Reveal the cloaked window after the first valid frame has completed submission and presentation.
    if (!reveal_.revealed()) {
      if (submitted_frames_ >= 1 && reveal_.OnFramePresented()) {
        SetWindowStartupCloak(WindowHandle(), false);
        REXLOG_INFO("Launcher startup: window revealed after first presented frame");
      } else if (reveal_.CheckTimeout(frame_start_ns)) {
        SetWindowStartupCloak(WindowHandle(), false);
        REXLOG_WARN("Launcher startup: window revealed via safety timeout");
      }
    }

    PollInstall();
    content_->Poll();
    PollOnline();
    PollUpdate();
    PollHardwareDiscovery();

    const bool focused = LocalInputAccepted();
    const bool is_minimized = minimized_ || WindowMinimized();
    const LauncherIdleDecision idle = EvaluateLauncherIdle(
        {true, is_minimized, false, focused, install_.running() || content_->Busy(), done_});

    if (!nav_taken_) {
      saved_nav_flags_ = io.ConfigFlags & kNavFlags;
      saved_has_gamepad_ = io.BackendFlags & ImGuiBackendFlags_HasGamepad;
      io.ConfigFlags |= kNavFlags;
      nav_taken_ = true;
    }

    if (idle.poll_controllers) {
      gamepad_.Update(io, focused, is_minimized);
    } else {
      gamepad_.Update(io, false, is_minimized);
    }

    if (!is_minimized) {
      TrackPlacement();
    }

    const bool modal_or_popup = ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);
    const bool f11_pressed = ImGui::IsKeyPressed(ImGuiKey_F11, false);
    if (CanToggleLauncherFullscreen(starting_, f11_pressed, false, focused, modal_or_popup, io.WantTextInput,
                                    fullscreen_gate_.Pending())) {
      ToggleLauncherFullscreen();
    }
    if (starting_ && ImGui::GetTime() - play_started_ >= kPlayFeedbackSeconds && !LeavingFullscreen()) {
      StartGame();
      return;
    }
    if (starting_) {
      io.ClearInputKeys();
      io.ClearInputMouse();
    }
    ImGui::BeginDisabled(starting_);
    launcher_->SetRenderScale(g_font_density);
    launcher_->config().sponsor.icon = sponsor_tex_ ? sponsor_tex_->Id() : ImTextureID{};
    ApplyLanguageIfChanged();
    const trg::Result result = launcher_->Frame();
    ImGui::EndDisabled();
    if (result == trg::Result::kNone && !starting_) {
      HandleUpdateAction(
          trg::update::DrawUpdateBanner(updater_->snapshot(), launcher_->config().theme, g_fonts));
    }
    if (starting_) {
      DrawStartingMessage();
    }
    switch (result) {
      case trg::Result::kPlay:
        RequestPlay();
        break;
      case trg::Result::kQuit:
        if (!starting_ && crackdown::LauncherQuitAllowed(ImGui::IsKeyPressed(ImGuiKey_Escape, false))) {
          Finish(cb_.quit);
        }
        break;
      case trg::Result::kNone:
        break;
    }

    const int64_t frame_end_ns = NowMonotonicNs();
    last_frame_end_ns_ = frame_end_ns;
    ++submitted_frames_;
    reveal_.OnFrameSubmitted();

    if (!is_minimized) {
      const LauncherFrameTimes times{frame_end_ns - frame_start_ns, 0, present_gap_ns};
      const bool resize_active =
          last_resize_ns_ > 0 && frame_end_ns >= last_resize_ns_ && (frame_end_ns - last_resize_ns_) < 500 * kLauncherNsPerMs;
      const PresentStallReport stall = stall_tracker_.Observe(
          frame_end_ns, {reveal_.revealed() ? "launcher_interactive" : "first_frame", "launcher",
                         GraphicsBackendName(), WindowFullscreen() ? "fullscreen" : "windowed", present_gap_ns,
                         resize_active, false});
      if (stall.should_log) {
        REXLOG_WARN("{}", stall.line);
      }
      if (const auto sample = loop_monitor_.RecordFrame(frame_end_ns, times, QueryCurrentThreadCpuTimeNs())) {
        if (DetailedLoggingEnabled() || sample->first || sample->excessive_rate || sample->present_stall) {
          REXLOG_INFO("{}", FormatLauncherLoopSample(GraphicsBackendName(), *sample));
        }
      }
    }
  }

  void RefreshOnlineCompatibility() {
    if (content_->Revision() == online_content_revision_) {
      return;
    }
    online_content_revision_ = content_->Revision();
    const content::GuestBuild build = content::SelectGuestBuild(content_->State());
    RefreshOnlineContent(OnlineGuest(build), OnlineContentMask(ListInstalledDlc(paths_.user_dir), build,
                                                               settings_.GetBool(kGettingBusySetting, true)));
  }

  // The chosen Online Play value, including a change not saved yet.
  bool OnlinePlayOn() const { return settings_.GetBool(kOnlineEnabledSetting, kDefaultOnlineEnabled); }

  // While Online Play is on every saved cheat is Off. Nothing turns them on again when it goes Off.
  void KeepCheatsOffOnline() {
    if (OnlinePlayOn()) {
      cheats::TurnOffSavedCheats(settings_);
    }
  }

  void PollOnline() {
    KeepCheatsOffOnline();
    RefreshOnlineCompatibility();
    const std::vector<std::string> notices = online_page_.Tick(settings_);
    if (!notices.empty()) {
      launcher_->SetStatus(TrMessage(notices.back()), 5.0);
    }
  }

  // Every PLAY (mouse, Enter, Xbox Start) ends here. The one save happens here; StartGame never saves.
  void RequestPlay() {
    if (play_guard_.active() || starting_ || install_.running() || content_->Busy() || content_->NeedsAttention() ||
        game_files_ != GameFiles::kReady) {
      return;
    }
    if (!play_guard_.BeginPlay()) {
      return;
    }
    if (!launcher_->Save()) {
      play_guard_.AbortToIdle();
      return;
    }
    starting_ = true;
    play_started_ = ImGui::GetTime();
    launcher_->SetStatus("", 0.0);
  }

  // The running process carries one guest: when the installed content selects the other, Play starts a new process of
  // this program, like a window change does.
  bool BuildChanged() const { return content::SelectGuestBuild(content_->State()) != RunningBuild(); }

  void StartGame() {
    if (achievements_loader_) {
      achievements_loader_->Reset();
    }
    if ((cb_.window_changed && cb_.window_changed()) || BuildChanged()) {
      if (!play_guard_.BeginRelaunch()) {
        return;
      }
      if (BuildChanged()) {
        const SaveSwitchResult saves = PrepareSaveGeneration(
            paths_.user_dir, GenerationFor(content::SelectGuestBuild(content_->State())));
        if (saves.blocks_play()) {
          starting_ = false;
          play_guard_.AbortToIdle();
          launcher_->SetStatus(DescribeSaveSwitch(saves), 8);
          return;
        }
        GlobalLifecycle().RecordExit(ExitClassification::kGuestBuildSwitch);
      }
      if (cb_.restart && cb_.restart()) {
        play_guard_.Complete();
        Finish(nullptr);
        return;
      }
      starting_ = false;
      play_guard_.AbortToIdle();
      launcher_->SetStatus("Could not start the game in a new window. Press Play to try again.", 8);
      return;
    }
    if (!play_guard_.BeginLaunch()) {
      return;
    }
    play_guard_.Complete();
    PlaceWindowForGame();
    Finish(cb_.play);
  }

  // Drawn outside the disabled frame so the message keeps full brightness.
  void DrawStartingMessage() {
    const char* text = Tr("Settings saved. Starting game...");
    ImFont* font = g_fonts.semibold ? g_fonts.semibold : ImGui::GetFont();
    const float size = g_fonts.size * 1.25f;
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 text_size = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
    const ImVec2 pos(vp->Pos.x + (vp->Size.x - text_size.x) * 0.5f, vp->Pos.y + (vp->Size.y - text_size.y) * 0.5f);
    ImGui::GetForegroundDrawList()->AddText(font, size, pos, ImGui::GetColorU32(kAgencyAccent), text);
  }

  // Textures need the ImGui context, so they are created in the first Draw rather than the constructor.
  void EnsureTextures() {
    if (!header_tex_ && header_image_.ok()) {
      header_tex_ = UiTexture::Create(header_image_);
    }
    if (!sponsor_tex_ && sponsor_image_.ok()) {
      sponsor_tex_ = UiTexture::Create(sponsor_image_);
    }
  }

  // Runs inside the last frame, with the ImGui context current.
  void CloseLauncher(ImGuiIO& io) {
    pacer_.RequestShutdown();
    reveal_.OnCancel();
    SetWindowStartupCloak(WindowHandle(), false);
    StopBackgroundWorkers();
    if (updater_) {
      updater_->Cancel();
      if (updater_->Busy()) {
        updater_.release();
      }
    }
    gamepad_.Release(io);
    io.ConfigFlags = (io.ConfigFlags & ~kNavFlags) | saved_nav_flags_;
    io.BackendFlags = (io.BackendFlags & ~ImGuiBackendFlags_HasGamepad) | saved_has_gamepad_;
    // Release launcher-only GPU textures; shared gameplay resources remain untouched.
    header_tex_.reset();
    sponsor_tex_.reset();
    for (PageIconSlot& slot : page_icons_) {
      slot.texture.reset();
      slot.pixels = 0;
    }
    if (achievements_loader_) {
      achievements_loader_->Reset();
    }
  }

  // The launcher follows the Language setting and switches as soon as it changes.
  void ApplyLanguageIfChanged() {
    const std::string lang = settings_.Get(kLanguageSetting, kDefaultLanguage);
    if (lang == last_language_ && !cached_game_languages_.empty()) {
      return;
    }
    last_language_ = lang;
    SetActiveLanguage(LanguageFor(lang).key);
    cached_render_res_valid_ = false;
    cached_game_languages_.clear();
    for (const GameLanguage* language : LanguageMenuOrder([](const char* label) { return Tr(label); })) {
      cached_game_languages_.push_back({language->key, language->label});
    }
  }

  void StartHardwareDiscovery() {
    StopHardwareWorker();
    stop_hw_worker_.store(false, std::memory_order_release);
    const uint64_t gen = hardware_cache_.BeginRefresh(GraphicsBackendName());
    const std::string backend = GraphicsBackendName();
    hw_worker_ = std::thread([this, gen, backend]() {
      std::vector<GraphicsAdapter> adapters = ListGraphicsAdapters();
      const bool cancelled = stop_hw_worker_.load(std::memory_order_acquire);
      const bool ok = !adapters.empty();
      hardware_cache_.PublishResult(gen, backend, std::move(adapters), ok, cancelled, false,
                                    ok ? std::string() : std::string("No compatible GPU adapter found"));
    });
  }

  void PollHardwareDiscovery() {
    const HardwareCacheSnapshot snap = hardware_cache_.Snapshot();
    if (snap.generation != cached_hw_generation_ || snap.state != cached_hw_state_) {
      cached_hw_generation_ = snap.generation;
      cached_hw_state_ = snap.state;
      if (snap.has_valid_data) {
        graphics_adapters_ = snap.adapters;
        cached_adapter_options_.clear();
        for (const auto& [option_value, label] : GraphicsAdapterOptions(graphics_adapters_)) {
          cached_adapter_options_.push_back({option_value, label});
        }
      }
    }
  }

  void StopHardwareWorker() {
    stop_hw_worker_.store(true, std::memory_order_release);
    hardware_cache_.CancelActive();
    if (hw_worker_.joinable()) {
      hw_worker_.join();
    }
  }

  void StopBackgroundWorkers() {
    StopHardwareWorker();
    const auto report_workers = {&bug_log_worker_, &bug_submit_worker_, &bug_status_worker_,
                                 &bug_feedback_worker_, &bug_read_worker_, &bug_dump_worker_};
    for (auto* worker : report_workers) worker->request_stop();
    for (auto* worker : report_workers) {
      if (worker->joinable()) worker->join();
    }
  }

  void Finish(std::function<void()> action) {
    done_ = true;
    pacer_.RequestShutdown();
    SetWindowStartupCloak(WindowHandle(), false);
    StopBackgroundWorkers();
    if (achievements_loader_) {
      achievements_loader_->Reset();
    }
    if (updater_) {
      updater_->Cancel();
      if (updater_->Busy()) {
        // Do not join a network call on the UI thread when the launcher leaves.
        updater_.release();
      }
    }
    if (!skip_finish_save_) {
      SavePlacement(placement_.Flush());
    }
    if (action) {
      action();
    }
  }

  void* WindowHandle() const { return WindowNativeHandle(ui_); }

  bool WindowFullscreen() const { return WindowIsFullscreen(ui_); }

  void StartInSavedState() {
    RestorePlacement();
    if (fullscreen_pref_.wanted()) {
      RequestFullscreen(true);
    }
  }

  void ToggleLauncherFullscreen() {
    const bool fullscreen = !WindowFullscreen();
    RequestFullscreen(fullscreen);
    fullscreen_pref_.UserSet(fullscreen);
    if (!settings_.SaveNow(LauncherFullscreenValues(fullscreen))) {
      REXLOG_WARN("Could not save the launcher fullscreen state");
    }
  }

  void RequestFullscreen(bool fullscreen) {
    fullscreen_gate_.Request(fullscreen);
    SetWindowFullscreen(fullscreen);
  }

  // The game gets the window out of the launcher's temporary fullscreen.
  bool LeavingFullscreen() {
    if (!WindowFullscreen() || leave_gave_up_) {
      return false;
    }
    if (!leave_requested_) {
      leave_requested_ = true;
      leave_started_ = ImGui::GetTime();
      RequestFullscreen(false);
    }
    leave_gave_up_ = ImGui::GetTime() - leave_started_ >= FullscreenGate::kTimeoutSeconds;
    return !leave_gave_up_;
  }

  void RestorePlacement() {
    if (const auto placed = TakePreShowResult()) {
      startup_ = placed->startup;
      placement_ = PlacementTracker(placed->applied);
      return;
    }
    void* window = WindowHandle();
    const auto state = QueryWindowState(window);
    if (!state || WindowFullscreen()) {
      return;
    }
    const WindowPlacement saved = SavedLauncherPlacement();
    const std::optional<Rect> normal = RecoverDisconnectedPlacement(saved, WorkAreas());
    startup_ = WindowPlacement{state->rect, state->maximized};
    placement_ = PlacementTracker(normal ? std::optional<WindowPlacement>(saved) : std::nullopt);
    if (normal) {
      ApplyWindowPlacement(window, {*normal, saved.maximized});
    }
  }

  void TrackPlacement() {
    const double now = ImGui::GetTime();
    const FullscreenGate::Step step = fullscreen_gate_.Update(WindowFullscreen(), now);
    if (restore_when_windowed_) {
      if (!WindowFullscreen() && !fullscreen_gate_.Pending()) {
        restore_when_windowed_ = false;
        StartInSavedState();
      }
      return;
    }
    if (!startup_) {
      return;
    }
    if (step.restore) {
      if (const auto current = placement_.Current()) {
        ApplyWindowPlacement(WindowHandle(), *current);
      }
    }
    if (!step.observe) {
      return;
    }
    if (const auto state = QueryWindowState(WindowHandle())) {
      placement_.Observe(*state, WindowFullscreen(), now);
      SavePlacement(placement_.TakeSettled(now));
    }
  }

  void SavePlacement(const std::optional<WindowPlacement>& placement) {
    if (placement && !settings_.SaveNow(PlacementValues(*placement))) {
      REXLOG_WARN("Could not save the launcher window placement");
    }
  }

  // The game window takes the game's own Window size and Monitor, never the launcher's placement. The size it got
  // becomes the window setting, so ReXGlue's own resize does not undo the fit.
  void PlaceWindowForGame() {
    if (WindowFullscreen()) {
      return;
    }
    const std::optional<DpiWindowSize> client =
        PlaceGameWindow(WindowHandle(), settings_.GetInt("monitor", 0), settings_.GetInt("window_width", 0),
                        settings_.GetInt("window_height", 0));
    if (client) {
      SetSettingText("window_width", std::to_string(client->width));
      SetSettingText("window_height", std::to_string(client->height));
    }
  }

  trg::Page MakePage(LauncherPage page, std::string name, std::string subtitle, std::function<void(trg::Ui&)> draw,
                     std::function<bool()> needs_attention = nullptr) {
    trg::Page p;
    p.name = std::move(name);
    p.blurb = std::move(subtitle);
    p.draw = std::move(draw);
    p.needs_attention = std::move(needs_attention);
    p.icon = [this, page](int pixels) { return PageIconTexture(page, pixels); };
    return p;
  }

  struct PageIconSlot {
    int pixels = 0;
    std::unique_ptr<UiTexture> texture;
  };

  ImTextureID PageIconTexture(LauncherPage page, int physical_pixels) {
    if (physical_pixels <= 0) {
      return ImTextureID{};
    }
    PageIconSlot& slot = page_icons_[static_cast<size_t>(page)];
    if (slot.pixels != physical_pixels) {
      slot.pixels = physical_pixels;
      slot.texture.reset();
      const std::vector<uint8_t> rgba = RenderPageIcon(page, physical_pixels);
      if (!rgba.empty()) {
        DecodedImage image;
        image.rgba = rgba;
        image.width = image.height = physical_pixels;
        slot.texture = UiTexture::Create(image);
      }
      if (!slot.texture) {
        REXLOG_WARN("Launcher sidebar icon unavailable: page {} at {} px", static_cast<int>(page), physical_pixels);
      }
    }
    return slot.texture ? slot.texture->Id() : ImTextureID{};
  }

  trg::LauncherConfig MakeConfig() {
    trg::LauncherConfig c;
    c.settings = &settings_;
    // PLAY saves in RequestPlay, so a failed save keeps the launcher open.
    c.save_on_play = false;
    c.theme = CrackdownTheme();
    c.note = "Play applies the changes. Save keeps them without starting.";
    c.hints = "Enter  Play     Alt+F4  Quit     Ctrl+S  Save";
    c.fonts = g_fonts;
    c.render_scale = g_font_density;
    c.branding.title = "CRACKDOWN";
    c.branding.fade_into_page = false;
    c.branding.subtitle_segments = {
        {"PC PORT   \xC2\xB7   ", ""},
        {"v" CRACKDOWN_PORT_VERSION "   \xC2\xB7   ", ""},
        {"BY SAULOB", kAuthorUrl},
    };
    const float art_aspect =
        header_image_.ok() ? float(header_image_.width) / float(header_image_.height) : kHeaderArtAspect;
    c.branding.background = LauncherHeader(&header_tex_, art_aspect);
    c.sponsor = {"Sponsor on GitHub", kSponsorUrl, ImTextureID{}};
    for (const LauncherPage page : kLauncherPageOrder) {
      c.pages.push_back(PageFor(page));
    }
    c.can_play = [this] {
      const bool pressed = play_attempt_.PressedThisCall(ImGui::GetFrameCount());
      if (install_.running() || content_->Busy()) {
        return trg::PlayCheck{false, "Wait for the install to finish.", 0};
      }
      if (!content_->SaveError().empty()) {
        return trg::PlayCheck{false, content_->SaveError(), PageIndex(LauncherPage::kDlc)};
      }
      if (content_->NeedsAttention()) {
        return trg::PlayCheck{false,
                              "Free-For-All Pack needs Title Update 6. Install Title Update 6 or remove the pack.",
                              PageIndex(LauncherPage::kDlc)};
      }
      if (game_files_ != GameFiles::kReady) {
        return trg::PlayCheck{false, "The game files are not ready: see the Play page.", 0};
      }
      if (online_page_.PlayNeedsTest(settings_)) {
        if (pressed) {
          online_page_.RequestConnectionTestAttention();
        }
        return trg::PlayCheck{false, kConnectionTestRequired, PageIndex(LauncherPage::kOnline)};
      }
      return trg::PlayCheck{};
    };
    c.on_file_drop = [this](const std::string& path) { FileDropped(PathFromUtf8(path)); };
    return c;
  }

  static int PageIndex(LauncherPage page) {
    return int(std::find(kLauncherPageOrder.begin(), kLauncherPageOrder.end(), page) - kLauncherPageOrder.begin());
  }

  trg::Page PageFor(LauncherPage page) {
    switch (page) {
      case LauncherPage::kPlay:
        return MakePage(page, "Play", "Check the game files and start playing.",
                        [this](trg::Ui& ui) { PagePlay(ui); }, [this] { return game_files_ != GameFiles::kReady; });
      case LauncherPage::kDlc:
        return MakePage(page, "DLC", "Optional downloadable content and Title Update 6.",
                        [this](trg::Ui& ui) { content_->Draw(ui); }, [this] { return content_->NeedsAttention(); });
      case LauncherPage::kDisplay:
        return MakePage(page, "Display", "Window, monitor and how the picture fits your screen.",
                        [this](trg::Ui& ui) { PageDisplay(ui); });
      case LauncherPage::kGraphics:
        return MakePage(page, "Graphics", "Graphics card, render resolution, anti-aliasing and texture filtering.",
                        [this](trg::Ui& ui) { PageGraphics(ui); });
      case LauncherPage::kGameplay:
        return MakePage(page, "Gameplay", "Language, frame rate, and what the window shows while you play.",
                        [this](trg::Ui& ui) { PageGameplay(ui); });
      case LauncherPage::kCheats:
        return MakePage(page, "Cheats", "Optional gameplay modifiers", [this](trg::Ui& ui) { PageCheats(ui); });
      case LauncherPage::kControls:
        return MakePage(page, "Controls", "Controller, keyboard and mouse.",
                        [this](trg::Ui& ui) { PageControls(ui); });
      case LauncherPage::kOnline:
        return MakePage(page, "Online", "Friends, the Lobby and online play.",
                        [this](trg::Ui& ui) { online_page_.Draw(ui); }, [this] { return online_page_.NeedsAttention(); });
      case LauncherPage::kAchievements:
        return MakePage(page, "Achievements", "Your achievements on this PC.",
                        [this](trg::Ui& ui) { PageAchievements(ui); });
      case LauncherPage::kBugReport:
        return MakePage(page, "Bug Report", "Collect diagnostics and report a problem.",
                        [this](trg::Ui& ui) { PageBugReport(ui); }, [this] { return bug_has_updates_; });
      case LauncherPage::kAbout:
        return MakePage(page, "About", "About this port, and where your files and settings live.",
                        [this](trg::Ui& ui) { PageAbout(ui); });
    }
    return {};
  }

  AchievementLoadRequest CurrentAchievementRequest() const {
    const bool use_tu6 = content_ && content::SelectGuestBuild(content_->State()) == content::GuestBuild::kTitleUpdate6;
    const uint32_t xbox_language = LanguageFor(settings_.Get(kLanguageSetting, kDefaultLanguage)).xbox_language;
    return {paths_.game_dir, paths_.user_dir, use_tu6 ? TitleUpdateFolder(paths_.user_dir) : std::filesystem::path(),
            game_files_ == GameFiles::kReady, use_tu6, xbox_language, PortugueseBrazilSelected()};
  }

  void PageAchievements(trg::Ui& ui) {
    if (!achievements_loader_) {
      ui.Paragraph("Install the game to see its achievements.");
      return;
    }
    achievements_loader_->EnsureLoaded(CurrentAchievementRequest());
    switch (achievements_loader_->state()) {
      case AchievementCatalogState::kGameNotInstalled:
        ui.Paragraph("Install the game to see its achievements.");
        return;
      case AchievementCatalogState::kLoading:
        ui.Paragraph("Loading achievements...");
        return;
      case AchievementCatalogState::kMetadataUnavailable:
        ui.Paragraph("Achievement metadata could not be loaded from the installed game files.");
        return;
      case AchievementCatalogState::kMetadataInvalid:
        ui.Paragraph("Achievement metadata in the installed game files is invalid or unsupported.");
        return;
      case AchievementCatalogState::kEmpty:
        ui.Paragraph("This game lists no achievements.");
        return;
      case AchievementCatalogState::kReady:
        break;
    }
    const std::string player_name = DisplayPlayerName(ui.settings().Get(kLocalPlayerNameKey, ""));
    DrawAchievementsPage(ui, achievements_loader_->entries(), achievements_loader_->icons(), player_name);
  }

  void PagePlay(trg::Ui& ui) {
    const std::string dir = Utf8(paths_.game_dir);
    if (install_.running()) {
      ui.StatusCard(trg::Status::kBusy, "Installing game files", nullptr, std::max(0.0f, install_.fraction()));
    } else {
      switch (game_files_) {
        case GameFiles::kReady:
          ui.StatusCard(trg::Status::kReady, "Ready to play", dir.c_str());
          if (online_page_.PlayNeedsTest(settings_)) {
            ImGui::PushStyleColor(ImGuiCol_Text, ui.theme().warn_dot);
            ImGui::TextWrapped("%s", Tr(kConnectionTestRequired));
            ImGui::PopStyleColor();
          }
          break;
        case GameFiles::kUnsupported:
          ui.StatusCard(trg::Status::kAttention, "Different version of the game",
                        DescribeInstall(InstallStatus::kWrongVersion).text.c_str());
          break;
        case GameFiles::kIncomplete:
          ui.StatusCard(trg::Status::kAttention, "Game files incomplete",
                        DescribeInstall(InstallStatus::kIncomplete).text.c_str());
          break;
        case GameFiles::kMissing:
          ui.StatusCard(trg::Status::kAttention, "Game files needed",
                        "This port requires your own copy of the Crackdown disc.");
          break;
      }
    }
    if (!install_failure_.empty()) {
      DrawFailure(ui, install_failure_, install_failure_text_);
    }
    if (unsupported_build_) {
      ui.Spacer(4);
      ImGui::PushStyleColor(ImGuiCol_Text, ui.theme().warn_dot);
      ImGui::TextUnformatted(Tr("This Crackdown version is not supported yet."));
      ImGui::PopStyleColor();
      ui.Help(Tr("A diagnostic report has been generated. Open Bug Report and send the log so support for this version can be investigated."));
      if (ui.AccentButton(Tr("Copy diagnostic report"))) {
        ImGui::SetClipboardText(unsupported_markdown_.c_str());
        ui.SetStatus(Tr("Diagnostic report copied to clipboard."));
      }
      if (ui.ButtonRow("Open logs folder", "Open the folder containing the diagnostic log", "Open logs folder")) {
        OpenLogsFolder();
      }
      ui.Spacer(4);
    }
    if (paths_.game_dir.empty()) {
      ui.Help("No game folder was given: start the game with --game_data_root.");
    } else {
      ui.Row("Game files",
             "Title ID: 4D5307DC. No game files are included with this port: the installer copies them (about 6 GB) "
             "from your own Crackdown disc image or from a folder with the disc's contents. You can also drop one "
             "on this window.");
      if (!ui.TaskProgress(install_)) {
        const bool ready = game_files_ == GameFiles::kReady;
        if (ready ? ImGui::Button("Reinstall from disc image...", ImVec2(-FLT_MIN, 0))
                  : ui.AccentButton("Install from disc image...")) {
          BrowseAndInstall(false);
        }
        if (ImGui::Button("Install from folder...", ImVec2(-FLT_MIN, 0))) {
          BrowseAndInstall(true);
        }
      }
    }
    ui.Info("Game version", content::SelectGuestBuild(content_->State()) == content::GuestBuild::kTitleUpdate6
                                ? "Title Update 6"
                                : "Original release");
    ui.LauncherVisibilityRow("crackdown_launcher");
    ui.EndRows();
  }

  static void DrawFailure(trg::Ui& ui, const std::string& title, const std::string& text) {
    ui.Spacer(4);
    ImGui::PushStyleColor(ImGuiCol_Text, ui.theme().warn_dot);
    ImGui::TextUnformatted(Tr(title).c_str());
    ImGui::PopStyleColor();
    ui.Help(text.c_str());
    ui.Spacer(4);
  }

  void BrowseAndInstall(bool folder) {
    PollInstall();
    if (install_.running()) {
      return;
    }
    const std::string picked =
        folder ? trg::BrowseForFolder(Tr("Select the folder with the Crackdown disc contents"))
               : trg::BrowseForFile(Tr("Select your Crackdown disc image"), {{Tr("Xbox 360 disc image"), "*.iso"}});
    if (!picked.empty()) {
      StartInstall(PathFromUtf8(picked));
    }
  }

  void StartInstall(const std::filesystem::path& source) {
    install_failure_.clear();
    install_failure_text_.clear();
    unsupported_build_ = false;
    unsupported_markdown_.clear();
    outcome_ = std::make_shared<InstallOutcome>();
    const bool started = install_.Start(
        "Reading the game files...",
        [outcome = outcome_, source, game_dir = paths_.game_dir](trg::Task& task) {
          InstallHooks hooks;
          hooks.progress = [&task](const InstallProgress& progress) {
            task.SetLabel(progress.phase);
            task.Progress(static_cast<long long>(progress.done_bytes), static_cast<long long>(progress.total_bytes));
            return !task.cancelled();
          };
          // Never replace another game's files: validate destination ownership first. An empty
          // destination is left to InstallGame, which reports the missing game folder precisely.
          if (!game_dir.empty()) {
            const OwnershipResult ownership = ValidateDestinationOwnership(game_dir, content::kTitleId);
            if (!ownership.can_replace()) {
              outcome->result = InstallResult{InstallStatus::kForeignFolder, ownership.detail};
              return DescribeInstall(outcome->result.status).title;
            }
          }
          // Cheap pre-check: an unsupported Crackdown build is diagnosed without extracting the game.
          const BuildClass preset = ClassifySource(source);
          if (preset == BuildClass::kUnknownCrackdown || preset == BuildClass::kDifferentGame ||
              preset == BuildClass::kCorrupt) {
            outcome->diagnostics = DiagnoseBuild(source);
            DiagnoseWithDecodedImage(outcome->diagnostics, source);
            outcome->diagnostics_ready = true;
            LogBuildDiagnostics(outcome->diagnostics);
            outcome->result = InstallResult{InstallStatus::kWrongVersion, outcome->diagnostics.detail};
            return DescribeInstall(outcome->result.status).title;
          }
          outcome->result = InstallGame(source, game_dir, hooks);
          if (outcome->result.ok()) {
            WriteOwnershipMarker(game_dir, content::kTitleId);
            outcome->files = CheckGameFiles(game_dir);
          } else if (outcome->result.status == InstallStatus::kWrongVersion) {
            // A matching-size but different-hash build is rejected before staging; diagnose it too.
            outcome->diagnostics = DiagnoseBuild(source);
            DiagnoseWithDecodedImage(outcome->diagnostics, source);
            outcome->diagnostics_ready = true;
            LogBuildDiagnostics(outcome->diagnostics);
          }
          return outcome->result.ok() ? std::string() : DescribeInstall(outcome->result.status).title;
        });
    if (started) {
      REXLOG_INFO("Installing game files from {}", Utf8(source));
    } else {
      outcome_.reset();
    }
  }

  void PollUpdate() {
    if (updater_) {
      updater_->Poll();
    }
  }

  void HandleUpdateAction(trg::update::UpdateUiAction action) {
    switch (action) {
      case trg::update::UpdateUiAction::kDownload:
        updater_->StartDownload();
        break;
      case trg::update::UpdateUiAction::kRetry:
        if (updater_->RetryNeedsInstall()) {
          if (install_.running() || starting_) {
            launcher_->SetStatus("Wait for the current install to finish.", 5.0);
            break;
          }
          if (!launcher_->Save()) {
            break;
          }
          SavePlacement(placement_.Flush());
          if (updater_->Retry()) {
            GlobalLifecycle().RecordExit(ExitClassification::kUpdaterRestart);
            ExportParentSessionForUpdater();
            skip_finish_save_ = true;
            Finish(cb_.quit);
          }
        } else {
          updater_->Retry();
        }
        break;
      case trg::update::UpdateUiAction::kRestart:
        if (install_.running() || starting_) {
          launcher_->SetStatus("Wait for the current install to finish.", 5.0);
          break;
        }
        if (!launcher_->Save()) {
          break;
        }
        SavePlacement(placement_.Flush());
        if (updater_->BeginInstall()) {
          GlobalLifecycle().RecordExit(ExitClassification::kUpdaterRestart);
          ExportParentSessionForUpdater();
          skip_finish_save_ = true;
          Finish(cb_.quit);
        }
        break;
      case trg::update::UpdateUiAction::kNone:
        break;
    }
  }

  // Runs every frame so a finished install is picked up whichever page is open.
  void PollInstall() {
    std::string error;
    if (install_.Finish(&error) == trg::Task::State::kIdle) {
      return;
    }
    const std::shared_ptr<InstallOutcome> outcome = std::move(outcome_);
    if (!outcome) {
      return;
    }
    const InstallResult& result = outcome->result;
    const InstallMessage message = DescribeInstall(result.status);
    if (result.ok() || result.status == InstallStatus::kCancelled) {
      if (result.ok()) {
        game_files_ = outcome->files.state;
        REXLOG_INFO("Game files installed");
        if (achievements_loader_) {
          achievements_loader_->Invalidate("game_installed");
          achievements_loader_->EnsureLoaded(CurrentAchievementRequest());
        }
      } else {
        REXLOG_INFO("Game install cancelled");
      }
      launcher_->SetStatus(Tr(message.title) + ". " + Tr(message.text), 6.0);
      return;
    }
    if (outcome->diagnostics_ready && result.status == InstallStatus::kWrongVersion) {
      unsupported_build_ = true;
      unsupported_markdown_ = FormatDiagnosticsMarkdown(outcome->diagnostics);
      game_files_ = CheckAndLogGameFiles(paths_.game_dir).state;
    }
    REXLOG_WARN("Game install failed: {} ({})", message.title, result.detail);
    install_failure_ = message.title;
    install_failure_text_ = message.text;
    launcher_->SetStatus(TrFormat("Install failed: %s", {Tr(install_failure_)}), 8.0);
  }

  void PageDisplay(trg::Ui& ui) {
    RefreshMonitors();
    ui.Toggle("Display mode",
              "How the game starts. Borderless Fullscreen fills the monitor. F11 switches while playing.", "fullscreen",
              false, "Windowed", "Borderless Fullscreen");
    ui.Row("Window size",
           "The game's picture area in Windowed mode, in screen pixels. Only sizes that fit the monitor are listed.");
    WindowSizeCombo();
    ui.Row("Monitor", "The display the game opens on.");
    MonitorCombo();
    if (ui.Combo("Aspect Ratio",
                 "The shape the game renders. Wider shapes show more of the scene to the sides. Auto follows the "
                 "monitor in Borderless Fullscreen and the window in Windowed mode.",
                 "crackdown_aspect_ratio", "16:9", cached_aspect_options_)) {
      SelectWindowSizeForAspect();
    }
    ui.Row("VSync", "On prevents tearing. Off allows it, for the lowest latency and G-Sync/FreeSync.");
    {
      const bool tearing = settings_.GetBool(kTearingSetting, true);
      if (int i = ui.Segmented("vsync", {"Off", "On"}, tearing ? 0 : 1); i >= 0) {
        for (std::string_view key : kVsyncOffSettings) {
          settings_.SetBool(key, i == 0);
        }
      }
    }
    ui.Row(kPresentationLabel, kPresentationHelp);
    {
      const bool letterbox = settings_.GetBool(kLetterboxSetting, true);
      if (int i = ui.Segmented("presentation", {"Letterbox", "Stretch"}, LetterboxSegment(letterbox)); i >= 0) {
        settings_.SetBool(kLetterboxSetting, LetterboxFromSegment(i));
      }
    }
  }

  const MonitorInfo* SelectedMonitor() const {
    const int index = settings_.GetInt("monitor", 0);
    if (index >= 1 && index <= int(monitors_.size())) {
      return &monitors_[size_t(index - 1)];
    }
    for (const MonitorInfo& m : monitors_) {
      if (m.primary) {
        return &m;
      }
    }
    return monitors_.empty() ? nullptr : &monitors_.front();
  }

  AspectRatio SelectedAspectRatio() const {
    return ParseAspectRatio(settings_.Get("crackdown_aspect_ratio", "16:9"));
  }

  // Monitors come and go while the launcher is open, and the Display page lists them.
  void RefreshMonitors() {
    const double now = ImGui::GetTime();
    if (now - monitors_listed_at_ < 1.0) {
      return;
    }
    monitors_listed_at_ = now;
    if (std::vector<MonitorInfo> monitors = ListMonitors(); !monitors.empty()) {
      monitors_ = std::move(monitors);
    }
  }

  // Whether a Window size and the window frame fit the display's work area. Sizes are physical pixels.
  static bool WindowSizeFits(int width, int height, const MonitorInfo* monitor) {
    if (!monitor || monitor->work_width <= 0 || monitor->work_height <= 0) {
      return true;
    }
    return ClientFitsWorkArea({width, height}, PhysicalWorkArea(*monitor), WindowFrameSize(*monitor));
  }

  // The largest Window size of the format's shape that fits the display; for Auto, the whole work area.
  static std::optional<WindowSize> FitToDisplaySize(AspectRatio aspect, const MonitorInfo* monitor) {
    if (!monitor || monitor->work_width <= 0 || monitor->work_height <= 0) {
      return std::nullopt;
    }
    const DpiWindowSize work = PhysicalWorkArea(*monitor);
    const DpiWindowSize frame = WindowFrameSize(*monitor);
    const AspectRatioInfo& info = InfoFor(aspect);
    const DpiWindowSize shape = aspect == AspectRatio::kAuto
                                    ? DpiWindowSize{work.width - frame.width, work.height - frame.height}
                                    : DpiWindowSize{info.ratio_x * 10000, info.ratio_y * 10000};
    const DpiWindowSize fit = FitClientToWorkArea(shape, work, frame);
    if (!ClientFitsWorkArea(fit, work, frame)) {
      return std::nullopt;
    }
    return WindowSize{fit.width & ~1, fit.height & ~1};
  }

  // The shape Auto takes from the pending settings: the monitor in Borderless Fullscreen, else the Window size.
  WindowSize PendingAutoShape() const {
    const MonitorInfo* monitor = SelectedMonitor();
    return AutoAspectShape(settings_.GetBool(kFullscreenKey, false),
                           monitor ? WindowSize{monitor->width, monitor->height} : WindowSize{},
                           {settings_.GetInt("window_width", 0), settings_.GetInt("window_height", 0)});
  }

  void SelectWindowSizeForAspect() {
    const MonitorInfo* monitor = SelectedMonitor();
    const WindowSize current{settings_.GetInt("window_width", 0), settings_.GetInt("window_height", 0)};
    WindowSize chosen = WindowSizeForAspect(SelectedAspectRatio(), current, [monitor](WindowSize size) {
      return WindowSizeFits(size.width, size.height, monitor);
    });
    if (chosen.width != current.width || chosen.height != current.height) {
      if (!WindowSizeFits(chosen.width, chosen.height, monitor)) {
        chosen = FitToDisplaySize(SelectedAspectRatio(), monitor).value_or(chosen);
      }
    }
    if (chosen.width != current.width || chosen.height != current.height) {
      settings_.SetInt("window_width", chosen.width);
      settings_.SetInt("window_height", chosen.height);
    }
  }

  // window_width/height are the client area in physical pixels, the size the screen shows.
  void WindowSizeCombo() {
    const int width = settings_.GetInt("window_width", 0);
    const int height = settings_.GetInt("window_height", 0);
    const AspectRatio aspect = SelectedAspectRatio();
    const MonitorInfo* monitor = SelectedMonitor();
    const bool has_size = width > 0 && height > 0;
    std::string preview = has_size ? Size(width, height) : std::string(Tr("Default"));
    if (has_size && !WindowSizeFits(width, height, monitor)) {
      preview += "   " + std::string(Tr("(shrunk to fit the monitor)"));
    }
    if (ImGui::BeginCombo("##window_size", preview.c_str())) {
      bool listed_current = false;
      for (const AspectWindowSize& size : kWindowSizes) {
        if (aspect != AspectRatio::kAuto && size.aspect != aspect) {
          continue;
        }
        const bool current = size.width == width && size.height == height;
        listed_current |= current;
        if (!current && !WindowSizeFits(size.width, size.height, monitor)) {
          continue;
        }
        if (ImGui::Selectable(Size(size.width, size.height).c_str(), current) && !current) {
          settings_.SetInt("window_width", size.width);
          settings_.SetInt("window_height", size.height);
        }
      }
      if (const std::optional<WindowSize> fit = FitToDisplaySize(aspect, monitor)) {
        const bool current = fit->width == width && fit->height == height;
        listed_current |= current;
        const std::string text = std::string(Tr("Fit to monitor")) + "   " + Size(fit->width, fit->height);
        if (ImGui::Selectable(text.c_str(), current) && !current) {
          settings_.SetInt("window_width", fit->width);
          settings_.SetInt("window_height", fit->height);
        }
      }
      if (has_size && !listed_current) {
        ImGui::Selectable((Size(width, height) + "   " + Tr("(custom)")).c_str(), true);
      }
      ImGui::EndCombo();
    }
  }

  void MonitorCombo() {
    const int current = settings_.GetInt("monitor", 0);
    auto label = [this](int index) {
      if (index <= 0) {
        return std::string(Tr("Default"));
      }
      const std::string number = std::to_string(index);
      if (index > int(monitors_.size())) {
        return TrFormat("Display %s (not connected)", {number});
      }
      const MonitorInfo& m = monitors_[size_t(index - 1)];
      return TrFormat(m.primary ? "Display %s (primary)" : "Display %s", {number}) + "   " + Size(m.width, m.height);
    };
    if (ImGui::BeginCombo("##monitor", label(current).c_str())) {
      for (int i = 1; i <= int(monitors_.size()); ++i) {
        if (ImGui::Selectable(label(i).c_str(), i == current) && i != current) {
          settings_.SetInt("monitor", i);
        }
      }
      ImGui::EndCombo();
    }
  }

  void FieldOfViewRow(trg::Ui& ui) {
    ui.Row("Field of View",
           "How much of the scene the game camera shows. 70\xC2\xB0 is the original view, measured across a 4:3 picture; "
           "wider aspect ratios add to the sides on top of it. Aiming, sniper and vehicle views keep their zoom, and "
           "cinematics keep the original framing. Higher values draw more of the city and can lower the frame rate.");
    int degrees = ui.settings().GetInt(fov::kSetting, fov::kOriginalDegrees);
    const bool original = degrees == fov::kOriginalDegrees;
    const char* reset = Tr("Original (70\xC2\xB0)");
    const ImGuiStyle& style = ImGui::GetStyle();
    const float reset_width = ImGui::CalcTextSize(reset).x + style.FramePadding.x * 2.0f;
    ImGui::PushID(fov::kSetting);
    ImGui::SetNextItemWidth(std::max(1.0f, ImGui::GetContentRegionAvail().x - reset_width - style.ItemSpacing.x));
    if (ImGui::SliderInt("##slider", &degrees, fov::kMinDegrees, fov::kMaxDegrees, "%d\xC2\xB0",
                         ImGuiSliderFlags_AlwaysClamp)) {
      ui.settings().SetInt(fov::kSetting, degrees);
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(original);
    if (ImGui::Button(reset)) {
      ui.settings().SetInt(fov::kSetting, fov::kOriginalDegrees);
    }
    ImGui::EndDisabled();
    ImGui::PopID();
  }

  void PageGraphics(trg::Ui& ui) {
    const HardwareCacheSnapshot hw = hardware_cache_.Snapshot();
    if (hw.loading && !hw.has_valid_data) {
      ui.Info("Graphics card", "Detecting graphics hardware...");
    } else if (hw.has_valid_data && !cached_adapter_options_.empty()) {
      const EffectiveGpuSelection gpu =
          ResolveEffectiveGpu(settings_.Get("crackdown_graphics_adapter"), graphics_adapters_);
      const std::string fallback_value = gpu.effective_index ? std::to_string(*gpu.effective_index) : std::string("0");
      ui.Combo("Graphics card", "Selects which GPU renders the game and restarts the game window.",
               "crackdown_graphics_adapter", fallback_value.c_str(), cached_adapter_options_);
      if (gpu.fallback_active && !gpu.effective_name.empty()) {
        const std::string note = TrFormat("Configured GPU (%s) is unavailable; using %s until you select another card.",
                                          {gpu.configured, gpu.effective_name});
        ui.Help(note.c_str());
      }
    } else if (hw.state == HardwareCacheState::kRefreshFailed || hw.state == HardwareCacheState::kConfirmedUnavailable) {
      if (ui.ButtonRow("Graphics card", "Could not detect a compatible GPU adapter.", "Retry detection")) {
        StartHardwareDiscovery();
      }
    }
    const AspectRatio aspect = SelectedAspectRatio();
    const WindowSize auto_shape = aspect == AspectRatio::kAuto ? PendingAutoShape() : WindowSize{};
    const int canvas_width = CanvasWidth(aspect, auto_shape);
    if (!cached_render_res_valid_ || cached_render_res_aspect_ != aspect ||
        cached_render_res_canvas_width_ != canvas_width) {
      cached_render_res_aspect_ = aspect;
      cached_render_res_canvas_width_ = canvas_width;
      cached_render_res_options_ = RenderResolutionOptions(aspect, auto_shape);
      cached_render_res_valid_ = true;
    }
    ui.Combo("Render resolution",
             "Draws the game at a multiple of its own picture, then scales it to the window. Higher is sharper and "
             "costs more GPU time. Window size is separate.",
             "resolution_scale", "1", cached_render_res_options_);
    ui.Combo("Internal render resolution",
             "Renders the game internally at a lower resolution, then scales it to the selected render resolution. "
             "Lower values improve GPU performance but reduce image sharpness.",
             "internal_render_scale", "100",
             {{"100", "100% Native"}, {"75", "75% Performance"}, {"50", "50% Low-end"}});
    FieldOfViewRow(ui);
    ui.Choice("Anti-aliasing", "Smooths jagged edges after the frame is drawn. Extreme is softer but cleaner.",
              "swap_post_effect", "none", {{"none", "Off"}, {"fxaa", "FXAA"}, {"fxaa_extreme", "FXAA Extreme"}});
    ui.Combo("Multisampling",
             "Disable multisampling for better performance, use the original 2x MSAA, or select 4x MSAA for "
             "compatibility.",
             kMultisamplingSetting, "2x",
             {{"off", "Off"}, {"2x", "2\xC3\x97 MSAA"}, {"4x", "4\xC3\x97 MSAA (Compatibility)"}});
    ui.Choice("Texture filtering",
              "Anisotropic filtering keeps textures sharp at oblique angles. Game leaves it to the game.",
              "anisotropic_override", "3",
              {{"-1", "Game"},
               {"0", "Off"},
               {"2", "2\xC3\x97"},
               {"3", "4\xC3\x97"},
               {"4", "8\xC3\x97"},
               {"5", "16\xC3\x97"}},
              6);
    ui.Toggle("Sharp HUD text",
              "Redraws the game's text in Arial at the render resolution. Off enlarges the game's own lettering.",
              "crackdown_sharp_hud_text", true, "Off", "On");
  }

  void PageGameplay(trg::Ui& ui) {
    if (ui.Combo(kLanguageLabel, kLanguageHelp, kLanguageSetting, kDefaultLanguage, cached_game_languages_)) {
      ApplyLanguageIfChanged();
    }
    ui.Row("Player name",
           "Name shown for your local Xbox profile (up to 15 bytes). Leave empty for User.");
    const std::string saved_name = ui.settings().Get(kLocalPlayerNameKey, "");
    char name_buf[32]{};
    const size_t copy_len = std::min(saved_name.size(), sizeof(name_buf) - 1);
    std::memcpy(name_buf, saved_name.data(), copy_len);
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::InputText("##local_player_name", name_buf, sizeof(name_buf))) {
      const std::string accepted = AcceptPlayerNameEdit(saved_name, name_buf);
      if (accepted != saved_name) {
        ui.settings().Set(kLocalPlayerNameKey, accepted);
      }
    }
    ui.Toggle("Skip intro", "Start directly at the title screen", "crackdown_skip_intro", false, "Off", "On");
    ui.Toggle("Free Aim", "Disable automatic target lock-on while aiming.", free_aim::kSetting, false, "Off", "On");
    ui.Combo("Frame rate",
             "The most frames per second the game draws. Game speed stays the same at every rate; 30 is the "
             "console's own timing.",
             "crackdown_frame_rate", "60", cached_frame_rate_options_);
    ui.Toggle("Frame counter", "Shows the game's frame rate and frame time in the corner. F2 toggles it while playing.",
              "crackdown_show_frame_counter", false, "Hidden", "Shown");
    ui.Toggle("Frame rate in title", "Shows the game's frame rate in the window title: Crackdown Recompiled | FPS: 60.00",
              "crackdown_show_fps", true, "Off", "On");
    ui.Toggle("Render resolution in title", "Shows the game's render resolution in the window title",
              "crackdown_show_render_resolution", false, "Off", "On");
  }

  static std::vector<trg::Option> CheatOptions(cheats::Kind kind, std::span<const int> values) {
    std::vector<trg::Option> options;
    for (const int value : values) {
      options.push_back({std::to_string(value), cheats::ValueLabel(kind, value)});
    }
    return options;
  }

  static std::vector<trg::Option> MultiplierOptions(std::span<const int> values) {
    return CheatOptions(cheats::Kind::Multiplier, values);
  }

  void PageCheats(trg::Ui& ui) {
    if (OnlinePlayOn()) {
      ui.Paragraph(cheats::kOnlineLockoutText);
      return;
    }
    ui.Paragraph("Cheats start with these values. F10 in the game changes them for that session only.");
    ui.Heading("PLAYER");
    ui.Toggle("Infinite Health", "Your character takes no damage.", "cheat_infinite_health", false, "Off", "On");
    ui.Combo("Movement Speed", "How much faster your character moves on foot.", "cheat_movement_speed", "0",
             MultiplierOptions(cheats::kMovementValues));
    ui.Combo("Jump Height", "How much higher your character jumps.", "cheat_jump_height", "0",
             MultiplierOptions(cheats::kJumpValues));
    ui.Toggle("No Fall Damage", "Falling does not hurt your character.", "cheat_no_fall_damage", false, "Off", "On");
    ui.Heading("WEAPONS");
    ui.Toggle("Infinite Ammo", "Weapons never run out of ammunition.", "cheat_infinite_ammo", false, "Off", "On");
    ui.Toggle("Infinite Grenades", "Grenades never run out.", "cheat_infinite_grenades", false, "Off", "On");
    ui.Heading("VEHICLE");
    ui.Toggle("Infinite Vehicle Health", "The vehicle you drive takes no damage.", "cheat_infinite_vehicle_health",
              false, "Off", "On");
    ui.Combo("Vehicle Speed", "How much faster the vehicle you drive goes.", "cheat_vehicle_speed", "0",
             MultiplierOptions(cheats::kVehicleValues));
    ui.Heading("MAP");
    ui.Combo("Agility Orbs on Map", "Marks uncollected agility orbs on the minimap, and on the pause menu's map too "
             "if you choose.", "cheat_agility_orbs_on_map", "0", CheatOptions(cheats::Kind::MapDisplay, cheats::kMapValues));
    ui.Combo("Hidden Orbs on Map", "Marks uncollected hidden orbs on the minimap, and on the pause menu's map too if "
             "you choose.", "cheat_hidden_orbs_on_map", "0", CheatOptions(cheats::Kind::MapDisplay, cheats::kMapValues));
  }

  void PageControls(trg::Ui& ui) {
    ui.Info("Controller", "Automatic: Xbox, PlayStation and SDL-compatible controllers work without setup.");
    if (ui.Choice("Button prompts",
                  "Button labels shown in runtime overlays. Auto follows the active controller.",
                  "crackdown_button_prompts", "auto",
                  {{"auto", "Auto"}, {"xbox", "Xbox"}, {"playstation", "PlayStation"}})) {
      SetButtonPromptPreference(ParseButtonPromptPreference(ui.settings().Get("crackdown_button_prompts", "auto")));
    }
    ui.Toggle("Keyboard and mouse", "Use keyboard and mouse for gameplay controls together with the controller.",
              "mnk_mode", false, "Off", "On");
    ImGui::BeginDisabled(!ui.settings().GetBool("mnk_mode", false));
    ui.SliderFloat("Mouse sensitivity", "How fast the mouse turns the camera.", "mnk_sensitivity",
                   float(mouse_look::kDefaultSensitivity), float(mouse_look::kMinSensitivity),
                   float(mouse_look::kMaxSensitivity), "%.2fx");
    ImGui::EndDisabled();
    if (ui.ConfirmRow("Keyboard and mouse defaults",
                      "Restores the default keyboard controls and mouse sensitivity.", "Reset to defaults",
                      "Put the keyboard controls and mouse sensitivity back to their defaults?", "Reset")) {
      ResetKeyboardAndMouseDefaults(ui.settings());
      ui.SetStatus("Keyboard and mouse controls reset to defaults.");
    }
    const bool keyboard = ui.settings().GetBool("mnk_mode", false);
    if (ui.Section("Keyboard controls", true)) {
      ui.Help("Each action takes several inputs. Click one to replace it, or add another.");
      ImGui::BeginDisabled(!keyboard);
      BindingRows(ui, kKeyboardActions);
      BindingRows(ui, kGameplayActions);
      ui.EndRows();
      ImGui::EndDisabled();
    }
    if (ui.Section("Vehicle controls", true)) {
      ImGui::BeginDisabled(!keyboard);
      ui.Toggle("PC-style driving",
                "While you drive, the keys below only drive and stop doing anything else. Controllers do not change.",
                kPcDrivingSetting, false, "Off", "On");
      ImGui::BeginDisabled(!ui.settings().GetBool(kPcDrivingSetting, false));
      BindingRows(ui, kDrivingActions);
      ui.EndRows();
      ImGui::EndDisabled();
      ImGui::EndDisabled();
    }
    ui.EndRows();
    binding_editor_.DrawCapture(ui);
  }

  void BindingRows(trg::Ui& ui, std::span<const KeyboardAction> actions) {
    for (const KeyboardAction& action : actions) {
      binding_editor_.Row(ui, action, action.hint);
    }
  }

  std::vector<std::filesystem::path> LocalSanitizeRoots() const {
    return {PortFolder(), paths_.game_dir, paths_.user_dir, paths_.logs_dir};
  }

  BugReportFacts CurrentBugReportFacts() const {
    BugReportFacts facts;
    facts.port_version = CRACKDOWN_PORT_VERSION;
    facts.build_config = CRACKDOWN_BUILD_CONFIG;
    facts.game_build = RunningBuild() == content::GuestBuild::kTitleUpdate6
                           ? "Xbox 360 (4D5307DC) - Title Update 6"
                           : "Xbox 360 (4D5307DC) - Original (TU0)";
    facts.platform = OsDescription();
    facts.libraries = "ReXGlue SDK " REXGLUE_VERSION_STRING " / TRG Launcher " CRACKDOWN_TRG_VERSION;
    return facts;
  }

  void RefreshBugReportLogs(bool newest = false) {
    if (bug_log_scan_) return;
    const auto chosen = selected_bug_log_ < 0 ? std::filesystem::path{} : bug_logs_[size_t(selected_bug_log_)].path;
    bug_log_scan_ = std::make_shared<BugLogScan>();
    bug_log_scan_->chosen = newest ? std::filesystem::path{} : chosen;
    bug_log_worker_ = std::jthread([scan = bug_log_scan_, folder = paths_.logs_dir, active = ActiveLogFile()] {
      scan->logs = DiscoverBugReportLogs(folder, active);
      scan->done.store(true, std::memory_order_release);
    });
  }

  void CollectBugLogScan() {
    if (!bug_log_scan_ || !bug_log_scan_->done.load(std::memory_order_acquire)) return;
    const auto scan = std::move(bug_log_scan_);
    bug_logs_ = std::move(scan->logs);
    const auto kept = std::find_if(bug_logs_.begin(), bug_logs_.end(), [&](const auto& log) {
      return log.path == scan->chosen;
    });
    selected_bug_log_ = bug_logs_.empty() ? -1 : kept == bug_logs_.end()
        ? static_cast<int>(DefaultBugReportLog(bug_logs_))
        : static_cast<int>(kept - bug_logs_.begin());
    if (kept == bug_logs_.end()) {
      bug_attach_dump_ = false;
      ForgetBugPreview();
    }
    bug_logs_loaded_ = true;
  }

  std::string BugReportBaseUrl() const {
    const std::string configured = settings_.Get(kBugReportUrlSetting, "");
#if defined(_WIN32)
    char* value = nullptr;
    size_t size = 0;
    const auto error = _dupenv_s(&value, &size, "CRACKDOWN_BUG_REPORT_URL");
    const std::unique_ptr<char, decltype(&std::free)> env(value, &std::free);
    const char* override_url = error == 0 ? env.get() : nullptr;
#else
    const char* override_url = std::getenv("CRACKDOWN_BUG_REPORT_URL");
#endif
    return ResolveBugReportEndpoint(override_url && *override_url ? override_url : configured);
  }

  void EnsureBugHistory() {
    if (!bug_history_) {
      bug_history_ = std::make_unique<BugReportHistory>(paths_.user_dir / "bug_reports.json");
      bug_history_->Load();
      UpdateBugNotifications();
    }
  }

  static std::string BugReportCleanText(std::string text) {
    std::string out;
    out.reserve(text.size());
    for (const char ch : text) {
      const unsigned char c = static_cast<unsigned char>(ch);
      if (c == '\n' || c == '\t' || c >= 0x20) {
        out.push_back(ch);
      }
    }
    return out;
  }

  std::string FinalizeLogText(std::string text, bool* clipped) const {
    text = RedactSensitiveText(BugReportCleanText(std::move(text)));
    if (clipped) {
      *clipped = text.size() > kBugReportLogMaxBytes;
    }
    if (text.size() > kBugReportLogMaxBytes) {
      text.resize(kBugReportLogMaxBytes);
    }
    return text;
  }

  // Hang blocks go first: the size limit cuts the end of the text, and a hang stack is useless when shortened.
  std::string LogTextWithHangBlocks(const std::filesystem::path& log, const std::string& diagnostic) const {
    std::string text = ReadHangReportBlocks(log, LocalSanitizeRoots());
    text += diagnostic.empty() ? ReadSanitizedLogTail(log, LocalSanitizeRoots()) : diagnostic;
    return text;
  }

  std::string BugReportLogText(bool* clipped) const {
    std::string text;
    if (selected_bug_log_ >= 0 && selected_bug_log_ < int(bug_logs_.size())) {
      const std::filesystem::path& log = bug_logs_[size_t(selected_bug_log_)].path;
      const std::string diagnostic = ReadLatestDiagnosticBlock(log, LocalSanitizeRoots());
      text = LogTextWithHangBlocks(log, diagnostic);
    }
    return FinalizeLogText(std::move(text), clipped);
  }

  std::optional<std::filesystem::path> BugReportDumpForSelectedLog() const {
    if (selected_bug_log_ < 0 || selected_bug_log_ >= int(bug_logs_.size())) {
      return std::nullopt;
    }
    const std::filesystem::path& log = bug_logs_[size_t(selected_bug_log_)].path;
    for (int attempt = 1; attempt <= 3; ++attempt) {
      const std::filesystem::path dump = CrashDumpPathForLog(log, attempt);
      if (ValidateCrashDumpForLog(log, dump).ok) {
        return dump;
      }
    }
    return std::nullopt;
  }

  BugReportPayload BuildBugPayload() const {
    BugReportPayload payload;
    payload.description = bug_description_;
    payload.launcher_version = cached_bug_facts_.port_version;
    payload.game_build = cached_bug_facts_.game_build;
    if (game_files_ == GameFiles::kReady) {
      payload.title_id = std::format("{:08X}", content::kTitleId);
      payload.media_id = std::format("{:08X}", content::kMediaId);
    } else if (game_files_ == GameFiles::kUnsupported) {
      payload.game_build = "Unsupported Xbox 360 build";
    } else {
      payload.game_build.clear();
    }
    payload.runtime = "ReXGlue SDK " REXGLUE_VERSION_STRING " (" CRACKDOWN_BUILD_CONFIG ")";
    payload.operating_system = cached_bug_facts_.platform;
    if (selected_bug_log_ >= 0 && selected_bug_log_ < int(bug_logs_.size())) {
      payload.log_file = bug_logs_[size_t(selected_bug_log_)].name;
    }
    payload.log_text = BugReportLogText(&payload.log_clipped);
    if (bug_attach_dump_) {
      const std::optional<std::filesystem::path> dump = BugReportDumpForSelectedLog();
      if (dump) {
        const CrashDumpCheck check = ValidateCrashDumpForLog(bug_logs_[size_t(selected_bug_log_)].path, *dump);
        payload.has_dump = true;
        payload.dump_file = dump->filename().string();
        payload.dump_bytes = check.bytes;
      }
    }
    return payload;
  }

  BugReportPayload BugPayloadForReport(const TrackedBugReport& report) const {
    BugReportPayload payload;
    payload.description = report.description;
    payload.launcher_version = report.launcher_version;
    payload.game_build = report.game_build;
    payload.title_id = report.title_id;
    payload.media_id = report.media_id;
    payload.runtime = report.runtime;
    payload.operating_system = report.operating_system;
    payload.log_file = report.log_file;
    payload.client_key = report.client_key;
    payload.receipt = report.receipt;
    payload.has_dump = report.has_dump;
    payload.dump_file = report.dump_file;
    payload.dump_bytes = report.dump_bytes;
    std::string text;
    if (!report.log_file.empty()) {
      const std::filesystem::path log = paths_.logs_dir / report.log_file;
      const std::string diagnostic = ReadLatestDiagnosticBlock(log, LocalSanitizeRoots());
      text = LogTextWithHangBlocks(log, diagnostic);
    }
    payload.log_text = FinalizeLogText(std::move(text), &payload.log_clipped);
    return payload;
  }

  void StartBugSubmit(std::string_view retry_key = {}) {
    if (bug_submit_ || bug_dump_) return;
    EnsureBugHistory();
    const std::string url = BugReportBaseUrl();
    if (url.empty()) {
      ui_status_ = "config";
      return;
    }
    TrackedBugReport pending;
    bool have_pending = false;
    for (const TrackedBugReport& report : bug_history_->reports_const()) {
      if (report.status == "sending" && report.client_key == retry_key && !retry_key.empty()) { pending = report; have_pending = true; break; }
    }
    if (!retry_key.empty() && !have_pending) return;
    BugReportPayload payload;
    if (have_pending) {
      payload = BugPayloadForReport(pending);
    } else {
      if (!AcceptBugDraft()) return;
      payload = bug_preview_ ? *bug_preview_ : BuildBugPayload();
      if (payload.log_text.empty()) {
        bug_draft_problem_ = "log_read";
        return;
      }
      const auto& reports = bug_history_->reports_const();
      const auto retry = std::ranges::find_if(reports, [&](const auto& report) {
        return report.status == "sending" && !report.client_key.empty() &&
               report.description == payload.description && report.log_file == payload.log_file &&
               report.dump_file == payload.dump_file;
      });
      if (retry != reports.end()) {
        StartBugSubmit(retry->client_key);
        return;
      }
      payload.client_key = GenerateBugReportClientKey();
      payload.receipt = GenerateBugReportReceipt();
      pending.description = payload.description;
      pending.launcher_version = payload.launcher_version;
      pending.game_build = payload.game_build;
      pending.title_id = payload.title_id;
      pending.media_id = payload.media_id;
      pending.runtime = payload.runtime;
      pending.operating_system = payload.operating_system;
      pending.log_file = payload.log_file;
      pending.client_key = payload.client_key;
      pending.receipt = payload.receipt;
      pending.ticket = "pending-" + payload.client_key;
      pending.submitted_at = std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::system_clock::now().time_since_epoch()).count();
      pending.status = "sending";
      pending.has_dump = payload.has_dump;
      pending.dump_file = payload.dump_file;
      pending.dump_bytes = payload.dump_bytes;
      bug_history_->Upsert(pending);
      if (!bug_history_->Save()) {
        bug_history_->Remove(pending.ticket);
        ui_status_ = "history_save_failed";
        return;
      }
    }
    const std::string json = BuildBugReportJson(payload);
    bug_result_ticket_.clear();
    ui_status_.clear();
    auto task = std::make_shared<BugSubmitTask>();
    bug_submit_ = task;
    bug_submit_worker_ = std::jthread([task, url, json, payload](std::stop_token stop) {
      if (stop.stop_requested()) return;
      std::string error;
      const HttpResponse response = HttpPost(url + "/v1/reports", json, {{"Content-Type", "application/json"}}, 15000, &error);
      if (response.status == 0) {
        task->error = error.empty() ? "unreachable" : error;
        task->done.store(true, std::memory_order_release);
        return;
      }
      if (response.status == 201) {
        if (auto report = ParseBugReportSubmission(response.body, payload)) {
          task->report = std::move(*report);
          task->ok = true;
        }
      }
      if (!task->ok) {
        const auto root = trg::update::json::Parse(response.body);
        task->error = [&] { const auto* v = root ? root->Find("error") : nullptr; return v && v->IsString() ? v->AsString() : std::string(); }();
        if (task->error.empty()) {
          task->error = "http_" + std::to_string(response.status);
        }
      }
      task->done.store(true, std::memory_order_release);
    });
  }

  void StartBugStatus() {
    if (bug_status_ || bug_feedback_) return;
    EnsureBugHistory();
    std::vector<std::pair<std::string, std::string>> claims;
    for (const TrackedBugReport& report : bug_history_->reports_const()) {
      if (report.status != "sending" && !report.receipt.empty() && !report.ticket.empty()) {
        claims.emplace_back(report.ticket, report.receipt);
      }
    }
    if (claims.empty()) {
      return;
    }
    const std::string url = BugReportBaseUrl();
    if (url.empty()) {
      return;
    }
    std::string json = "{\"reports\":[";
    for (size_t i = 0; i < claims.size(); ++i) {
      if (i) json += ",";
      json += "{\"ticket\":\"" + claims[i].first + "\",\"receipt\":\"" + claims[i].second + "\"}";
    }
    json += "]}";
    auto task = std::make_shared<BugStatusTask>();
    bug_status_ = task;
    bug_status_worker_ = std::jthread([task, url, json](std::stop_token stop) {
      if (stop.stop_requested()) return;
      std::string error;
      const HttpResponse response = HttpPost(url + "/v1/reports/status", json, {{"Content-Type", "application/json"}}, 15000, &error);
      if (response.status == 0) {
        task->done.store(true, std::memory_order_release);
        return;
      }
      std::string parse_error;
      const std::optional<trg::update::json::Value> root = trg::update::json::Parse(response.body, &parse_error);
      if (response.status == 200 && root && root->IsObject()) {
        const trg::update::json::Value* list = root->Find("reports");
        if (list && list->IsArray()) {
          for (const trg::update::json::Value& item : list->AsArray()) {
            if (!item.IsObject()) continue;
            TrackedBugReport update;
            const auto* ticket = item.Find("ticket");
            update.ticket = ticket && ticket->IsString() ? ticket->AsString() : std::string();
            const auto* status = item.Find("status");
            update.status = status && status->IsString() ? status->AsString() : "new";
            const auto* at = item.Find("status_updated_at");
            update.status_updated_at = at && at->IsNumber() ? static_cast<int64_t>(at->AsNumber()) : 0;
            const auto* fixed = item.Find("fixed_version");
            update.fixed_version = fixed && fixed->IsString() ? fixed->AsString() : std::string();
            const auto* message = item.Find("player_message");
            update.player_message = message && message->IsString() ? message->AsString() : std::string();
            const auto* feedback = item.Find("test_feedback");
            update.test_feedback = feedback && feedback->IsString() ? feedback->AsString() : std::string();
            const auto* revision = item.Find("test_feedback_revision");
            update.test_feedback_revision = revision && revision->IsNumber() ? static_cast<int64_t>(revision->AsNumber()) : 0;
            const auto* dump = item.Find("dump_status");
            update.dump_status = dump && dump->IsString() ? dump->AsString() : std::string();
            if (!update.ticket.empty()) task->reports.push_back(std::move(update));
          }
        }
        task->ok = true;
      }
      task->done.store(true, std::memory_order_release);
    });
  }

  void StartBugFeedback(const std::string& ticket, const std::string& result) {
    if (bug_feedback_) return;
    EnsureBugHistory();
    const TrackedBugReport* found = nullptr;
    for (const TrackedBugReport& report : bug_history_->reports_const()) {
      if (report.ticket == ticket) { found = &report; break; }
    }
    if (!found || found->receipt.empty()) {
      return;
    }
    const std::string url = BugReportBaseUrl();
    if (url.empty()) {
      return;
    }
    const int64_t revision = found->status_updated_at;
    std::string json = "{\"ticket\":\"" + ticket + "\",\"receipt\":\"" + found->receipt + "\",\"revision\":" +
                       std::to_string(revision) + ",\"result\":\"" + result + "\",\"launcher_version\":\"" +
                       cached_bug_facts_.port_version + "\",\"game_build\":\"" + cached_bug_facts_.game_build + "\"}";
    auto task = std::make_shared<BugFeedbackTask>();
    task->ticket = ticket;
    bug_feedback_ = task;
    bug_feedback_worker_ = std::jthread([task, url, json](std::stop_token stop) {
      if (stop.stop_requested()) return;
      std::string error;
      const HttpResponse response = HttpPost(url + "/v1/reports/feedback", json, {{"Content-Type", "application/json"}}, 15000, &error);
      if (response.status == 0) {
        task->error = "unreachable";
      } else if (response.status == 200) {
        std::string parse_error;
        const std::optional<trg::update::json::Value> root = trg::update::json::Parse(response.body, &parse_error);
        if (root && root->IsObject()) {
          const auto* feedback = root->Find("test_feedback");
          task->test_feedback = feedback && feedback->IsString() ? feedback->AsString() : std::string();
          const auto* revision_value = root->Find("revision");
          task->revision = revision_value && revision_value->IsNumber() ? static_cast<int64_t>(revision_value->AsNumber()) : 0;
          task->ok = true;
        }
      } else {
        std::string parse_error;
        const std::optional<trg::update::json::Value> root = trg::update::json::Parse(response.body, &parse_error);
        const auto* err = root ? root->Find("error") : nullptr;
        task->error = err && err->IsString() ? err->AsString() : "http_" + std::to_string(response.status);
      }
      task->done.store(true, std::memory_order_release);
    });
  }

  void StartBugRead(const std::string& ticket) {
    if (bug_read_) return;
    EnsureBugHistory();
    const TrackedBugReport* found = nullptr;
    for (const TrackedBugReport& report : bug_history_->reports_const()) {
      if (report.ticket == ticket) { found = &report; break; }
    }
    if (!found || found->receipt.empty()) {
      return;
    }
    const std::string url = BugReportBaseUrl();
    if (url.empty()) {
      return;
    }
    auto task = std::make_shared<BugReadTask>();
    task->ticket = ticket;
    bug_read_ = task;
    bug_read_ticket_ = ticket;
    bug_read_worker_ = std::jthread([task, url, ticket, receipt = found->receipt](std::stop_token stop) {
      if (stop.stop_requested()) return;
      std::string error;
      const std::string json = "{\"ticket\":\"" + ticket + "\",\"receipt\":\"" + receipt + "\"}";
      const HttpResponse response = HttpPost(url + "/v1/reports/read", json, {{"Content-Type", "application/json"}}, 15000, &error);
      if (response.status == 0) {
        task->error = "unreachable";
      } else if (response.status == 404) {
        task->unavailable = true;
        task->ok = true;
      } else if (response.status == 200) {
        std::string parse_error;
        const std::optional<trg::update::json::Value> root = trg::update::json::Parse(response.body, &parse_error);
        const trg::update::json::Value* report = root ? root->Find("report") : nullptr;
        if (report && report->IsObject()) {
          const auto str = [&](const char* key) { const auto* v = report->Find(key); return v && v->IsString() ? v->AsString() : std::string(); };
          BugReportPayload sent;
          sent.description = str("description");
          sent.log_file = str("log_file");
          sent.launcher_version = str("launcher_version");
          sent.game_build = str("game_build");
          sent.title_id = str("title_id");
          sent.media_id = str("media_id");
          sent.runtime = str("runtime");
          sent.operating_system = str("operating_system");
          sent.log_text = str("log_text");
          sent.log_clipped = str("log_clipped") == "yes";
          sent.dump_file = str("dump_file");
          if (const auto* bytes = report->Find("dump_bytes"); bytes && bytes->IsNumber()) {
            sent.dump_bytes = static_cast<uint64_t>(bytes->AsNumber());
            sent.has_dump = !sent.dump_file.empty();
          }
          task->text = BugReportPreviewText(sent);
          task->ok = true;
        }
      }
      task->done.store(true, std::memory_order_release);
    });
  }

  void StartBugDump(const std::string& ticket) {
    if (bug_dump_) return;
    EnsureBugHistory();
    std::filesystem::path dump_path;
    std::string receipt;
    for (const TrackedBugReport& report : bug_history_->reports_const()) {
      if (report.ticket == ticket && report.has_dump) {
        receipt = report.receipt;
        const auto log = paths_.logs_dir / report.log_file;
        const auto candidate = paths_.logs_dir / report.dump_file;
        if (ValidateCrashDumpForLog(log, candidate).ok) {
          dump_path = candidate;
        }
        break;
      }
    }
    if (dump_path.empty() || receipt.empty()) {
      return;
    }
    const std::string url = BugReportBaseUrl();
    if (url.empty()) {
      return;
    }
    auto task = std::make_shared<BugDumpTask>();
    task->ticket = ticket;
    bug_dump_ = task;
    bug_dump_worker_ = std::jthread([task, url, ticket, receipt, dump_path](std::stop_token stop) {
      if (stop.stop_requested()) return;
      const std::string base = "{\"ticket\":\"" + ticket + "\",\"receipt\":\"" + receipt + "\"}";
      std::string error;
      HttpResponse response = HttpPost(url + "/v1/reports/dump", base, {{"Content-Type", "application/json"}}, 15000, &error);
      if (response.status != 200 && response.status != 409) {
        task->error = response.status == 0 ? "unreachable" : "http_" + std::to_string(response.status);
        task->done.store(true, std::memory_order_release);
        return;
      }
      uint64_t offset = 0;
      uint64_t total = 0;
      std::string parse_error;
      const std::optional<trg::update::json::Value> start = trg::update::json::Parse(response.body, &parse_error);
      if (start && start->IsObject()) {
        const auto* stored = start->Find("stored");
        offset = stored && stored->IsNumber() ? static_cast<uint64_t>(stored->AsNumber()) : 0;
        const auto* bytes = start->Find("bytes");
        total = bytes && bytes->IsNumber() ? static_cast<uint64_t>(bytes->AsNumber()) : 0;
        const auto* complete = start->Find("complete");
        if (complete && complete->IsBool() && complete->AsBool()) {
          task->ok = true;
          task->dump_status = "stored";
          task->done.store(true, std::memory_order_release);
          return;
        }
      }
      std::ifstream in(dump_path, std::ios::binary);
      if (!in) {
        task->error = "missing";
        task->done.store(true, std::memory_order_release);
        return;
      }
      in.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
      std::vector<uint8_t> buffer(kBugReportDumpChunkBytes);
      while (offset < total && !stop.stop_requested()) {
        in.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(kBugReportDumpChunkBytes));
        const std::streamsize got = in.gcount();
        if (got <= 0) break;
        const std::string data = Base64Encode(buffer.data(), static_cast<size_t>(got));
        const std::string body = base.substr(0, base.size() - 1) + ",\"offset\":" + std::to_string(offset) + ",\"data\":\"" + data + "\"}";
        response = HttpPost(url + "/v1/reports/dump/chunk", body, {{"Content-Type", "application/json"}}, 20000, &error);
        if (response.status != 200) {
          task->error = response.status == 0 ? "unreachable" : "http_" + std::to_string(response.status);
          task->done.store(true, std::memory_order_release);
          return;
        }
        const std::optional<trg::update::json::Value> chunk = trg::update::json::Parse(response.body, &parse_error);
        const auto* stored = chunk ? chunk->Find("stored") : nullptr;
        offset = stored && stored->IsNumber() ? static_cast<uint64_t>(stored->AsNumber()) : offset + static_cast<uint64_t>(got);
      }
      if (stop.stop_requested()) return;
      response = HttpPost(url + "/v1/reports/dump/end", base, {{"Content-Type", "application/json"}}, 15000, &error);
      if (response.status == 200) {
        task->ok = true;
        task->dump_status = "stored";
      } else if (response.status == 409) {
        task->dump_status = "uploading";
      } else {
        task->error = response.status == 0 ? "unreachable" : "http_" + std::to_string(response.status);
      }
      task->done.store(true, std::memory_order_release);
    });
  }

  void CollectBugTasks() {
    if (bug_submit_ && bug_submit_->done.load(std::memory_order_acquire)) {
      const std::shared_ptr<BugSubmitTask> task = std::move(bug_submit_);
      if (task->ok) {
        EnsureBugHistory();
        bug_history_->Upsert(task->report);
        bug_result_remembered_ = bug_history_->Save();
        bug_result_ticket_ = task->report.ticket;
        bug_description_.clear();
        bug_attach_dump_ = false;
        ForgetBugPreview();
        bug_open_ticket_ = task->report.ticket;
        ui_status_.clear();
        bug_refresh_wanted_ = true;
        if (task->report.has_dump && task->report.dump_status == "uploading") {
          StartBugDump(task->report.ticket);
        }
      } else {
        ui_status_ = task->error.empty() ? "failed" : task->error;
      }
      bug_submit_.reset();
    }
    if (bug_status_ && bug_status_->done.load(std::memory_order_acquire)) {
      const std::shared_ptr<BugStatusTask> task = std::move(bug_status_);
      bug_check_failed_ = !task->ok;
      if (task->ok) {
        EnsureBugHistory();
        bool updates = false;
        for (const TrackedBugReport& update : task->reports) {
          for (TrackedBugReport& report : bug_history_->mutable_reports()) {
            if (report.ticket != update.ticket) continue;
            updates |= ApplyBugReportStatus(report, update);
            break;
          }
        }
        if (updates) {
          bug_has_updates_ = true;
        }
        bug_history_->Save();
      }
      bug_status_.reset();
    }
    if (bug_feedback_ && bug_feedback_->done.load(std::memory_order_acquire)) {
      const std::shared_ptr<BugFeedbackTask> task = std::move(bug_feedback_);
      if (task->ok) {
        EnsureBugHistory();
        for (TrackedBugReport& report : bug_history_->mutable_reports()) {
          if (report.ticket == task->ticket && report.status == "awaiting_player_test") {
            report.test_feedback = task->test_feedback;
            report.test_feedback_revision = task->revision;
            break;
          }
        }
        bug_history_->Save();
        ui_status_ = "feedback_saved";
      } else {
        ui_status_ = task->error.empty() ? "feedback_failed" : task->error;
      }
      bug_feedback_.reset();
    }
    if (bug_read_ && bug_read_->done.load(std::memory_order_acquire)) {
      const std::shared_ptr<BugReadTask> task = std::move(bug_read_);
      if (task->ticket == bug_read_ticket_) {
        bug_read_unavailable_ = task->unavailable;
        bug_read_failed_ = !task->ok;
        bug_read_text_ = task->text;
      }
      bug_read_.reset();
    }
    if (bug_dump_ && bug_dump_->done.load(std::memory_order_acquire)) {
      const std::shared_ptr<BugDumpTask> task = std::move(bug_dump_);
      EnsureBugHistory();
      for (TrackedBugReport& report : bug_history_->mutable_reports()) {
        if (report.ticket == task->ticket) {
          report.dump_status = task->ok ? "stored" : (task->dump_status.empty() ? report.dump_status : task->dump_status);
          break;
        }
      }
      bug_history_->Save();
      if (!task->ok) {
        ui_status_ = task->error.empty() ? "dump_failed" : task->error;
      }
      bug_dump_.reset();
    }
    if (bug_refresh_wanted_ && !bug_status_ && !bug_feedback_) {
      bug_refresh_wanted_ = false;
      StartBugStatus();
    }
  }

  static size_t BugDescriptionChars(const std::string& text) {
    size_t count = 0;
    for (const unsigned char c : text) {
      if ((c & 0xC0) != 0x80) ++count;
    }
    return count;
  }

  void ForgetBugPreview() {
    bug_preview_.reset();
    bug_preview_text_.clear();
    bug_draft_problem_.clear();
  }

  bool AcceptBugDraft() {
    if (!ValidateBugReportDescription(bug_description_, &bug_draft_problem_)) {
      bug_focus_description_ = true;
      return false;
    }
    bug_draft_problem_ = selected_bug_log_ < 0 ? "no_log" : "";
    return bug_draft_problem_.empty();
  }

  static int KeepBugDescriptionShort(ImGuiInputTextCallbackData* data) {
    size_t chars = 0;
    for (int i = 0; i < data->BufTextLen; ++i) {
      if ((static_cast<unsigned char>(data->Buf[i]) & 0xc0) == 0x80) continue;
      if (chars++ == kBugReportDescriptionMaxChars) {
        data->DeleteChars(i, data->BufTextLen - i);
        break;
      }
    }
    return 0;
  }

  void PageBugReport(trg::Ui& ui) {
    CollectBugLogScan();
    if (!bug_logs_loaded_) {
      RefreshBugReportLogs();
      ui.StatusCard(trg::Status::kBusy, Tr("Loading Bug Report..."), Tr("Looking for the game logs."));
      return;
    }
    EnsureBugHistory();
    CollectBugTasks();

    const int frame = ImGui::GetFrameCount();
    if (frame != std::exchange(bug_last_page_frame_, frame) + 1 &&
        std::chrono::steady_clock::now() >= bug_next_status_check_) {
      StartBugStatus();
      bug_next_status_check_ = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    }

    const std::string url = BugReportBaseUrl();
    const bool configured = !url.empty();
    const bool sending = bug_submit_ != nullptr || bug_dump_ != nullptr;

    ImGui::PushStyleColor(ImGuiCol_Text, ui.theme().accent);
    ImGui::TextUnformatted(Tr("No personal user data is intentionally included."));
    ImGui::PopStyleColor();
    ui.Paragraph(Tr("The launcher filters local paths and common secrets from the selected log. Automatic filtering cannot "
                    "catch everything. Use the preview to check what will be sent."));

    if (bug_has_updates_) {
      const bool reply = std::any_of(bug_history_->reports_const().begin(), bug_history_->reports_const().end(),
                                     [](const auto& report) { return report.message_unseen; });
      if (ui.ButtonRow(Tr(reply ? "A report has a new reply" : "A report has an update"),
                       Tr(reply ? "The developer replied to one of your reports."
                                : "Its status changed since you last looked."), Tr("Show"))) {
        bug_open_ticket_.clear();
        for (const TrackedBugReport& report : bug_history_->reports_const()) {
          if (reply ? report.message_unseen : report.unseen) { OpenBugReportDetails(report.ticket); break; }
        }
      }
    }

    ui.EndRows();
    if (std::exchange(bug_scroll_form_, false)) ImGui::SetScrollHereY(0.0f);
    ui.Heading(Tr("1. Report the problem"));
    if (std::exchange(bug_focus_description_, false)) ImGui::SetKeyboardFocusHere();
    ImGui::BeginDisabled(sending);
    bug_description_.resize(kBugReportDescriptionMaxChars * 4 + 1);
    if (report_ui::InputTextKeptOnCancel("##bug_description", bug_description_.data(), bug_description_.size(),
                                  ImVec2(-FLT_MIN, 112.0f * ui.scale()),
                                  ImGuiInputTextFlags_WordWrap | ImGuiInputTextFlags_CallbackEdit,
                                  KeepBugDescriptionShort)) {
      ForgetBugPreview();
    }
    ImGui::EndDisabled();
    bug_description_.resize(std::strlen(bug_description_.c_str()));
    const size_t used = BugDescriptionChars(bug_description_);
    ImGui::PushFont(nullptr, trg::layout::kTextHelp);
    ImGui::TextColored(used >= size_t(kBugReportDescriptionMaxChars) ? ui.theme().warn_dot : ui.theme().dim,
                       "%zu / %d", used, int(kBugReportDescriptionMaxChars));
    if (bug_draft_problem_ == "too_short" || bug_draft_problem_ == "empty") {
      ImGui::SameLine();
      ImGui::TextColored(ui.theme().warn_dot, "%s", Tr("Please describe the problem, minimum 10 characters"));
    }
    ImGui::PopFont();
    ui.Help(Tr("What were you doing, what went wrong, and does it happen every time?"));

    ui.Heading(Tr("2. Choose one game log"));
    if (bug_logs_.empty()) {
      ui.Paragraph(Tr("No game log is available yet, so a report cannot be sent. Start the game once and try again."));
    } else {
      ui.Help(Tr("The newest logs, most recent first. Only the one you choose is sent."));
      ui.EndRows();
      for (int i = 0; i < int(bug_logs_.size()); ++i) {
        const auto& log = bug_logs_[size_t(i)];
        const std::string details = LogDateText(log.written) + " \xC2\xB7 " + LogSizeText(log.bytes);
        ui.RowLeft(log.name.c_str(), details.c_str());
        ImGui::PushFont(nullptr, trg::layout::kTextHelp);
        ImGui::TextColored(ui.theme().accent, "%s", Tr(LogRoleText(log.role)));
        if (log.crashed) {
          ImGui::SameLine(0, ImGui::GetStyle().ItemSpacing.x * 2);
          ImGui::TextColored(ui.theme().warn_dot, "%s", Tr("Crash detected"));
        }
        ImGui::PopFont();
        ui.RowControl();
        ImGui::PushID(i);
        ImGui::BeginDisabled(sending || bug_log_scan_ != nullptr);
        ImGui::AlignTextToFramePadding();
        if (ImGui::RadioButton(Tr("Send this log"), selected_bug_log_ == i) && selected_bug_log_ != i) {
          selected_bug_log_ = i;
          bug_attach_dump_ = false;
          ForgetBugPreview();
        }
        ImGui::EndDisabled();
        ImGui::PopID();
      }
      ui.EndRows();
      const auto& selected = bug_logs_[size_t(selected_bug_log_)];
      if (report_ui::DrawLogFacts(ui, selected)) trg::OpenUrl(Utf8(selected.path));
      const std::optional<std::filesystem::path> dump = BugReportDumpForSelectedLog();
      if (selected.crashed) {
        ImGui::BeginDisabled(sending || !dump);
        if (ImGui::Checkbox(Tr("Attach crash report"), &bug_attach_dump_)) ForgetBugPreview();
        ImGui::EndDisabled();
        ui.Help(dump ? Tr("Includes the crash dump. It holds parts of the game's memory; only the developer can read it.")
                     : Tr("The crash dump of this session cannot be sent, so only the log is."));
      } else {
        bug_attach_dump_ = false;
      }
    }

    ui.Heading(Tr("3. Preview what will be sent"));
    ImGui::BeginDisabled(sending || bug_log_scan_ != nullptr);
    if (ui.ButtonRow(Tr("Preview"), Tr("Shows exactly what will be sent, after the privacy filter."),
                     bug_preview_ ? Tr("Close preview") : Tr("Open preview"))) {
      if (bug_preview_) ForgetBugPreview();
      else if (AcceptBugDraft()) {
        auto payload = BuildBugPayload();
        if (payload.log_text.empty()) bug_draft_problem_ = "log_read";
        else {
          bug_preview_text_ = BugReportPreviewText(payload);
          bug_preview_ = std::move(payload);
        }
      }
    }
    ImGui::EndDisabled();
    ui.EndRows();
    if (bug_draft_problem_ == "no_log" || bug_draft_problem_ == "log_read") {
      ImGui::TextColored(ui.theme().warn_dot, "%s", Tr(bug_draft_problem_ == "no_log"
          ? "There is no game log to send." : "That log could not be read. Choose another one and try again."));
    }
    if (bug_preview_) {
      ImGui::InputTextMultiline("##bug_preview", bug_preview_text_.data(), bug_preview_text_.size() + 1,
                                ImVec2(-FLT_MIN, 300.0f * ui.scale()),
                                ImGuiInputTextFlags_ReadOnly | ImGuiInputTextFlags_WordWrap);
    }

    ui.Heading(Tr("4. Send"));
    if (!configured) {
      ui.Help(Tr("The report service is currently unavailable."));
    }
    ImGui::BeginDisabled(!BugReportSendEnabled(url, sending || bug_log_scan_ != nullptr));
    if (ui.ButtonRow(Tr("Send report"), Tr("Sends the selected log after the privacy filter is applied."),
                     sending ? Tr("Sending...") : Tr("Send report"), true)) {
      StartBugSubmit();
    }
    ImGui::EndDisabled();

    const char* failure = nullptr;
    if (ui_status_ == "config") failure = Tr("The report service is currently unavailable.");
    else if (ui_status_ == "too_short") failure = Tr("The description is too short.");
    else if (ui_status_ == "too_large") failure = Tr("The description is too long.");
    else if (ui_status_ == "empty") failure = Tr("Enter a description first.");
    else if (ui_status_ == "unreachable") failure = Tr("Could not reach the report service. Your draft was kept.");
    else if (ui_status_ == "history_save_failed") failure = Tr("The report could not be saved on this PC. Your draft was kept.");
    else if (!ui_status_.empty() && ui_status_ != "feedback_saved") failure = ui_status_.c_str();
    if (report_ui::DrawSubmissionResult(ui, bug_dump_ != nullptr, bug_submit_ != nullptr,
                                        bug_result_ticket_, failure, bug_result_remembered_)) {
      bug_result_ticket_.clear();
      ui_status_.clear();
    }

    DrawMyBugReports(ui, configured, sending);
  }

  void OpenBugReportDetails(std::string ticket) {
    bug_open_ticket_ = bug_open_ticket_ == ticket ? std::string{} : std::move(ticket);
    bug_read_ticket_.clear();
    bug_read_text_.clear();
    bug_read_unavailable_ = false;
    bug_read_failed_ = false;
    bug_fresh_reply_.clear();
    bug_scroll_details_ = true;
  }

  void DrawMyBugReports(trg::Ui& ui, bool configured, bool sending) {
    using namespace report_ui;
    ui.EndRows();
    const float scale = ui.scale();
    const bool any = !bug_history_->reports_const().empty();
    ImGui::Dummy(ImVec2(0, trg::layout::kSectionGap * scale));
    ImGui::AlignTextToFramePadding();
    ImGui::PushFont(ui.fonts().semibold, trg::layout::kTextSection);
    const char* title = Tr("My reports");
    const float title_width = ImGui::CalcTextSize(title).x;
    ImGui::TextUnformatted(title);
    ImGui::PopFont();
    if (any) {
      const auto& style = ImGui::GetStyle();
      const float width = std::max(ButtonWidth("Refresh"), ButtonWidth("Checking...")) + kRefreshPadding * scale;
      const float room = ImGui::GetContentRegionAvail().x;
      if (room >= title_width + style.ItemSpacing.x + width) ImGui::SameLine(ImGui::GetCursorPosX() + room - width);
      ImGui::BeginDisabled(!configured || sending || bug_status_ != nullptr);
      if (ImGui::Button(Tr(bug_status_ ? "Checking..." : "Refresh"), ImVec2(width, 0))) StartBugStatus();
      ImGui::EndDisabled();
    }
    ui.Help(Tr("Only reports sent from this PC are listed here."));
    if (bug_check_failed_) HelpLine(ui.theme().warn_dot, Tr("Could not check for updates. The last known status is shown."));
    if (!any) {
      ui.Paragraph(Tr("No reports sent from this PC"));
      return;
    }

    std::string toggled, removed, retry;
    for (TrackedBugReport& report : bug_history_->mutable_reports()) {
      const bool online = configured && !sending;
      const bool clicked = DrawTrackedReportRow(ui, report, bug_open_ticket_ == report.ticket, online,
          [&] { DrawBugReportDetails(ui, report, online, toggled, removed); },
          [&] {
            const auto description = ReportPreview(report.description);
            ui.RowLeft(report.ticket.c_str(), description.c_str());
            HelpLine(report.unavailable ? ui.theme().dim : ui.theme().accent, StatusText(report));
            if (report.message_unseen) NewReplyMarker(ui);
            HelpLine(ui.theme().dim, DateText(report.submitted_at));
          });
      if (clicked) {
        if (report.status == "sending") retry = report.client_key;
        else toggled = report.ticket;
      }
    }
    ui.EndRows();
    if (!toggled.empty()) OpenBugReportDetails(toggled);
    if (!removed.empty()) {
      bug_history_->Remove(removed);
      bug_history_->Save();
      OpenBugReportDetails(removed);
    }
    if (!retry.empty()) StartBugSubmit(retry);
  }

  void DrawBugReportDetails(trg::Ui& ui, TrackedBugReport& report, bool online,
                            std::string& toggled, std::string& removed) {
    using namespace report_ui;
    ui.EndRows();
    if (report.message_unseen) bug_fresh_reply_ = report.ticket;
    if (report.message_unseen || report.unseen) {
      report.message_unseen = report.unseen = false;
      bug_history_->Save();
      UpdateBugNotifications();
    }
    const float scale = ui.scale();
    const float pad = kFramePadding * scale;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    ImDrawListSplitter layers;
    layers.Split(draw, 2);
    layers.SetCurrentChannel(draw, 1);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    if (std::exchange(bug_scroll_details_, false)) KeepInView(origin.y, scale);

    ImGuiWindow* window = CurrentWindow();
    const float work_right = window ? window->WorkRect.Max.x : 0.0f;
    const float content_right = window ? window->ContentRegionRect.Max.x : 0.0f;
    ImGui::Dummy(ImVec2(0, pad));
    ImGui::Indent(pad);
    if (window) {
      window->WorkRect.Max.x -= pad;
      window->ContentRegionRect.Max.x -= pad;
    }

    DrawSummary(ui, report, toggled);
    ImGui::Dummy(ImVec2(0, kDetailGap * scale));
    if (report.unavailable) {
      HelpLine(ui.theme().warn_dot, Tr("This report is no longer available online."), true);
    }
    if (!report.player_message.empty()) {
      DrawDeveloperMessage(ui, report.player_message, bug_fresh_reply_ == report.ticket);
      ImGui::Dummy(ImVec2(0, kDetailGap * scale));
    }
    if (!report.unavailable && report.status == "awaiting_player_test") {
      if (report.test_feedback == "fixed") {
        HelpLine(ui.theme().accent, Tr("You confirmed that this issue is fixed"), true);
      } else if (report.test_feedback == "not_fixed") {
        QuestionLabel(ui, "You reported that the issue is still happening");
        HelpLine(ui.theme().dim, Tr("Send a new report with the log of a session where it happened, so the developer gets fresh details."), true);
        if (ImGui::Button(Tr("Send a new report"))) {
          bug_scroll_form_ = true;
          RefreshBugReportLogs(true);
        }
      } else {
        QuestionLabel(ui, "Did this fix the issue?");
        ImGui::BeginDisabled(!online || bug_feedback_ != nullptr || bug_status_ != nullptr);
        if (ImGui::Button(Tr("Yes, fixed"))) StartBugFeedback(report.ticket, "fixed");
        if (ImGui::GetContentRegionAvail().x >= ButtonWidth("No, still happening") + ImGui::GetStyle().ItemSpacing.x) ImGui::SameLine();
        if (ImGui::Button(Tr("No, still happening"))) StartBugFeedback(report.ticket, "not_fixed");
        ImGui::EndDisabled();
        if (bug_feedback_ && bug_feedback_->ticket == report.ticket) HelpLine(ui.theme().dim, Tr("Sending your answer..."));
      }
    }
    DrawFacts(ui, report);
    ImGui::Dummy(ImVec2(0, kDetailGap * scale));
    const bool shown = bug_read_ticket_ == report.ticket;
    ImGui::BeginDisabled(!online || bug_read_ != nullptr || bug_status_ != nullptr);
    if (ImGui::Button(Tr(bug_read_ && shown ? "Loading..." : shown ? "Hide report" : "What was sent"))) {
      bug_read_ticket_ = shown ? std::string{} : report.ticket;
      bug_read_text_.clear();
      bug_read_unavailable_ = false;
      bug_read_failed_ = false;
      if (!shown) StartBugRead(report.ticket);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ConfirmRemoval(ui)) removed = report.ticket;
    HelpLine(ui.theme().dim, Tr("Removes it from this list only. The report stays with the developer."));
    if (bug_read_ticket_ == report.ticket) {
      if (bug_read_failed_) HelpLine(ui.theme().warn_dot, Tr("Could not load the report."));
      if (bug_read_unavailable_) HelpLine(ui.theme().warn_dot, Tr("This report is no longer available online."));
      if (!bug_read_text_.empty()) {
        ImGui::InputTextMultiline("##sent", bug_read_text_.data(), bug_read_text_.size() + 1,
                                  ImVec2(-FLT_MIN, kSentReportHeight * scale),
                                  ImGuiInputTextFlags_ReadOnly | ImGuiInputTextFlags_WordWrap);
      }
    }
    if (report.has_dump && report.dump_status != "stored") {
      ImGui::BeginDisabled(!online || bug_status_ != nullptr);
      if (ui.ButtonRow(Tr("Crash dump"), Tr("Resume the crash dump upload."), Tr("Retry upload"))) StartBugDump(report.ticket);
      ImGui::EndDisabled();
      ui.EndRows();
    }
    ImGui::Dummy(ImVec2(0, pad));
    const float bottom = ImGui::GetItemRectMax().y;
    if (window) {
      window->WorkRect.Max.x = work_right;
      window->ContentRegionRect.Max.x = content_right;
    }
    ImGui::Unindent(pad);
    layers.SetCurrentChannel(draw, 0);
    DrawFrame(ui, origin, ImVec2(origin.x + width, bottom));
    layers.Merge(draw);
  }

  void UpdateBugNotifications() {
    bug_has_updates_ = std::any_of(bug_history_->reports_const().begin(), bug_history_->reports_const().end(),
                                   [](const auto& report) { return report.unseen || report.message_unseen; });
  }

  std::filesystem::path FindLicensesFile() const {
    std::error_code ec;
    const std::filesystem::path exe_dir = rex::platform::GetExecutableFolder();
    const std::filesystem::path candidates[] = {
        exe_dir / "THIRD-PARTY-LICENSES.txt",
        exe_dir / "licenses" / "THIRD-PARTY-LICENSES.txt",
        exe_dir.parent_path() / "share" / "doc" / "crackdown" / "THIRD-PARTY-LICENSES.txt",
        exe_dir.parent_path() / "packaging" / "licenses" / "THIRD-PARTY-LICENSES.txt",
    };
    for (const std::filesystem::path& candidate : candidates) {
      if (std::filesystem::is_regular_file(candidate, ec)) {
        return candidate;
      }
    }
    return {};
  }

  void PageAbout(trg::Ui& ui) {
    ui.SponsorCard(
        "This open source PC port is maintained and developed in my free time. If you enjoy the project and would "
        "like to support its continued development, you can sponsor my work on GitHub.",
        "Support is completely optional and helps support ongoing improvements and future projects.");
    ui.Paragraph(
        "Crackdown for Xbox 360, statically recompiled to run natively on PC with the ReXGlue SDK. No game code or "
        "assets are included: the game runs from your own game files.");
    ui.Spacer(4);
    if (!paths_.game_dir.empty()) {
      ui.FolderRow("Game files", "Where the game data is read from.", "Open game folder", Utf8(paths_.game_dir));
    }
    ui.FolderRow("Saves and settings",
                 paths_.user_data_outcome == UserDataOutcome::kExplicit
                     ? "A folder given with --user_data_root."
                     : "Saves, settings and caches live next to the program. Copy this folder to move them.",
                 "Open user folder", Utf8(paths_.user_dir));
    if (ui.ButtonRow("Settings file", "Your launcher choices, as plain text. Loaded after crackdown.toml.",
                     "Show settings file") &&
        launcher_->Save()) {
      std::error_code ec;
      const bool exists = std::filesystem::exists(paths_.settings_file, ec);
      trg::OpenInFileManager(Utf8(exists ? paths_.settings_file : paths_.user_dir));
    }
    ui.ResetAllRow();
    ui.Heading("Diagnostics");
    if (ui.Toggle("Detailed logging", "Keeps logs for normal sessions. Crash diagnostics are always preserved.",
                  "crackdown_detailed_logging", true)) {
      SetSettingText("crackdown_detailed_logging", settings_.Get("crackdown_detailed_logging", "true"));
      ApplyDetailedLogging();
    }
    if (ui.ButtonRow("Logs folder", "Open the folder containing session and crash logs", "Open logs folder")) {
      OpenLogsFolder();
    }
    ui.Info("Port version", CRACKDOWN_PORT_VERSION);
    ui.Info("Runtime",
            RunningBuild() == content::GuestBuild::kTitleUpdate6
                ? "ReXGlue (" CRACKDOWN_BUILD_CONFIG ")   \xC2\xB7   Xbox 360 4D5307DC (Title Update 6)"
                : "ReXGlue (" CRACKDOWN_BUILD_CONFIG ")   \xC2\xB7   Xbox 360 4D5307DC (TU0)");
    ui.Info("Libraries",
            "ReXGlue SDK " REXGLUE_VERSION_STRING "   \xC2\xB7   TRG Launcher " CRACKDOWN_TRG_VERSION
            "   \xC2\xB7   Dear ImGui   \xC2\xB7   SDL3   \xC2\xB7   NanoSVG");
    ui.Info("Credits", "SauloB   \xC2\xB7   ReXGlue SDK   \xC2\xB7   TRG Launcher   \xC2\xB7   Dear ImGui   \xC2\xB7   SDL3");
    if (!cached_licenses_path_.empty()) {
      if (ui.ButtonRow("Licenses", "Third-party open-source licenses bundled with this port.", "Open licenses")) {
        trg::OpenInFileManager(Utf8(cached_licenses_path_));
      }
    }
    ui.Link(DisplayUrl(kRepositoryUrl).c_str(), kRepositoryUrl);
  }

  void OpenLogsFolder() {
    std::error_code ec;
    std::filesystem::path folder = paths_.logs_dir;
    std::filesystem::create_directories(folder, ec);
    if (!std::filesystem::is_directory(folder, ec)) {
      REXLOG_WARN("Could not create the logs folder {}: {}", Utf8(folder), ec.message());
      folder = folder.parent_path();
    }
    trg::OpenInFileManager(Utf8(folder));
  }

  rex::ui::IUISystem& ui_;
  LauncherPaths paths_;
  LauncherCallbacks cb_;
  GameSettings& settings_;
  LauncherGameContext game_;
  GameFiles::State game_files_;
  std::unique_ptr<LauncherAchievementsLoader> achievements_loader_;
  std::vector<MonitorInfo> monitors_;
  std::vector<GraphicsAdapter> graphics_adapters_;
  DecodedImage header_image_;
  DecodedImage sponsor_image_;
  std::unique_ptr<UiTexture> header_tex_;
  std::unique_ptr<UiTexture> sponsor_tex_;
  std::array<PageIconSlot, kLauncherPageOrder.size()> page_icons_;
  std::vector<BugReportLogEntry> bug_logs_;
  int selected_bug_log_ = -1;
  struct BugLogScan {
    std::atomic<bool> done{false};
    std::filesystem::path chosen;
    std::vector<BugReportLogEntry> logs;
  };
  std::shared_ptr<BugLogScan> bug_log_scan_;
  std::unique_ptr<ContentPage> content_;
  uint32_t online_content_revision_ = 0;
  OnlinePage online_page_;
  PlayAttemptDetector play_attempt_;
  std::unique_ptr<trg::Launcher> launcher_;
  ImGuiGamepad gamepad_;
  BindingEditor binding_editor_;
  bool nav_taken_ = false;
  bool starting_ = false;
  double play_started_ = 0.0;
  ImGuiConfigFlags saved_nav_flags_ = 0;
  ImGuiBackendFlags saved_has_gamepad_ = 0;
  bool done_ = false;
  bool closed_ = false;
  std::optional<WindowPlacement> startup_;
  PlacementTracker placement_;
  FullscreenGate fullscreen_gate_;
  LauncherFullscreenPreference fullscreen_pref_{SavedLauncherFullscreen()};
  bool restore_when_windowed_ = false;
  bool leave_requested_ = false;
  bool leave_gave_up_ = false;
  double leave_started_ = 0.0;
  std::string install_failure_;
  std::string install_failure_text_;
  bool unsupported_build_ = false;
  std::string unsupported_markdown_;
  std::shared_ptr<InstallOutcome> outcome_;
  trg::Task install_;
  std::unique_ptr<trg::update::UpdateController> updater_;
  bool skip_finish_save_ = false;
  HardwareDiscoveryCache hardware_cache_;
  std::atomic<bool> stop_hw_worker_{false};
  std::thread hw_worker_;
  uint64_t cached_hw_generation_ = 0;
  HardwareCacheState cached_hw_state_ = HardwareCacheState::kNoDataYet;
  std::vector<trg::Option> cached_adapter_options_;
  std::vector<trg::Option> cached_aspect_options_;
  std::vector<trg::Option> cached_render_res_options_;
  AspectRatio cached_render_res_aspect_ = AspectRatio::k16x9;
  int cached_render_res_canvas_width_ = 0;
  double monitors_listed_at_ = 0.0;
  bool cached_render_res_valid_ = false;
  std::vector<trg::Option> cached_frame_rate_options_;
  std::vector<trg::Option> cached_game_languages_;
  std::filesystem::path cached_licenses_path_;
  BugReportFacts cached_bug_facts_;
  bool bug_logs_loaded_ = false;

  struct BugSubmitTask {
    std::atomic<bool> done{false};
    bool ok = false;
    std::string error;
    TrackedBugReport report;
  };
  struct BugStatusTask {
    std::atomic<bool> done{false};
    bool ok = false;
    std::vector<TrackedBugReport> reports;
  };
  struct BugFeedbackTask {
    std::atomic<bool> done{false};
    std::string ticket;
    bool ok = false;
    std::string error;
    std::string test_feedback;
    int64_t revision = 0;
  };
  struct BugReadTask {
    std::atomic<bool> done{false};
    std::string ticket;
    bool ok = false;
    bool unavailable = false;
    std::string text;
    std::string error;
  };
  struct BugDumpTask {
    std::atomic<bool> done{false};
    std::string ticket;
    bool ok = false;
    std::string error;
    std::string dump_status;
  };
  std::unique_ptr<BugReportHistory> bug_history_;
  std::string bug_description_;
  std::string bug_preview_text_;
  std::optional<BugReportPayload> bug_preview_;
  std::string bug_draft_problem_;
  bool bug_focus_description_ = false;
  bool bug_attach_dump_ = false;
  std::shared_ptr<BugSubmitTask> bug_submit_;
  std::shared_ptr<BugStatusTask> bug_status_;
  std::shared_ptr<BugFeedbackTask> bug_feedback_;
  std::shared_ptr<BugReadTask> bug_read_;
  std::shared_ptr<BugDumpTask> bug_dump_;
  std::string bug_open_ticket_;
  std::string bug_read_ticket_;
  std::string bug_read_text_;
  bool bug_read_unavailable_ = false;
  bool bug_read_failed_ = false;
  std::string bug_result_ticket_;
  bool bug_result_remembered_ = false;
  bool bug_has_updates_ = false;
  bool bug_check_failed_ = false;
  int bug_last_page_frame_ = -2;
  std::chrono::steady_clock::time_point bug_next_status_check_{};
  bool bug_scroll_details_ = false;
  bool bug_scroll_form_ = false;
  std::string bug_fresh_reply_;
  bool bug_refresh_wanted_ = false;
  std::jthread bug_log_worker_;
  std::jthread bug_submit_worker_;
  std::jthread bug_status_worker_;
  std::jthread bug_feedback_worker_;
  std::jthread bug_read_worker_;
  std::jthread bug_dump_worker_;
  std::string ui_status_;
  std::string last_language_;
  LauncherFramePacer pacer_;
  LauncherLoopMonitor loop_monitor_;
  PresentStallTracker stall_tracker_;
  WindowRevealController reveal_;
  PlayTransitionGuard play_guard_;
  int64_t last_frame_end_ns_ = 0;
  int64_t last_resize_ns_ = 0;
  int64_t submitted_frames_ = 0;
  bool minimized_ = false;
};

bool g_skipped_once = false;

// The launcher's layout size at the primary display's scaling, in physical pixels, within its share of the work area.
std::pair<int, int> LauncherWindowSize() {
  const MonitorInfo primary = MonitorForSetting(1);
  if (primary.work_width <= 0 || primary.work_height <= 0) {
    return kLauncherWindowSize;
  }
  const DpiWindowSize work = PhysicalWorkArea(primary);
  const int width = ScaleLogicalToPhysical(kLauncherWindowSize.first, primary.scale);
  const int height = ScaleLogicalToPhysical(kLauncherWindowSize.second, primary.scale);
  const DpiWindowSize units = PhysicalToWindowUnits(
      {std::min(width, int(work.width * kLauncherMaxShare)), std::min(height, int(work.height * kLauncherMaxShare))},
      primary.pixel_density);
  return {units.width, units.height};
}

}  // namespace

void LoadLauncherFonts(ImFontAtlas* atlas, float density) {
  // Latin-1 plus General Punctuation.
  static const ImWchar kRanges[] = {0x0020, 0x00FF, 0x2010, 0x205E, 0};
  density = ValidDpiScale(density);
  g_font_density = density;
  ImFontConfig config;
  config.RasterizerDensity = density;
  auto load = [&](const std::filesystem::path& path) -> ImFont* {
    std::error_code ec;
    if (path.empty() || !std::filesystem::exists(path, ec)) {
      return nullptr;
    }
    return atlas->AddFontFromFileTTF(Utf8(path).c_str(), g_fonts.size, &config, kRanges);
  };
  const UiFontFiles fonts = FindUiFonts();
  g_fonts.regular = load(fonts.regular);
  g_fonts.semibold = load(fonts.semibold);
  g_fonts.bold = load(fonts.bold);
}

void UpdateLauncherFonts(float density) {
  if (!g_fonts.regular) {
    return;
  }
  density = ValidDpiScale(density);
  if (std::abs(density - g_font_density) < 0.001f) {
    return;
  }
  for (ImFont* font : {g_fonts.regular, g_fonts.semibold, g_fonts.bold}) {
    if (!font) {
      continue;
    }
    const ImWchar fallback = font->FallbackChar;
    const ImWchar ellipsis = font->EllipsisChar;
    font->ClearOutputData();
    font->FallbackChar = fallback;
    font->EllipsisChar = ellipsis;
    font->CurrentRasterizerDensity = density;
    for (ImFontConfig* source : font->Sources) {
      source->RasterizerDensity = density;
    }
  }
  g_font_density = density;
}

bool ShouldShowLauncher(const std::filesystem::path& game_dir, bool content_ready) {
  g_skipped_once = Settings().skip_launcher.Get() || ArgumentsSkipLauncher(trg::update::CurrentProcessArguments());
  ResetSetting("crackdown_skip_launcher");
  return LauncherWanted(CheckAndLogGameFiles(game_dir).state == GameFiles::kReady && content_ready, g_skipped_once,
                        ShiftHeld(), Settings().launcher.Get());
}

bool ShiftHeldAfterWindowOpened() {
#if defined(_WIN32)
  return false;
#else
  return !g_skipped_once && ShiftHeld();
#endif
}

void PrepareLauncherWindow() {
  RememberPlayerWindow();
  const WindowPlacement saved = SavedLauncherPlacement();
  auto [width, height] = LauncherWindowSize();
#if !defined(_WIN32)
  // Without a pre-show hook the window is moved once it exists, so it is at least created at the saved size.
  if (PlacementIsSet(saved)) {
    width = saved.normal.width();
    height = saved.normal.height();
  }
#endif
  SetSettingText(kFullscreenKey, "false");
  SetSettingText("window_width", std::to_string(width));
  SetSettingText("window_height", std::to_string(height));
  // Monitor 0 lets SDL centre the window on the primary display, whatever the display order.
  SetSettingText("monitor", "0");
  RequestPreShowStartupCloak(true);
  InstallPreShowPlacement(PlanPreShow(saved, WorkAreas()), saved);
}

std::unique_ptr<rex::ui::IDialog> CreateLauncher(rex::ui::IUISystem& ui, LauncherPaths paths,
                                                 GameSettings& settings, LauncherGameContext game,
                                                 LauncherCallbacks callbacks) {
  return std::make_unique<LauncherDialog>(ui, std::move(paths), settings, game, std::move(callbacks));
}

void LauncherFileDropped(const std::filesystem::path& path) {
  if (g_dialog) {
    g_dialog->FileDropped(path);
  }
}

void NotifyLauncherWindowMinimized(bool minimized) {
  if (g_dialog) {
    g_dialog->NotifyMinimized(minimized);
  }
}

void NotifyLauncherWindowResized() {
  if (g_dialog) {
    g_dialog->NotifyResized();
  }
}

void FlushLauncherPlacement() {
  if (g_dialog) {
    g_dialog->FlushPlacementOnClose();
  }
}

}  // namespace crackdown

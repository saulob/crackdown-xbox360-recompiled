#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <thread>

#include <rex/app/title_app.h>
#include <rex/hid/input_system.h>
#include <rex/kernel/runtime_settings.h>
#include <rex/kernel/title_paths.h>
#include <rex/kernel/title_runtime.h>
#include <rex/logging/logger.h>
#include <rex/logging/log_category.h>
#include <rex/path_settings.h>
#include <rex/platform/file.h>
#include <rex/string/text.h>
#include <rex/ui/ui_event.h>
#include <rex/ui/ui_system.h>
#include <rex/version.h>

#include <trg/game_helpers.h>

#include "achievements_input.h"
#include "achievements_overlay.h"
#include "active_log.h"
#include "aspect_ratio.h"
#include "build_revision.h"
#include "cache_device.h"
#include "cheat_menu_input.h"
#include "cheat_menu_key.h"
#include "cheat_menu_overlay.h"
#include "content_state.h"
#include "controller_db.h"
#include "cpu_features.h"
#include "crash_report.h"
#include "diagnostics.h"
#include "frame_counter.h"
#include "frame_rate.h"
#include "frame_timing.h"
#include "free_aim.h"
#include "game_files.h"
#include "glyph_overlay.h"
#include "localization/localization_overlay.h"
#include "localization/online_names.h"
#include "graphics_adapters.h"
#include "guest_build.h"
#include "guest_fault_log.h"
#include "guest_image.h"
#include "hang_watchdog.h"
#include "input_context.h"
#include "input_focus.h"
#include "internal_render_scale.h"
#include "language_setting.h"
#include "title_language.h"
#include "launcher.h"
#include "launcher_pacing.h"
#include "launcher_startup.h"
#include "launcher_transition.h"
#include "lifecycle.h"
#include "log_filter.h"
#include "log_path.h"
#include "log_retention.h"
#include "main_menu_quit.h"
#include "mouse_look.h"
#include "online_bridge.h"
#include "online_content.h"
#include "online_runtime.h"
#include "invite_ui.h"
#include "cheat_menu_rules.h"
#include "field_of_view.h"
#include "launcher_l10n.h"
#include "notice_overlay.h"
#include "ping_overlay.h"
#include "orb_map.h"
#include "overlay_theme.h"
#include "platform.h"
#include "privacy.h"
#include "session_log.h"
#include "setting_access.h"
#include "settings.h"
#include "shader_cache_policy.h"
#include "skip_intro.h"
#include "startup_selection.h"
#include "system_info.h"
#include "title_memory.h"
#include "user_data.h"
#include "window_host.h"

class CrackdownApp final : public rex::app::TitleApp, private rex::ui::IUIEventListener {
 public:
  // Runs the whole process: checks, guest selection, then the app. The guest is chosen from the installed content before
  // the app is constructed, so the image the runtime gets is the selected guest's and no other guest is initialized.
  static int Main(const rex::CLIArgList& args) {
    crackdown::InitializeProcessUptime();
    const crackdown::CpuSupportDecision cpu_support = crackdown::EvaluateCpuSupport(crackdown::DetectHostCpuFeatures());
    if (!cpu_support.supported) {
      std::fprintf(stderr, "ERROR: Host CPU lacks required x86-64-v2 instructions (%s).\n",
                   cpu_support.missing_baseline.c_str());
      return 1;
    }
    crackdown::GlobalLifecycle().SetStartupPhase(crackdown::StartupPhase::kGuestSelection);
    crackdown::SetApplicationId();
    crackdown::ConsumeParentSessionFromEnvironment();
    const std::string explicit_root = std::string(args.Get("user_data_root").value_or(args.Get("app.user_root").value_or("")));
    std::optional<bool> getting_busy;
    for (const char* name : {crackdown::kGettingBusySetting, "crackdown.getting_busy_enabled"}) {
      if (const auto value = args.Get(name)) {
        getting_busy = crackdown::ParseGettingBusy(*value);
        break;
      }
    }
    crackdown::StartupSelection startup = crackdown::SelectStartup(
        {crackdown::PortFolder(), explicit_root.empty() ? std::filesystem::path() : crackdown::PathFromUtf8(explicit_root)},
        crackdown::FindGuestImage(crackdown::content::GuestBuild::kTitleUpdate6) != nullptr, {},
        crackdown::TitleUpdate6(), {}, getting_busy);
    const crackdown::GuestImage* guest = crackdown::SelectGuest(startup.build);
    if (!guest) {
      crackdown::GlobalLifecycle().RecordStartupFailure(
          crackdown::StartupPhase::kGuestSelection,
          "Installed content requires a guest build not present in this executable");
      crackdown::ShowFatalMessage("This program does not contain the game version the installed content needs. "
                                  "Reinstall the port.");
      return 1;
    }
    crackdown::SetCrashBuildIdentity(REXGLUE_VERSION_STRING, crackdown::GuestBuildName(guest->build));
    crackdown::RecordStartupStep("guest_selected", guest->build == crackdown::content::GuestBuild::kTitleUpdate6
                                                       ? "Guest image selected: TU6"
                                                       : "Guest image selected: Base");
    CrackdownApp app(guest->module(), std::move(startup), args);
    if (app.Init(args)) {
      app.RunSession();
    }
    return app.Shutdown();
  }

 private:
  enum class LauncherChoice { kNone, kPlay, kRestart, kQuit };

  CrackdownApp(rex::kernel::RecompiledModule& code, crackdown::StartupSelection startup, const rex::CLIArgList& args)
      : TitleApp("crackdown", code), startup_(std::move(startup)), args_(args) {}

  // The launcher runs first, before the title is loaded, and chooses what the process does next.
  void RunSession() {
    if (show_launcher_) {
      OpenLauncher();
      while (launcher_choice_ == LauncherChoice::kNone && RunFrame()) {
      }
      RunFrame();
      launcher_open_ = false;
      SetGameInputGate(false);
      SetCursorOverlayOpen(false);
      switch (launcher_choice_) {
        case LauncherChoice::kPlay:
          game_settings_.Apply();
          crackdown::ApplyDetailedLogging();
          game_settings_.ApplyDisplayMode();
          break;
        case LauncherChoice::kRestart:
          return;
        default:
          crackdown::GlobalLifecycle().RecordExit(crackdown::ExitClassification::kLauncherQuit);
          return;
      }
    }
    (void)crackdown::ApplyRuntimeLanguage(GameRoot(), rex::SettingLayer::kRuntime);
    crackdown::GlobalLifecycle().SetStartupPhase(crackdown::StartupPhase::kGuestExecution);
    crackdown::RecordStartupStep("guest_launch", "Launching guest module");
    if (LaunchTitle()) {
      crackdown::RecordStartupStep("guest_running", "Guest main thread started");
      Run();
    }
  }

 protected:
  // Everything here runs before the command line, the config file and the environment are read, so it sets the layers
  // under them: the shipped config and the player's file are loaded first, the derived graphics and audio settings follow,
  // and an explicit command line value still wins.
  rex::Result<void> OnConfigure(rex::SettingsRegistry& registry) override {
    crackdown::GlobalLifecycle().SetStartupPhase(crackdown::StartupPhase::kPathConfig);
    crackdown::RegisterSettingAliases(registry);
    REX_TRY_VOID(registry.Register(crackdown::Settings()));
    settings_registered_ = true;

    const std::filesystem::path port_folder = crackdown::PortFolder();
    REX_TRY_VOID(root.SetText(rex::SettingLayer::kTitle, crackdown::Utf8(port_folder)));
    shipped_config_ = crackdown::ShippedConfigFile();
    if (const auto inherited = crackdown::TakeInheritedSessionLog()) {
      inherited_log_ = *inherited;
      crackdown::InstallCrashReports(inherited_log_);
    }
    ChooseUserData();
    const std::filesystem::path user_root = startup_.user_data.root;
    REX_TRY_VOID(REX_PATHS().user_root.SetText(rex::SettingLayer::kTitle, crackdown::Utf8(user_root)));
    REX_TRY_VOID(REX_PATHS().cache_root.SetText(rex::SettingLayer::kTitle, crackdown::Utf8(user_root / "cache")));
    const std::filesystem::path player_file = crackdown::PlayerSettingsPath(user_root);
    REX_TRY_VOID(REX_PATHS().config_file.SetText(rex::SettingLayer::kTitle, crackdown::Utf8(player_file)));
    REX_TRY_VOID(GetTitleRuntime().GetTitlePaths().game_root.SetText(rex::SettingLayer::kTitle,
                                                                       crackdown::Utf8(port_folder / "game")));
    REX_TRY_VOID(GetInput().GetSettings().shared_pads.SetText(rex::SettingLayer::kTitle, "true"));
    REX_TRY_VOID(GetInput().GetSettings().background_input.SetText(rex::SettingLayer::kTitle, "false"));
    REX_TRY_VOID(GetUI().GetSettings().title.SetText(rex::SettingLayer::kTitle, kWindowTitle));
    if (crackdown::RunningBuild() == crackdown::content::GuestBuild::kTitleUpdate6) {
      REX_TRY_VOID(GetTitleRuntime().GetTitlePaths().update_root.SetText(
          rex::SettingLayer::kRuntime, crackdown::Utf8(crackdown::TitleUpdateFolder(user_root))));
      REX_TRY_VOID(GetTitleRuntime().GetRuntimeSettings().xex_patch.SetText(rex::SettingLayer::kRuntime,
                                                                             "update:\\Default.xexp"));
    }
    REX_TRY_VOID(GetTitleRuntime().GetRuntimeSettings().title_memory_mb.SetText(
        rex::SettingLayer::kTitle, std::to_string(crackdown::kTitleMemoryCapMb)));
    // The session log is the app's own file, written through the project's filter.
    REX_TRY_VOID(REX_LOGGER().file.SetText(rex::SettingLayer::kTitle, "false"));

    if (std::filesystem::exists(shipped_config_)) {
      crackdown::MigrateRendererSetting(shipped_config_);
      crackdown::MigrateRetiredSettings(shipped_config_);
      (void)registry.Load(shipped_config_, rex::SettingLayer::kTitle);
    }
    crackdown::GlobalLifecycle().SetStartupPhase(crackdown::StartupPhase::kSettingsLoad);
    crackdown::LoadPlayerSettings(player_file);
    crackdown::ConfigureHidMappingsFile(user_root, port_folder);
    crackdown::ConfigureOnline(user_root, crackdown::OnlineGuest(crackdown::RunningBuild()),
                               crackdown::OnlineContentMask(crackdown::ListInstalledDlc(user_root),
                                                            crackdown::RunningBuild(),
                                                            crackdown::Settings().getting_busy_enabled.Get()));

    // Settings the runtime reads while it starts follow the player's choices, and again when a command line value
    // changes one of them.
    derived_settings_ = rex::Bind([this](const auto&...) { ApplyDerivedSettings(); }, crackdown::Settings().aspect_ratio,
                                  crackdown::Settings().graphics_adapter, crackdown::Settings().resolution_scale,
                                  crackdown::Settings().language, crackdown::Settings().msaa_mode);
    // The launcher picks the frame rate after the runtime is up, and the backend reads the wait every frame.
    shader_wait_ = crackdown::Settings().frame_rate.Bind([](const rex::i32&) { ApplyShaderWait(); });

    crackdown::ApplyDetailedLogging();
    AttachLog(user_root);
    crackdown::SetCrashSessionContext(crackdown::CurrentSessionId().c_str(), crackdown::BuildConfigurationName(),
                                      crackdown::GraphicsBackendName());
    if (inherited_log_.empty()) {
      crackdown::InstallCrashReports();
    }

    const std::filesystem::path game_root = GameRoot();
    show_launcher_ = crackdown::ShouldShowLauncher(game_root, !crackdown::content::UnsafeContent(startup_.content));
    if (show_launcher_) {
      crackdown::PrepareLauncherWindow();
    } else {
      crackdown::RequestPreShowStartupCloak(false);
    }
    crackdown::FitWindowToDisplay();
    return rex::Ok();
  }

  rex::Result<void> OnInit() override {
    crackdown::GlobalLifecycle().SetStartupPhase(crackdown::StartupPhase::kLoggingInit);
    startup_stages_.Start(crackdown::NowMonotonicNs());
    startup_stages_.Mark(crackdown::StartupStage::kSettingsReady, crackdown::NowMonotonicNs());
    rex::ui::IUISystem& ui = GetUI();
    if (!ui.HasWindow() || !crackdown::GraphicalSessionAvailable()) {
      crackdown::GlobalLifecycle().RecordStartupFailure(crackdown::StartupPhase::kGraphicsInit,
                                                        "No usable graphical display session");
      startup_stages_.Fail(crackdown::StartupStage::kRendererInitStarted, crackdown::NowMonotonicNs(),
                           "No usable graphical display session");
      REXLOG_ERROR("STARTUP FAILURE (graphics_init): No usable graphical display session");
      REX_LOGGER().Flush();
      crackdown::RunLauncherWithoutGraphics(DescribeGameFiles("No usable graphical display session", false));
      error_shown_ = true;
      return std::unexpected(rex::Error(rex::ErrorCategory::kRuntime, "No usable graphical display session"));
    }
    startup_stages_.Mark(crackdown::StartupStage::kRendererInitCompleted, crackdown::NowMonotonicNs());
    startup_stages_.Mark(crackdown::StartupStage::kWindowCreated, crackdown::NowMonotonicNs());
    crackdown::RecordGpuTimelineEvent("Presentation initialized");
    // The SDK reads its style on the UI thread while it builds a frame.
    ui.PostTask([&ui] { ui.GetStyle() = crackdown::CrackdownOverlayStyle(ui.GetStyle()); });

    const std::filesystem::path user_root = UserRoot();
    crackdown::EnforceLogRetention(LogsDir(user_root), crackdown::ActiveLogFile());
    if (crackdown::RecoverInterruptedInstall(GameRoot())) {
      REXLOG_WARN("Restored the game files after an interrupted install");
    }
    const crackdown::UserDataMessage message = crackdown::DescribeUserData(startup_.user_data);
    if (message.warning) {
      REXLOG_WARN("{}", crackdown::RedactSensitivePath(message.text));
    } else {
      REXLOG_INFO("{}", crackdown::RedactSensitivePath(message.text));
    }
    crackdown::ApplyDetailedLogging();
    ApplyPipelineWorkerLimit();
    crackdown::ApplyResolutionScale(rex::SettingLayer::kFile);
    crackdown::ApplyMultisampling(rex::SettingLayer::kFile);
    // Auto needs the monitor's size, which SDL reports only once it has started (always on Linux).
    if (crackdown::ParseAspectRatio(crackdown::Settings().aspect_ratio.Get()) == crackdown::AspectRatio::kAuto) {
      crackdown::ApplyAspectRatio(rex::SettingLayer::kFile);
    }
    crackdown::InstallSessionLogCleanup();
    REXLOG_INFO("Crackdown port {} ({}, {}, ReXGlue SDK {})", CRACKDOWN_PORT_VERSION, crackdown::ArchitectureName(),
                crackdown::GraphicsBackendName(), REXGLUE_VERSION_STRING);
    const crackdown::CpuSupportDecision cpu_support = crackdown::EvaluateCpuSupport(crackdown::DetectHostCpuFeatures());
    REXLOG_INFO("Host CPU ISA: {}", cpu_support.summary);
    REXLOG_INFO("Guest build: {}", crackdown::GuestBuildName(crackdown::RunningBuild()));
    LogSessionHardwareSummary();
    LogSaveGeneration();
    StartPortuguesePreparation();
    REXLOG_INFO("Save compatibility: {}", crackdown::SaveCompatibilityName(startup_.content.save));
    crackdown::RecordDiagnosticEvent(crackdown::DiagnosticCategory::kStartup, "Logging and settings initialized");

    game_settings_.Capture(crackdown::PlayerSettingsPath(user_root), shipped_config_);
    game_settings_.MarkWindowCreated();
    game_settings_.CaptureLateRegistered();

    void* handle = WindowNativeHandle(ui);
    (void)crackdown::Settings().skip_launcher.Reset();
    if (crackdown::Settings().launcher_handoff.Get()) {
      (void)crackdown::Settings().launcher_handoff.Reset();
      crackdown::CompleteLauncherHandoff(handle);
    }
    if (!show_launcher_ && crackdown::ShiftHeldAfterWindowOpened()) {
      show_launcher_ = true;
    }
    crackdown::SetWindowStartupCloak(handle, false);
    crackdown::ApplyWindowIcon();

    listener_guard_ = ui.AddEventListener(*this);
    crackdown::LoadLauncherFonts(&ui.GetFonts(), WindowContentScale(ui));
    AttachWindowHost(ui, GetInput(), [this] { ToggleWindowMode(); });
    crackdown::AttachFrameRate(
        {[this] {
           const rex::VideoMode mode = GetUI().GetVideoMode();
           return std::pair<uint32_t, uint32_t>{mode.width, mode.height};
         },
         [this](const std::string& title) { (void)GetUI().GetSettings().title.Set(title); },
         [this](std::function<void()> fn) { GetUI().PostTask(std::move(fn)); }});
    crackdown::CheckWindowDisplay(handle, GetUI().GetSettings().monitor.Get());
    crackdown::StartHangWatchdog(handle);
    crackdown::mouse_look::Install(ui, GetInput());
    crackdown::mouse_look::Configure();
    crackdown::input_context::Install(GetInput());
    crackdown::CreateFrameCounter(ui);
    crackdown::CreatePingOverlay(ui);
    crackdown::CreateNoticeOverlay(ui);
    crackdown::orb_map::CreateOverlay(ui);
    game_settings_.MarkRuntimeBuilt();
    crackdown::SetAchievementsCloseRequest([this] { GetUI().PostTask([this] { CloseAchievements(); }); });
    crackdown::main_menu_quit::SetQuitHandler([this] { RequestHardExitFromUIThread(); });
    crackdown::main_menu_quit::Install();
    InstallSkipIntro();
    InstallFreeAim();
    crackdown::GlobalLifecycle().SetStartupPhase(crackdown::StartupPhase::kRunning);
    crackdown::GlobalLifecycle().RecordSubsystemTransition("running");
    crackdown::RecordDiagnosticEvent(crackdown::DiagnosticCategory::kLifecycle, "App initialized");
    return rex::Ok();
  }

  rex::Result<void> OnTitleLaunch(rex::kernel::TitleRuntime& title) override {
    crackdown::RecordStartupStep("title_loaded", "Title image loaded and recompiled functions registered");
    TeardownTitleUi();
    REXLOG_INFO("Gameplay: guest main thread starting");
    LogInstalledContent(title);
    MountCacheDevice(title.GetFileSystem(), UserRoot());
    crackdown::InstallCrashDiagnostics(title.GetMembase().GetBase());
    crackdown::LogLocalizationDiagnostics(GameRoot(), crackdown::content::kTitleId, crackdown::content::kMediaId,
                                          crackdown::GuestBuildName(crackdown::RunningBuild()));
    InstallLanguageFolders(title.GetFileSystem());
    const crackdown::WindowSize picture{crackdown::ActiveCanvasWidth(), crackdown::kCanvasHeight};
    REXLOG_INFO("{}", crackdown::DescribeInternalRenderResolution(
                          picture, std::max(1, crackdown::SettingInt("resolution_scale", 1)),
                          crackdown::SettingInt("internal_render_scale", 100)));
#if defined(_WIN32)
    REXLOG_INFO("Scheduling: {}", trg::TuneProcessScheduling());
#endif
    rex::ui::IUISystem& ui = GetUI();
    cheat_menu_key_ = std::make_unique<crackdown::CheatMenuKey>(ui, [this] { GetUI().PostTask([this] { ToggleCheatMenu(); }); });
    achievements_key_ = std::make_unique<crackdown::CheatMenuKey>(
        ui, [this] { GetUI().PostTask([this] { ToggleAchievements(); }); }, rex::VirtualKey::kF7);
    crackdown::InstallInviteUi(ui, {[this](std::function<void()> fn) { GetUI().PostTask(std::move(fn)); },
                                    [this](const crackdown::GuideFocus& focus) { return OpenGuide(focus); }});
    crackdown::RecordStartupStep("title_systems", "Attaching graphics, audio, input and XAM to the title");
    REX_LOGGER().Flush();
    return rex::Ok();
  }

  void OnTitleExit(rex::kernel::TitleExitReason reason) override {
    crackdown::StopOnlineNetwork();
    crackdown::GlobalLifecycle().RecordExit(crackdown::ExitClassification::kNormalGuestExit);
    TitleApp::OnTitleExit(reason);
  }

  void OnShutdown() override {
    crackdown::GlobalLifecycle().SetStartupPhase(crackdown::StartupPhase::kShutdown);
    crackdown::StopHangWatchdog();
    crackdown::StopOnlineNetwork();
    TeardownTitleUi();
    crackdown::input_context::Uninstall();
    crackdown::mouse_look::Uninstall();
    DetachWindowHost();
    crackdown::DetachFrameRate();
    crackdown::DestroyFrameCounter();
    crackdown::DestroyPingOverlay();
    crackdown::DestroyNoticeOverlay();
    crackdown::orb_map::DestroyOverlay();
    launcher_guard_ = {};
    listener_guard_ = {};
  }

  // A graphics driver that cannot start fails while the providers come up, before OnInit: the player gets the
  // graphics error screen with the game files status, as when the presentation failed in the old runtime.
  void ReportError(std::string_view message) override {
    if (error_shown_) {
      return;
    }
    if (GetPhase() == rex::app::AppPhase::kProviders && crackdown::GraphicalSessionAvailable()) {
      error_shown_ = true;
      REXLOG_ERROR("STARTUP FAILURE (graphics_init): {}", message);
      REX_LOGGER().Flush();
      crackdown::GlobalLifecycle().RecordStartupFailure(crackdown::StartupPhase::kGraphicsInit, std::string(message));
      crackdown::RunLauncherWithoutGraphics(DescribeGameFiles(message, message.contains("selects no graphics driver")));
      return;
    }
    TitleApp::ReportError(message);
  }

  void OnRelease() override {
    crackdown::FinalizeSessionLog();
    crackdown::ShutdownCrashReports();
    derived_settings_ = {};
    shader_wait_ = {};
    if (settings_registered_) {
      REX_SETTINGS().Unregister(crackdown::Settings());
      settings_registered_ = false;
    }
    TitleApp::OnRelease();
  }

  void OnInputEvent(rex::InputEvent&) override {}

  void OnUIEvent(const rex::ui::UIEvent& event) override {
    using Type = rex::ui::UIEvent::Type;
    switch (event.GetType()) {
      case Type::kDPIChanged:
        crackdown::UpdateLauncherFonts(WindowContentScale(GetUI()));
        break;
      case Type::kClosing:
        if (launcher_open_) {
          crackdown::FlushLauncherPlacement();
        }
        crackdown::GlobalLifecycle().RecordExit(crackdown::ExitClassification::kWindowClose);
        BeginShutdown();
        break;
      default:
        break;
    }
  }

 private:
  void OpenLauncher() {
    crackdown::GlobalLifecycle().SetStartupPhase(crackdown::StartupPhase::kLauncherUi);
    crackdown::RecordStartupStep("launcher_ui", "Launcher shown");
    REXLOG_INFO("Launcher shown");
    launcher_open_ = true;
    SetGameInputGate(true);
    SetCursorOverlayOpen(true);
    const std::filesystem::path user_root = UserRoot();
    GetUI().AddDialog(crackdown::CreateLauncher(
        GetUI(),
        {GameRoot(), user_root, crackdown::PlayerSettingsPath(user_root), LogsDir(user_root), startup_.user_data.outcome,
         SaveSwitchError()},
        game_settings_, {nullptr}, MakeLauncherCallbacks()));
  }

  crackdown::LauncherCallbacks MakeLauncherCallbacks() {
    crackdown::LauncherCallbacks callbacks;
    callbacks.play = [this] { launcher_choice_ = LauncherChoice::kPlay; };
    // Settings the runtime reads at startup take effect only in a new process.
    callbacks.window_changed = [this] { return game_settings_.WindowChanged() || game_settings_.RuntimeChanged(); };
    callbacks.restart = [this] {
      if (!relaunch_guard_.TryReserveRelaunch()) {
        REXLOG_WARN("Relaunch blocked: bounded relaunch attempt limit ({}) reached", crackdown::kMaxRelaunchAttempts);
        return false;
      }
      crackdown::GlobalLifecycle().RecordExit(crackdown::ExitClassification::kSettingsRelaunch);
      if (!crackdown::RelaunchSelf(L"--crackdown_skip_launcher=true")) {
        relaunch_guard_.CancelFailedRelaunch();
        return false;
      }
      launcher_choice_ = LauncherChoice::kRestart;
      return true;
    };
    callbacks.quit = [this] { launcher_choice_ = LauncherChoice::kQuit; };
    return callbacks;
  }

  void RequestHardExitFromUIThread() {
    crackdown::GlobalLifecycle().RecordExit(crackdown::ExitClassification::kInGameQuit);
    GetUI().PostTask([this] { BeginShutdown(); });
  }

  // Shutdown runs in the SDK's order. The watchdog only ends the process when a guest thread cannot be stopped.
  void BeginShutdown() {
    if (shutdown_started_.exchange(true)) {
      return;
    }
    REXLOG_INFO("Shutdown requested.");
    std::thread([] {
      std::this_thread::sleep_for(kShutdownWatchdog);
      REXLOG_ERROR("Shutdown did not finish within {} s; exiting.", kShutdownWatchdog.count());
      crackdown::FinalizeSessionLog();
      REX_LOGGER().Flush();
      std::_Exit(1);
    }).detach();
    rex::app::RequestShutdown(0);
  }

  // The player's choices and the host's capabilities become the settings the runtime starts from. Runs while the app
  // configures, before any device exists, so the graphics adapter, render target path and worker counts are in place.
  void ApplyDerivedSettings() {
    constexpr rex::SettingLayer kLayer = rex::SettingLayer::kFile;
    (void)crackdown::ApplyRuntimeLanguage(GameRoot(), kLayer);
    crackdown::ApplyAspectRatio(kLayer);
    crackdown::ApplyFieldOfView();
    crackdown::ApplyInternalRenderPath(kLayer);
    crackdown::ApplyResolutionScale(kLayer);
    crackdown::ApplyMultisampling(kLayer);
    crackdown::ApplyGraphicsAdapter(kLayer);
    ApplyPipelineWorkerLimit();
  }

  // The D3D12 backend registers its settings after the app configures, so the limit is also applied once the
  // runtime is up and before the title creates its pipeline workers.
  void ApplyPipelineWorkerLimit() {
    constexpr rex::SettingLayer kLayer = rex::SettingLayer::kFile;
    const char* worker_setting = crackdown::PipelineWorkerCvarName(crackdown::UsesVulkan());
    const crackdown::PhysicalMemoryInfo mem = crackdown::QueryPhysicalMemory();
    const uint64_t total_ram_mib = mem.total_bytes / (1024ull * 1024ull);
    const int cpus = crackdown::LogicalProcessorCount();
    if (const auto limit = crackdown::ResolvePipelineWorkerSetting(
            crackdown::SettingText(worker_setting), cpus > 0 ? static_cast<uint32_t>(cpus) : 1u, total_ram_mib,
            crackdown::IsSteamDeckOrHandheldHost())) {
      if (crackdown::SetSettingText(worker_setting, std::to_string(*limit), kLayer)) {
        REXLOG_INFO("Pipeline creation workers: {}={} (auto cap from {} CPUs, {} MiB RAM)", worker_setting, *limit, cpus,
                    total_ram_mib);
      }
    }
    ApplyShaderWait();
    ApplyPerformanceSummary();
  }

  // Title layer: a settings-file or command-line value still wins.
  static void ApplyPerformanceSummary() {
    (void)crackdown::SetSettingText("gpu.xenos.performance_summary", "true", rex::SettingLayer::kTitle);
  }

  // The title layer, so a value in the settings file or on the command line still wins.
  static void ApplyShaderWait() {
    (void)crackdown::SetSettingText(
        "gpu.xenos.async_shader_wait_ms",
        std::to_string(crackdown::ShaderWaitMsFor(crackdown::NormalizeFrameRate(crackdown::Settings().frame_rate.Get()))),
        rex::SettingLayer::kTitle);
  }

  void AttachLog(const std::filesystem::path& user_root) {
    const std::filesystem::path port_folder = crackdown::PortFolder();
    std::filesystem::path file = inherited_log_;
    if (file.empty()) {
      const std::filesystem::path logs =
          crackdown::LogsFolder(port_folder, user_root, {}, port_folder != rex::platform::GetExecutableFolder());
      std::string session_id;
      file = crackdown::CreateSessionLogFile(logs, "crackdown", &session_id);
      if (!file.empty()) {
        crackdown::SetCurrentSessionId(std::move(session_id));
      }
    }
    if (crackdown::CurrentSessionId().empty()) {
      crackdown::SetCurrentSessionId(crackdown::GenerateSessionId());
    }
    if (!file.empty()) {
      crackdown::AttachSessionLog(file);
    }
  }

  void ChooseUserData() {
    const crackdown::UserDataSelection& user_data = startup_.user_data;
    if (user_data.outcome == crackdown::UserDataOutcome::kNotWritable) {
      crackdown::GlobalLifecycle().RecordStartupFailure(crackdown::StartupPhase::kPathConfig,
                                                        "User data directory is not writable");
      crackdown::ShowFatalMessage(crackdown::UserDataNotWritableText(user_data));
      std::_Exit(1);
    }
  }

  // The folders as the command line, the config and the defaults resolve them.
  std::filesystem::path UserRoot() { return REX_PATHS().user_root.Get(); }

  // The language folder the title reads, with modern button glyphs; under Brazilian Portuguese the prepared translation
  // stands in for Local\en-US (and the update's), and every other language reads its own text with the Online wording
  // in place of Xbox Live. A failure leaves the game's own text.
  void InstallLanguageFolders(rex::filesystem::IFileSystem& file_system) {
    const crackdown::GameLanguage& language = crackdown::ActiveGameLanguage();
    crackdown::GlyphLanguageFolder folder{language.local_folder, language.local_folder, {}};
    crackdown::localization::PortugueseFolders portuguese;
    if (crackdown::IsPortugueseBrazil(language.key)) {
      const PortugueseInputs inputs = MakePortugueseInputs();
      const auto waiting = std::chrono::steady_clock::now();
      portuguese = crackdown::localization::TakePortuguesePreparation(inputs.game, inputs.update, inputs.user_data,
                                                                      inputs.free_for_all);
      const auto waited = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - waiting);
      REXLOG_INFO("Portuguese text: {}; the title start waited {} ms for it", portuguese.summary, waited.count());
      if (portuguese.ready) {
        folder = {language.local_folder, language.key, portuguese.game, true};
      }
    }
    crackdown::localization::OnlineNameFolders online;
    if (!portuguese.ready && crackdown::localization::HasOnlineNames(language.key)) {
      const PortugueseInputs inputs = MakePortugueseInputs();
      online = crackdown::localization::PrepareOnlineNameFolders(inputs.game, inputs.user_data, inputs.free_for_all,
                                                                 language.key);
      REXLOG_INFO("Online wording: {}", online.summary);
      if (online.ready) {
        folder = {language.local_folder, language.key, online.game, true};
      }
    }
    if (folder.source.empty()) {
      const auto font = crackdown::FindGameFile(GameRoot(), "Local/" + folder.guest_folder + "/Crackdown_Font.abc");
      folder.source = font ? font->parent_path() : GameRoot() / "Local" / folder.guest_folder;
    }
    crackdown::InstallGlyphOverlay(file_system, &GetInput(), folder, UserRoot());
    if (portuguese.ready) {
      const bool active = crackdown::localization::LinkPortugueseFolders(file_system, portuguese);
      REXLOG_INFO("Portuguese text: {}", active ? "active" : "not linked, English text kept");
    }
    if (online.ready) {
      const bool active = crackdown::localization::LinkOnlineNameFolders(file_system, online);
      REXLOG_INFO("Online wording: {}", active ? "active" : "not linked, the game's own wording kept");
    }
  }
  struct PortugueseInputs {
    std::filesystem::path game;
    std::filesystem::path update;
    std::filesystem::path user_data;
    std::filesystem::path free_for_all;
  };

  PortugueseInputs MakePortugueseInputs() {
    PortugueseInputs inputs{GameRoot(), {}, UserRoot(), {}};
    if (crackdown::RunningBuild() == crackdown::content::GuestBuild::kTitleUpdate6) {
      inputs.update = crackdown::TitleUpdateFolder(inputs.user_data);
      const auto* identity = crackdown::content::IdentityOf(crackdown::content::DlcPack::kFreeForAll);
      std::error_code ec;
      inputs.free_for_all = crackdown::DlcFolder(inputs.user_data) / identity->content_id;
      if (!std::filesystem::is_directory(inputs.free_for_all, ec)) {
        inputs.free_for_all.clear();
      }
    }
    return inputs;
  }

  // The translated text is built on a worker while the window starts, so a launch that needs a rebuild never stalls it.
  void StartPortuguesePreparation() {
    if (crackdown::IsPortugueseBrazil(crackdown::ActiveGameLanguage().key)) {
      const PortugueseInputs inputs = MakePortugueseInputs();
      crackdown::localization::BeginPortuguesePreparation(inputs.game, inputs.update, inputs.user_data,
                                                          inputs.free_for_all);
    }
  }

  std::filesystem::path GameRoot() {
    if (const auto given = args_.Get("game_data_root")) {
      return crackdown::PathFromUtf8(std::string(*given));
    }
    if (const auto given = args_.Get("title.game_root")) {
      return crackdown::PathFromUtf8(std::string(*given));
    }
    return GetTitleRuntime().GetTitlePaths().game_root.Get();
  }

  std::string SaveSwitchError() const {
    return startup_.save_switch.blocks_play() ? crackdown::DescribeSaveSwitch(startup_.save_switch) : std::string();
  }

  void LogInstalledContent(rex::kernel::TitleRuntime& title) {
    for (const std::string& line : crackdown::DescribeInstalledContent(
             crackdown::ListInstalledDlc(UserRoot()), crackdown::RunningBuild(),
             crackdown::Settings().getting_busy_enabled.Get())) {
      REXLOG_INFO("{}", line);
    }
    REXLOG_INFO("Title memory cap: {}",
                crackdown::DescribeTitleMemoryCap(title.GetRuntimeSettings().title_memory_mb.Get()));
  }

  void LogSaveGeneration() const {
    const crackdown::SaveSwitchResult& saves = startup_.save_switch;
    if (saves.status == crackdown::SaveSwitchStatus::kSwitched) {
      REXLOG_INFO("Save generation transition: {} -> {}", crackdown::SaveGenerationName(saves.from),
                  crackdown::SaveGenerationName(saves.to));
      if (saves.preserved_snapshot) {
        REXLOG_INFO("{} save snapshot preserved", crackdown::SaveGenerationName(saves.from));
      }
      if (saves.created_empty_snapshot) {
        REXLOG_INFO("No base snapshot found; creating empty base generation");
      }
      if (saves.restored_snapshot) {
        REXLOG_INFO("{} save snapshot restored", crackdown::SaveGenerationName(saves.to));
      }
    } else if (saves.ok()) {
      REXLOG_INFO("Save generation: {}", crackdown::SaveGenerationName(saves.to));
    } else {
      REXLOG_WARN("Save switch to {} not made: {}", crackdown::SaveGenerationName(saves.to),
                  crackdown::DescribeSaveSwitch(saves));
    }
  }

  void ToggleAchievements() {
    if (launcher_open_ || cheat_menu_) {
      return;
    }
    if (achievements_) {
      CloseAchievements();
    } else {
      OpenAchievements();
    }
  }

  void OpenAchievements() {
    if (achievements_ || cheat_menu_ || guide_ || !GetTitleRuntime().IsLoaded()) {
      return;
    }
    achievements_ = std::make_unique<crackdown::AchievementsOverlay>(
        GetUI(), GetTitleRuntime(),
        crackdown::AchievementsOverlay::Controls{
            .request_close = [this] { GetUI().PostTask([this] { CloseAchievements(); }); },
            .scroll_axis = [] { return crackdown::AchievementsScrollAxis(); },
        });
    achievements_guard_ = GetUI().AddDialog(*achievements_);
    crackdown::SetAchievementsModal(true);
    SetCursorOverlayOpen(true);
  }

  void CloseAchievements() {
    if (!achievements_) {
      return;
    }
    achievements_guard_ = {};
    achievements_.reset();
    crackdown::SetAchievementsModal(false);
    SetCursorOverlayOpen(false);
  }

  void ToggleCheatMenu() {
    switch (crackdown::cheats::MenuKeyPress(cheat_menu_ != nullptr, crackdown::cheats::OnlineLocked())) {
      case crackdown::cheats::MenuKeyAction::Close:
        cheat_menu_->RequestClose();
        break;
      case crackdown::cheats::MenuKeyAction::Open:
        OpenCheatMenu();
        break;
      case crackdown::cheats::MenuKeyAction::OnlineHint:
        if (launcher_open_ || achievements_ || guide_ || !GetTitleRuntime().IsLoaded()) {
          break;
        }
        crackdown::ShowNotice(crackdown::Tr(crackdown::cheats::kOnlineLockoutText));
        break;
    }
  }

  void OpenCheatMenu() {
    if (launcher_open_ || achievements_ || guide_ || !GetTitleRuntime().IsLoaded()) {
      return;
    }
    crackdown::cheats::SetMenuInputOpen(true);
    cheat_menu_ = std::make_unique<crackdown::CheatMenuOverlay>(crackdown::CheatMenuOverlay::Controls{
        .finished = [this] { GetUI().PostTask([this] { CloseCheatMenu(); }); },
    });
    cheat_menu_guard_ = GetUI().AddDialog(*cheat_menu_);
    SetCursorOverlayOpen(true);
  }

  void CloseCheatMenu() {
    if (!cheat_menu_) {
      return;
    }
    cheat_menu_guard_ = {};
    cheat_menu_.reset();
    crackdown::cheats::SetMenuInputOpen(false);
    SetCursorOverlayOpen(false);
  }

  // The Guide shares the cheat menu's input gate, so at most one of them, or the achievements list, is open.
  bool OpenGuide(const crackdown::GuideFocus& focus) {
    if (launcher_open_ || achievements_ || cheat_menu_ || guide_ || !GetTitleRuntime().IsLoaded()) {
      return false;
    }
    crackdown::cheats::SetMenuInputOpen(true);
    guide_ = std::make_unique<crackdown::GuideOverlay>(
        crackdown::GuideOverlay::Controls{.finished = [this] { GetUI().PostTask([this] { CloseGuide(); }); }},
        focus);
    guide_guard_ = GetUI().AddDialog(*guide_);
    SetCursorOverlayOpen(true);
    return true;
  }

  void CloseGuide() {
    if (!guide_) {
      return;
    }
    guide_guard_ = {};
    guide_.reset();
    crackdown::cheats::SetMenuInputOpen(false);
    SetCursorOverlayOpen(false);
  }

  void TeardownTitleUi() {
    crackdown::UninstallInviteUi();
    CloseGuide();
    CloseAchievements();
    CloseCheatMenu();
    cheat_menu_key_.reset();
    achievements_key_.reset();
  }

  std::filesystem::path LogsDir(const std::filesystem::path& user_data_root) const {
    const std::filesystem::path port_folder = crackdown::PortFolder();
    return crackdown::LogsFolder(port_folder, user_data_root, crackdown::ActiveLogFile(),
                                 port_folder != rex::platform::GetExecutableFolder());
  }

  crackdown::GraphicsFallbackInfo DescribeGameFiles(std::string_view failure_detail = {},
                                                    bool plugin_missing = false) {
    const std::filesystem::path game_root = GameRoot();
    crackdown::GraphicsFallbackInfo info;
    info.game_dir = crackdown::Utf8(game_root);
    switch (crackdown::CheckGameFiles(game_root).state) {
      case crackdown::GameFiles::kReady:
        info.game_files_status = "Ready";
        info.game_files_ready = true;
        break;
      case crackdown::GameFiles::kUnsupported:
        info.game_files_status = "Unsupported version";
        info.game_files_ready = false;
        break;
      default:
        info.game_files_status = "Setup required";
        info.game_files_ready = false;
        break;
    }
    crackdown::StartupErrorContext err;
    err.what_failed = "Crackdown could not initialize the graphics renderer.";
    err.backend = crackdown::GraphicsBackendName();
    err.configured_gpu = crackdown::Settings().graphics_adapter.Get();
    err.gpu_plugin_missing = plugin_missing;
    err.gpu_plugin_detail = std::string(failure_detail);
    err.compatible_gpu_found = !plugin_missing && !crackdown::ListGraphicsAdapters().empty();
    err.redacted_logs_hint = crackdown::RedactSensitivePath(crackdown::Utf8(LogsDir(UserRoot())));
    info.error_report = crackdown::FormatStartupErrorReport(err);
    return info;
  }

  // F11 changes the window at once and keeps the choice as the player's Display mode for the next start.
  void ToggleWindowMode() {
    const bool fullscreen = !WindowIsFullscreen(GetUI());
    const std::string value = fullscreen ? "true" : "false";
    SetWindowFullscreen(fullscreen);
    game_settings_.SaveNow(crackdown::kFullscreenKey, value);
  }

  void LogSessionHardwareSummary() {
    crackdown::SessionHardwareSummary summary{};
    summary.session_id = crackdown::CurrentSessionId();
    summary.parent_session_id = crackdown::ParentSessionId();
    summary.port_version = CRACKDOWN_PORT_VERSION;
    summary.code_revision = CRACKDOWN_BUILD_REVISION;
    summary.build_config = crackdown::BuildConfigurationName();
    summary.architecture = crackdown::ArchitectureName();
    summary.guest_variant = crackdown::GuestBuildName(crackdown::RunningBuild());
    summary.sdk_version = REXGLUE_VERSION_STRING;
    summary.runtime_fingerprint = crackdown::RuntimePatchFingerprint();
    summary.requested_renderer = crackdown::SettingText("gpu");
    summary.effective_renderer = crackdown::GraphicsBackendName();
    summary.requested_adapter = crackdown::Settings().graphics_adapter.Get();
    const std::vector<crackdown::GraphicsAdapter> adapters = crackdown::ListGraphicsAdapters();
    if (const auto resolved = crackdown::ResolveGraphicsAdapter(summary.requested_adapter, adapters)) {
      for (const crackdown::GraphicsAdapter& a : adapters) {
        if (a.index == *resolved) {
          summary.gpu_model = a.name;
          summary.gpu_vendor_id = a.vendor_id;
          summary.gpu_device_id = a.device_id;
          summary.gpu_dedicated_vram_bytes = a.dedicated_vram_bytes;
          summary.gpu_available_vram_bytes = a.available_vram_bytes;
          summary.gpu_driver_version = a.driver_version;
          break;
        }
      }
    }
    summary.cpu_model = crackdown::CpuDescription();
    summary.logical_cpus = crackdown::LogicalProcessorCount();
    summary.os_version = crackdown::OsDescription();
    const crackdown::PhysicalMemoryInfo mem = crackdown::QueryPhysicalMemory();
    summary.physical_mem_available_bytes = mem.available_bytes;
    summary.physical_mem_total_bytes = mem.total_bytes;
    summary.graphics_config = "aspect=" + crackdown::Settings().aspect_ratio.Get() +
                              " | render_scale=" + crackdown::SettingText("resolution_scale") +
                              " | internal_scale=" + crackdown::SettingText("internal_render_scale") +
                              " | msaa=" + crackdown::Settings().msaa_mode.Get() +
                              " | fullscreen=" + crackdown::SettingText("fullscreen");
    summary.audio_config = "backend=" + crackdown::SettingText("apu") +
                           " | max_queued_frames=" + crackdown::SettingText("apu_max_queued_frames");
    summary.detailed_logging = crackdown::DetailedLoggingEnabled();
    for (const std::string& line : crackdown::FormatSessionHeader(summary)) {
      REXLOG_INFO("{}", line);
    }
  }

  crackdown::GameSettings game_settings_;
  std::filesystem::path shipped_config_;
  std::filesystem::path inherited_log_;
  crackdown::StartupSelection startup_;
  rex::CLIArgList args_;
  rex::ScopeGuard derived_settings_;
  rex::ScopeGuard shader_wait_;
  rex::ScopeGuard listener_guard_;
  rex::ScopeGuard launcher_guard_;
  rex::ScopeGuard achievements_guard_;
  rex::ScopeGuard cheat_menu_guard_;
  rex::ScopeGuard guide_guard_;
  std::unique_ptr<crackdown::AchievementsOverlay> achievements_;
  std::unique_ptr<crackdown::CheatMenuOverlay> cheat_menu_;
  std::unique_ptr<crackdown::GuideOverlay> guide_;
  std::unique_ptr<crackdown::CheatMenuKey> cheat_menu_key_;
  std::unique_ptr<crackdown::CheatMenuKey> achievements_key_;
  crackdown::StartupStageTracker startup_stages_;
  crackdown::RelaunchLoopGuard relaunch_guard_;
  LauncherChoice launcher_choice_ = LauncherChoice::kNone;
  bool show_launcher_ = false;
  bool launcher_open_ = false;
  bool settings_registered_ = false;
  bool error_shown_ = false;
  std::atomic<bool> shutdown_started_ = false;
  static constexpr std::chrono::seconds kShutdownWatchdog{15};
};

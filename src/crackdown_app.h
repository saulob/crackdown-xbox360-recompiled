#pragma once

#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/input/input_system.h>
#include <rex/logging.h>
#include <rex/rex_app.h>
#include <rex/runtime.h>
#include <rex/version.h>
#include <rex/system/kernel_state.h>
#include <rex/ui/ui_event.h>
#include <rex/ui/windowed_app_context.h>

#include <trg/game_helpers.h>

#include "achievements_input.h"
#include "achievements_overlay.h"
#include "active_log.h"
#include "aspect_ratio.h"
#include "cache_device.h"
#include "cheat_menu_input.h"
#include "cheat_menu_key.h"
#include "cheat_menu_overlay.h"
#include "frame_counter.h"
#include "frame_rate.h"
#include "content_state.h"
#include "cpu_features.h"
#include "shader_cache_policy.h"
#include "controller_db.h"
#include "crash_report.h"
#include "diagnostics.h"
#include "game_files.h"
#include "glyph_overlay.h"
#include "graphics_adapters.h"
#include "guest_build.h"
#include "guest_image.h"
#include "guest_fault_log.h"
#include "hang_watchdog.h"
#include "input_focus.h"
#include "internal_render_scale.h"
#include "language_setting.h"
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
#include "orb_map.h"
#include "platform.h"
#include "present_effect_compat.h"
#include "privacy.h"
#include "session_log.h"
#include "settings.h"
#include "skip_intro.h"
#include "startup_selection.h"
#include "system_info.h"
#include "user_data.h"
#include "window_host.h"

class CrackdownApp : public rex::ReXApp {
 public:
  // The guest is chosen here, from the installed content, before the runtime is constructed: the image the runtime
  // gets is the selected guest's and no other guest is initialized.
  static std::unique_ptr<rex::ui::WindowedApp> Create(rex::ui::WindowedAppContext& ctx) {
    crackdown::InitializeProcessUptime();
    crackdown::GlobalLifecycle().SetStartupPhase(crackdown::StartupPhase::kGuestSelection);
    crackdown::SetApplicationId();
    const std::string explicit_root = rex::cvar::GetFlagByName("user_data_root");
    crackdown::StartupSelection startup = crackdown::SelectStartup(
        {crackdown::PortFolder(), explicit_root.empty() ? std::filesystem::path() : rex::to_path(explicit_root)},
        crackdown::FindGuestImage(crackdown::content::GuestBuild::kTitleUpdate6) != nullptr);
    const crackdown::GuestImage* guest = crackdown::SelectGuest(startup.build);
    if (!guest) {
      crackdown::GlobalLifecycle().RecordStartupFailure(
          crackdown::StartupPhase::kGuestSelection,
          "Installed content requires a guest build not present in this executable");
      crackdown::ShowFatalMessage("This program does not contain the game version the installed content needs. "
                                  "Reinstall the port.");
      std::_Exit(1);
    }
    return std::unique_ptr<CrackdownApp>(new CrackdownApp(ctx, "crackdown", *guest->image, std::move(startup)));
  }

 protected:
  CrackdownApp(rex::ui::WindowedAppContext& ctx, std::string_view name, rex::PPCImageInfo image,
               crackdown::StartupSelection startup)
      : rex::ReXApp(ctx, name, image), startup_(std::move(startup)) {}

  // On Windows ReXGlue converts the --*_root flags with the ANSI code page, so a UTF-8 path outside ASCII came out
  // garbled or threw. Such flags are held back from it and converted as UTF-8 in OnConfigurePaths.
  bool SetupEnvironment() override {
    const crackdown::CpuSupportDecision cpu_support =
        crackdown::EvaluateCpuSupport(crackdown::DetectHostCpuFeatures());
    if (!cpu_support.supported) {
      std::fprintf(stderr, "ERROR: Host CPU lacks required x86-64-v2 instructions (%s).\n",
                   cpu_support.missing_baseline.c_str());
      return false;
    }
#if defined(_WIN32)
    for (HeldPathFlag& flag : held_path_flags_) {
      const std::string value = rex::cvar::GetFlagByName(flag.name);
      if (std::ranges::any_of(value, [](char c) { return static_cast<unsigned char>(c) >= 0x80; }) &&
          rex::cvar::SetFlagByName(flag.name, "")) {
        flag.value = value;
      }
    }
#endif
    return rex::ReXApp::SetupEnvironment();
  }

  void OnConfigurePaths(rex::PathConfig& paths) override {
    crackdown::GlobalLifecycle().SetStartupPhase(crackdown::StartupPhase::kPathConfig);
    crackdown::ConsumeParentSessionFromEnvironment();
    RestoreHeldPathFlags(paths);
    shipped_config_ = paths.config_path;
    crackdown::InstallPresentEffectCompatibility();
    if (const auto inherited = crackdown::TakeInheritedSessionLog()) {
      rex::cvar::SetFlagFromCommandLine("log_file", crackdown::Utf8(*inherited));
      crackdown::InstallCrashReports();
    }
    const std::filesystem::path port_folder = crackdown::PortFolder();
    if (paths.game_data_root.empty()) {
      paths.game_data_root = port_folder / "game";
    }
    ChooseUserData(paths);
    crackdown::ConfigureHidMappingsFile(paths.user_data_root, port_folder);
    if (crackdown::RunningBuild() == crackdown::content::GuestBuild::kTitleUpdate6) {
      paths.update_data_root = crackdown::TitleUpdateFolder(paths.user_data_root);
      rex::cvar::SetFlagByName("xex_patch", "update:\\Default.xexp");
    }
    const bool appimage = port_folder != rex::filesystem::GetExecutableFolder();
    if (rex::cvar::GetFlagByName("log_file").empty()) {
      const std::filesystem::path logs = crackdown::LogsFolder(port_folder, paths.user_data_root, {}, appimage);
      std::string session_id;
      if (const std::filesystem::path file = crackdown::CreateSessionLogFile(logs, "crackdown", &session_id);
          !file.empty()) {
        crackdown::SetCurrentSessionId(std::move(session_id));
        rex::cvar::SetFlagByName("log_file", crackdown::Utf8(file));
      }
    }
  }

  bool SetupPresentation() override {
    crackdown::GlobalLifecycle().SetStartupPhase(crackdown::StartupPhase::kGraphicsInit);
    crackdown::GlobalLifecycle().RecordSubsystemTransition("graphics_init");
    startup_stages_.Mark(crackdown::StartupStage::kRendererInitStarted, crackdown::NowMonotonicNs());
    if (!crackdown::GraphicalSessionAvailable()) {
      crackdown::GlobalLifecycle().RecordStartupFailure(crackdown::StartupPhase::kGraphicsInit,
                                                        "No usable graphical display session");
      startup_stages_.Fail(crackdown::StartupStage::kRendererInitStarted, crackdown::NowMonotonicNs(),
                           "No usable graphical display session");
      REXLOG_ERROR("STARTUP FAILURE (graphics_init): No usable graphical display session");
      rex::FlushLogging();
      return false;
    }
    const std::string plugin_issue =
        crackdown::CheckGpuPluginConfig(rex::cvar::GetFlagByName("gpu_plugin"), shipped_config_);
    if (!plugin_issue.empty()) {
      crackdown::GlobalLifecycle().RecordStartupFailure(crackdown::StartupPhase::kGraphicsInit, plugin_issue);
      startup_stages_.Fail(crackdown::StartupStage::kRendererInitStarted, crackdown::NowMonotonicNs(), plugin_issue);
      REXLOG_ERROR("STARTUP FAILURE (graphics_init): {}", plugin_issue);
      rex::FlushLogging();
      crackdown::RunLauncherWithoutGraphics(DescribeGameFiles(plugin_issue, true));
      return false;
    }
    if (rex::ReXApp::SetupPresentation()) {
      const int64_t now_ns = crackdown::NowMonotonicNs();
      startup_stages_.Mark(crackdown::StartupStage::kRendererInitCompleted, now_ns);
      if (window()) {
        startup_stages_.Mark(crackdown::StartupStage::kWindowCreated, now_ns);
        AttachMouseFocusGate(window());
        if (!show_launcher_) {
          crackdown::SetWindowStartupCloak(window()->GetNativeWindowHandle(), false);
        }
      }
      crackdown::RecordGpuTimelineEvent("Presentation initialized");
      return true;
    }
    crackdown::GlobalLifecycle().RecordStartupFailure(crackdown::StartupPhase::kGraphicsInit,
                                                      "Graphics presentation initialization failed");
    startup_stages_.Fail(crackdown::StartupStage::kRendererInitStarted, crackdown::NowMonotonicNs(),
                         "Graphics presentation initialization failed");
    REXLOG_ERROR("STARTUP FAILURE (graphics_init): Graphics presentation unavailable");
    REXLOG_WARN("Graphics unavailable; showing the graphics error");
    rex::FlushLogging();
    crackdown::RunLauncherWithoutGraphics(DescribeGameFiles("Graphics presentation initialization failed", false));
    return false;
  }

  void OnPostInitLogging() override {
    crackdown::GlobalLifecycle().SetStartupPhase(crackdown::StartupPhase::kLoggingInit);
    if (crackdown::CurrentSessionId().empty()) {
      crackdown::SetCurrentSessionId(crackdown::GenerateSessionId());
    }
    crackdown::SetCrashSessionContext(crackdown::CurrentSessionId().c_str(),
                                      crackdown::BuildConfigurationName(),
                                      crackdown::GraphicsBackendName());
    crackdown::InstallCrashReports();
    crackdown::EnforceLogRetention(LogsDir(user_data_root()), crackdown::ActiveLogFile());
    if (crackdown::RecoverInterruptedInstall(game_data_root())) {
      REXLOG_WARN("Restored the game files after an interrupted install");
    }
    const crackdown::UserDataMessage message = crackdown::DescribeUserData(startup_.user_data);
    if (message.warning) {
      REXLOG_WARN("{}", crackdown::RedactSensitivePath(message.text));
    } else {
      REXLOG_INFO("{}", crackdown::RedactSensitivePath(message.text));
    }
    crackdown::GlobalLifecycle().SetStartupPhase(crackdown::StartupPhase::kSettingsLoad);
    crackdown::LoadPlayerSettings(crackdown::PlayerSettingsPath(user_data_root()));
    crackdown::ApplyDetailedLogging();
    crackdown::InstallSessionLogCleanup();
    REXLOG_INFO("Crackdown port {} ({}, {}, ReXGlue SDK {})", CRACKDOWN_PORT_VERSION,
                crackdown::ArchitectureName(), crackdown::GraphicsBackendName(), REXGLUE_VERSION_STRING);
    const crackdown::CpuSupportDecision cpu_support =
        crackdown::EvaluateCpuSupport(crackdown::DetectHostCpuFeatures());
    if (cpu_support.supported) {
      REXLOG_INFO("Host CPU ISA: {}", cpu_support.summary);
    } else {
      REXLOG_ERROR("Host CPU lacks required x86-64-v2 instructions: {}", cpu_support.missing_baseline);
    }
    REXLOG_INFO("Guest build: {}", crackdown::GuestBuildName(crackdown::RunningBuild()));
    LogSessionHardwareSummary();
    LogSaveGeneration();
    REXLOG_INFO("Save compatibility: {}", crackdown::SaveCompatibilityName(startup_.content.save));
    crackdown::ApplyGraphicsAdapter();
    {
      const char* worker_cvar = crackdown::PipelineWorkerCvarName();
      const std::string current_workers = rex::cvar::GetFlagByName(worker_cvar);
      const auto mem = crackdown::QueryPhysicalMemory();
      const uint64_t total_ram_mib = mem.total_bytes / (1024ull * 1024ull);
      const int cpus = crackdown::LogicalProcessorCount();
      if (const auto limit = crackdown::ResolvePipelineWorkerSetting(
              current_workers, cpus > 0 ? static_cast<uint32_t>(cpus) : 1u, total_ram_mib,
              crackdown::IsSteamDeckOrHandheldHost())) {
        if (rex::cvar::SetFlagByName(worker_cvar, std::to_string(*limit))) {
          REXLOG_INFO("Pipeline creation workers: {}={} (auto cap from {} CPUs, {} MiB RAM)",
                      worker_cvar, *limit, cpus, total_ram_mib);
        }
      }
    }
    crackdown::RecordDiagnosticEvent(crackdown::DiagnosticCategory::kStartup, "Logging and settings initialized");
  }

  void OnConfigureFonts(ImFontAtlas* atlas) override {
    crackdown::LoadLauncherFonts(atlas, window() ? float(window()->GetDpi()) / float(window()->GetMediumDpi()) : 1.0f);
  }

  void OnDpiScaleChanged(float scale) override {
    crackdown::UpdateLauncherFonts(imgui_drawer(), immediate_drawer(), scale);
  }

  void OnWindowFocusChanged(bool focused) override { OnWindowFocus(focused, window(), imgui_drawer()); }

  void OnWindowMinimized() override {
    window_minimized_ = true;
    crackdown::NotifyLauncherWindowMinimized(true);
  }

  void OnWindowRestored() override {
    window_minimized_ = false;
    crackdown::NotifyLauncherWindowMinimized(false);
  }

  void OnWindowResized(uint32_t, uint32_t) override { crackdown::NotifyLauncherWindowResized(); }

  void OnPreSetup(rex::RuntimeConfig&) override {
    startup_stages_.Start(crackdown::NowMonotonicNs());
    game_settings_.Capture(crackdown::PlayerSettingsPath(user_data_root()), shipped_config_);
    rex::cvar::SetFlagByName(
        "user_language",
        std::to_string(crackdown::LanguageFor(REXCVAR_GET(crackdown_language)).xbox_language));
    startup_stages_.Mark(crackdown::StartupStage::kSettingsReady, crackdown::NowMonotonicNs());
    show_launcher_ = crackdown::ShouldShowLauncher(game_data_root(), !crackdown::content::UnsafeContent(startup_.content));
    if (show_launcher_) {
      crackdown::PrepareLauncherWindow();
    } else {
      crackdown::RequestPreShowStartupCloak(false);
    }
    game_settings_.MarkWindowCreated();
    crackdown::FitWindowToDisplay();
  }

  std::optional<rex::PathConfig> OnFinalizePaths(const rex::PathConfig& defaults,
                                                 std::function<void(rex::PathConfig)> resume) override {
    if (window()) {
      window()->SetTitle(kWindowTitle);
      if (rex::cvar::GetFlagByName(crackdown::kLauncherHandoffKey) == "true") {
        rex::cvar::ResetToDefault(crackdown::kLauncherHandoffKey);
        crackdown::CompleteLauncherHandoff(window()->GetNativeWindowHandle());
      }
    }
    crackdown::ApplyWindowIcon();
    game_settings_.CaptureLateRegistered();
    if (!show_launcher_ && crackdown::ShiftHeldAfterWindowOpened()) {
      show_launcher_ = true;
    }
    if (!show_launcher_) {
      if (window()) {
        crackdown::SetWindowStartupCloak(window()->GetNativeWindowHandle(), false);
      }
      crackdown::ApplyAspectRatio();
      crackdown::ApplyInternalRenderPath();
      crackdown::ApplyMultisampling();
      return defaults;
    }
    if (!imgui_drawer()) {
      if (window()) {
        crackdown::SetWindowStartupCloak(window()->GetNativeWindowHandle(), false);
      }
      game_settings_.Apply();
      return defaults;
    }
    if (crackdown::CheckGameFiles(game_data_root()).state == crackdown::GameFiles::kReady) {
      show_launcher_after_runtime_ = true;
      crackdown::ApplyAspectRatio();
      crackdown::ApplyInternalRenderPath();
      crackdown::ApplyMultisampling();
      return defaults;
    }
    REXLOG_INFO("Launcher shown");
    launcher_open_ = true;
    crackdown::ShowLauncher(imgui_drawer(),
                            {defaults.game_data_root, defaults.user_data_root,
                             crackdown::PlayerSettingsPath(defaults.user_data_root), LogsDir(defaults.user_data_root),
                             startup_.user_data.outcome, SaveSwitchError()},
                            game_settings_, {nullptr, immediate_drawer(), nullptr},
                            MakeLauncherCallbacks([resume, defaults] { resume(defaults); }));
    return std::nullopt;
  }

  // With game files installed, the launcher opens after the runtime to read its achievement manager.
  void LaunchModule() override {
    if (!show_launcher_after_runtime_) {
      crackdown::GlobalLifecycle().SetStartupPhase(crackdown::StartupPhase::kGuestExecution);
      crackdown::GlobalLifecycle().RecordSubsystemTransition("guest_launch");
      crackdown::RecordDiagnosticEvent(crackdown::DiagnosticCategory::kStartup, "Launching guest module");
      ReXApp::LaunchModule();
      return;
    }
    show_launcher_after_runtime_ = false;
    crackdown::GlobalLifecycle().SetStartupPhase(crackdown::StartupPhase::kLauncherUi);
    crackdown::GlobalLifecycle().RecordSubsystemTransition("launcher_ui");
    REXLOG_INFO("Launcher shown after the runtime");
    launcher_open_ = true;
    SetCursorOverlayOpen(true);
    crackdown::LauncherCallbacks callbacks = MakeLauncherCallbacks([this] {
      crackdown::GlobalLifecycle().SetStartupPhase(crackdown::StartupPhase::kGuestExecution);
      crackdown::GlobalLifecycle().RecordSubsystemTransition("guest_launch");
      crackdown::RecordDiagnosticEvent(crackdown::DiagnosticCategory::kStartup, "Launching guest module from launcher");
      ReXApp::LaunchModule();
    });
    // Settings the runtime reads at startup take effect only in a new process.
    callbacks.window_changed = [this] { return game_settings_.WindowChanged() || game_settings_.RuntimeChanged(); };
    crackdown::ShowLauncher(imgui_drawer(),
                            {game_data_root(), user_data_root(), crackdown::PlayerSettingsPath(user_data_root()),
                             LogsDir(user_data_root()), startup_.user_data.outcome, SaveSwitchError()},
                            game_settings_, {runtime(), immediate_drawer(), &achievements()}, std::move(callbacks));
  }

  void OnPostLaunchModule(rex::system::XThread*) override {
    REXLOG_INFO("Gameplay: guest main thread starting");
    rex::FlushLogging();
  }

  // F7 toggles the overlay owned here; ReXApp's own list has no B, X or controller handling.
  std::unique_ptr<rex::ui::ImGuiDialog> CreateAchievementsOverlay() override {
    if (launcher_open_ || cheat_menu_) {
      return nullptr;
    }
    if (achievements_) {
      CloseAchievements();
    } else {
      OpenAchievements();
    }
    return nullptr;
  }

  void OnPostSetup() override {
    const crackdown::WindowSize picture =
        crackdown::RenderPicture(crackdown::ParseAspectRatio(REXCVAR_GET(crackdown_aspect_ratio)));
    REXLOG_INFO("{}", crackdown::DescribeInternalRenderResolution(
                          picture, std::max(1, std::atoi(rex::cvar::GetFlagByName("resolution_scale").c_str())),
                          std::atoi(rex::cvar::GetFlagByName("internal_render_scale").c_str())));
#if defined(_WIN32)
    REXLOG_INFO("Scheduling: {}", trg::TuneProcessScheduling());
#endif
    if (window()) {
      const uint32_t width = window()->GetActualLogicalWidth();
      const uint32_t height = window()->GetActualLogicalHeight();
      if (width != 0 && height != 0) {
        REXLOG_INFO("Window: {}x{} at {} DPI, {}", width, height, window()->GetDpi(),
                    window()->IsFullscreen() ? "borderless fullscreen" : "windowed");
      }
    }
    if (runtime()) {
      MountCacheDevice(runtime()->file_system(), user_data_root());
      crackdown::InstallCrashDiagnostics(runtime()->virtual_membase());
      crackdown::InstallGlyphOverlay(runtime()->file_system(), game_data_root(), user_data_root(),
                                     crackdown::LanguageFor(REXCVAR_GET(crackdown_language)).key);
      // Crackdown has no local split screen and polls user 0 (XUSER_INDEX_ANY is pinned there), so every pad drives
      // user 0 instead of the default one-pad-per-user slots.
      if (auto* input = static_cast<rex::input::InputSystem*>(runtime()->input_system())) {
        input->SetDeviceAssignment(std::make_unique<rex::input::SharedAssignment>());
        input->SetActiveCallback([this] { return crackdown::GameReadsInput(LocalInputAccepted(), launcher_open_); });
      }
    }
    if (window()) {
      AttachWindowHost(
          window(), app_context(),
          [this] {
            rex::ui::ImGuiDrawer* drawer = imgui_drawer();
            return drawer && drawer->GetIO().WantCaptureMouse;
          },
          [this] { ToggleWindowMode(); });
      SetCursorOverlayOpen(launcher_open_);
      crackdown::AttachFrameRate(window(), app_context());
      crackdown::CheckWindowDisplay(window()->GetNativeWindowHandle(), REXCVAR_GET(monitor));
      crackdown::StartHangWatchdog(window()->GetNativeWindowHandle(), LogsDir(user_data_root()));
      crackdown::mouse_look::Install(window());
    }
    crackdown::mouse_look::Configure();
    if (imgui_drawer()) {
      crackdown::CreateFrameCounter(imgui_drawer());
      crackdown::orb_map::CreateOverlay(imgui_drawer());
      CreateCursorSync(imgui_drawer());
    }
    game_settings_.MarkRuntimeBuilt();
    crackdown::SetAchievementsCloseRequest(
        [this] { app_context().CallInUIThreadDeferred([this] { CloseAchievements(); }); });
    crackdown::main_menu_quit::SetQuitHandler([this] { RequestHardExitFromUIThread(); });
    crackdown::main_menu_quit::Install();
    InstallSkipIntro();
    if (window()) {
      cheat_menu_key_ = std::make_unique<crackdown::CheatMenuKey>(
          window(), [this] { app_context().CallInUIThreadDeferred([this] { ToggleCheatMenu(); }); });
    }
    crackdown::GlobalLifecycle().SetStartupPhase(crackdown::StartupPhase::kRunning);
    crackdown::GlobalLifecycle().RecordSubsystemTransition("running");
    crackdown::RecordDiagnosticEvent(crackdown::DiagnosticCategory::kLifecycle, "Runtime setup complete");
  }

  void OnFileDrop(rex::ui::FileDropEvent& e) override { crackdown::LauncherFileDropped(e.filename()); }

  void OnShutdown() override {
    crackdown::GlobalLifecycle().RecordExit(crackdown::ExitClassification::kNormalGuestExit);
    crackdown::GlobalLifecycle().SetStartupPhase(crackdown::StartupPhase::kShutdown);
    CloseAchievements();
    cheat_menu_key_.reset();
    CloseCheatMenu();
    crackdown::mouse_look::Uninstall();
    DetachWindowHost();
    // ReXApp destroys the window before the runtime; the input drivers must detach while it still exists.
    if (auto* input = runtime() ? runtime()->input_system() : nullptr) {
      input->Shutdown();
    }
    crackdown::DetachFrameRate();
    crackdown::FinalizeSessionLog();
    crackdown::ShutdownCrashReports();
  }

  // The hard-exit path must not wait for guest threads: the OS reclaims the process. Finalizing here is the
  // only chance to apply the logging policy before the hard exit.
  void OnClosing(rex::ui::UIEvent& e) override {
    (void)e;
    crackdown::GlobalLifecycle().RecordExit(crackdown::ExitClassification::kWindowClose);
    HardExitFromUIThread();
  }

 private:
  void RequestHardExitFromUIThread() {
    crackdown::GlobalLifecycle().RecordExit(crackdown::ExitClassification::kInGameQuit);
    app_context().CallInUIThreadDeferred([this] { HardExitFromUIThread(); });
  }

  void HardExitFromUIThread() {
    DetachWindowHost();
    REXLOG_INFO("Window closing, hard-exiting process.");
    crackdown::FinalizeSessionLog();
    rex::FlushLogging();
    std::_Exit(0);
  }

  std::string SaveSwitchError() const {
    return startup_.save_switch.blocks_play() ? crackdown::DescribeSaveSwitch(startup_.save_switch) : std::string();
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

  crackdown::LauncherCallbacks MakeLauncherCallbacks(std::function<void()> start) {
    crackdown::LauncherCallbacks callbacks;
    callbacks.play = [this, start] {
      launcher_open_ = false;
      SetCursorOverlayOpen(false);
      app_context().CallInUIThreadDeferred([this, start] {
        game_settings_.Apply();
        crackdown::ApplyDetailedLogging();
        game_settings_.ApplyDisplayMode();
        start();
      });
    };
    callbacks.window_changed = [this] { return game_settings_.WindowChanged(); };
    callbacks.restart = [this] {
      if (!relaunch_guard_.TryReserveRelaunch()) {
        REXLOG_WARN("Relaunch blocked: bounded relaunch attempt limit ({}) reached",
                    crackdown::kMaxRelaunchAttempts);
        return false;
      }
      crackdown::GlobalLifecycle().RecordExit(crackdown::ExitClassification::kSettingsRelaunch);
      if (!crackdown::RelaunchSelf(L"--crackdown_skip_launcher=true")) {
        relaunch_guard_.CancelFailedRelaunch();
        return false;
      }
      app_context().CallInUIThreadDeferred([this] { app_context().QuitFromUIThread(); });
      return true;
    };
    callbacks.quit = [this] {
      crackdown::GlobalLifecycle().RecordExit(crackdown::ExitClassification::kLauncherQuit);
      launcher_open_ = false;
      SetCursorOverlayOpen(false);
      app_context().CallInUIThreadDeferred([this] { app_context().QuitFromUIThread(); });
    };
    callbacks.window_handle = [this] { return window() ? window()->GetNativeWindowHandle() : nullptr; };
    callbacks.window_fullscreen = [this] { return window() && window()->IsFullscreen(); };
    callbacks.set_window_fullscreen = [this](bool fullscreen) {
      if (window()) {
        window()->SetFullscreen(fullscreen);
      }
    };
    callbacks.window_minimized = [this] { return window_minimized_; };
    return callbacks;
  }

  void OpenAchievements() {
    if (achievements_ || cheat_menu_ || !runtime() || !runtime()->kernel_state() || !imgui_drawer() ||
        !immediate_drawer()) {
      return;
    }
    achievements_ = std::make_unique<crackdown::AchievementsOverlay>(
        imgui_drawer(), immediate_drawer(), runtime(), &achievements(),
        crackdown::AchievementsOverlay::Controls{
            .request_close = [this] { app_context().CallInUIThreadDeferred([this] { CloseAchievements(); }); },
            .scroll_axis = [] { return crackdown::AchievementsScrollAxis(); },
        });
    crackdown::SetAchievementsModal(true);
    SetCursorOverlayOpen(true);
  }

  void CloseAchievements() {
    if (!achievements_) {
      return;
    }
    achievements_.reset();
    crackdown::SetAchievementsModal(false);
    SetCursorOverlayOpen(false);
  }

  void ToggleCheatMenu() {
    if (cheat_menu_) {
      cheat_menu_->RequestClose();
    } else {
      OpenCheatMenu();
    }
  }

  void OpenCheatMenu() {
    if (launcher_open_ || achievements_ || !runtime() || !imgui_drawer()) {
      return;
    }
    crackdown::cheats::SetMenuInputOpen(true);
    cheat_menu_ = std::make_unique<crackdown::CheatMenuOverlay>(
        imgui_drawer(), crackdown::CheatMenuOverlay::Controls{
                            .finished = [this] { app_context().CallInUIThreadDeferred([this] { CloseCheatMenu(); }); },
                        });
    SetCursorOverlayOpen(true);
  }

  void CloseCheatMenu() {
    if (!cheat_menu_) {
      return;
    }
    cheat_menu_.reset();
    crackdown::cheats::SetMenuInputOpen(false);
    SetCursorOverlayOpen(false);
  }

  std::filesystem::path LogsDir(const std::filesystem::path& user_data_root) const {
    const std::filesystem::path port_folder = crackdown::PortFolder();
    return crackdown::LogsFolder(port_folder, user_data_root, crackdown::ActiveLogFile(),
                                 port_folder != rex::filesystem::GetExecutableFolder());
  }

  crackdown::GraphicsFallbackInfo DescribeGameFiles(std::string_view failure_detail = {},
                                                    bool plugin_missing = false) const {
    const std::string folder = crackdown::Utf8(game_data_root());
    crackdown::GraphicsFallbackInfo info;
    info.game_dir = folder;
    switch (crackdown::CheckGameFiles(game_data_root()).state) {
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
    err.configured_gpu = rex::cvar::GetFlagByName("crackdown_graphics_adapter");
    err.gpu_plugin_missing = plugin_missing;
    err.gpu_plugin_detail = std::string(failure_detail);
    err.compatible_gpu_found = !plugin_missing && !crackdown::ListGraphicsAdapters().empty();
    err.redacted_logs_hint = crackdown::RedactSensitivePath(crackdown::Utf8(LogsDir(user_data_root())));
    info.error_report = crackdown::FormatStartupErrorReport(err);
    return info;
  }

  // F11 changes the window at once and keeps the choice as the player's Display mode for the next start.
  void ToggleWindowMode() {
    const bool fullscreen = !window()->IsFullscreen();
    const std::string value = fullscreen ? "true" : "false";
    window()->SetFullscreen(fullscreen);
    rex::cvar::SetFlagByName(crackdown::kFullscreenKey, value);
    game_settings_.SaveNow(crackdown::kFullscreenKey, value);
  }

  void LogSessionHardwareSummary() const {
    crackdown::SessionHardwareSummary summary{};
    summary.session_id = crackdown::CurrentSessionId();
    summary.parent_session_id = crackdown::ParentSessionId();
    summary.port_version = CRACKDOWN_PORT_VERSION;
    summary.build_config = crackdown::BuildConfigurationName();
    summary.architecture = crackdown::ArchitectureName();
    summary.guest_variant = crackdown::GuestBuildName(crackdown::RunningBuild());
    summary.sdk_version = REXGLUE_VERSION_STRING;
    summary.runtime_fingerprint = crackdown::RuntimePatchFingerprint();
    summary.requested_renderer = rex::cvar::GetFlagByName("gpu");
    summary.effective_renderer = crackdown::GraphicsBackendName();
    summary.requested_adapter = rex::cvar::GetFlagByName("crackdown_graphics_adapter");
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
    summary.graphics_config =
        "aspect=" + rex::cvar::GetFlagByName("crackdown_aspect_ratio") +
        " | render_scale=" + rex::cvar::GetFlagByName("resolution_scale") +
        " | internal_scale=" + rex::cvar::GetFlagByName("internal_render_scale") +
        " | fullscreen=" + rex::cvar::GetFlagByName("fullscreen");
    summary.audio_config =
        "backend=" + rex::cvar::GetFlagByName("apu") +
        " | max_queued_frames=" + rex::cvar::GetFlagByName("apu_max_queued_frames");
    summary.detailed_logging = crackdown::DetailedLoggingEnabled();
    for (const std::string& line : crackdown::FormatSessionHeader(summary)) {
      REXLOG_INFO("{}", line);
    }
  }

  // The user data folder is the one the guest was selected from (see Create). The cache folder ReXGlue derived from the
  // system root follows it unless it was set explicitly.
  void ChooseUserData(rex::PathConfig& paths) {
    const crackdown::UserDataSelection& user_data = startup_.user_data;
    if (user_data.outcome == crackdown::UserDataOutcome::kNotWritable) {
      crackdown::GlobalLifecycle().RecordStartupFailure(crackdown::StartupPhase::kPathConfig,
                                                        "User data directory is not writable");
      crackdown::ShowFatalMessage(crackdown::UserDataNotWritableText(user_data));
      std::_Exit(1);
    }
    if (user_data.root == paths.user_data_root) {
      return;
    }
    paths.user_data_root = user_data.root;
    if (REXCVAR_GET(cache_root).empty()) {
      paths.cache_root = user_data.root / "cache";
    }
  }

  struct HeldPathFlag {
    const char* name;
    std::filesystem::path rex::PathConfig::*path;
    std::string value;
  };

  void RestoreHeldPathFlags(rex::PathConfig& paths) {
    bool user_data_held = false;
    for (const HeldPathFlag& flag : held_path_flags_) {
      if (!flag.value.empty()) {
        rex::cvar::SetFlagByName(flag.name, flag.value);
        paths.*flag.path = rex::to_path(flag.value);
        user_data_held |= flag.path == &rex::PathConfig::user_data_root;
      }
    }
    if (user_data_held && REXCVAR_GET(cache_root).empty()) {
      paths.cache_root = paths.user_data_root / "cache";
    }
  }

  std::array<HeldPathFlag, 5> held_path_flags_{{
      {"game_data_root", &rex::PathConfig::game_data_root, {}},
      {"user_data_root", &rex::PathConfig::user_data_root, {}},
      {"update_data_root", &rex::PathConfig::update_data_root, {}},
      {"cache_root", &rex::PathConfig::cache_root, {}},
      {"metadata_root", &rex::PathConfig::metadata_root, {}},
  }};
  crackdown::GameSettings game_settings_;
  std::filesystem::path shipped_config_;
  crackdown::StartupSelection startup_;
  std::unique_ptr<crackdown::AchievementsOverlay> achievements_;
  std::unique_ptr<crackdown::CheatMenuOverlay> cheat_menu_;
  std::unique_ptr<crackdown::CheatMenuKey> cheat_menu_key_;
  crackdown::StartupStageTracker startup_stages_;
  crackdown::RelaunchLoopGuard relaunch_guard_;
  bool show_launcher_ = false;
  bool show_launcher_after_runtime_ = false;
  bool launcher_open_ = false;
  bool window_minimized_ = false;
};

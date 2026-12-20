#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>

#include <cstdint>

#include "field_of_view_math.h"
#include "getting_busy.h"
#include "setting_access.h"
#include "trg/settings.h"
#include "ui_fit.h"

#include "window_placement.h"

namespace crackdown {

// The port's own settings. Players' files keep the v0.10 names (crackdown_frame_rate and so on); setting_access.cpp maps
// them to these.
class CrackdownSettings : public rex::SettingOwner {
 public:
  CrackdownSettings() : SettingOwner("crackdown") {}

  REX_SETTING(bool, launcher, true, "Show the launcher before the game starts (hold Shift at start to force it)");
  REX_SETTING(bool, skip_launcher, false, "Skip the launcher once (set when the launcher restarts the game)");
  REX_SETTING(bool, skip_intro, false, "Start directly at the title screen");
  REX_SETTING(bool, free_aim, false, "Free Aim: LT aims without locking on to targets");
  REX_SETTING(bool, pc_driving, false, "PC-style driving: the driving keys replace their other bindings while driving");
  REX_SETTING(std::string, keybind_next_weapon, "WheelUp,WheelDown", "Keys that switch equipment during gameplay");
  REX_SETTING(std::string, keybind_drive_accelerate, "W", "PC-style driving keys that accelerate");
  REX_SETTING(std::string, keybind_drive_reverse, "S", "PC-style driving keys that brake and reverse");
  REX_SETTING(std::string, keybind_drive_left, "A", "PC-style driving keys that steer left");
  REX_SETTING(std::string, keybind_drive_right, "D", "PC-style driving keys that steer right");
  REX_SETTING(bool, getting_busy_enabled, true,
              "Getting Busy Bonus Pack: its weapons, Agency vehicles and activities, which Free-For-All carries");
  REX_SETTING(rex::i32, frame_rate, 60,
              "Frame rate: 30 (the console's), 60, 90, 120, 144, 165, 240, or 0 for unlimited; other values use 60");
  REX_SETTING(bool, show_fps, true, "Show the frame rate in the window title");
  REX_SETTING(bool, show_render_resolution, false, "Show the render resolution in the window title");
  REX_SETTING(bool, show_frame_counter, false, "Show the frame rate in the corner (F2 toggles it while playing)");
  REX_SETTING(std::string, msaa_mode, "2x",
              "Multisampling: off (single-sample render targets), 2x, or 4x (draws the game's 2x targets with 4x MSAA "
              "for GPUs or drivers whose native 2x MSAA misrenders)",
              rex::Allowed("off", "2x", "4x"));
  REX_SETTING(rex::i32, log_max_file_size_mb, 30,
              "Size at which a session log stops taking routine lines, 0 for no limit", rex::Range{0, 1024});
  REX_SETTING(bool, detailed_logging, true, "Keep logs for normal sessions (crash logs are always preserved)");
  REX_SETTING(std::string, graphics_adapter, "auto",
              "Graphics card: the index the backend's adapter setting takes; anything else uses the first adapter");
  REX_SETTING(std::string, aspect_ratio, "16:9",
              "Aspect ratio the game renders in: 16:9, 16:10, 21:9, 32:9, 4:3, 5:4, or auto for the display's shape");
  REX_SETTING(rex::i32, field_of_view, fov::kOriginalDegrees,
              "Field of view of the game camera: degrees across a 4:3 picture; 70 is the original view",
              rex::Range{fov::kMinDegrees, fov::kMaxDegrees});
  REX_SETTING(std::string, language, "en-US",
              "Language of the game, the launcher and the overlays: en-US, pt-BR, fr-FR and so on");
  REX_SETTING(rex::i32, launcher_x, 0, "Launcher window left edge, written by the launcher");
  REX_SETTING(rex::i32, launcher_y, 0, "Launcher window top edge, written by the launcher");
  REX_SETTING(rex::i32, launcher_width, 0, "Launcher window restored width, written by the launcher");
  REX_SETTING(rex::i32, launcher_height, 0, "Launcher window restored height, written by the launcher");
  REX_SETTING(bool, launcher_maximized, false, "Launcher window was maximized when closed");
  REX_SETTING(bool, launcher_fullscreen, false, "Launcher was left in its own F11 fullscreen, written by the launcher");
  REX_SETTING(std::string, window_size_units, "",
              "Units of ui.window_width and ui.window_height: physical, or empty for the old logical pixels that the "
              "next start converts");
  REX_SETTING(bool, launcher_handoff, false, "Process was started via a launcher-to-game handoff");
  REX_SETTING(rex::i32, relaunch_attempt, 0, "Bounded relaunch attempt counter to prevent relaunch loops");
  REX_SETTING(bool, sharp_hud_text, true,
              "Redraw the HUD's Latin text from Arial at the render resolution; off enlarges the game's own glyphs");
  REX_SETTING(std::string, button_prompts, "auto", "Controller button prompts: auto, xbox or playstation",
              rex::Allowed("auto", "xbox", "playstation"));
  REX_SETTING(rex::i32, debug_frame_dips, 0, "Debug: milliseconds of artificial frame dips");
  REX_SETTING(bool, native_audio_mixer_priority, true, "Raise the audio mixer thread priority");
  REX_SETTING(rex::i32, resolution_scale, 1,
              "Draw resolution scale applied to both axes of gpu.resolution_scale_x and _y", rex::Range{1, 8},
              rex::kRequiresRestart);
  REX_SETTING(bool, cheat_infinite_health, false, "Infinite Health cheat");
  REX_SETTING(rex::i32, cheat_movement_speed, 0, "Movement Speed cheat: 0 (Off), 2, 4, 6, 8 or 10");
  REX_SETTING(rex::i32, cheat_jump_height, 0, "Jump Height cheat: 0 (Off), 2, 4, 6, 8, 10, 15, 20, 25 or 30");
  REX_SETTING(bool, cheat_no_fall_damage, false, "No Fall Damage cheat");
  REX_SETTING(bool, cheat_infinite_ammo, false, "Infinite Ammo cheat");
  REX_SETTING(bool, cheat_infinite_grenades, false, "Infinite Grenades cheat");
  REX_SETTING(bool, cheat_infinite_vehicle_health, false, "Infinite Vehicle Health cheat");
  REX_SETTING(rex::i32, cheat_vehicle_speed, 0, "Vehicle Speed cheat: 0 (Off), 2, 4 or 6");
  REX_SETTING(rex::i32, cheat_agility_orbs_on_map, 0,
              "Uncollected agility orbs: 0 (Off), 1 (Minimap) or 2 (Minimap and world map)");
  REX_SETTING(rex::i32, cheat_hidden_orbs_on_map, 0,
              "Uncollected hidden orbs: 0 (Off), 1 (Minimap) or 2 (Minimap and world map)");
  REX_SETTING(bool, online_enabled, false, "Online play: friends, and the game's own co-op sessions over the internet");
  REX_SETTING(std::string, online_name, "Player", "Name other players see during online play");
  REX_SETTING(bool, online_lobby_visible, false, "Lists this player in the public online Lobby while Online play is on");
  REX_SETTING(bool, online_ping_display, false, "Shows the round trip to the other player during an online session");
  REX_SETTING(std::string, online_connection_test, "",
              "Configuration of the last Connection test finished with Online play on, written by the launcher; empty: "
              "none since Online play was turned on");
};

// The one instance. The app registers it with the registry in OnConfigure and unregisters it on release.
CrackdownSettings& Settings();


// Allowing tearing is VSync Off. Each platform's presenter has its own setting for it.
#if defined(_WIN32)
inline constexpr char kTearingSetting[] = "d3d12_allow_variable_refresh_rate_and_tearing";
#else
inline constexpr char kTearingSetting[] = "vulkan_allow_present_mode_immediate";
#endif
inline constexpr char kFullscreenKey[] = "fullscreen";

// The cheats the launcher saved become the values the game starts with.
void SyncSavedCheats();

// Makes the file loadable (ReXGlue discards a whole file for one invalid line), then loads it.
void LoadPlayerSettings(const std::filesystem::path& path);

// Removes a renderer choice the runtime cannot select from `file`, keeping the original as a .bak.
void MigrateRendererSetting(const std::filesystem::path& file);

// Renames the flat setting names ReXGlue retired in `file` (retired_settings.h), keeping the original as a .bak.
void MigrateRetiredSettings(const std::filesystem::path& file);

// Moves `file` to the current setting names and drops the settings nothing reads, keeping the original as a .bak.
void MigrateStoredSettings(const std::filesystem::path& file);

// Sets gpu.xenos.native_2x_msaa and gpu.xenos.single_sample_surfaces from the launcher's Multisampling choice.
void ApplyMultisampling(rex::SettingLayer layer = rex::SettingLayer::kRuntime);

// Sets the guest video mode to the Aspect Ratio's canvas, whatever the window size. 16:9 Original sets none. Auto takes
// the display's shape: the monitor when `fullscreen` (by default the current setting), else the window. The video mode
// is read when the title starts, so a later change applies in the next process.
void ApplyAspectRatio(rex::SettingLayer layer = rex::SettingLayer::kRuntime,
                      std::optional<bool> fullscreen = std::nullopt);

// The canvas width this session renders, and the camera aspect it needs, or nullopt for the game's own 16:9 camera.
// Both follow the last ApplyAspectRatio.
int ActiveCanvasWidth();
std::optional<double> ActiveCameraAspect();
// The 16:9 fit of the HUD and XUI frame for that canvas; none for 16:9 Original.
UiFit ActiveUiFit();

// Converts a player file's Window size from logical to physical pixels once; see MigrateWindowSizeUnits.
void MigrateWindowSizeSetting(const std::filesystem::path& path);

// Keeps the player's fullscreen, window size and monitor settings before the launcher sets its own window's.
void RememberPlayerWindow();
// The player's value of a setting, which for the window settings is the one RememberPlayerWindow kept.
std::string PlayerSettingText(std::string_view key);

// Makes the backend's render target path the host one when Internal render resolution is below 100%. The path is
// init-only, so call it while the app configures.
void ApplyInternalRenderPath(rex::SettingLayer layer = rex::SettingLayer::kRuntime);
// Sets gpu.resolution_scale_x and _y, which the backend reads once at start, from the launcher's Render resolution.
void ApplyResolutionScale(rex::SettingLayer layer = rex::SettingLayer::kRuntime);

// Sets the backend's adapter from the launcher's Graphics card choice, which becomes the first adapter when it names none
// that is present. The adapter is init-only, so call it while the app configures.
void ApplyGraphicsAdapter(rex::SettingLayer layer = rex::SettingLayer::kRuntime);

// Shrinks the requested client size, physical pixels, until it and the window frame fit the work area of the display
// the `monitor` setting names. Call before the window exists.
void FitWindowToDisplay();

// The launcher window placement loaded from the player file.
WindowPlacement SavedLauncherPlacement();
bool SavedLauncherFullscreen();

// Edits stay pending until Save() or Apply(), so nothing reaches the window while the launcher is open.
class GameSettings final : public trg::SettingsStore {
 public:
  // The settings file is TOML, so toggles are written as true and false.
  GameSettings() {
    true_value = "true";
    false_value = "false";
  }

  // Takes the settings in effect now as the saved state.
  void Capture(const std::filesystem::path& player_file, const std::filesystem::path& shipped_config);
  // Takes the settings that were not registered at Capture (the Xenos graphics cvars). Call once after
  // SetupPresentation and before the launcher is shown.
  void CaptureLateRegistered();

  std::string Get(std::string_view key, std::string_view def = {}) const override;
  void Set(std::string_view key, std::string value) override;
  bool Save() override;
  // Writes the given values at once. Pending edits stay pending, and Reset never touches them.
  bool SaveNow(const SettingValues& values);
  // Writes one setting now and keeps its saved and pending values in step.
  bool SaveNow(std::string_view key, std::string value);
  void ResetToDefaults() override;

  // Sets the running game's cvars that differ from the pending values, except the window mode.
  void Apply() const;
  // Sets the window mode from the pending value. Call once the launcher is no longer fullscreen.
  void ApplyDisplayMode() const;

  // Records the window settings this process creates its window with.
  void MarkWindowCreated();
  // Whether the pending window size, monitor, VSync or graphics card needs a new process.
  bool WindowChanged() const;
  // Records the pending settings the runtime is built with.
  void MarkRuntimeBuilt();
  // Whether a pending game setting differs from the one the runtime was built with.
  bool RuntimeChanged() const;

 private:
  std::filesystem::path player_file_;
  std::filesystem::path shipped_config_;
  std::map<std::string, std::string> saved_;
  std::map<std::string, std::string> pending_;
  std::map<std::string, std::string> window_created_;
  std::map<std::string, std::string> runtime_built_;
  std::set<std::string> unregistered_;
};

}  // namespace crackdown

#pragma once

#include <filesystem>
#include <functional>
#include <string>

#include "user_data.h"

struct ImFont;
struct ImFontAtlas;

namespace rex {
class Runtime;
namespace system {
class AchievementManager;
}  // namespace system
}  // namespace rex

namespace rex::ui {
class ImGuiDrawer;
class ImmediateDrawer;
}  // namespace rex::ui

namespace crackdown {

class GameSettings;

struct LauncherPaths {
  std::filesystem::path game_dir;
  std::filesystem::path user_dir;
  std::filesystem::path settings_file;
  std::filesystem::path logs_dir;
  UserDataOutcome user_data_outcome = UserDataOutcome::kPortable;
  std::string save_error;  // why the saves could not be switched to the selected game version; empty when they could
};

// Empty when the launcher opens before the runtime exists, which is only when the game files are not installed.
struct LauncherGameContext {
  rex::Runtime* runtime = nullptr;
  rex::ui::ImmediateDrawer* immediate_drawer = nullptr;
  rex::system::AchievementManager* achievements = nullptr;
};

struct LauncherCallbacks {
  std::function<void()> play;               // starts the game in this window
  std::function<bool()> window_changed;     // the saved window size, monitor or VSync needs a new window
  std::function<bool()> restart;            // starts a new process with the saved settings; false if it could not
  std::function<void()> quit;
  std::function<void*()> window_handle;     // the native window the launcher is shown in
  std::function<bool()> window_fullscreen;
  std::function<void(bool)> set_window_fullscreen;  // the launcher's own temporary fullscreen
  std::function<bool()> window_minimized;
};

// `density` is the window's display scale, so text is rasterized for its real pixel size.
void LoadLauncherFonts(ImFontAtlas* atlas, float density);

// Re-rasterizes the launcher fonts in place when the window moves to a display with another scale.
void UpdateLauncherFonts(rex::ui::ImGuiDrawer* drawer, rex::ui::ImmediateDrawer* immediate_drawer, float density);

// Game files that are not ready, or DLC that the build to run cannot use, always show the launcher: it is the only
// way to fix them, so neither the player's "off" choice nor the relaunch flag can hide it.
inline bool LauncherWanted(bool game_ready, bool skip_once, bool shift_held, bool enabled) {
  if (!game_ready) {
    return true;
  }
  return !skip_once && (shift_held || enabled);
}

// Shown when the game files are not ready, when Shift is held, or unless the player turned it off. Not shown on the
// relaunch that follows a window change.
bool ShouldShowLauncher(const std::filesystem::path& game_dir, bool content_ready = true);

// Linux: SDL sees Shift only once the window has focus, so it is checked again then. Always false on Windows, where
// ShouldShowLauncher already saw it.
bool ShiftHeldAfterWindowOpened();

// Call before the window is created when the launcher is shown: the window is Windowed, at the launcher's size, on
// the primary display.
void PrepareLauncherWindow();

// Creates the launcher dialog; it deletes itself when closed.
void ShowLauncher(rex::ui::ImGuiDrawer* drawer, LauncherPaths paths, GameSettings& settings,
                  LauncherGameContext game, LauncherCallbacks callbacks);

// A file or folder dropped on the launcher window is offered as the install source. Call on the UI thread.
void LauncherFileDropped(const std::filesystem::path& path);

// Window state notifications from CrackdownApp so the launcher can throttle minimized work and classify resize stalls.
void NotifyLauncherWindowMinimized(bool minimized);
void NotifyLauncherWindowResized();

}  // namespace crackdown

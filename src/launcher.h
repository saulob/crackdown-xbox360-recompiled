#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "user_data.h"

struct ImFont;
struct ImFontAtlas;

namespace rex::kernel {
class TitleRuntime;
}  // namespace rex::kernel

namespace rex::ui {
class IDialog;
class IUISystem;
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

// The loaded title, when there is one: the launcher then reads achievements from it instead of from default.xex. Null
// while no title is loaded, which is the normal launcher phase.
struct LauncherGameContext {
  rex::kernel::TitleRuntime* title = nullptr;
};

struct LauncherCallbacks {
  // play, restart and quit run on the UI thread inside the launcher's last frame. They must only record the choice:
  // the app starts the title (LaunchTitle) or exits after the dialog has been destroyed.
  std::function<void()> play;               // starts the game in this window
  std::function<bool()> window_changed;     // the saved window size, monitor or VSync needs a new window
  std::function<bool()> restart;            // starts a new process with the saved settings; false if it could not
  std::function<void()> quit;
};

// `density` is the window's display scale, so text is rasterized for its real pixel size.
void LoadLauncherFonts(ImFontAtlas* atlas, float density);

// Re-rasterizes the launcher fonts in place when the window moves to a display with another scale. UI thread, with an
// ImGui context current (inside a Draw or the UI event handler that already has one).
void UpdateLauncherFonts(float density);

// Game files that are not ready, or DLC that the build to run cannot use, always show the launcher: it is the only
// way to fix them, so neither the player's "off" choice nor the relaunch flag can hide it.
inline bool LauncherWanted(bool game_ready, bool skip_once, bool shift_held, bool enabled) {
  if (!game_ready) {
    return true;
  }
  return !skip_once && (shift_held || enabled);
}

// The relaunch after a window change carries the skip on its command line, which the SDK applies only after the app
// has configured, so the launcher decision has to read it from the arguments.
inline bool ArgumentsSkipLauncher(const std::vector<std::string>& arguments) {
  for (const std::string& argument : arguments) {
    if (argument == "--crackdown_skip_launcher=true" || argument == "--crackdown.skip_launcher=true") {
      return true;
    }
  }
  return false;
}

// Shown when the game files are not ready, when Shift is held, or unless the player turned it off. Not shown on the
// relaunch that follows a window change.
bool ShouldShowLauncher(const std::filesystem::path& game_dir, bool content_ready = true);

// Linux: SDL sees Shift only once the window has focus, so it is checked again then. Always false on Windows, where
// ShouldShowLauncher already saw it.
bool ShiftHeldAfterWindowOpened();

// Call before the window is created when the launcher is shown: the window is Windowed, at the launcher's size, on
// the primary display, and moved to its saved placement before it is first shown. Keeps the player's own window
// settings for the game first.
void PrepareLauncherWindow();

// Creates the launcher dialog. Add it with IUISystem::AddDialog(std::move(dialog)) on the UI thread: the UI system
// owns it and destroys it after its last frame (Draw returned false). The window, fullscreen state and minimized state
// come from window_host.h, so AttachWindowHost must have run.
std::unique_ptr<rex::ui::IDialog> CreateLauncher(rex::ui::IUISystem& ui, LauncherPaths paths, GameSettings& settings,
                                                 LauncherGameContext game, LauncherCallbacks callbacks);

// A file or folder dropped on the launcher window is offered as the install source. Call on the UI thread.
void LauncherFileDropped(const std::filesystem::path& path);

// Window state notifications from CrackdownApp so the launcher can throttle minimized work and classify resize stalls.
void NotifyLauncherWindowMinimized(bool minimized);
void NotifyLauncherWindowResized();

// Saves the launcher window's placement now, for a window closing before its last move has settled.
void FlushLauncherPlacement();

}  // namespace crackdown

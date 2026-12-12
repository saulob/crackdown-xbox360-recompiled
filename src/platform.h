#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "dpi.h"
#include "window_placement.h"
#include "window_size.h"

struct ImGuiIO;

inline constexpr char kWindowTitle[] = "Crackdown Recompiled";

namespace crackdown {

// ImGui and the settings file take UTF-8 paths.
std::string Utf8(const std::filesystem::path& path);
std::filesystem::path PathFromUtf8(const std::string& utf8);

// The folder the player sees the program in: the executable's, or the AppImage's.
std::filesystem::path PortFolder();

// The crackdown.toml shipped with the program files: inside the AppImage's mount, not next to the AppImage.
std::filesystem::path ShippedConfigFile();

// The fonts shipped with the program files (packaging/fonts).
std::filesystem::path BundledFontFolder();

// The next free <name>_NNN.log in `folder`, which is created. Empty when it cannot be created.
std::filesystem::path NextLogFile(const std::filesystem::path& folder, std::string_view name);

// Windows: caches the current run's log file and installs the unhandled exception filter that appends
// a CRASH REPORT block and writes a paired minidump. A no-op on Linux.
// Installs crash reporting for `log_file`, or for the active log when it is empty.
void InstallCrashReports(const std::filesystem::path& log_file = {});
void ShutdownCrashReports();

// The architecture this build runs as ("x86-64", "arm64", ...), for the startup log line.
const char* ArchitectureName();

// Whether the gpu setting starts the Vulkan backend (always on Linux).
bool UsesVulkan();
// The graphics backend the xenos GPU plugin uses here.
const char* GraphicsBackendName();

struct UiFontFiles {
  std::filesystem::path regular, semibold, bold;
};
UiFontFiles FindUiFonts();

// Names the application to the Linux desktop; SDL uses it as the Wayland app_id and the X11 WM_CLASS class, so it
// has to be set before the window is created. A no-op on Windows.
void SetApplicationId();

// Gives the window the application icon. Windows takes it from the executable's resources; on Linux SDL does not.
void ApplyWindowIcon();

// Shows a message that needs no GPU. Windows uses a message box; Linux draws on an SDL surface because SDL's own
// message box runs zenity first, which can stall before any window appears.
void ShowFatalMessage(const std::string& text);

// False when no window can be created because the session has no usable display; logs why and flushes the log.
bool GraphicalSessionAvailable();

struct GraphicsFallbackInfo {
  std::string game_dir;
  std::string game_files_status;
  bool game_files_ready = false;
  std::string error_report;
};

// Tells the player that graphics could not start. Windows shows a native error dialog; Linux opens an SDL surface
// fallback with stderr fallback if headless. Returns when the player closes it.
void RunLauncherWithoutGraphics(const GraphicsFallbackInfo& info);

// True while Shift is held. On Linux SDL only knows the keyboard once a window has focus.
bool ShiftHeld();

struct MonitorInfo {
  int left = 0, top = 0;                // window system units: pixels, but points on Wayland
  int width = 0, height = 0;
  int work_left = 0, work_top = 0;      // without the taskbar
  int work_width = 0, work_height = 0;
  float scale = 1.0f;                   // display scaling
  float pixel_density = 1.0f;           // physical pixels per unit; above 1 only where units are points
  bool primary = false;
};

// The display's work area in physical pixels, the unit Window size and WindowFrameSize use.
constexpr DpiWindowSize PhysicalWorkArea(const MonitorInfo& display) {
  return WindowUnitsToPhysical({display.work_width, display.work_height}, display.pixel_density);
}

// In the order ReXGlue's `monitor` setting numbers them: the primary display, then the system's order.
std::vector<MonitorInfo> ListMonitors();

// The display a `monitor` setting names. 0 (Default) and 1 are the primary display.
MonitorInfo MonitorForSetting(int monitor);

// Logs when the window did not open on the display the monitor setting names.
void CheckWindowDisplay(void* native_window, int monitor);

// Display work areas in screen pixels, the primary display's first.
std::vector<Rect> WorkAreas();

// The frame a decorated window adds around its client area on the display: exact on Windows, estimated elsewhere.
DpiWindowSize WindowFrameSize(const MonitorInfo& display);

// Restores the window and gives it a client area of the size, shrunk to fit and centred in the work area of the
// display the `monitor` setting names. The size is physical pixels; the result is the client size in the window
// system's units, the ones ReXGlue's window settings take.
std::optional<DpiWindowSize> PlaceGameWindow(void* native_handle, int monitor, int client_width, int client_height);

// The native window's state, or nothing when the handle is not a window.
std::optional<WindowState> QueryWindowState(void* native_handle);

// Puts the window at the placement: the restored rectangle first, then maximized when asked.
void ApplyWindowPlacement(void* native_handle, const WindowPlacement& placement);

// Windows: cloaks/uncloaks the window via DWMWA_CLOAK so D3D12 can present the first valid frame before reveal,
// preventing white window flashes without deadlocking swapchain creation. No-op elsewhere.
void SetWindowStartupCloak(void* native_handle, bool cloaked);
void RequestPreShowStartupCloak(bool enable);

// Windows: restores a relaunched game window if the handoff inherited a minimized state. No-op elsewhere.
void CompleteLauncherHandoff(void* native_handle);

struct PreShowResult {
  WindowPlacement startup;  // where the window was created
  WindowPlacement applied;
};

// Applies the plan to the next top-level window of this thread before it is first shown. Windows only: elsewhere
// the launcher places the window once it exists.
void InstallPreShowPlacement(const PreShowPlan& plan, const WindowPlacement& saved);

// Set once the window has been shown; empty when no window was placed.
std::optional<PreShowResult> TakePreShowResult();

// Starts a new instance with this run's command line plus `extra_args`.
bool RelaunchSelf(std::wstring_view extra_args);

}  // namespace crackdown

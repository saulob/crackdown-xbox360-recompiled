#pragma once

#include <functional>

struct ImGuiIO;

namespace rex::hid {
class IInputSystem;
}  // namespace rex::hid

namespace rex::ui {
class IUISystem;
}  // namespace rex::ui

// Window and cursor glue over IUISystem and IInputSystem. Everything runs on the UI thread unless a comment says
// otherwise. The cursor follows the last gameplay input device: mouse shows it, keyboard or controller hides it.
// Overlays and a lost focus force it visible, and mouse look keeps its own pointer lock.

// Registers the window listener, the cursor sync dialog and the controller activity callback. Call once the UI system
// has its window (App::OnInit). `toggle_window_mode` runs on F11 and flips the window mode; it may be empty.
// Also forwards minimize, restore, resize and file-drop events to the launcher.
void AttachWindowHost(rex::ui::IUISystem& ui, rex::hid::IInputSystem& input, std::function<void()> toggle_window_mode);

// Must run before the UI system is released.
void DetachWindowHost();

// Called while an in-game overlay or the launcher owns input.
void SetCursorOverlayOpen(bool open);
void PushCursorOverlay();
void PopCursorOverlay();

// Blocks the pads from the title while the window has no focus or `launcher_open` is true, through
// IInputSystem::AcquireUIBlock.
void SetGameInputGate(bool launcher_open);

// Whether this process owns local physical input (keyboard focus). Any thread.
bool LocalInputAccepted();

// Whether the window is minimized, from the last UI event. Any thread.
bool WindowMinimized();

// Call at the top of a dialog's Draw: an unfocused window does not feed the mouse to ImGui.
void GateUnfocusedMouse(ImGuiIO& io);

// The ratio of window pixels to ImGui units, 1 when the window is not open.
float WindowContentScale(rex::ui::IUISystem& ui);

// The native window handle (HWND on Windows), null when the window is not open or the platform has none.
void* WindowNativeHandle(rex::ui::IUISystem& ui);

// The real window state, not the requested setting.
bool WindowIsFullscreen(rex::ui::IUISystem& ui);

// Writes ui.fullscreen at the runtime layer; the UI system applies it on its next frame, so WindowIsFullscreen
// follows later.
void SetWindowFullscreen(bool fullscreen);

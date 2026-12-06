#pragma once

namespace rex::ui {
class IUISystem;
}  // namespace rex::ui

namespace crackdown {
struct HudBatchBounds;
}  // namespace crackdown

namespace crackdown::orb_map {

// Adds the overlay that marks uncollected agility and hidden orbs on the minimap and the pause menu's map. UI thread.
void CreateOverlay(rex::ui::IUISystem& ui);

// Removes it again; call before the UI system is released.
void DestroyOverlay();

// The title's own draws, in draw order, that decide whether the native maps can be seen in a guest frame.
void NoteHudBatch(const HudBatchBounds& batch);
void NoteFullFrameLayer(float opacity);

// The guest presented a new frame: the overlay shows what that frame showed.
void NotePresentedFrame();

}  // namespace crackdown::orb_map

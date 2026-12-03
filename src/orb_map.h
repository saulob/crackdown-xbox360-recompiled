#pragma once

namespace rex::ui {
class IUISystem;
}  // namespace rex::ui

namespace crackdown::orb_map {

// Adds the overlay that marks uncollected agility and hidden orbs on the minimap and the pause menu's map. UI thread.
void CreateOverlay(rex::ui::IUISystem& ui);

// Removes it again; call before the UI system is released.
void DestroyOverlay();

}  // namespace crackdown::orb_map

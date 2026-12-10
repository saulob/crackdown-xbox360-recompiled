#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace crackdown::localization {

// The multiplayer popup scene (join-inviteSettingsPopUp.xur) without its System Link entry: Up and Down skip the entry,
// the four remaining buttons take the spacing of the game's other two-button popups, and the entry itself is moved
// off the canvas. The control stays in the scene; the title never reaches it. Nothing when the scene is not the
// shipped one (the controls, their order and their navigation must match).
std::optional<std::vector<uint8_t>> RemoveSystemLinkEntry(std::span<const uint8_t> xur);

}  // namespace crackdown::localization

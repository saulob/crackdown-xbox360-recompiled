#pragma once

#include <optional>
#include <string>

#include "online/online_service.h"

namespace rex::ui {
class IUISystem;
}  // namespace rex::ui

namespace crackdown {

// "Ping: 32 ms" (the worst round trip among the session's connected players), or "Ping: --" while none is measured.
inline std::string PingText(const std::optional<int>& rtt_ms) {
  return rtt_ms ? "Ping: " + std::to_string(*rtt_ms) + " ms" : "Ping: --";
}

// Shown with Online play on and the display switched on; without a connected peer it reads "Ping: --".
constexpr bool PingVisible(bool online_enabled, bool display_on) { return online_enabled && display_on; }

// Adds the in-game Ping panel, under the frame counter's corner, and its F3 toggle.
void CreatePingOverlay(rex::ui::IUISystem& ui);
void DestroyPingOverlay();

}  // namespace crackdown

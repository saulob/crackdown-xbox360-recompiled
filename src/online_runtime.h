#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

#include "netplay/online_game_socket.h"
#include "online/online_service.h"

namespace crackdown {

// Called once the user data folder and the guest are known; nothing connects before Online play is on.
// `guest` is online::kGuestBase or kGuestTu6, `content` the installed kContent* bits.
void ConfigureOnline(const std::filesystem::path& user_dir, const std::string& guest, uint32_t content);

// What this copy offers a peer: the guest and content ConfigureOnline or the last refresh was told, and the co-op cap of
// the selected frame rate.
struct LocalPlay {
  std::string guest;
  uint32_t content = 0;
  int frame_rate = 0;
};
LocalPlay CurrentLocalPlay();

// The launcher installed or removed content, which can also change the guest that Play will start.
void RefreshOnlineContent(const std::string& guest, uint32_t content);

// The process-wide service. Valid only after ConfigureOnline; it outlives the launcher so a lobby survives Play.
online::OnlineService& Online();

// Whether Online() was ever called, so code that runs with Online play off can avoid creating the service.
bool OnlineServiceCreated();

// The launcher's edited (not yet saved) settings, applied right away.
void TickOnline(const online::UserSettings& settings);

// Once per presented frame while the game runs, with the saved settings. A no-op until ConfigureOnline and after
// StopOnline.
void PumpOnlineService();

// Online play is on and the service is configured and not stopped: only then may the game's hooks use Online().
bool OnlineRunning();

// Clean shutdown: leaves any match and closes the service connection; the service is not pumped again.
void StopOnline();

double OnlineNowSeconds();

// The gameplay UDP socket, bound as soon as Online play is on (well before any session) so a firewall prompt comes
// early. It then stays bound for the whole process. False while the bind fails (retried every few seconds).
bool EnsureOnlineGameSocket();
netplay::OnlineGameSocket& GameSocket();

}  // namespace crackdown

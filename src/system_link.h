#pragma once

#include <cstdint>
#include <vector>

#include "netplay/lan_session.h"
#include "player_match_net.h"

namespace crackdown {

// System Link, the game's own LAN co-op, open from the network start that asks for it to the network shutdown. No
// account, service or Internet connection takes part.
bool SystemLinkOpen();
// Where it listens and broadcasts; tests keep it on loopback.
void SetSystemLinkOptions(const netplay::LanSession::Options& options);
bool OpenSystemLink();
void CloseSystemLink(const char* reason);

// This copy's XUID while System Link is open, else 0.
uint64_t SystemLinkXuid();
uint32_t SystemLinkAddress(uint64_t xuid);
std::vector<PeerRoute> SystemLinkRoutes();
netplay::PeerLink& SystemLinkPeers();
// Once per network pump, before the sockets. `busy_slots` has bit n set for a slot with a stream; `hosting` says the
// game is listening for players.
void PumpSystemLink(uint32_t busy_slots, bool hosting);

// The co-op partner is the other copy the game holds a stream with; 0 when there is none.
uint64_t SystemLinkPartner();
int SystemLinkPartnerRate();
int SystemLinkPing();  // milliseconds, -1 while unknown

// Why the host/join popup's online options are unavailable, as a notice code, or null when they are not.
const char* OnlineUnavailableReason(bool online_running, bool signed_in);

}  // namespace crackdown

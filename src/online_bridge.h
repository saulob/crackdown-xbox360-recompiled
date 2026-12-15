#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include "netplay/guest_sockets.h"
#include "player_match_net.h"

namespace crackdown {

// The title-local LIVE profile: present while Online play is on and the service has signed this player in.
struct LiveProfile {
  bool available = false;
  uint64_t xuid = 0;
  std::string name;
};
LiveProfile CurrentLive();
bool LiveNow();

// The other participants of the party's session, or of System Link while it is open, with their synthetic addresses.
std::vector<PeerRoute> ActiveRoutes();
uint32_t ActiveSyntheticAddress(uint64_t xuid);
// The co-op frame-rate cap the other member announced (30 or 60), 0 before its first probe.
int PeerCoopFrameRate();
// Whether there is a co-op partner; without one there is no shared simulation to negotiate.
bool CoopPeerPresent();
const char* MultiplayerModeName();

// The game's online session, from its XSessionCreate to its XSessionDelete. Only TCP and VDP sockets created while it is
// open are taken over.
void OpenLiveSession(bool host);
void CloseLiveSession(const char* reason);
bool LiveSessionOpen();
bool LiveSessionHost();

// The game's networked session over System Link instead: only one of the two is open at a time.
void OpenSystemLinkSession();
void CloseSystemLinkSession(const char* reason);
// Whether the game's sockets are taken over, for either kind of session.
bool SessionSocketsOpen();

// The taken-over sockets; every call holds SocketsLock.
std::unique_lock<std::mutex> SocketsLock();
netplay::GuestSockets& Sockets();
netplay::PeerLink& Link();
// Takes in datagrams, flushes the streams and brings the game's socket events up to date. Any thread.
void PumpSockets();
void SetGuestEvent(uint32_t handle, bool signaled);

// Overlapped completion without the runtime's dispatch thread, which must not wait on the online service.
void MarkOverlappedPending(uint32_t overlapped);
void CompleteOverlapped(uint32_t overlapped, uint32_t result);
void CompleteOverlapped(uint32_t overlapped, uint32_t result, uint32_t extended, uint32_t length);
// What a waiting completion finishes with; a bare result is an error that is also the extended error.
struct OverlappedAnswer {
  uint32_t result = 0;
  uint32_t extended = 0;
  uint32_t length = 0;
  OverlappedAnswer(uint32_t result_code) : OverlappedAnswer(result_code, result_code) {}
  OverlappedAnswer(uint32_t result_code, uint32_t extended_error)
      : result(result_code), extended(extended_error), length(result_code ? 0xFFFFFFFFu : 0) {}
};

// On the completion worker: waits (bounded by `limit`) until `ready` is true, then completes with `result()`.
void CompleteOverlappedWhen(uint32_t overlapped, std::chrono::milliseconds limit, std::function<bool()> ready,
                            std::function<OverlappedAnswer()> result);
// Drops a wait whose block the title has taken back.
void ForgetOverlappedWait(uint32_t overlapped);

// Once per guest frame: the online service, each participant's transport and the taken-over sockets.
void PumpOnlineNetwork();
// Once per guest frame: bounded log lines of the co-op lockstep, from its start to its end.
void NoteLockstepFrame(bool active, uint32_t frame);
// For a guest thread that spins waiting on the network (XNetGetConnectStatus): one bounded pump and a short pause.
void PumpWhileWaiting();
// Before the runtime unloads: no completion or pump touches guest memory after this.
void StopOnlineNetwork();

}  // namespace crackdown

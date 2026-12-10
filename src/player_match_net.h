#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string_view>
#include <vector>

#include "netplay/guest_sockets.h"
#include "online/online_service.h"

namespace crackdown {

// The guest addresses a session peer by a synthetic IN_ADDR in 10.83.0.0/16 derived from its virtual XUID; it never
// sees a real address. Host byte order.
inline constexpr uint32_t kSyntheticNet = 0x0A530000;
uint32_t SyntheticAddress(uint64_t xuid);
constexpr bool IsSyntheticAddress(uint32_t address) { return (address & 0xFFFF0000u) == kSyntheticNet; }

// A room member, in the terms every console of the room shares.
struct AddressMember {
  int slot = 0;
  uint64_t xuid = 0;
};

// The synthetic addresses of the current room. Two XUIDs can hash to one address, and the game could not tell those
// members apart, so a member whose address is taken gets the next free one. Consoles walk the roster in slot order,
// which is the same everywhere, so they all agree. A member keeps its address until it leaves.
class SyntheticAddressBook {
 public:
  void Update(std::vector<AddressMember> roster);
  // A member's address; outside the room, the hashed one.
  uint32_t AddressOf(uint64_t xuid) const;

 private:
  std::map<uint64_t, uint32_t> assigned_;
};

// XNADDR: ina (4), inaOnline (4), wPortOnline (2), abEnet (6), abOnline (20).
inline constexpr uint32_t kXnAddrBytes = 36;
void WriteXnAddr(uint8_t* xnaddr, uint64_t xuid, uint32_t address);
// The XUID of an XNADDR written by WriteXnAddr.
std::optional<uint64_t> XnAddrXuid(const uint8_t* xnaddr);

uint32_t SessionTag(std::string_view match);

// One other participant of the party, as the guest and the mux see it.
struct PeerRoute {
  int slot = 0;
  uint32_t address = 0;
  uint64_t xuid = 0;
  uint32_t tag = 0;
  bool host = false;
};
std::optional<PeerRoute> RouteFor(const online::ActivePeer& peer, const SyntheticAddressBook& book = {});
// Brings the book up to date with this console (at `my_slot`, when it has one) and `peers`.
std::vector<PeerRoute> RoutesFor(const std::vector<online::ActivePeer>& peers, int my_slot, uint64_t my_xuid,
                                 SyntheticAddressBook& book);
const PeerRoute* RouteForAddress(const std::vector<PeerRoute>& routes, uint32_t address);
const PeerRoute* RouteForXuid(const std::vector<PeerRoute>& routes, uint64_t xuid);
const PeerRoute* HostRoute(const std::vector<PeerRoute>& routes);
std::vector<netplay::NetRoute> NetRoutesOf(const std::vector<PeerRoute>& routes);

// XNQOS: cxnqos, cxnqosPending, then one XNQOSINFO (24 bytes) per probed address, then the probe data.
inline constexpr uint32_t kQosHeaderBytes = 8;
inline constexpr uint32_t kQosInfoBytes = 24;
inline constexpr uint8_t kQosComplete = 0x01;
inline constexpr uint8_t kQosTargetContacted = 0x02;
inline constexpr uint8_t kQosTargetDisabled = 0x04;
inline constexpr uint8_t kQosDataReceived = 0x08;
// No probe runs before the join; the server list only needs a plausible value.
inline constexpr uint16_t kUnmeasuredRttMs = 50;

struct QosTarget {
  bool reachable = false;
  std::vector<uint8_t> data;
  uint16_t rtt_ms = 0;
};
uint32_t QosResultBytes(const std::vector<QosTarget>& targets);
// `out` is the host view of guest address `address`, at least QosResultBytes() long.
void WriteQosResult(uint8_t* out, uint32_t address, const std::vector<QosTarget>& targets);
// The probe target for an XNADDR of a listed session, with its host's QoS listen data when the service has it.
QosTarget QosTargetFor(const uint8_t* xnaddr, const std::vector<online::PlayerMatchAd>& ads);

}  // namespace crackdown

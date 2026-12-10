#include "player_match_net.h"

#include <algorithm>
#include <cstring>

#include "be_bytes.h"
#include "player_match.h"

namespace crackdown {
namespace {

constexpr uint32_t kInaOffset = 0;
constexpr uint32_t kInaOnlineOffset = 4;
constexpr uint32_t kEnetOffset = 10;
constexpr uint32_t kOnlineIdOffset = 16;
constexpr uint8_t kXnAddrTag[4] = {'C', 'K', 'D', 'N'};

// Neither of the two low bytes is ever 0 or 255, the values a subnet reserves.
uint32_t NextAddress(uint32_t address) {
  uint32_t hi = (address >> 8) & 0xFF;
  uint32_t lo = (address & 0xFF) + 1;
  if (lo > 254) {
    lo = 1;
    hi = hi % 254 + 1;
  }
  return kSyntheticNet | hi << 8 | lo;
}

}  // namespace

uint32_t SyntheticAddress(uint64_t xuid) {
  const uint32_t hi = 1 + uint32_t((xuid >> 8) & 0xFF) % 254;
  const uint32_t lo = 1 + uint32_t(xuid & 0xFF) % 254;
  return kSyntheticNet | hi << 8 | lo;
}

void SyntheticAddressBook::Update(std::vector<AddressMember> roster) {
  std::sort(roster.begin(), roster.end(), [](const AddressMember& a, const AddressMember& b) { return a.slot < b.slot; });
  for (auto it = assigned_.begin(); it != assigned_.end();) {
    const uint64_t xuid = it->first;
    const bool member = std::any_of(roster.begin(), roster.end(), [xuid](const AddressMember& m) { return m.xuid == xuid; });
    it = member ? std::next(it) : assigned_.erase(it);
  }
  const auto taken = [this](uint32_t address) {
    return std::any_of(assigned_.begin(), assigned_.end(), [address](const auto& entry) { return entry.second == address; });
  };
  for (const AddressMember& member : roster) {
    if (assigned_.count(member.xuid)) continue;
    uint32_t address = SyntheticAddress(member.xuid);
    while (taken(address)) address = NextAddress(address);
    assigned_[member.xuid] = address;
  }
}

uint32_t SyntheticAddressBook::AddressOf(uint64_t xuid) const {
  const auto found = assigned_.find(xuid);
  return found == assigned_.end() ? SyntheticAddress(xuid) : found->second;
}

void WriteXnAddr(uint8_t* xnaddr, uint64_t xuid, uint32_t address) {
  std::memset(xnaddr, 0, kXnAddrBytes);
  StoreBE32(xnaddr, kInaOffset, address);
  StoreBE32(xnaddr, kInaOnlineOffset, address);
  for (uint32_t i = 0; i < 6; ++i) xnaddr[kEnetOffset + i] = uint8_t(xuid >> (40 - 8 * i));
  StoreBE64(xnaddr, kOnlineIdOffset, xuid);
  std::memcpy(xnaddr + kOnlineIdOffset + 8, kXnAddrTag, sizeof(kXnAddrTag));
}

std::optional<uint64_t> XnAddrXuid(const uint8_t* xnaddr) {
  if (std::memcmp(xnaddr + kOnlineIdOffset + 8, kXnAddrTag, sizeof(kXnAddrTag)) != 0) return std::nullopt;
  if (!IsSyntheticAddress(LoadBE32(xnaddr, kInaOffset))) return std::nullopt;
  return LoadBE64(xnaddr, kOnlineIdOffset);
}

uint32_t SessionTag(std::string_view match) {
  uint32_t hash = 0x811C9DC5u;
  for (const char c : match) {
    hash ^= static_cast<unsigned char>(c);
    hash *= 0x01000193u;
  }
  return hash ? hash : 1;
}

std::optional<PeerRoute> RouteFor(const online::ActivePeer& peer, const SyntheticAddressBook& book) {
  if (peer.match.empty() || peer.player.empty() || peer.slot < 1 || peer.slot > online::kMaxParty) return std::nullopt;
  PeerRoute route;
  route.slot = peer.slot;
  route.xuid = VirtualXuid(peer.player);
  route.address = book.AddressOf(route.xuid);
  route.tag = SessionTag(peer.match);
  route.host = peer.host;
  return route;
}

std::vector<PeerRoute> RoutesFor(const std::vector<online::ActivePeer>& peers, int my_slot, uint64_t my_xuid,
                                 SyntheticAddressBook& book) {
  std::vector<AddressMember> roster;
  if (my_slot) roster.push_back({my_slot, my_xuid});
  for (const online::ActivePeer& peer : peers) roster.push_back({peer.slot, VirtualXuid(peer.player)});
  book.Update(std::move(roster));
  std::vector<PeerRoute> routes;
  for (const online::ActivePeer& peer : peers) {
    if (const auto route = RouteFor(peer, book)) routes.push_back(*route);
  }
  return routes;
}

const PeerRoute* RouteForAddress(const std::vector<PeerRoute>& routes, uint32_t address) {
  for (const PeerRoute& route : routes) {
    if (route.address == address) return &route;
  }
  return nullptr;
}

const PeerRoute* RouteForXuid(const std::vector<PeerRoute>& routes, uint64_t xuid) {
  for (const PeerRoute& route : routes) {
    if (route.xuid == xuid) return &route;
  }
  return nullptr;
}

const PeerRoute* HostRoute(const std::vector<PeerRoute>& routes) {
  for (const PeerRoute& route : routes) {
    if (route.host) return &route;
  }
  return nullptr;
}

std::vector<netplay::NetRoute> NetRoutesOf(const std::vector<PeerRoute>& routes) {
  std::vector<netplay::NetRoute> out;
  for (const PeerRoute& route : routes) out.push_back({route.slot, route.address});
  return out;
}

uint32_t QosResultBytes(const std::vector<QosTarget>& targets) {
  uint32_t bytes = kQosHeaderBytes + uint32_t(std::max<size_t>(targets.size(), 1)) * kQosInfoBytes;
  for (const QosTarget& t : targets) bytes += uint32_t(t.data.size());
  return bytes;
}

void WriteQosResult(uint8_t* out, uint32_t address, const std::vector<QosTarget>& targets) {
  std::memset(out, 0, QosResultBytes(targets));
  StoreBE32(out, 0, uint32_t(targets.size()));
  uint32_t data_at = kQosHeaderBytes + uint32_t(std::max<size_t>(targets.size(), 1)) * kQosInfoBytes;
  for (size_t i = 0; i < targets.size(); ++i) {
    const QosTarget& t = targets[i];
    uint8_t* info = out + kQosHeaderBytes + i * kQosInfoBytes;
    if (!t.reachable) {
      info[0] = kQosComplete | kQosTargetDisabled;
      continue;
    }
    info[0] = kQosComplete | kQosTargetContacted | (t.data.empty() ? 0 : kQosDataReceived);
    StoreBE16(info, 2, 1);  // probes sent
    StoreBE16(info, 4, 1);  // probes received
    StoreBE16(info, 6, uint16_t(t.data.size()));
    StoreBE32(info, 8, t.data.empty() ? 0 : address + data_at);
    StoreBE16(info, 12, t.rtt_ms);
    StoreBE16(info, 14, t.rtt_ms);
    if (!t.data.empty()) std::memcpy(out + data_at, t.data.data(), t.data.size());
    data_at += uint32_t(t.data.size());
  }
}

QosTarget QosTargetFor(const uint8_t* xnaddr, const std::vector<online::PlayerMatchAd>& ads) {
  QosTarget target;
  const std::optional<uint64_t> xuid = XnAddrXuid(xnaddr);
  if (!xuid) return target;
  for (const online::PlayerMatchAd& ad : ads) {
    if (AdXuid(ad) != *xuid) continue;
    target.data = online::BytesOfHex(ad.qos);
    target.reachable = true;
    target.rtt_ms = kUnmeasuredRttMs;
    break;
  }
  return target;
}

}  // namespace crackdown

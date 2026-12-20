#include "netplay/lan_session.h"

#include <algorithm>
#include <cstring>

#include "be_bytes.h"
#include "online/content_match.h"
#include "online/net_addr.h"

namespace crackdown::netplay {
namespace {

constexpr uint8_t kMagic[4] = {'C', 'K', 'L', 'N'};
constexpr uint8_t kKindBroadcast = 1;
constexpr uint8_t kKindDatagram = 2;
constexpr uint8_t kKindPing = 3;
constexpr uint8_t kKindRefuse = 4;
constexpr uint8_t kKindBye = 5;

constexpr size_t kAtVersion = 4;
constexpr size_t kAtKind = 5;
constexpr size_t kAtBuild = 6;
constexpr size_t kAtPool = 7;
constexpr size_t kAtContent = 8;
constexpr size_t kAtRate = 12;
constexpr size_t kAtInstance = 16;
constexpr size_t kAtSequence = 24;
constexpr size_t kAtFromPort = 28;
constexpr size_t kAtToPort = 30;

constexpr uint32_t kLimitedBroadcast = 0xFFFFFFFF;
constexpr uint32_t kLoopback = 0x7F000001;
constexpr uint64_t kSearchMemoryMs = 10000;
constexpr uint64_t kEvictSilentMs = 3000;
constexpr size_t kMaxInbox = 512;
constexpr size_t kMaxRefused = 32;
constexpr int kMaxDrain = 256;
constexpr int kByeCopies = 3;

bool IsSearch(const uint8_t* payload, size_t size) {
  return size >= 5 && payload[0] == kChannelDatagram && LoadBE32(payload, 1) == kSystemLinkQuery;
}

bool ValidRate(int rate) { return rate == 30 || rate == 60; }

}  // namespace

std::vector<Endpoint> LanBroadcastTargets(const std::vector<LanInterface>& interfaces, uint16_t discovery_port,
                                          uint16_t data_port, bool loopback_only) {
  std::vector<Endpoint> out;
  const auto add = [&out](uint32_t address, uint16_t port) {
    const Endpoint target{address, port};
    if (std::find(out.begin(), out.end(), target) == out.end()) out.push_back(target);
  };
  if (!loopback_only) {
    for (const LanInterface& at : interfaces) {
      if (at.mask && at.mask != kLimitedBroadcast) add(at.address | ~at.mask, discovery_port);
    }
    add(kLimitedBroadcast, discovery_port);
  }
  for (int i = 0; i < kLanDataPorts; ++i) add(kLoopback, uint16_t(data_port + i));
  return out;
}

bool LanSourceAllowed(uint32_t address, const std::vector<LanInterface>& interfaces) {
  if (online::net::IsLan(address)) return true;
  return std::any_of(interfaces.begin(), interfaces.end(), [address](const LanInterface& at) {
    return at.mask && (address & at.mask) == (at.address & at.mask);
  });
}

bool LanSession::Open(const LanIdentity& identity, uint64_t instance, std::vector<LanInterface> interfaces) {
  Close();
  if (!instance) return false;
  identity_ = identity;
  instance_ = instance;
  const bool loopback = options_.loopback_only;
  if (!discovery_.Open(options_.discovery_port, loopback, false, true)) return false;
  bool bound = false;
  for (int i = 0; i < kLanDataPorts && !bound; ++i) {
    bound = data_.Open(uint16_t(options_.data_port + i), loopback, true);
  }
  if (!bound && !data_.Open(0, loopback, true)) {
    discovery_.Close();
    return false;
  }
  SetInterfaces(std::move(interfaces));
  return true;
}

void LanSession::Close() {
  if (data_.is_open()) {
    for (int slot = 1; slot <= kMaxSlot; ++slot) {
      if (!peers_[slot].instance) continue;
      for (int i = 0; i < kByeCopies; ++i) {
        const std::vector<uint8_t> bye = Encode(kKindBye, 0, 0, nullptr, 0);
        data_.Send(peers_[slot].endpoint, bye.data(), bye.size());
      }
    }
  }
  discovery_.Close();
  data_.Close();
  peers_ = {};
  ping_ = {};
  inbox_.clear();
  refused_.clear();
  refusal_.clear();
  hosting_ = false;
  searched_ms_ = 0;
  busy_slots_ = 0;
}

void LanSession::SetInterfaces(std::vector<LanInterface> interfaces) {
  interfaces_ = std::move(interfaces);
  targets_ = LanBroadcastTargets(interfaces_, options_.discovery_port, options_.data_port, options_.loopback_only);
}

std::vector<uint8_t> LanSession::Encode(uint8_t kind, uint16_t from_port, uint16_t to_port, const uint8_t* payload,
                                        size_t size) {
  std::vector<uint8_t> out(kLanHeaderBytes + size, 0);
  std::memcpy(out.data(), kMagic, sizeof kMagic);
  out[kAtVersion] = kLanProtocol;
  out[kAtKind] = kind;
  out[kAtBuild] = identity_.build;
  out[kAtPool] = identity_.pool;
  StoreBE32(out.data(), kAtContent, identity_.content);
  out[kAtRate] = uint8_t(ValidRate(identity_.frame_rate) ? identity_.frame_rate : 0);
  StoreBE64(out.data(), kAtInstance, instance_);
  StoreBE32(out.data(), kAtSequence, ++sequence_);
  StoreBE16(out.data(), kAtFromPort, from_port);
  StoreBE16(out.data(), kAtToPort, to_port);
  if (size) std::memcpy(out.data() + kLanHeaderBytes, payload, size);
  return out;
}

bool LanSession::Send(int slot, const LobbyDatagram& datagram) {
  if (!is_open() || slot < 1 || slot > kMaxSlot || !peers_[slot].instance) return false;
  if (datagram.data.empty() || datagram.data.size() > kMaxLobbyPayload) return false;
  const std::vector<uint8_t> packet =
      Encode(kKindDatagram, datagram.from_port, datagram.to_port, datagram.data.data(), datagram.data.size());
  return data_.Send(peers_[slot].endpoint, packet.data(), packet.size());
}

bool LanSession::Broadcast(const LobbyDatagram& datagram) {
  if (!is_open() || datagram.data.empty() || datagram.data.size() > kMaxLanBroadcast) return false;
  if (IsSearch(datagram.data.data(), datagram.data.size())) searched_ms_ = std::max<uint64_t>(now_ms_, 1);
  const std::vector<uint8_t> packet =
      Encode(kKindBroadcast, datagram.from_port, datagram.to_port, datagram.data.data(), datagram.data.size());
  for (const Endpoint& target : targets_) data_.Send(target, packet.data(), packet.size());
  return true;
}

bool LanSession::Take(int& slot, LobbyDatagram& out) {
  if (inbox_.empty()) return false;
  slot = inbox_.front().first;
  out = std::move(inbox_.front().second);
  inbox_.pop_front();
  return true;
}

void LanSession::Drain(UdpTransport& socket) {
  uint8_t buffer[kLanHeaderBytes + kMaxLobbyPayload + 1];
  Endpoint from;
  for (int i = 0; i < kMaxDrain; ++i) {
    const size_t size = socket.Receive(buffer, sizeof buffer, from);
    if (!size) return;
    Handle(buffer, size, from);
  }
}

std::string LanSession::Mismatch(const uint8_t* packet) const {
  if (packet[kAtBuild] != identity_.build || packet[kAtPool] != identity_.pool) return "version_mismatch";
  const uint32_t content = LoadBE32(packet, kAtContent);
  const bool verified = (content & online::kContentUnverified) == 0;
  return std::string(online::ContentReasonCode(online::CompareContent(identity_.content, verified, content)));
}

int LanSession::SlotOf(uint64_t instance) const {
  for (int slot = 1; slot <= kMaxSlot; ++slot) {
    if (peers_[slot].instance == instance) return slot;
  }
  return 0;
}

int LanSession::NewSlot() const {
  int stale = 0;
  for (int slot = 1; slot <= kMaxSlot; ++slot) {
    const Peer& peer = peers_[slot];
    if (!peer.instance) return slot;
    if ((busy_slots_ >> slot & 1) || now_ms_ - peer.heard_ms < kEvictSilentMs) continue;
    if (!stale || peer.heard_ms < peers_[stale].heard_ms) stale = slot;
  }
  return stale;
}

// A broadcast reaches a copy once per route to it, so each sequence number is taken once.
bool LanSession::Fresh(Peer& peer, uint32_t sequence) {
  if (sequence > peer.highest) {
    const uint32_t step = sequence - peer.highest;
    peer.seen = step >= 64 ? 0 : peer.seen << step;
    peer.seen |= 1;
    peer.highest = sequence;
    return true;
  }
  const uint32_t age = peer.highest - sequence;
  if (age >= 64 || (peer.seen >> age & 1)) return false;
  peer.seen |= uint64_t(1) << age;
  return true;
}

void LanSession::Handle(const uint8_t* packet, size_t size, const Endpoint& from) {
  if (size < kLanHeaderBytes || size > kLanHeaderBytes + kMaxLobbyPayload) return;
  if (std::memcmp(packet, kMagic, sizeof kMagic) != 0 || packet[kAtVersion] != kLanProtocol) return;
  const uint8_t kind = packet[kAtKind];
  const uint64_t instance = LoadBE64(packet, kAtInstance);
  if (kind < kKindBroadcast || kind > kKindBye || !instance || instance == instance_) return;
  if (!from.port || !LanSourceAllowed(from.address, interfaces_)) return;
  const uint8_t* payload = packet + kLanHeaderBytes;
  const size_t length = size - kLanHeaderBytes;
  if (kind == kKindBroadcast && length > kMaxLanBroadcast) return;

  if (const std::string reason = Mismatch(packet); !reason.empty()) {
    if (kind == kKindRefuse && searched_ms_ && now_ms_ - searched_ms_ <= kSearchMemoryMs) {
      if (refused_.size() < kMaxRefused && std::find(refused_.begin(), refused_.end(), instance) == refused_.end()) {
        refused_.push_back(instance);
        refusal_ = reason;
      }
    } else if (kind == kKindBroadcast && hosting_ && IsSearch(payload, length)) {
      const std::vector<uint8_t> refuse = Encode(kKindRefuse, 0, 0, nullptr, 0);
      data_.Send(from, refuse.data(), refuse.size());
    }
    return;
  }
  if (kind == kKindRefuse) return;

  int slot = SlotOf(instance);
  if (!slot) {
    if (kind == kKindBye) return;
    slot = NewSlot();
    if (!slot) return;
    Drop(slot);
    peers_[slot].instance = instance;
  }
  Peer& peer = peers_[slot];
  const uint32_t sequence = LoadBE32(packet, kAtSequence);
  if (!Fresh(peer, sequence)) return;
  if (kind == kKindBye) {
    if (!peer.leaving_ms) peer.leaving_ms = now_ms_ + kLanLeaveMs;
    return;
  }
  // Anything newer than the goodbye means that copy is back.
  if (sequence == peer.highest) peer.leaving_ms = 0;
  peer.endpoint = from;
  peer.heard_ms = now_ms_;
  if (ValidRate(packet[kAtRate])) peer.frame_rate = packet[kAtRate];

  if (kind == kKindPing) {
    std::vector<uint8_t> reply;
    ping_.Take(slot, payload, length, now_ms_, reply, identity_.frame_rate);
    if (!reply.empty()) {
      const std::vector<uint8_t> pong = Encode(kKindPing, 0, 0, reply.data(), reply.size());
      data_.Send(from, pong.data(), pong.size());
    }
    return;
  }
  if (!length) return;
  if (inbox_.size() >= kMaxInbox) inbox_.pop_front();
  inbox_.push_back(
      {slot, {LoadBE16(packet, kAtFromPort), LoadBE16(packet, kAtToPort), std::vector<uint8_t>(payload, payload + length)}});
}

void LanSession::Drop(int slot) {
  peers_[slot] = {};
  ping_.Reset(slot);
  std::erase_if(inbox_, [slot](const auto& entry) { return entry.first == slot; });
}

void LanSession::Pump(uint64_t now_ms, uint32_t busy_slots) {
  if (!is_open()) return;
  now_ms_ = now_ms;
  busy_slots_ = busy_slots;
  Drain(discovery_);
  Drain(data_);
  for (int slot = 1; slot <= kMaxSlot; ++slot) {
    Peer& peer = peers_[slot];
    if (!peer.instance) continue;
    if ((peer.leaving_ms && now_ms >= peer.leaving_ms) || now_ms - peer.heard_ms > kLanSilentMs) {
      Drop(slot);
    } else if (const auto ping = ping_.Due(slot, now_ms, identity_.frame_rate)) {
      const std::vector<uint8_t> packet = Encode(kKindPing, 0, 0, ping->data(), ping->size());
      data_.Send(peer.endpoint, packet.data(), packet.size());
    }
  }
}

std::vector<LanPeer> LanSession::Peers() const {
  std::vector<LanPeer> out;
  for (int slot = 1; slot <= kMaxSlot; ++slot) {
    const Peer& peer = peers_[slot];
    if (!peer.instance) continue;
    out.push_back({slot, peer.instance, peer.frame_rate, ping_.rtt_ms(slot).value_or(-1), peer.leaving_ms != 0});
  }
  return out;
}

std::string LanSession::TakeRefusal() { return std::exchange(refusal_, {}); }

}  // namespace crackdown::netplay

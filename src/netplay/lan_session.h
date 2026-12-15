#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <utility>
#include <vector>

#include "netplay/guest_sockets.h"
#include "netplay/udp_transport.h"
#include "online/local_addresses.h"
#include "online/peer_ping.h"

namespace crackdown::netplay {

// Apart from the online gameplay ports, so both can be bound at once.
inline constexpr uint16_t kLanDiscoveryPort = 31001;  // shared by every copy on a PC
inline constexpr uint16_t kLanDataPort = 31002;       // one per copy
inline constexpr int kLanDataPorts = 4;

inline constexpr size_t kLanHeaderBytes = 32;
inline constexpr uint8_t kLanProtocol = 1;
inline constexpr size_t kMaxLanBroadcast = 512;
inline constexpr uint64_t kLanSilentMs = 20000;  // longer than a ReliableStream's own dead time
inline constexpr uint64_t kLanLeaveMs = 500;

// The first word of the game's own System Link search datagram, which it sends to port 1001.
inline constexpr uint32_t kSystemLinkQuery = 1001;

// What two copies must share to play together, and the frame rate this one offers.
struct LanIdentity {
  uint8_t build = 0;     // online::kOnlineBuild
  uint8_t pool = 0;      // 0 Base, 1 Title Update 6
  uint32_t content = 0;  // OnlineContentMask, unverified bit included
  int frame_rate = 0;    // 30 or 60
};

using online::LanInterface;

// Where a copy's broadcasts go: each subnet and the limited broadcast on the discovery port, and every data port of
// this PC, which reaches a second copy without any network.
std::vector<Endpoint> LanBroadcastTargets(const std::vector<LanInterface>& interfaces, uint16_t discovery_port,
                                          uint16_t data_port, bool loopback_only);
bool LanSourceAllowed(uint32_t address, const std::vector<LanInterface>& interfaces);

struct LanPeer {
  int slot = 0;
  uint64_t instance = 0;
  int frame_rate = 0;
  int rtt_ms = -1;
  bool leaving = false;  // it said goodbye
};

// System Link between PCs on one network: every other compatible copy heard is a peer with a slot, and the game's
// broadcasts, datagrams and streams travel between them. Not thread safe.
class LanSession final : public PeerLink {
 public:
  struct Options {
    uint16_t discovery_port = kLanDiscoveryPort;
    uint16_t data_port = kLanDataPort;
    bool loopback_only = false;
  };

  LanSession() = default;
  explicit LanSession(const Options& options) : options_(options) {}
  // Takes effect at the next Open.
  void SetOptions(const Options& options) { options_ = options; }
  ~LanSession() override { Close(); }

  bool Open(const LanIdentity& identity, uint64_t instance, std::vector<LanInterface> interfaces);
  void Close();
  bool is_open() const { return data_.is_open(); }
  uint64_t instance() const { return instance_; }
  uint16_t discovery_port() const { return options_.discovery_port; }
  uint16_t data_port() const { return data_.bound_port(); }
  void SetInterfaces(std::vector<LanInterface> interfaces);
  void SetFrameRate(int rate) { identity_.frame_rate = rate; }
  void SetHosting(bool hosting) { hosting_ = hosting; }

  // Takes in what the sockets hold, pings the peers and drops the silent ones. `busy_slots` has bit n set for a slot
  // with a stream, which a newcomer must not take.
  void Pump(uint64_t now_ms, uint32_t busy_slots);

  bool Send(int slot, const LobbyDatagram& datagram) override;
  bool Broadcast(const LobbyDatagram& datagram) override;
  bool Take(int& slot, LobbyDatagram& out) override;

  std::vector<LanPeer> Peers() const;
  // The reason code of a copy this one cannot play with, once per copy; empty when there is none.
  std::string TakeRefusal();

 private:
  struct Peer {
    uint64_t instance = 0;
    Endpoint endpoint;
    uint64_t heard_ms = 0;
    uint64_t leaving_ms = 0;
    int frame_rate = 0;
    uint32_t highest = 0;
    uint64_t seen = 0;
  };
  static bool Fresh(Peer& peer, uint32_t sequence);
  void Drain(UdpTransport& socket);
  void Handle(const uint8_t* packet, size_t size, const Endpoint& from);
  std::string Mismatch(const uint8_t* packet) const;
  int SlotOf(uint64_t instance) const;
  int NewSlot() const;
  void Drop(int slot);
  std::vector<uint8_t> Encode(uint8_t kind, uint16_t from_port, uint16_t to_port, const uint8_t* payload, size_t size);

  Options options_;
  LanIdentity identity_;
  uint64_t instance_ = 0;
  uint64_t now_ms_ = 0;
  uint32_t sequence_ = 0;
  uint32_t busy_slots_ = 0;
  bool hosting_ = false;
  uint64_t searched_ms_ = 0;
  UdpTransport discovery_;
  UdpTransport data_;
  std::vector<LanInterface> interfaces_;
  std::vector<Endpoint> targets_;
  std::array<Peer, kMaxSlot + 1> peers_{};
  online::PeerPing ping_;
  std::deque<std::pair<int, LobbyDatagram>> inbox_;
  std::vector<uint64_t> refused_;
  std::string refusal_;
};

}  // namespace crackdown::netplay

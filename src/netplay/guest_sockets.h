#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <tuple>
#include <vector>

#include "netplay/lobby_mux.h"
#include "netplay/reliable_stream.h"

namespace crackdown::netplay {

// A participant of the current session: the synthetic address the game uses for it and its party slot.
struct NetRoute {
  int slot = 0;
  uint32_t address = 0;
};

// Where the sockets send and take datagrams, per participant.
class PeerLink {
 public:
  virtual ~PeerLink() = default;
  virtual bool Send(int slot, const LobbyDatagram& datagram) = 0;
  // A datagram to the broadcast address; false when the link has no network to broadcast on.
  virtual bool Broadcast(const LobbyDatagram&) { return false; }
  virtual bool Take(int& slot, LobbyDatagram& out) = 0;
};

// The first payload byte says what a lobby datagram carries.
inline constexpr uint8_t kChannelDatagram = 0;
inline constexpr uint8_t kChannelStream = 1;

inline constexpr uint32_t kBroadcastAddress = 0xFFFFFFFF;

// Winsock values the sockets answer with.
inline constexpr uint32_t kWsaWouldBlock = 10035;
inline constexpr uint32_t kWsaInvalid = 10022;
inline constexpr uint32_t kWsaNotSocket = 10038;
inline constexpr uint32_t kWsaAddressInUse = 10048;
inline constexpr uint32_t kWsaNetUnreachable = 10051;
inline constexpr uint32_t kWsaNotConnected = 10057;
inline constexpr uint32_t kWsaShutdown = 10058;
inline constexpr uint32_t kWsaIsConnected = 10056;
inline constexpr uint32_t kWsaMessageSize = 10040;

// WSAEventSelect network events.
inline constexpr uint32_t kFdRead = 0x01;
inline constexpr uint32_t kFdWrite = 0x02;
inline constexpr uint32_t kFdAccept = 0x08;
inline constexpr uint32_t kFdConnect = 0x10;
inline constexpr uint32_t kFdClose = 0x20;

struct Readiness {
  bool readable = false;
  bool writable = false;
  bool except = false;
};

struct EventLevel {
  uint32_t event = 0;
  bool signaled = false;
};

// The game's sockets to session participants while an online session runs: guest handles that never reach a host
// socket. Datagram sockets exchange datagrams with a participant's synthetic address; stream sockets listen, accept
// and connect, with their bytes carried by a ReliableStream. Not thread safe: the caller serializes every call.
class GuestSockets {
 public:
  static constexpr uint32_t kFirstHandle = 0x5C500001;
  static constexpr size_t kMaxQueuedDatagrams = 256;
  static constexpr size_t kMaxDatagram = kMaxLobbyPayload - 1;
  static constexpr size_t kMaxBacklog = 8;
  static constexpr size_t kMaxSockets = 64;
  static constexpr size_t kMaxStreams = 32;

  explicit GuestSockets(uint32_t conn_seed = 1) : next_conn_(conn_seed ? conn_seed : 1) {}

  // 0 when the table is full.
  uint32_t Create(bool stream);
  bool Owns(uint32_t handle) const { return sockets_.count(handle) != 0; }
  bool IsStream(uint32_t handle) const;

  uint32_t Bind(uint32_t handle, uint16_t port);
  uint32_t Listen(uint32_t handle);
  // A stream connect is in progress (kWsaWouldBlock) until the peer answers; a datagram connect only sets the peer.
  uint32_t Connect(uint32_t handle, uint32_t address, uint16_t port, double now, const std::vector<NetRoute>& routes);

  struct Accepted {
    uint32_t handle = 0;
    uint32_t address = 0;
    uint16_t port = 0;
  };
  std::optional<Accepted> Accept(uint32_t handle, const std::vector<NetRoute>& routes, uint32_t& error);

  // Bytes sent, or -1 with `error`.
  int64_t Send(uint32_t handle, const uint8_t* data, size_t size, const std::vector<NetRoute>& routes, PeerLink& link,
               uint32_t& error);
  int64_t SendTo(uint32_t handle, uint32_t address, uint16_t port, const uint8_t* data, size_t size,
                 const std::vector<NetRoute>& routes, PeerLink& link, uint32_t& error);

  struct Received {
    uint32_t address = 0;
    uint16_t port = 0;
    size_t size = 0;
  };
  // Bytes received (0 at a stream's end), or -1 with `error`. A datagram longer than `max` is cut, as Winsock does.
  int64_t Recv(uint32_t handle, uint8_t* out, size_t max, uint32_t& error, Received* from = nullptr);

  // SD_RECEIVE 0, SD_SEND 1, SD_BOTH 2.
  uint32_t Shutdown(uint32_t handle, uint32_t how);
  void Close(uint32_t handle);

  Readiness Ready(uint32_t handle) const;
  bool PeerName(uint32_t handle, uint32_t& address, uint16_t& port) const;
  uint16_t LocalPort(uint32_t handle) const;
  bool Listening(uint16_t port) const;
  // Whether any stream to the participant in `slot` is still alive.
  bool HasStream(int slot) const;

  // The event's state the registration asks for right now.
  EventLevel EventSelect(uint32_t handle, uint32_t event, uint32_t mask);
  // Signaled events, and those that just stopped being signaled.
  std::vector<EventLevel> EventLevels();

  // Takes in what the link holds, sends what the streams owe, and fails streams to participants no longer routed.
  void Pump(double now, const std::vector<NetRoute>& routes, PeerLink& link);
  // Every stream to `slot` fails at once, as a reset (the participant left or its transport was lost).
  void LosePeer(int slot);
  // The session ended: every stream fails and queued datagrams are dropped; the game still owns its handles.
  void EndSession();

  size_t socket_count() const { return sockets_.size(); }
  size_t stream_count() const { return streams_.size(); }
  size_t queued(uint32_t handle) const;

 private:
  // A stream is known by its participant, the id its initiator chose, and which side initiated it.
  using StreamKey = std::tuple<int, uint32_t, bool>;
  struct Stream {
    ReliableStream stream;
    uint16_t local_port = 0;
    uint16_t remote_port = 0;
    uint32_t handle = 0;  // 0 once the game has closed it, or while it waits in a backlog
  };
  struct Datagram {
    uint32_t address = 0;
    uint16_t port = 0;
    std::vector<uint8_t> data;
  };
  struct Socket {
    bool stream = false;
    uint16_t port = 0;
    bool listening = false;
    bool has_peer = false;
    uint32_t peer_address = 0;
    uint16_t peer_port = 0;
    std::deque<Datagram> datagrams;
    std::deque<StreamKey> backlog;
    std::optional<StreamKey> key;
    bool read_shut = false;
    bool write_shut = false;
    uint32_t event = 0;
    uint32_t mask = 0;
    bool signaled = false;
    uint64_t bound_order = 0;
  };

  Stream* StreamOf(const Socket& socket);
  const Stream* StreamOf(const Socket& socket) const;
  uint16_t EphemeralPort();
  void EnsurePort(Socket& socket);
  Readiness ReadyOf(const Socket& socket) const;
  bool Signal(const Socket& socket) const;
  void TakeIn(double now, const std::vector<NetRoute>& routes, PeerLink& link);
  void TakeDatagram(const NetRoute& route, const LobbyDatagram& datagram);
  void TakeSegment(double now, const NetRoute& route, const LobbyDatagram& datagram, PeerLink& link);
  void FlushStreams(double now, PeerLink& link);
  void SendSegment(int slot, uint16_t from_port, uint16_t to_port, const Segment& segment, PeerLink& link);
  void Reap();

  uint32_t next_handle_ = kFirstHandle;
  uint32_t next_conn_;
  uint16_t next_ephemeral_ = 0;
  uint64_t bind_order_ = 0;
  std::map<uint32_t, Socket> sockets_;
  std::map<StreamKey, Stream> streams_;
};

}  // namespace crackdown::netplay

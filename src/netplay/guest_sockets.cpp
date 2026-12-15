#include "netplay/guest_sockets.h"

#include <algorithm>
#include <cstring>

namespace crackdown::netplay {
namespace {

constexpr uint32_t kWsaAlready = 10037;
constexpr uint32_t kWsaNoBuffers = 10055;
constexpr uint32_t kWsaTooManySockets = 10024;
constexpr uint32_t kWsaNotSupported = 10045;
constexpr uint16_t kFirstEphemeral = 49152;
constexpr uint16_t kEphemeralCount = 16384;

const NetRoute* RouteBySlot(const std::vector<NetRoute>& routes, int slot) {
  for (const NetRoute& route : routes) {
    if (route.slot == slot) return &route;
  }
  return nullptr;
}

const NetRoute* RouteByAddress(const std::vector<NetRoute>& routes, uint32_t address) {
  for (const NetRoute& route : routes) {
    if (route.address == address) return &route;
  }
  return nullptr;
}

uint32_t StreamError(const ReliableStream& stream) { return stream.error() ? stream.error() : kStreamReset; }

}  // namespace

uint32_t GuestSockets::Create(bool stream) {
  if (sockets_.size() >= kMaxSockets) return 0;
  const uint32_t handle = next_handle_++;
  Socket socket;
  socket.stream = stream;
  sockets_.emplace(handle, std::move(socket));
  return handle;
}

bool GuestSockets::IsStream(uint32_t handle) const {
  const auto it = sockets_.find(handle);
  return it != sockets_.end() && it->second.stream;
}

GuestSockets::Stream* GuestSockets::StreamOf(const Socket& socket) {
  if (!socket.key) return nullptr;
  const auto it = streams_.find(*socket.key);
  return it == streams_.end() ? nullptr : &it->second;
}

const GuestSockets::Stream* GuestSockets::StreamOf(const Socket& socket) const {
  if (!socket.key) return nullptr;
  const auto it = streams_.find(*socket.key);
  return it == streams_.end() ? nullptr : &it->second;
}

uint16_t GuestSockets::EphemeralPort() {
  for (uint32_t tries = 0; tries < kEphemeralCount; ++tries) {
    const uint16_t port = uint16_t(kFirstEphemeral + next_ephemeral_++ % kEphemeralCount);
    const bool used = std::any_of(sockets_.begin(), sockets_.end(), [port](const auto& e) { return e.second.port == port; });
    if (!used) return port;
  }
  return kFirstEphemeral;
}

void GuestSockets::EnsurePort(Socket& socket) {
  if (socket.port) return;
  socket.port = EphemeralPort();
  socket.bound_order = ++bind_order_;
}

uint32_t GuestSockets::Bind(uint32_t handle, uint16_t port) {
  const auto it = sockets_.find(handle);
  if (it == sockets_.end()) return kWsaNotSocket;
  Socket& socket = it->second;
  if (socket.port) return kWsaInvalid;
  socket.port = port ? port : EphemeralPort();
  socket.bound_order = ++bind_order_;
  return 0;
}

uint32_t GuestSockets::Listen(uint32_t handle) {
  const auto it = sockets_.find(handle);
  if (it == sockets_.end()) return kWsaNotSocket;
  Socket& socket = it->second;
  if (!socket.stream) return kWsaNotSupported;
  if (socket.key) return kWsaIsConnected;
  if (socket.listening) return 0;
  EnsurePort(socket);
  for (const auto& [other_handle, other] : sockets_) {
    if (other_handle != handle && other.listening && other.port == socket.port) return kWsaAddressInUse;
  }
  socket.listening = true;
  return 0;
}

uint32_t GuestSockets::Connect(uint32_t handle, uint32_t address, uint16_t port, double now,
                               const std::vector<NetRoute>& routes) {
  const auto it = sockets_.find(handle);
  if (it == sockets_.end()) return kWsaNotSocket;
  Socket& socket = it->second;
  if (!socket.stream) {
    EnsurePort(socket);
    socket.has_peer = address != 0;
    socket.peer_address = address;
    socket.peer_port = port;
    return 0;
  }
  if (socket.listening) return kWsaInvalid;
  if (const Stream* existing = StreamOf(socket)) return existing->stream.connecting() ? kWsaAlready : kWsaIsConnected;
  const NetRoute* route = RouteByAddress(routes, address);
  if (!route) return kWsaNetUnreachable;
  if (streams_.size() >= kMaxStreams) return kWsaNoBuffers;
  EnsurePort(socket);
  uint32_t conn = next_conn_++;
  if (!conn) conn = next_conn_++;
  const StreamKey key{route->slot, conn, true};
  streams_.erase(key);
  streams_.emplace(key, Stream{ReliableStream::Connect(conn, now), socket.port, port, handle});
  socket.key = key;
  socket.has_peer = true;
  socket.peer_address = address;
  socket.peer_port = port;
  return kWsaWouldBlock;
}

std::optional<GuestSockets::Accepted> GuestSockets::Accept(uint32_t handle, const std::vector<NetRoute>& routes,
                                                           uint32_t& error) {
  const auto it = sockets_.find(handle);
  if (it == sockets_.end()) {
    error = kWsaNotSocket;
    return std::nullopt;
  }
  Socket& listener = it->second;
  if (!listener.listening) {
    error = kWsaInvalid;
    return std::nullopt;
  }
  while (!listener.backlog.empty() && !streams_.count(listener.backlog.front())) listener.backlog.pop_front();
  if (listener.backlog.empty()) {
    error = kWsaWouldBlock;
    return std::nullopt;
  }
  if (sockets_.size() >= kMaxSockets) {
    error = kWsaTooManySockets;
    return std::nullopt;
  }
  const StreamKey key = listener.backlog.front();
  listener.backlog.pop_front();
  Stream& stream = streams_.at(key);
  const NetRoute* route = RouteBySlot(routes, std::get<0>(key));
  const uint32_t accepted = next_handle_++;
  Socket socket;
  socket.stream = true;
  socket.port = listener.port;
  socket.bound_order = ++bind_order_;
  socket.key = key;
  socket.has_peer = true;
  socket.peer_address = route ? route->address : 0;
  socket.peer_port = stream.remote_port;
  stream.handle = accepted;
  sockets_.emplace(accepted, std::move(socket));
  return Accepted{accepted, route ? route->address : 0, stream.remote_port};
}

int64_t GuestSockets::Send(uint32_t handle, const uint8_t* data, size_t size, const std::vector<NetRoute>& routes,
                           PeerLink& link, uint32_t& error) {
  const auto it = sockets_.find(handle);
  if (it == sockets_.end()) {
    error = kWsaNotSocket;
    return -1;
  }
  Socket& socket = it->second;
  if (!socket.stream) {
    if (!socket.has_peer) {
      error = kWsaNotConnected;
      return -1;
    }
    return SendTo(handle, socket.peer_address, socket.peer_port, data, size, routes, link, error);
  }
  if (socket.write_shut) {
    error = kWsaShutdown;
    return -1;
  }
  Stream* stream = StreamOf(socket);
  if (!stream) {
    error = kWsaNotConnected;
    return -1;
  }
  if (stream->stream.failed()) {
    error = StreamError(stream->stream);
    return -1;
  }
  const size_t sent = size ? stream->stream.Write(data, size) : 0;
  if (size && !sent) {
    error = kWsaWouldBlock;
    return -1;
  }
  return int64_t(sent);
}

int64_t GuestSockets::SendTo(uint32_t handle, uint32_t address, uint16_t port, const uint8_t* data, size_t size,
                             const std::vector<NetRoute>& routes, PeerLink& link, uint32_t& error) {
  const auto it = sockets_.find(handle);
  if (it == sockets_.end()) {
    error = kWsaNotSocket;
    return -1;
  }
  Socket& socket = it->second;
  if (socket.stream) return Send(handle, data, size, routes, link, error);
  if (size > kMaxDatagram) {
    error = kWsaMessageSize;
    return -1;
  }
  EnsurePort(socket);
  // As UDP does, a datagram to nobody in the session is sent into the void.
  const NetRoute* route = RouteByAddress(routes, address);
  const bool broadcast = address == kBroadcastAddress;
  if (!route && !broadcast) return int64_t(size);
  LobbyDatagram datagram;
  datagram.from_port = socket.port;
  datagram.to_port = port;
  datagram.data.reserve(size + 1);
  datagram.data.push_back(kChannelDatagram);
  datagram.data.insert(datagram.data.end(), data, data + size);
  if (broadcast) {
    link.Broadcast(datagram);
  } else {
    link.Send(route->slot, datagram);
  }
  return int64_t(size);
}

int64_t GuestSockets::Recv(uint32_t handle, uint8_t* out, size_t max, uint32_t& error, Received* from) {
  const auto it = sockets_.find(handle);
  if (it == sockets_.end()) {
    error = kWsaNotSocket;
    return -1;
  }
  Socket& socket = it->second;
  if (!socket.stream) {
    if (socket.datagrams.empty()) {
      error = kWsaWouldBlock;
      return -1;
    }
    Datagram datagram = std::move(socket.datagrams.front());
    socket.datagrams.pop_front();
    const size_t n = std::min(max, datagram.data.size());
    if (n) std::memcpy(out, datagram.data.data(), n);
    if (from) *from = {datagram.address, datagram.port, n};
    return int64_t(n);
  }
  Stream* stream = StreamOf(socket);
  if (socket.listening || !stream) {
    error = kWsaNotConnected;
    return -1;
  }
  if (stream->stream.available() && !socket.read_shut) {
    const size_t n = stream->stream.Read(out, max);
    if (from) *from = {socket.peer_address, socket.peer_port, n};
    return int64_t(n);
  }
  if (stream->stream.failed()) {
    error = StreamError(stream->stream);
    return -1;
  }
  if (stream->stream.eof() || socket.read_shut) return 0;
  error = kWsaWouldBlock;
  return -1;
}

uint32_t GuestSockets::Shutdown(uint32_t handle, uint32_t how) {
  const auto it = sockets_.find(handle);
  if (it == sockets_.end()) return kWsaNotSocket;
  Socket& socket = it->second;
  if (how > 2) return kWsaInvalid;
  if (!socket.stream) return 0;
  Stream* stream = StreamOf(socket);
  if (!stream) return kWsaNotConnected;
  if (how != 1) socket.read_shut = true;
  if (how != 0) {
    socket.write_shut = true;
    stream->stream.Close();
  }
  return 0;
}

void GuestSockets::Close(uint32_t handle) {
  const auto it = sockets_.find(handle);
  if (it == sockets_.end()) return;
  Socket& socket = it->second;
  if (Stream* stream = StreamOf(socket)) {
    stream->handle = 0;
    stream->stream.Close();
  }
  for (const StreamKey& key : socket.backlog) {
    if (const auto waiting = streams_.find(key); waiting != streams_.end()) waiting->second.stream.Abort();
  }
  sockets_.erase(it);
}

Readiness GuestSockets::Ready(uint32_t handle) const {
  const auto it = sockets_.find(handle);
  return it == sockets_.end() ? Readiness{} : ReadyOf(it->second);
}

Readiness GuestSockets::ReadyOf(const Socket& socket) const {
  Readiness ready;
  if (!socket.stream) {
    ready.readable = !socket.datagrams.empty();
    ready.writable = true;
    return ready;
  }
  if (socket.listening) {
    ready.readable = std::any_of(socket.backlog.begin(), socket.backlog.end(),
                                 [this](const StreamKey& key) { return streams_.count(key) != 0; });
    return ready;
  }
  const Stream* stream = StreamOf(socket);
  if (!stream || stream->stream.connecting()) return ready;
  if (stream->stream.failed() && !stream->stream.opened()) {
    ready.except = true;
    return ready;
  }
  ready.readable = stream->stream.readable() || socket.read_shut;
  ready.writable = stream->stream.writable() && !socket.write_shut;
  return ready;
}

bool GuestSockets::PeerName(uint32_t handle, uint32_t& address, uint16_t& port) const {
  const auto it = sockets_.find(handle);
  if (it == sockets_.end() || !it->second.has_peer) return false;
  address = it->second.peer_address;
  port = it->second.peer_port;
  return true;
}

uint16_t GuestSockets::LocalPort(uint32_t handle) const {
  const auto it = sockets_.find(handle);
  return it == sockets_.end() ? 0 : it->second.port;
}

bool GuestSockets::Listening(uint16_t port) const {
  return std::any_of(sockets_.begin(), sockets_.end(),
                     [port](const auto& e) { return e.second.listening && e.second.port == port; });
}

bool GuestSockets::HasStream(int slot) const {
  return std::any_of(streams_.begin(), streams_.end(), [slot](const auto& e) {
    return std::get<0>(e.first) == slot && !e.second.stream.failed() && !e.second.stream.finished();
  });
}

bool GuestSockets::Signal(const Socket& socket) const {
  if (!socket.event || !socket.mask) return false;
  const Readiness ready = ReadyOf(socket);
  const Stream* stream = StreamOf(socket);
  if ((socket.mask & kFdRead) && ready.readable && !socket.listening) return true;
  if ((socket.mask & kFdAccept) && ready.readable && socket.listening) return true;
  if ((socket.mask & kFdWrite) && ready.writable) return true;
  if ((socket.mask & kFdConnect) && stream && (stream->stream.opened() || ready.except)) return true;
  if ((socket.mask & kFdClose) && stream && (stream->stream.eof() || stream->stream.failed())) return true;
  return false;
}

EventLevel GuestSockets::EventSelect(uint32_t handle, uint32_t event, uint32_t mask) {
  const auto it = sockets_.find(handle);
  if (it == sockets_.end()) return {event, false};
  Socket& socket = it->second;
  socket.event = mask ? event : 0;
  socket.mask = mask;
  socket.signaled = Signal(socket);
  return {event, socket.signaled};
}

std::vector<EventLevel> GuestSockets::EventLevels() {
  // Sockets may share an event: it stays signaled while any of them asks for it.
  std::map<uint32_t, std::pair<bool, bool>> levels;  // event -> (now, before)
  for (auto& [handle, socket] : sockets_) {
    if (!socket.event) continue;
    const bool now = Signal(socket);
    auto& level = levels[socket.event];
    level.first = level.first || now;
    level.second = level.second || socket.signaled;
    socket.signaled = now;
  }
  std::vector<EventLevel> out;
  for (const auto& [event, level] : levels) {
    if (level.first || level.second) out.push_back({event, level.first});
  }
  return out;
}

void GuestSockets::TakeDatagram(const NetRoute& route, const LobbyDatagram& datagram) {
  Socket* target = nullptr;
  for (auto& [handle, socket] : sockets_) {
    if (socket.stream || socket.port != datagram.to_port) continue;
    const bool exact = socket.has_peer && socket.peer_address == route.address;
    const bool target_exact = target && target->has_peer && target->peer_address == route.address;
    if (!target || (exact && !target_exact) || (exact == target_exact && socket.bound_order > target->bound_order)) {
      target = &socket;
    }
  }
  if (!target) return;
  if (target->datagrams.size() >= kMaxQueuedDatagrams) target->datagrams.pop_front();
  target->datagrams.push_back({route.address, datagram.from_port, {datagram.data.begin() + 1, datagram.data.end()}});
}

void GuestSockets::SendSegment(int slot, uint16_t from_port, uint16_t to_port, const Segment& segment, PeerLink& link) {
  LobbyDatagram datagram;
  datagram.from_port = from_port;
  datagram.to_port = to_port;
  const std::vector<uint8_t> encoded = EncodeSegment(segment);
  datagram.data.reserve(encoded.size() + 1);
  datagram.data.push_back(kChannelStream);
  datagram.data.insert(datagram.data.end(), encoded.begin(), encoded.end());
  link.Send(slot, datagram);
}

void GuestSockets::TakeSegment(double now, const NetRoute& route, const LobbyDatagram& datagram, PeerLink& link) {
  const std::optional<Segment> segment = DecodeSegment(datagram.data.data() + 1, datagram.data.size() - 1);
  if (!segment) return;
  const StreamKey key{route.slot, segment->conn, !segment->from_initiator};
  if (const auto it = streams_.find(key); it != streams_.end()) {
    it->second.stream.Receive(*segment, now);
    return;
  }
  if (segment->kind == SegmentKind::kRst) return;
  if (segment->kind == SegmentKind::kSyn && segment->from_initiator) {
    for (auto& [handle, socket] : sockets_) {
      if (!socket.listening || socket.port != datagram.to_port) continue;
      if (socket.backlog.size() >= kMaxBacklog || streams_.size() >= kMaxStreams) break;
      streams_.emplace(key, Stream{ReliableStream::Accept(segment->conn, now), datagram.to_port, datagram.from_port, 0});
      socket.backlog.push_back(key);
      return;
    }
  }
  Segment reset{SegmentKind::kRst, segment->conn, 0, 0, !segment->from_initiator, {}};
  SendSegment(route.slot, datagram.to_port, datagram.from_port, reset, link);
}

void GuestSockets::TakeIn(double now, const std::vector<NetRoute>& routes, PeerLink& link) {
  LobbyDatagram datagram;
  int slot = 0;
  while (link.Take(slot, datagram)) {
    const NetRoute* route = RouteBySlot(routes, slot);
    if (!route || datagram.data.empty()) continue;
    if (datagram.data[0] == kChannelDatagram) TakeDatagram(*route, datagram);
    else if (datagram.data[0] == kChannelStream) TakeSegment(now, *route, datagram, link);
  }
}

void GuestSockets::FlushStreams(double now, PeerLink& link) {
  std::vector<Segment> out;
  for (auto& [key, stream] : streams_) {
    out.clear();
    stream.stream.Flush(now, out);
    for (const Segment& segment : out) SendSegment(std::get<0>(key), stream.local_port, stream.remote_port, segment, link);
  }
}

void GuestSockets::Reap() {
  for (auto it = streams_.begin(); it != streams_.end();) {
    const bool closed = it->second.handle == 0 && it->second.stream.finished();
    it = closed ? streams_.erase(it) : std::next(it);
  }
}

void GuestSockets::Pump(double now, const std::vector<NetRoute>& routes, PeerLink& link) {
  TakeIn(now, routes, link);
  for (auto& [key, stream] : streams_) {
    if (!RouteBySlot(routes, std::get<0>(key))) stream.stream.Lose(kStreamReset);
  }
  FlushStreams(now, link);
  Reap();
}

void GuestSockets::LosePeer(int slot) {
  for (auto& [key, stream] : streams_) {
    if (std::get<0>(key) == slot) stream.stream.Lose(kStreamReset);
  }
}

void GuestSockets::EndSession() {
  for (auto& [key, stream] : streams_) stream.stream.Lose(kStreamReset);
  for (auto& [handle, socket] : sockets_) socket.datagrams.clear();
  Reap();
}

size_t GuestSockets::queued(uint32_t handle) const {
  const auto it = sockets_.find(handle);
  if (it == sockets_.end()) return 0;
  if (!it->second.stream) return it->second.datagrams.size();
  const Stream* stream = StreamOf(it->second);
  return stream ? stream->stream.available() : 0;
}

}  // namespace crackdown::netplay

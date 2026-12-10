// ReliableStream and GuestSockets: the game's TCP connections and VDP datagrams between two consoles of a session,
// over an in-memory link that can lose, reorder and duplicate datagrams. Headless, no sockets, simulated time.
// Run: netplay_guest_sockets_tests

#include <cstdio>
#include <cstring>
#include <deque>
#include <random>
#include <string>
#include <vector>

#include "netplay/guest_sockets.h"
#include "netplay/reliable_stream.h"

using namespace crackdown::netplay;

namespace {

int g_failures = 0;
int g_checks = 0;

#define CHECK(cond)                                                 \
  do {                                                              \
    ++g_checks;                                                     \
    if (!(cond)) {                                                  \
      ++g_failures;                                                 \
      std::printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
    }                                                               \
  } while (0)

constexpr uint32_t kHostAddress = 0x0A530101;
constexpr uint32_t kGuestAddress = 0x0A530202;
constexpr uint16_t kGamePort = 1002;
constexpr uint16_t kVdpPort = 1000;

// Two consoles: what one sends to the other's slot lands in the other's inbox, from the sender's slot.
struct Wire {
  std::deque<std::pair<int, LobbyDatagram>> to_host;
  std::deque<std::pair<int, LobbyDatagram>> to_guest;
  double loss = 0;
  double duplicate = 0;
  bool reorder = false;
  bool cut = false;
  std::mt19937 random{1234};
  size_t sent = 0;

  bool Roll(double p) { return p > 0 && std::uniform_real_distribution<double>(0, 1)(random) < p; }
  void Put(std::deque<std::pair<int, LobbyDatagram>>& box, int from, const LobbyDatagram& d) {
    ++sent;
    if (cut || Roll(loss)) return;
    if (reorder && !box.empty() && Roll(0.5)) {
      box.insert(box.end() - 1, {from, d});
    } else {
      box.push_back({from, d});
    }
    if (Roll(duplicate)) box.push_back({from, d});
  }
};

class Link final : public PeerLink {
 public:
  Link(Wire& wire, bool host) : wire_(wire), host_(host) {}
  bool Send(int slot, const LobbyDatagram& d) override {
    if (host_ && slot == 2) wire_.Put(wire_.to_guest, 1, d);
    else if (!host_ && slot == 1) wire_.Put(wire_.to_host, 2, d);
    else return false;
    return true;
  }
  bool Take(int& slot, LobbyDatagram& out) override {
    auto& box = host_ ? wire_.to_host : wire_.to_guest;
    if (box.empty()) return false;
    slot = box.front().first;
    out = std::move(box.front().second);
    box.pop_front();
    return true;
  }

 private:
  Wire& wire_;
  bool host_;
};

struct Pair {
  Wire wire;
  Link host_link{wire, true};
  Link guest_link{wire, false};
  GuestSockets host{100};
  GuestSockets guest{100};
  std::vector<NetRoute> host_routes{{2, kGuestAddress}};
  std::vector<NetRoute> guest_routes{{1, kHostAddress}};
  double now = 0;

  void Step(double dt = 0.01) {
    now += dt;
    host.Pump(now, host_routes, host_link);
    guest.Pump(now, guest_routes, guest_link);
  }
  void Run(double seconds, double dt = 0.01) {
    for (double end = now + seconds; now < end;) Step(dt);
  }
};

std::vector<uint8_t> Bytes(size_t n, uint32_t seed) {
  std::vector<uint8_t> out(n);
  std::mt19937 random(seed);
  for (uint8_t& b : out) b = uint8_t(random());
  return out;
}

// Connects the guest's stream to the host's listener on kGamePort, as the game does: bind 1000, connect, accept.
struct Connected {
  uint32_t listener = 0;
  uint32_t client = 0;
  uint32_t server = 0;
};

Connected Connect(Pair& p) {
  Connected c;
  c.listener = p.host.Create(true);
  CHECK(p.host.Bind(c.listener, kGamePort) == 0);
  CHECK(p.host.Listen(c.listener) == 0);
  c.client = p.guest.Create(true);
  CHECK(p.guest.Bind(c.client, kVdpPort) == 0);
  CHECK(p.guest.Connect(c.client, kHostAddress, kGamePort, p.now, p.guest_routes) == kWsaWouldBlock);
  uint32_t error = 0;
  for (int i = 0; i < 2000 && !c.server; ++i) {
    p.Step();
    if (auto accepted = p.host.Accept(c.listener, p.host_routes, error)) {
      c.server = accepted->handle;
      CHECK(accepted->address == kGuestAddress);
      CHECK(accepted->port == kVdpPort);
    }
  }
  for (int i = 0; i < 2000 && !p.guest.Ready(c.client).writable; ++i) p.Step();
  return c;
}

// Sends all of `data` from `from`, pumping as the game would, and reads what reaches `to`.
std::vector<uint8_t> Transfer(Pair& p, GuestSockets& from, uint32_t from_handle, std::vector<NetRoute>& from_routes,
                              PeerLink& from_link, GuestSockets& to, uint32_t to_handle, const std::vector<uint8_t>& data,
                              double limit_seconds = 60) {
  std::vector<uint8_t> got;
  size_t sent = 0;
  const double end = p.now + limit_seconds;
  uint8_t buffer[1024];
  while (got.size() < data.size() && p.now < end) {
    if (sent < data.size()) {
      uint32_t error = 0;
      const int64_t n = from.Send(from_handle, data.data() + sent, data.size() - sent, from_routes, from_link, error);
      if (n > 0) sent += size_t(n);
      else {
        CHECK(error == kWsaWouldBlock);
        if (error != kWsaWouldBlock) return got;
      }
    }
    p.Step();
    for (;;) {
      uint32_t error = 0;
      const int64_t n = to.Recv(to_handle, buffer, sizeof buffer, error);
      if (n <= 0) break;
      got.insert(got.end(), buffer, buffer + n);
    }
  }
  return got;
}

void TestSegmentCodecRejectsMalformedInput() {
  Segment s{SegmentKind::kData, 7, 3, 2, true, {1, 2, 3}};
  const std::vector<uint8_t> encoded = EncodeSegment(s);
  CHECK(encoded.size() == kSegmentHeaderBytes + 3);
  const auto decoded = DecodeSegment(encoded.data(), encoded.size());
  CHECK(decoded && decoded->kind == SegmentKind::kData && decoded->conn == 7 && decoded->seq == 3 && decoded->ack == 2);
  CHECK(decoded && decoded->from_initiator && decoded->data == s.data);
  CHECK(!DecodeSegment(encoded.data(), kSegmentHeaderBytes - 1));
  std::vector<uint8_t> bad = encoded;
  bad[0] = 0;
  CHECK(!DecodeSegment(bad.data(), bad.size()));
  bad = encoded;
  bad[0] = 9;
  CHECK(!DecodeSegment(bad.data(), bad.size()));
  bad = encoded;
  bad[1] = 2;
  CHECK(!DecodeSegment(bad.data(), bad.size()));
  bad = encoded;
  bad[2] = bad[3] = bad[4] = bad[5] = 0;
  CHECK(!DecodeSegment(bad.data(), bad.size()));
  Segment ack{SegmentKind::kAck, 7, 0, 5, false, {9}};
  const std::vector<uint8_t> ack_with_data = EncodeSegment(ack);
  CHECK(!DecodeSegment(ack_with_data.data(), ack_with_data.size()));
  Segment empty{SegmentKind::kData, 7, 1, 0, false, {}};
  const std::vector<uint8_t> empty_data = EncodeSegment(empty);
  CHECK(!DecodeSegment(empty_data.data(), empty_data.size()));
  std::vector<uint8_t> huge(kSegmentHeaderBytes + kMaxSegmentPayload + 1, 0);
  huge[0] = uint8_t(SegmentKind::kData);
  huge[5] = 1;
  CHECK(!DecodeSegment(huge.data(), huge.size()));
}

void TestConnectAcceptAndExchangeBothWays() {
  Pair p;
  const Connected c = Connect(p);
  CHECK(c.server != 0);
  CHECK(p.guest.Ready(c.client).writable);
  CHECK(!p.guest.Ready(c.client).readable);
  uint32_t address = 0;
  uint16_t port = 0;
  CHECK(p.guest.PeerName(c.client, address, port) && address == kHostAddress && port == kGamePort);
  CHECK(p.host.PeerName(c.server, address, port) && address == kGuestAddress && port == kVdpPort);
  CHECK(p.host.LocalPort(c.server) == kGamePort);
  const std::vector<uint8_t> up = Bytes(5000, 1);
  CHECK(Transfer(p, p.guest, c.client, p.guest_routes, p.guest_link, p.host, c.server, up) == up);
  const std::vector<uint8_t> down = Bytes(70000, 2);
  CHECK(Transfer(p, p.host, c.server, p.host_routes, p.host_link, p.guest, c.client, down) == down);
  uint8_t buffer[16];
  uint32_t error = 0;
  CHECK(p.guest.Recv(c.client, buffer, sizeof buffer, error) == -1 && error == kWsaWouldBlock);
}

void TestPartialReadsKeepTheByteStream() {
  Pair p;
  const Connected c = Connect(p);
  const std::vector<uint8_t> data = Bytes(3000, 3);
  uint32_t error = 0;
  CHECK(p.host.Send(c.server, data.data(), data.size(), p.host_routes, p.host_link, error) == int64_t(data.size()));
  p.Run(0.2);
  std::vector<uint8_t> got;
  uint8_t small[7];
  for (int64_t n; (n = p.guest.Recv(c.client, small, sizeof small, error)) > 0;) got.insert(got.end(), small, small + n);
  CHECK(got == data);
}

void TestLossReorderAndDuplicatesStillDeliverInOrder() {
  Pair p;
  const Connected c = Connect(p);
  p.wire.loss = 0.2;
  p.wire.duplicate = 0.1;
  p.wire.reorder = true;
  const std::vector<uint8_t> data = Bytes(200000, 4);
  const double started = p.now;
  CHECK(Transfer(p, p.host, c.server, p.host_routes, p.host_link, p.guest, c.client, data, 120) == data);
  // Selective acknowledgement keeps a lossy path moving: well under the time plain backoff would take.
  CHECK(p.now - started < 20);
  const std::vector<uint8_t> back = Bytes(40000, 5);
  CHECK(Transfer(p, p.guest, c.client, p.guest_routes, p.guest_link, p.host, c.server, back, 120) == back);
}

void TestHandshakeSurvivesLostSynAndSynAck() {
  Pair p;
  p.wire.loss = 0.5;
  const Connected c = Connect(p);
  CHECK(c.server != 0);
  CHECK(p.guest.Ready(c.client).writable);
  p.wire.loss = 0;
  const std::vector<uint8_t> data = Bytes(2000, 6);
  CHECK(Transfer(p, p.guest, c.client, p.guest_routes, p.guest_link, p.host, c.server, data) == data);
}

void TestConnectToNobodyListeningIsRefused() {
  Pair p;
  const uint32_t client = p.guest.Create(true);
  CHECK(p.guest.Connect(client, kHostAddress, kGamePort, p.now, p.guest_routes) == kWsaWouldBlock);
  p.Run(0.5);
  CHECK(p.guest.Ready(client).except);
  CHECK(!p.guest.Ready(client).writable);
  uint8_t buffer[4];
  uint32_t error = 0;
  CHECK(p.guest.Recv(client, buffer, sizeof buffer, error) == -1 && error == kStreamRefused);
  CHECK(p.guest.Send(client, buffer, sizeof buffer, p.guest_routes, p.guest_link, error) == -1 && error == kStreamRefused);
}

void TestConnectOutsideTheSessionFailsAtOnce() {
  Pair p;
  const uint32_t client = p.guest.Create(true);
  CHECK(p.guest.Connect(client, 0x0A530909, kGamePort, p.now, p.guest_routes) == kWsaNetUnreachable);
  CHECK(p.guest.stream_count() == 0);
}

void TestConnectTimesOutWhenThePeerNeverAnswers() {
  Pair p;
  p.wire.cut = true;
  const uint32_t client = p.guest.Create(true);
  CHECK(p.guest.Connect(client, kHostAddress, kGamePort, p.now, p.guest_routes) == kWsaWouldBlock);
  p.Run(ReliableStream::kDeadSeconds - 1);
  CHECK(!p.guest.Ready(client).except);
  p.Run(2);
  CHECK(p.guest.Ready(client).except);
  uint8_t buffer[4];
  uint32_t error = 0;
  CHECK(p.guest.Recv(client, buffer, sizeof buffer, error) == -1 && error == kStreamTimedOut);
}

void TestSendBeforeTheConnectFinishesWouldBlock() {
  Pair p;
  const uint32_t listener = p.host.Create(true);
  p.host.Bind(listener, kGamePort);
  p.host.Listen(listener);
  const uint32_t client = p.guest.Create(true);
  p.guest.Connect(client, kHostAddress, kGamePort, p.now, p.guest_routes);
  uint8_t byte = 1;
  uint32_t error = 0;
  CHECK(p.guest.Send(client, &byte, 1, p.guest_routes, p.guest_link, error) == -1 && error == kWsaWouldBlock);
  CHECK(p.guest.Recv(client, &byte, 1, error) == -1 && error == kWsaWouldBlock);
  CHECK(p.guest.Connect(client, kHostAddress, kGamePort, p.now, p.guest_routes) == 10037);
}

void TestGracefulCloseEndsTheStreamAfterItsData() {
  Pair p;
  const Connected c = Connect(p);
  const std::vector<uint8_t> data = Bytes(4000, 7);
  uint32_t error = 0;
  CHECK(p.host.Send(c.server, data.data(), data.size(), p.host_routes, p.host_link, error) == int64_t(data.size()));
  CHECK(p.host.Shutdown(c.server, 2) == 0);
  p.host.Close(c.server);
  CHECK(!p.host.Owns(c.server));
  p.Run(0.5);
  std::vector<uint8_t> got;
  uint8_t buffer[1024];
  int64_t n = 0;
  while ((n = p.guest.Recv(c.client, buffer, sizeof buffer, error)) > 0) got.insert(got.end(), buffer, buffer + n);
  CHECK(got == data);
  CHECK(n == 0);
  CHECK(p.guest.Ready(c.client).readable);
  p.guest.Close(c.client);
  p.Run(0.5);
  CHECK(p.host.stream_count() == 0);
  CHECK(p.guest.stream_count() == 0);
}

void TestAbortAndPeerLossResetTheStream() {
  {
    Pair p;
    const Connected c = Connect(p);
    p.host_routes.clear();
    p.Step();
    uint8_t buffer[8];
    uint32_t error = 0;
    CHECK(p.host.Recv(c.server, buffer, sizeof buffer, error) == -1 && error == kStreamReset);
    CHECK(p.host.Send(c.server, buffer, sizeof buffer, p.host_routes, p.host_link, error) == -1 && error == kStreamReset);
    CHECK(p.host.Ready(c.server).readable);
  }
  {
    Pair p;
    const Connected c = Connect(p);
    p.guest.LosePeer(1);
    uint8_t buffer[8];
    uint32_t error = 0;
    CHECK(p.guest.Recv(c.client, buffer, sizeof buffer, error) == -1 && error == kStreamReset);
  }
  {
    Pair p;
    const Connected c = Connect(p);
    p.guest.EndSession();
    uint8_t buffer[8];
    uint32_t error = 0;
    CHECK(p.guest.Recv(c.client, buffer, sizeof buffer, error) == -1 && error == kStreamReset);
  }
}

void TestASilentPeerTimesTheStreamOut() {
  Pair p;
  const Connected c = Connect(p);
  p.wire.cut = true;
  const std::vector<uint8_t> data = Bytes(100, 8);
  uint32_t error = 0;
  CHECK(p.host.Send(c.server, data.data(), data.size(), p.host_routes, p.host_link, error) == 100);
  p.Run(ReliableStream::kDeadSeconds + 1);
  uint8_t buffer[8];
  CHECK(p.host.Recv(c.server, buffer, sizeof buffer, error) == -1 && error == kStreamTimedOut);
}

void TestSendBufferIsBounded() {
  Pair p;
  const Connected c = Connect(p);
  p.wire.cut = true;
  const std::vector<uint8_t> chunk(64 * 1024, 0x5A);
  size_t total = 0;
  uint32_t error = 0;
  for (int i = 0; i < 64; ++i) {
    const int64_t n = p.host.Send(c.server, chunk.data(), chunk.size(), p.host_routes, p.host_link, error);
    if (n < 0) break;
    total += size_t(n);
  }
  CHECK(total == ReliableStream::kSendBufferBytes);
  CHECK(error == kWsaWouldBlock);
  CHECK(!p.host.Ready(c.server).writable);
}

void TestStrayAndForgedSegmentsAreRefused() {
  Pair p;
  const Connected c = Connect(p);
  const size_t before = p.wire.to_guest.size();
  // Data for a connection nobody has: answered with a reset, never delivered.
  Segment stray{SegmentKind::kData, 999, 1, 0, true, {1, 2, 3}};
  LobbyDatagram d;
  d.from_port = kVdpPort;
  d.to_port = kGamePort;
  const std::vector<uint8_t> encoded = EncodeSegment(stray);
  d.data.push_back(kChannelStream);
  d.data.insert(d.data.end(), encoded.begin(), encoded.end());
  p.wire.to_host.push_back({2, d});
  // From a slot outside the session: dropped without an answer.
  p.wire.to_host.push_back({3, d});
  // Garbage on both channels.
  LobbyDatagram junk;
  junk.to_port = kGamePort;
  junk.data = {kChannelStream, 0xFF, 0xFF};
  p.wire.to_host.push_back({2, junk});
  junk.data = {7, 1, 2, 3};
  p.wire.to_host.push_back({2, junk});
  junk.data.clear();
  p.wire.to_host.push_back({2, junk});
  p.host.Pump(p.now, p.host_routes, p.host_link);
  CHECK(p.wire.to_guest.size() == before + 1);
  const auto reset = DecodeSegment(p.wire.to_guest.back().second.data.data() + 1, p.wire.to_guest.back().second.data.size() - 1);
  CHECK(reset && reset->kind == SegmentKind::kRst && reset->conn == 999 && !reset->from_initiator);
  CHECK(p.host.queued(c.server) == 0);
  p.Run(0.1);
  CHECK(p.guest.Ready(c.client).writable);
}

void TestBacklogIsBoundedAndClosedListenerResetsWaitingStreams() {
  Pair p;
  const uint32_t listener = p.host.Create(true);
  p.host.Bind(listener, kGamePort);
  p.host.Listen(listener);
  std::vector<uint32_t> clients;
  for (size_t i = 0; i < GuestSockets::kMaxBacklog + 2; ++i) {
    const uint32_t client = p.guest.Create(true);
    p.guest.Connect(client, kHostAddress, kGamePort, p.now, p.guest_routes);
    clients.push_back(client);
  }
  p.Run(0.3);
  size_t refused = 0, open = 0;
  for (uint32_t client : clients) {
    if (p.guest.Ready(client).except) ++refused;
    if (p.guest.Ready(client).writable) ++open;
  }
  CHECK(open == GuestSockets::kMaxBacklog);
  CHECK(refused == 2);
  p.host.Close(listener);
  p.Run(0.3);
  uint8_t byte = 0;
  uint32_t error = 0;
  size_t reset = 0;
  for (uint32_t client : clients) {
    if (p.guest.Recv(client, &byte, 1, error) == -1 && (error == kStreamReset || error == kStreamRefused)) ++reset;
  }
  CHECK(reset == clients.size());
  CHECK(p.host.stream_count() == 0);
}

void TestListenRules() {
  GuestSockets s;
  const uint32_t a = s.Create(true);
  const uint32_t b = s.Create(true);
  const uint32_t d = s.Create(false);
  CHECK(s.Bind(a, 7940) == 0);
  CHECK(s.Bind(a, 7941) == kWsaInvalid);
  CHECK(s.Listen(a) == 0);
  CHECK(s.Bind(b, 7940) == 0);
  CHECK(s.Listen(b) == kWsaAddressInUse);
  CHECK(s.Listen(d) != 0);
  uint32_t error = 0;
  CHECK(!s.Accept(a, {}, error) && error == kWsaWouldBlock);
  CHECK(!s.Accept(d, {}, error) && error == kWsaInvalid);
  CHECK(!s.Accept(12345, {}, error) && error == kWsaNotSocket);
  CHECK(s.Bind(12345, 1) == kWsaNotSocket);
}

void TestDatagramsReachTheSocketBoundToTheirPort() {
  Pair p;
  const uint32_t host_vdp = p.host.Create(false);
  const uint32_t host_other = p.host.Create(false);
  const uint32_t guest_vdp = p.guest.Create(false);
  p.host.Bind(host_vdp, kVdpPort);
  p.host.Bind(host_other, 1001);
  p.guest.Bind(guest_vdp, kVdpPort);
  const uint8_t hello[] = {'h', 'i'};
  uint32_t error = 0;
  CHECK(p.guest.SendTo(guest_vdp, kHostAddress, kVdpPort, hello, sizeof hello, p.guest_routes, p.guest_link, error) == 2);
  // Broadcasts and strangers are accepted and dropped, as UDP would.
  CHECK(p.guest.SendTo(guest_vdp, 0xFFFFFFFF, 1001, hello, sizeof hello, p.guest_routes, p.guest_link, error) == 2);
  p.Step();
  CHECK(p.host.Ready(host_vdp).readable);
  CHECK(!p.host.Ready(host_other).readable);
  uint8_t buffer[1024];
  GuestSockets::Received from;
  CHECK(p.host.Recv(host_vdp, buffer, sizeof buffer, error, &from) == 2);
  CHECK(from.address == kGuestAddress && from.port == kVdpPort && std::memcmp(buffer, hello, 2) == 0);
  CHECK(p.host.Recv(host_vdp, buffer, sizeof buffer, error) == -1 && error == kWsaWouldBlock);
  std::vector<uint8_t> big(GuestSockets::kMaxDatagram + 1, 0);
  CHECK(p.guest.SendTo(guest_vdp, kHostAddress, kVdpPort, big.data(), big.size(), p.guest_routes, p.guest_link, error) == -1);
  CHECK(error == kWsaMessageSize);
  // A connected datagram socket sends with send(); a full queue drops the oldest.
  CHECK(p.host.Connect(host_vdp, kGuestAddress, kVdpPort, p.now, p.host_routes) == 0);
  for (int i = 0; i < int(GuestSockets::kMaxQueuedDatagrams) + 10; ++i) {
    const uint8_t n = uint8_t(i);
    CHECK(p.host.Send(host_vdp, &n, 1, p.host_routes, p.host_link, error) == 1);
  }
  p.Step();
  CHECK(p.guest.queued(guest_vdp) == GuestSockets::kMaxQueuedDatagrams);
  CHECK(p.guest.Recv(guest_vdp, buffer, sizeof buffer, error) == 1 && buffer[0] == 10);
}

void TestStreamAndDatagramShareAPortWithoutMixing() {
  Pair p;
  const Connected c = Connect(p);
  const uint32_t host_vdp = p.host.Create(false);
  const uint32_t guest_vdp = p.guest.Create(false);
  p.host.Bind(host_vdp, kVdpPort);
  p.guest.Bind(guest_vdp, kVdpPort);
  const uint8_t datagram[] = {1, 2, 3};
  uint32_t error = 0;
  p.host.SendTo(host_vdp, kGuestAddress, kVdpPort, datagram, sizeof datagram, p.host_routes, p.host_link, error);
  const std::vector<uint8_t> data = Bytes(500, 9);
  CHECK(Transfer(p, p.host, c.server, p.host_routes, p.host_link, p.guest, c.client, data) == data);
  uint8_t buffer[64];
  CHECK(p.guest.Recv(guest_vdp, buffer, sizeof buffer, error) == 3 && std::memcmp(buffer, datagram, 3) == 0);
}

void TestEventSelectFollowsReadiness() {
  Pair p;
  const Connected c = Connect(p);
  constexpr uint32_t kEvent = 0xF00D;
  EventLevel level = p.guest.EventSelect(c.client, kEvent, kFdRead);
  CHECK(level.event == kEvent && !level.signaled);
  CHECK(p.guest.EventLevels().empty());
  const uint8_t data[] = {4, 5, 6};
  uint32_t error = 0;
  p.host.Send(c.server, data, sizeof data, p.host_routes, p.host_link, error);
  p.Run(0.05);
  std::vector<EventLevel> levels = p.guest.EventLevels();
  CHECK(levels.size() == 1 && levels[0].event == kEvent && levels[0].signaled);
  CHECK(p.guest.EventSelect(c.client, kEvent, kFdRead).signaled);
  uint8_t buffer[8];
  CHECK(p.guest.Recv(c.client, buffer, sizeof buffer, error) == 3);
  levels = p.guest.EventLevels();
  CHECK(levels.size() == 1 && !levels[0].signaled);
  CHECK(p.guest.EventLevels().empty());
  // A listener signals FD_ACCEPT; a write registration is level, so always signaled while writable.
  const uint32_t listener = p.host.Create(true);
  p.host.Bind(listener, 7940);
  p.host.Listen(listener);
  CHECK(!p.host.EventSelect(listener, 0xBEEF, kFdAccept).signaled);
  CHECK(p.host.EventSelect(c.server, 0xCAFE, kFdWrite).signaled);
  CHECK(!p.host.EventSelect(c.server, 0xCAFE, 0).signaled);
  // Two sockets on one event: it stays signaled while either is ready.
  const uint32_t vdp = p.guest.Create(false);
  p.guest.Bind(vdp, kVdpPort);
  p.guest.EventSelect(vdp, kEvent, kFdRead);
  p.host.Send(c.server, data, sizeof data, p.host_routes, p.host_link, error);
  p.Run(0.05);
  levels = p.guest.EventLevels();
  CHECK(levels.size() == 1 && levels[0].signaled);
}

void TestSocketTableIsBounded() {
  GuestSockets s;
  size_t made = 0;
  while (s.Create(false)) ++made;
  CHECK(made == GuestSockets::kMaxSockets);
  CHECK(s.Create(true) == 0);
}

void TestStreamsToOneParticipantAreIndependent() {
  Pair p;
  const Connected game = Connect(p);
  const uint32_t restart_listener = p.host.Create(true);
  p.host.Bind(restart_listener, 7940);
  p.host.Listen(restart_listener);
  const uint32_t restart_client = p.guest.Create(true);
  p.guest.Connect(restart_client, kHostAddress, 7940, p.now, p.guest_routes);
  uint32_t restart_server = 0;
  uint32_t error = 0;
  for (int i = 0; i < 100 && !restart_server; ++i) {
    p.Step();
    if (auto accepted = p.host.Accept(restart_listener, p.host_routes, error)) restart_server = accepted->handle;
  }
  CHECK(restart_server != 0);
  p.Run(0.05);
  const std::vector<uint8_t> a = Bytes(3000, 10);
  const std::vector<uint8_t> b = Bytes(3000, 11);
  CHECK(Transfer(p, p.host, game.server, p.host_routes, p.host_link, p.guest, game.client, a) == a);
  CHECK(Transfer(p, p.host, restart_server, p.host_routes, p.host_link, p.guest, restart_client, b) == b);
  p.guest.Close(restart_client);
  p.Run(0.2);
  uint8_t byte = 0;
  CHECK(p.host.Recv(restart_server, &byte, 1, error) == 0);
  CHECK(Transfer(p, p.host, game.server, p.host_routes, p.host_link, p.guest, game.client, a) == a);
}

}  // namespace

int main() {
  std::printf("netplay guest sockets tests\n");
  TestSegmentCodecRejectsMalformedInput();
  TestConnectAcceptAndExchangeBothWays();
  TestPartialReadsKeepTheByteStream();
  TestLossReorderAndDuplicatesStillDeliverInOrder();
  TestHandshakeSurvivesLostSynAndSynAck();
  TestConnectToNobodyListeningIsRefused();
  TestConnectOutsideTheSessionFailsAtOnce();
  TestConnectTimesOutWhenThePeerNeverAnswers();
  TestSendBeforeTheConnectFinishesWouldBlock();
  TestGracefulCloseEndsTheStreamAfterItsData();
  TestAbortAndPeerLossResetTheStream();
  TestASilentPeerTimesTheStreamOut();
  TestSendBufferIsBounded();
  TestStrayAndForgedSegmentsAreRefused();
  TestBacklogIsBoundedAndClosedListenerResetsWaitingStreams();
  TestListenRules();
  TestDatagramsReachTheSocketBoundToTheirPort();
  TestStreamAndDatagramShareAPortWithoutMixing();
  TestEventSelectFollowsReadiness();
  TestSocketTableIsBounded();
  TestStreamsToOneParticipantAreIndependent();
  std::printf("%d checks, %d failures\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}

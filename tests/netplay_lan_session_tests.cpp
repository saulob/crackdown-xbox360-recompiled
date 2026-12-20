// System Link between copies of the port: the production LanSession and GuestSockets over real loopback UDP, playing the
// game's own search, host reply and stream the way the guest drives them. Loopback only, simulated session time.
// Run: netplay_lan_session_tests

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#include "be_bytes.h"
#include "check.h"
#include "coop_fps.h"
#include "netplay/guest_sockets.h"
#include "netplay/lan_session.h"
#include "online/content_match.h"

using namespace crackdown;
using namespace crackdown::netplay;
namespace on = crackdown::online;

namespace {

constexpr uint16_t kDiscovery = 41011;
constexpr uint16_t kData = 41012;
constexpr uint16_t kSearchPort = 1001;
constexpr uint16_t kHostPort = 1002;

uint64_t g_now = 100000;

LanSession::Options Loopback() { return {kDiscovery, kData, true}; }

LanIdentity Identity(int frame_rate = 60, uint32_t content = 0, uint8_t pool = 0, uint8_t build = 3) {
  return {build, pool, content, frame_rate};
}

std::vector<uint8_t> Search(uint32_t type) {
  std::vector<uint8_t> out(16, 0);
  StoreBE32(out.data(), 0, type);
  return out;
}

// One PC: the guest's sockets over the LAN layer, addresses numbered by slot.
struct Pc {
  LanSession lan{Loopback()};
  GuestSockets sockets{1};

  Pc() = default;
  Pc(uint64_t instance, const LanIdentity& identity) { CHECK(lan.Open(identity, instance, {})); }

  std::vector<NetRoute> Routes() const {
    std::vector<NetRoute> routes;
    for (const LanPeer& peer : lan.Peers()) routes.push_back({peer.slot, 0x0A530100u + uint32_t(peer.slot)});
    return routes;
  }
  uint32_t BusySlots() const {
    uint32_t busy = 0;
    for (int slot = 1; slot <= kMaxSlot; ++slot) busy |= uint32_t(sockets.HasStream(slot)) << slot;
    return busy;
  }
  void Pump() {
    lan.Pump(g_now, BusySlots());
    sockets.Pump(double(g_now) / 1000.0, Routes(), lan);
  }
  void Broadcast(uint32_t socket, const std::vector<uint8_t>& data) {
    uint32_t error = 0;
    CHECK(sockets.SendTo(socket, kBroadcastAddress, kSearchPort, data.data(), data.size(), Routes(), lan, error) ==
          int64_t(data.size()));
  }
  uint32_t Datagrams(uint16_t port) {
    const uint32_t socket = sockets.Create(false);
    CHECK(socket && !sockets.Bind(socket, port));
    return socket;
  }
};

// Loopback delivers at once but not synchronously; each round moves the session clock on.
bool PumpUntil(std::initializer_list<Pc*> pcs, const std::function<bool()>& done, int rounds = 500) {
  for (int i = 0; i < rounds; ++i) {
    g_now += 5;
    for (Pc* pc : pcs) pc->Pump();
    if (done()) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return false;
}

void Settle(std::initializer_list<Pc*> pcs) {
  PumpUntil(pcs, [] { return false; }, 30);
}

std::vector<uint8_t> Packet(uint64_t instance, uint32_t sequence, uint8_t kind, std::vector<uint8_t> payload,
                            const char* magic = "CKLN", uint8_t version = kLanProtocol) {
  std::vector<uint8_t> out(kLanHeaderBytes, 0);
  std::memcpy(out.data(), magic, 4);
  out[4] = version;
  out[5] = kind;
  out[6] = 3;
  out[12] = 60;
  StoreBE64(out.data(), 16, instance);
  StoreBE32(out.data(), 24, sequence);
  StoreBE16(out.data(), 28, kSearchPort);
  StoreBE16(out.data(), 30, kSearchPort);
  out.insert(out.end(), payload.begin(), payload.end());
  return out;
}

void TestTargetsAndSources() {
  std::printf("broadcasts go to each subnet, the limited broadcast and this PC's data ports\n");
  const std::vector<LanInterface> interfaces = {{0xC0A8010A, 0xFFFFFF00}, {0x0A000002, 0xFF000000}};
  const std::vector<Endpoint> targets = LanBroadcastTargets(interfaces, kLanDiscoveryPort, kLanDataPort, false);
  const auto has = [&](uint32_t address, uint16_t port) {
    for (const Endpoint& target : targets) {
      if (target.address == address && target.port == port) return true;
    }
    return false;
  };
  CHECK(has(0xC0A801FF, kLanDiscoveryPort));
  CHECK(has(0x0AFFFFFF, kLanDiscoveryPort));
  CHECK(has(0xFFFFFFFF, kLanDiscoveryPort));
  for (int i = 0; i < kLanDataPorts; ++i) CHECK(has(0x7F000001, uint16_t(kLanDataPort + i)));
  CHECK(targets.size() == 3 + kLanDataPorts);
  CHECK(LanBroadcastTargets(interfaces, 1, kData, true).size() == size_t(kLanDataPorts));
  CHECK(LanBroadcastTargets({}, 1, kData, false).size() == 1 + size_t(kLanDataPorts));

  CHECK(LanSourceAllowed(0x7F000001, {}));
  CHECK(LanSourceAllowed(0xC0A80005, {}));
  CHECK(LanSourceAllowed(0xA9FE0101, {}));
  CHECK(!LanSourceAllowed(0x08080808, {}));
  CHECK(!LanSourceAllowed(0x08080808, interfaces));
  // A network numbered outside the private ranges is still this network.
  CHECK(LanSourceAllowed(0x19000005, {{0x19000001, 0xFFFFFF00}}));
}

void TestSearchHostAndPlay() {
  std::printf("search, host reply and both directions of the game's stream, over three sessions in a row\n");
  Pc host, joiner;
  for (int session = 0; session < 3; ++session) {
    CHECK(host.lan.Open(Identity(30), 0xAAAA, {}));
    CHECK(joiner.lan.Open(Identity(60), 0xBBBB, {}));
    CHECK(host.lan.data_port() != joiner.lan.data_port());

    const uint32_t host_search = host.Datagrams(kSearchPort);
    const uint32_t join_search = joiner.Datagrams(kSearchPort);
    const uint32_t listener = host.sockets.Create(true);
    CHECK(!host.sockets.Bind(listener, kHostPort) && !host.sockets.Listen(listener));
    CHECK(host.sockets.Listening(kHostPort) && !joiner.sockets.Listening(kHostPort));

    joiner.Broadcast(join_search, Search(kSystemLinkQuery));
    CHECK(PumpUntil({&host, &joiner}, [&] { return host.sockets.queued(host_search) == 1; }));
    uint8_t data[64] = {};
    uint32_t error = 0;
    GuestSockets::Received from;
    CHECK(host.sockets.Recv(host_search, data, sizeof data, error, &from) == 16);
    CHECK(LoadBE32(data, 0) == kSystemLinkQuery && from.port == kSearchPort && from.address);

    host.Broadcast(host_search, Search(kSystemLinkQuery + 1));
    CHECK(PumpUntil({&host, &joiner}, [&] { return joiner.sockets.queued(join_search) == 1; }));
    CHECK(joiner.sockets.Recv(join_search, data, sizeof data, error, &from) == 16);
    CHECK(LoadBE32(data, 0) == kSystemLinkQuery + 1);
    Settle({&host, &joiner});
    CHECK(joiner.sockets.queued(join_search) == 0);  // one copy per broadcast, whatever routes it took

    CHECK(host.lan.Peers().size() == 1 && host.lan.Peers()[0].frame_rate == 60);
    CHECK(joiner.lan.Peers().size() == 1 && joiner.lan.Peers()[0].frame_rate == 30);
    CHECK(coop::AgreeCaps(60, joiner.lan.Peers()[0].frame_rate) == 30);
    CHECK(coop::AgreeCaps(30, host.lan.Peers()[0].frame_rate) == 30);

    const uint32_t client = joiner.sockets.Create(true);
    CHECK(joiner.sockets.Connect(client, from.address, kHostPort, double(g_now) / 1000.0, joiner.Routes()) ==
          kWsaWouldBlock);
    uint32_t accepted = 0;
    CHECK(PumpUntil({&host, &joiner}, [&] {
      uint32_t wait = 0;
      if (const auto taken = host.sockets.Accept(listener, host.Routes(), wait)) accepted = taken->handle;
      return accepted != 0 && joiner.sockets.Ready(client).writable;
    }));
    CHECK(host.BusySlots() != 0 && joiner.BusySlots() != 0);
    const uint8_t hello[] = {'h', 'i'};
    CHECK(joiner.sockets.Send(client, hello, sizeof hello, joiner.Routes(), joiner.lan, error) == 2);
    CHECK(PumpUntil({&host, &joiner}, [&] { return host.sockets.queued(accepted) == 2; }));
    CHECK(host.sockets.Recv(accepted, data, sizeof data, error) == 2 && data[0] == 'h');
    CHECK(host.sockets.Send(accepted, hello, sizeof hello, host.Routes(), host.lan, error) == 2);
    CHECK(PumpUntil({&host, &joiner}, [&] { return joiner.sockets.queued(client) == 2; }));

    joiner.sockets.Close(client);
    host.sockets.Close(accepted);
    host.sockets.Close(listener);
    host.sockets.Close(host_search);
    joiner.sockets.Close(join_search);
    Settle({&host, &joiner});
    joiner.sockets.EndSession();
    joiner.lan.Close();
    CHECK(PumpUntil({&host}, [&] { return host.lan.Peers().empty(); }));
    host.sockets.EndSession();
    host.lan.Close();
    CHECK(host.sockets.socket_count() == 0 && joiner.sockets.socket_count() == 0);
  }
}

void TestSilentAndReturningPeers() {
  std::printf("a copy that goes silent is dropped, one that says goodbye sooner, and both can come back\n");
  Pc a(1, Identity()), b(2, Identity());
  const uint32_t search = b.Datagrams(kSearchPort);
  b.Broadcast(search, Search(kSystemLinkQuery));
  CHECK(PumpUntil({&a, &b}, [&] { return !a.lan.Peers().empty() && !b.lan.Peers().empty(); }));
  Settle({&a});  // take in what the other copy sent before it went quiet
  g_now += kLanSilentMs + 1;
  a.lan.Pump(g_now, 0);
  CHECK(a.lan.Peers().empty());

  b.Broadcast(search, Search(kSystemLinkQuery));
  CHECK(PumpUntil({&a, &b}, [&] { return !a.lan.Peers().empty(); }));
  b.lan.Close();
  CHECK(PumpUntil({&a}, [&] { return a.lan.Peers().empty(); }, 200));
  CHECK(b.lan.Open(Identity(), 2, {}));
  b.Broadcast(search, Search(kSystemLinkQuery));
  CHECK(PumpUntil({&a, &b}, [&] { return !a.lan.Peers().empty() && !a.lan.Peers()[0].leaving; }));
}

void TestIncompatibleCopies() {
  std::printf("another build, guest or content never becomes a peer; a host tells the searcher why\n");
  struct Case {
    LanIdentity joiner;
    const char* reason;
    LanIdentity host = Identity();
  };
  const Case cases[] = {{Identity(60, 0, 0, 2), "version_mismatch"},
                        {Identity(60, 0, 1), "version_mismatch"},
                        {Identity(60, on::kContentFourPlay), "content_mismatch"},
                        {Identity(60, on::kContentUnverified), "content_unverified"},
                        {Identity(), "content_unknown", Identity(60, on::kContentUnverified)}};
  for (const Case& each : cases) {
    Pc host(10, each.host), joiner(20, each.joiner);
    const uint32_t search = joiner.Datagrams(kSearchPort);
    joiner.Broadcast(search, Search(kSystemLinkQuery));
    Settle({&host, &joiner});
    CHECK(joiner.lan.TakeRefusal().empty());  // nobody is hosting yet
    host.lan.SetHosting(true);
    joiner.Broadcast(search, Search(kSystemLinkQuery));
    std::string refusal;
    CHECK(PumpUntil({&host, &joiner}, [&] { return !(refusal = joiner.lan.TakeRefusal()).empty(); }));
    CHECK(refusal == each.reason);
    joiner.Broadcast(search, Search(kSystemLinkQuery));
    Settle({&host, &joiner});
    CHECK(joiner.lan.TakeRefusal().empty());  // once per copy
    CHECK(host.lan.Peers().empty() && joiner.lan.Peers().empty());
  }
}

void TestInvalidPackets() {
  std::printf("malformed, foreign, oversized and repeated packets are dropped\n");
  Pc pc(5, Identity());
  const uint32_t search = pc.Datagrams(kSearchPort);
  UdpTransport raw;
  CHECK(raw.Open(0, true));
  const Endpoint to{0x7F000001, pc.lan.data_port()};
  const std::vector<uint8_t> payload = {kChannelDatagram, 0, 0, 3, 233};
  const auto send = [&](const std::vector<uint8_t>& packet) {
    raw.Send(to, packet.data(), packet.size());
    Settle({&pc});
  };
  send(Packet(9, 1, 1, payload, "CKLX"));
  send(Packet(9, 1, 1, payload, "CKLN", kLanProtocol + 1));
  send(Packet(9, 1, 0, payload));
  send(Packet(9, 1, 6, payload));
  send(Packet(0, 1, 1, payload));
  send(Packet(5, 1, 1, payload));  // its own instance
  send(Packet(9, 1, 1, std::vector<uint8_t>(kMaxLanBroadcast + 1, 0)));
  send(Packet(9, 1, 2, std::vector<uint8_t>(kMaxLobbyPayload + 1, 0)));
  send(std::vector<uint8_t>(kLanHeaderBytes - 1, 'C'));
  send(Packet(9, 1, 5, {}));  // a goodbye from a stranger
  CHECK(pc.lan.Peers().empty() && pc.sockets.queued(search) == 0);
  send(Packet(9, 7, 1, payload));
  send(Packet(9, 7, 1, payload));
  CHECK(pc.lan.Peers().size() == 1 && pc.sockets.queued(search) == 1);

  std::printf("a fifth copy waits while four are alive\n");
  for (uint64_t instance = 100; instance < 104; ++instance) send(Packet(instance, 1, 1, payload));
  CHECK(pc.lan.Peers().size() == size_t(kMaxSlot));
}

void TestNegotiatedRates() {
  std::printf("30+30, 30+240, 120+240 and two unlimited copies agree one rate from what the LAN carries\n");
  struct Case {
    int a, b, agreed;
  };
  for (const Case& each : {Case{30, 30, 30}, Case{30, 240, 30}, Case{120, 240, 60}, Case{0, 0, 60}}) {
    Pc a(1, Identity(coop::RateForSetting(each.a))), b(2, Identity(coop::RateForSetting(each.b)));
    const uint32_t search = b.Datagrams(kSearchPort);
    b.Broadcast(search, Search(kSystemLinkQuery));
    CHECK(PumpUntil({&a, &b}, [&] { return !a.lan.Peers().empty() && !b.lan.Peers().empty(); }));
    if (a.lan.Peers().empty() || b.lan.Peers().empty()) continue;
    CHECK(coop::AgreeCaps(coop::RateForSetting(each.a), a.lan.Peers()[0].frame_rate) == each.agreed);
    CHECK(coop::AgreeCaps(coop::RateForSetting(each.b), b.lan.Peers()[0].frame_rate) == each.agreed);
  }
}

}  // namespace

int main() {
  TestTargetsAndSources();
  TestSearchHostAndPlay();
  TestSilentAndReturningPeers();
  TestIncompatibleCopies();
  TestInvalidPackets();
  TestNegotiatedRates();
  return check::Finish("netplay_lan_session_tests");
}

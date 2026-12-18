// The game's own session create step, flag getters, XSession wrappers and stream connect over the production
// session, socket and bridge hooks, on a loaded runtime with a scripted online service.
// The NetDll imports and the functions named `host` in tests/guest/session_*.guest are stand-ins.

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <rex/app/app.h>
#include <rex/cli.h>
#include <rex/kernel/heap.h>
#include <rex/kernel/object/kernel_thread.h>
#include <rex/kernel/object/object_table.h>
#include <rex/kernel/recompiled_module.h>
#include <rex/kernel/thread_registry.h>
#include <rex/kernel/thread_state.h>
#include <rex/kernel/title_runtime.h>
#include <rex/ppc/context.h>
#include <rex/ppc/image.h>
#include <rex/ppc/recompiled_code.h>

#include "be_bytes.h"
#include "cheats.h"
#include "guest_hooks.h"
#include "launcher_l10n.h"
#include "online_refusal_text.h"
#include "guest_image.h"
#include "invite_ui.h"
#include "netplay/online_game_socket.h"
#include "online/online_service.h"
#include "online_bridge.h"
#include "online_log.h"
#include "online_runtime.h"
#include "player_match.h"
#include "player_match_net.h"
#include "setting_access.h"
#include "system_link.h"
#include "title_runtime_support.h"

#include "guest_functions.h"

using namespace crackdown;
namespace on = crackdown::online;

namespace {

int g_failures = 0;
int g_checks = 0;

void Expect(bool cond, const char* expr, int line) {
  ++g_checks;
  if (!cond) {
    std::printf("  FAIL line %d: %s\n", line, expr);
    std::fflush(stdout);
    ++g_failures;
  }
}

#define EXPECT(expr) Expect(static_cast<bool>(expr), #expr, __LINE__)

constexpr uint32_t kLocalFlags = 0x10;  // stand-in vtable entries of the three session classes
constexpr uint32_t kHostFlags = 0x14;
constexpr uint32_t kClientFlags = 0x18;
constexpr uint32_t kFlagsSlot = 92;
constexpr uint32_t kSessionObjectBytes = 192;
constexpr uint32_t kHandleOffset = 32;
constexpr uint32_t kInfoOffset = 36;
constexpr uint32_t kOverlappedOffset = 104;
constexpr uint32_t kStateOffset = 136;
constexpr uint32_t kLocalOffset = 168;
constexpr uint32_t kSockaddrOffset = 156;
constexpr uint32_t kIoPending = 997;
constexpr uint32_t kWouldBlock = 10035;
constexpr uint32_t kPrivate = 2;
constexpr uint32_t kPublic = 0;
constexpr uint32_t kConnectError = 0x80004005;

constexpr char kToken[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
constexpr char kJoinToken[] = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
constexpr char kDiag[] = "0123456789ab";
const std::vector<std::string> kPeers = {"ABCD-2345", "EFGH-6789"};

struct ChannelState {
  std::string url;
  std::deque<on::ChannelEvent> in;
  std::vector<std::string> sent;
};

class FakeChannel final : public on::LobbyChannel {
 public:
  explicit FakeChannel(std::shared_ptr<ChannelState> state) : state_(std::move(state)) {}
  bool Poll(on::ChannelEvent& out) override {
    if (state_->in.empty()) return false;
    out = std::move(state_->in.front());
    state_->in.pop_front();
    return true;
  }
  void Send(const std::string& text) override { state_->sent.push_back(text); }
  bool SendBinary(std::vector<uint8_t>&&) override { return true; }
  void Close() override {}

 private:
  std::shared_ptr<ChannelState> state_;
};

bool Contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

struct Service {
  std::vector<std::shared_ptr<ChannelState>> channels;
  std::unique_ptr<on::OnlineService> service;
  std::string me;
  double now = 100;

  Service() {
    on::ServiceConfig config;
    config.url = "wss://example.test/";
    config.guest = on::kGuestBase;
    config.version = "0.2.2";
    config.platform = "Windows";
    config.synchronous_probes = true;
    config.resolve_stun = [](const std::string&) { return std::vector<netplay::Endpoint>(); };
    config.identity = [] {
      on::Identity id;
      id.token = kToken;
      id.player_id = on::DerivePlayerId(kToken);
      return id;
    };
    config.log = [](const std::string&) {};
    config.open_channel = [this](const std::string& url) {
      auto state = std::make_shared<ChannelState>();
      state->url = url;
      channels.push_back(state);
      return std::unique_ptr<on::LobbyChannel>(new FakeChannel(state));
    };
    config.test = [](const on::ConnectionTestRequest&) { return on::ConnectionReport(); };
    config.invite_accepted = [](const on::AcceptedInvite&) {};
    config.invite_refused = [](const std::string& player, const std::string& code) { ShowInviteRefusal(player, code); };
    config.test_beacon = [](const std::string&) {};
    service = std::make_unique<on::OnlineService>(config);
    me = on::DerivePlayerId(kToken);
  }

  ChannelState& Lobby() {
    for (auto it = channels.rbegin(); it != channels.rend(); ++it) {
      if (!Contains((*it)->url, "/match/")) return **it;
    }
    return *channels.back();
  }
  void Tick(double seconds = 0.05) {
    now += seconds;
    service->Update(now);
  }
  void Feed(const std::string& text) {
    Lobby().in.push_back({on::ChannelEvent::Kind::kText, text});
    Tick(0.01);
  }
  int Count(const std::string& op) {
    int n = 0;
    for (const std::string& s : Lobby().sent) n += Contains(s, "\"op\":\"" + op + "\"") ? 1 : 0;
    return n;
  }
  // Answers the newest request of `op`.
  void Reply(const std::string& op, const std::string& body = {}, const char* code = "ok") {
    std::string request;
    for (auto it = Lobby().sent.rbegin(); it != Lobby().sent.rend() && request.empty(); ++it) {
      if (Contains(*it, "\"op\":\"" + op + "\"")) request = *it;
    }
    EXPECT(!request.empty());
    const size_t at = request.find("\"seq\":");
    const int seq = at == std::string::npos ? 0 : std::atoi(request.c_str() + at + 6);
    Feed("{\"re\":" + std::to_string(seq) + ",\"code\":\"" + code + "\"" + (body.empty() ? "" : "," + body) + "}");
  }
  void Greet() {
    Tick();
    Lobby().in.push_back({on::ChannelEvent::Kind::kOpen, {}});
    Tick(0.01);
    Reply("hello", "\"player\":\"" + me + "\",\"name\":\"Saulo\",\"friend_code\":\"" + me + "\"");
  }
  void SignIn() {
    service->Apply({true, "Saulo"});
    Greet();
  }
  // A changed content greets the Worker again.
  void SetContent(uint32_t content) {
    service->SetCompatibility(on::kGuestBase, content);
    Greet();
  }
};

std::unique_ptr<Service> g_service;

struct World {
  uint8_t* base = nullptr;
  rex::kernel::TitleRuntime* runtime = nullptr;
  uint32_t stack = 0;
  uint32_t settings = 0;
  uint32_t profile = 0;
  uint32_t privacy_node = 0;
  uint32_t netobject = 0;
  uint32_t dlc_features = 0;
  std::vector<uint32_t> blocks;
  std::vector<std::string> log;
  uint32_t next_socket = 0x100;
  std::vector<uint32_t> runtime_connects;  // addresses the runtime's own sockets were asked to reach
  uint32_t last_error = 0;

  uint8_t* At(uint32_t address) const { return base + address; }
  uint32_t Load(uint32_t address) const { return LoadBE32(At(address), 0); }
  void Store(uint32_t address, uint32_t value) const { StoreBE32(At(address), 0, value); }
  uint32_t Allocate(uint32_t bytes) {
    const uint32_t block = runtime->GetGuestHeap().SystemHeapAlloc(bytes);
    std::memset(At(block), 0, bytes);
    blocks.push_back(block);
    return block;
  }
  int Logged(const std::string& part) const {
    int n = 0;
    for (const std::string& line : log) n += Contains(line, part) ? 1 : 0;
    return n;
  }
};

World g;

std::mutex g_notice_mutex;
std::vector<std::string> g_notices;

std::string LastNotice() {
  std::lock_guard<std::mutex> lock(g_notice_mutex);
  return g_notices.empty() ? std::string() : g_notices.back();
}
void ClearNotices() {
  std::lock_guard<std::mutex> lock(g_notice_mutex);
  g_notices.clear();
}

PPCContext Registers(uint32_t r3, uint32_t r4 = 0) {
  PPCContext ctx{};
  ctx.r1.u64 = g.stack;
  ctx.r3.u64 = r3;
  ctx.r4.u64 = r4;
  return ctx;
}

// ---- The title's session objects ----

uint32_t NewSession(uint32_t flags_entry) {
  const uint32_t object = g.Allocate(kSessionObjectBytes);
  const uint32_t vtable = g.Allocate(128);
  g.Store(vtable + kFlagsSlot, flags_entry);
  g.Store(object, vtable);
  g.Store(object + kStateOffset, 1);
  g.At(object + kLocalOffset)[0] = flags_entry == kLocalFlags ? 1 : 0;
  return object;
}

void SetPrivacy(uint32_t option) { g.Store(g.privacy_node + 16, option); }

void Open(uint32_t session) {
  PPCContext ctx = Registers(session);
  session_open(ctx, g.base);
}

uint32_t Handle(uint32_t session) { return g.Load(session + kHandleOffset); }
uint32_t Result(uint32_t session) { return g.Load(session + kOverlappedOffset); }

// Waits for the session's one overlapped, with the service running.
uint32_t Await(uint32_t session, std::chrono::seconds limit = std::chrono::seconds(10)) {
  const auto until = std::chrono::steady_clock::now() + limit;
  while (Result(session) == kIoPending && std::chrono::steady_clock::now() < until) {
    g_service->Tick(0.001);
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return Result(session);
}

void Delete(uint32_t session) {
  std::memset(g.At(session + kOverlappedOffset), 0, 28);
  PPCContext ctx = Registers(Handle(session), session + kOverlappedOffset);
  session_delete(ctx, g.base);
}

void Start(uint32_t session) {
  PPCContext ctx = Registers(Handle(session));
  session_start(ctx, g.base);
}

void End(uint32_t session) {
  PPCContext ctx = Registers(Handle(session));
  session_end(ctx, g.base);
}

void Leave(uint32_t session) {
  std::memset(g.At(session + kOverlappedOffset), 0, 28);
  PPCContext ctx = Registers(Handle(session));
  ctx.r6.u64 = session + kOverlappedOffset;
  session_leave(ctx, g.base);
  EXPECT(ctx.r3.u32 == kIoPending);
}

// The game's own stream connect to `address`; true when it kept the socket.
bool StreamConnect(uint32_t address, uint32_t* socket) {
  std::memset(g.At(g.netobject), 0, 256);
  StoreBE16(g.At(g.netobject + kSockaddrOffset), 0, 2);
  g.Store(g.netobject + kSockaddrOffset + 4, address);
  PPCContext ctx = Registers(g.netobject);
  stream_connect(ctx, g.base);
  *socket = ctx.r3.u32;
  return ctx.r3.u32 != 0xFFFFFFFF && ctx.r3.u32 != kConnectError;
}

void CloseSocket(uint32_t socket) {
  PPCContext ctx = Registers(socket);
  sock_close(ctx, g.base);
}

bool PortOwns(uint32_t socket) {
  auto lock = SocketsLock();
  return Sockets().Owns(socket);
}

// ---- The scripted service's answers ----

std::string MatchId(int round) {
  char text[17];
  std::snprintf(text, sizeof text, "00ff00ff00ff%04x", round);
  return text;
}

std::string SessionId(int round) {
  char text[17];
  std::snprintf(text, sizeof text, "00112233aabb%04x", round);
  return text;
}

std::string Member(int slot, const std::string& player) {
  return "{\"slot\":" + std::to_string(slot) + ",\"player\":\"" + player +
         "\",\"name\":\"P\",\"platform\":\"Windows\",\"version\":\"0.2.2\",\"state\":\"joined\"}";
}

std::string Access(int round, int slot, const std::string& peer) {
  const std::string host = slot == 1 ? g_service->me : peer;
  const std::string guest = slot == 1 ? peer : g_service->me;
  return "\"match\":\"" + MatchId(round) + "\",\"diag\":\"" + kDiag + "\",\"slot\":" + std::to_string(slot) +
         ",\"join_token\":\"" + kJoinToken + "\",\"generation\":0,\"party\":{\"match\":\"" + MatchId(round) +
         "\",\"diag\":\"" + kDiag + "\",\"host\":\"" + host + "\",\"generation\":1,\"session\":\"\",\"members\":[" +
         Member(1, host) + "," + Member(2, guest) + "],\"invited\":[]}";
}

bool RoutedOnlyTo(const std::string& peer) {
  const std::vector<PeerRoute> routes = ActiveRoutes();
  return routes.size() == 1 && routes[0].xuid == VirtualXuid(peer);
}

void Search(int round, const std::string& peer) {
  g_service->service->AskPlayerMatchSearch();
  g_service->Reply("pm.search", "\"sessions\":[{\"session\":\"" + SessionId(round) + "\",\"player\":\"" + peer +
                                    "\",\"name\":\"P\",\"guest\":\"base\",\"build\":2,\"requires\":0,\"slots\":2,\"rules\":{}}]");
}

void SearchContent(int round, const std::string& peer, int requires_content) {
  g_service->Tick(2.0);
  const std::string stated = requires_content < 0 ? "" : "\"requires\":" + std::to_string(requires_content) + ",";
  g_service->service->AskPlayerMatchSearch();
  g_service->Reply("pm.search", "\"sessions\":[{\"session\":\"" + SessionId(round) + "\",\"player\":\"" + peer +
                                    "\",\"name\":\"P\",\"guest\":\"base\",\"build\":2," + stated +
                                    "\"slots\":2,\"rules\":{}}]");
}

uint32_t NewJoin(int round) {
  const uint32_t session = NewSession(kClientFlags);
  const std::vector<uint8_t> id = SessionIdBytes(SessionId(round));
  std::memcpy(g.At(session + kInfoOffset), id.data(), id.size());
  return session;
}

void ExpectNothingLeft() {
  EXPECT(!LiveSessionOpen());
  EXPECT(!g_service->service->party());
  EXPECT(ActiveRoutes().empty());
  EXPECT(!g_service->service->snapshot().player_match.hosting);
}

void HostRound(int round, const std::string& peer, uint32_t privacy) {
  SetPrivacy(privacy);
  const uint32_t session = NewSession(kHostFlags);
  Open(session);
  EXPECT(Await(session) == 0);
  EXPECT(LiveSessionOpen() && LiveSessionHost());
  g_service->Reply("pm.host", "\"session\":\"" + SessionId(round) + "\"," + Access(round, 1, peer));
  EXPECT(RoutedOnlyTo(peer));
  Delete(session);
  EXPECT(Await(session) == 0);
  ExpectNothingLeft();
}

void JoinRound(int round, const std::string& peer) {
  Search(round, peer);
  const uint32_t session = NewJoin(round);
  Open(session);
  EXPECT(LiveSessionOpen() && !LiveSessionHost());
  EXPECT(Result(session) == kIoPending);
  g_service->Reply("pm.join", "\"session\":\"" + SessionId(round) + "\"," + Access(round, 2, peer));
  EXPECT(Await(session) == 0);
  EXPECT(RoutedOnlyTo(peer));
  uint32_t socket = 0;
  EXPECT(StreamConnect(ActiveRoutes().empty() ? 0 : ActiveRoutes()[0].address, &socket));
  EXPECT(PortOwns(socket));
  EXPECT(g.last_error == 0);
  CloseSocket(socket);
  EXPECT(!PortOwns(socket));
  Delete(session);
  EXPECT(Await(session) == 0);
  ExpectNothingLeft();
}

// ---- Scenarios ----

// A System Link session taken as an online one sends its stream to the service's routes, which have none for its peer
// (error 10051).
void TestSystemLinkStaysWithTheRuntime() {
  const int hosted = g_service->Count("pm.host");
  for (const uint32_t privacy : {kPrivate, kPublic}) {
    SetPrivacy(privacy);
    const uint32_t session = NewSession(kLocalFlags);
    Open(session);
    EXPECT(Await(session) == 0);
    EXPECT(g.Logged("local session left to the runtime flags=00000707") > 0);
    EXPECT(!LiveSessionOpen());
    EXPECT(g_service->Count("pm.host") == hosted);

    const uint32_t other = ActiveSyntheticAddress(VirtualXuid(kPeers[0]));
    const size_t before = g.runtime_connects.size();
    uint32_t socket = 0;
    EXPECT(StreamConnect(other, &socket));
    EXPECT(!PortOwns(socket));
    EXPECT(g.runtime_connects.size() == before + 1);
    EXPECT(g.Logged("error=10051") == 0);
    CloseSocket(socket);

    // The runtime's XNetRegisterKey answers nothing, so the title shows its own System Link error.
    PPCContext key = Registers(g.netobject, g.netobject + 8);
    register_key(key, g.base);
    EXPECT(key.r3.u32 != 0);

    Delete(session);
    EXPECT(Await(session) == 0);
    EXPECT(!LiveSessionOpen());
  }
}

// ---- System Link ----

namespace np = netplay;

np::LanSession::Options LanOptions() { return {41001, 41002, true}; }

void NetworkStandIn(PPCContext&, uint8_t*) {}
void NetworkFailsStandIn(PPCContext& ctx, uint8_t* base) { StoreBE32(base + ctx.r3.u32, 0, kConnectError); }

void StartNetwork(bool live, hooks::GuestFunction original = NetworkStandIn) {
  PPCContext ctx = Registers(g.Allocate(4));
  ctx.r6.u64 = live ? 1 : 0;
  hooks::NetworkStart(ctx, g.base, original);
}

void StopNetwork() {
  PPCContext ctx = Registers(0);
  hooks::NetworkStop(ctx, g.base, NetworkStandIn);
}

// The other PC: the port's LAN layer and sockets, hosting at the game's own port.
struct OtherPc {
  np::LanSession lan{LanOptions()};
  np::GuestSockets sockets{77};
  uint32_t listener = 0;
  uint32_t accepted = 0;

  std::vector<np::NetRoute> Routes() {
    std::vector<np::NetRoute> routes;
    for (const np::LanPeer& peer : lan.Peers()) routes.push_back({peer.slot, 0x0A530101});
    return routes;
  }

  bool Host(int frame_rate) {
    np::LanIdentity identity;
    identity.build = uint8_t(on::kOnlineBuild);
    identity.frame_rate = frame_rate;
    listener = sockets.Create(true);
    return lan.Open(identity, 0x1234, {}) && !sockets.Bind(listener, 1002) && !sockets.Listen(listener);
  }

  bool Search(int frame_rate) {
    np::LanIdentity identity;
    identity.build = uint8_t(on::kOnlineBuild);
    identity.frame_rate = frame_rate;
    return lan.Open(identity, 0x5678, {});
  }

  // The game's 16-byte search: its type, a nonce and the key the host compares with its own.
  std::vector<uint8_t> SendSearch(uint32_t key, uint32_t nonce) {
    std::vector<uint8_t> query(16, 0);
    StoreBE32(query.data(), 0, 1001);
    StoreBE32(query.data(), 8, nonce);
    StoreBE32(query.data(), 12, key);
    np::LobbyDatagram datagram;
    datagram.from_port = 1001;
    datagram.to_port = 1001;
    datagram.data.push_back(np::kChannelDatagram);
    datagram.data.insert(datagram.data.end(), query.begin(), query.end());
    lan.Broadcast(datagram);
    return query;
  }

  void Announce() {
    np::LobbyDatagram query;
    query.from_port = 1001;
    query.to_port = 1001;
    query.data = {np::kChannelDatagram, 0, 0, 0x03, 0xE9};
    lan.Broadcast(query);
  }

  void Pump() {
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch());
    lan.Pump(uint64_t(now.count()), uint32_t(sockets.HasStream(1)) << 1);
    sockets.Pump(double(now.count()) / 1000.0, Routes(), lan);
    uint32_t error = 0;
    if (!accepted) {
      if (const auto taken = sockets.Accept(listener, Routes(), error)) accepted = taken->handle;
    }
  }
};

bool PumpBoth(OtherPc& other, const std::function<bool()>& done) {
  const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
  while (std::chrono::steady_clock::now() < until) {
    PumpSockets();
    other.Pump();
    if (done()) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  return false;
}

void TestSystemLinkNeedsNoService() {
  SetSystemLinkOptions(LanOptions());
  const int hosted = g_service->Count("pm.host");
  OtherPc other;
  EXPECT(other.Host(30));
  for (int round = 0; round < 2; ++round) {
    StartNetwork(false);
    EXPECT(SystemLinkOpen() && SessionSocketsOpen() && !LiveSessionOpen());

    PPCContext key = Registers(g.netobject, g.netobject + 8);
    register_key(key, g.base);
    EXPECT(key.r3.u32 == 0);
    PPCContext search = Registers(2, 2);
    search.r5.u64 = 17;
    sock_socket(search, g.base);
    EXPECT(PortOwns(search.r3.u32));
    CloseSocket(search.r3.u32);

    other.Announce();
    EXPECT(PumpBoth(other, [&] { return !ActiveRoutes().empty() && !other.lan.Peers().empty(); }));
    EXPECT(!CoopPeerPresent());  // heard on the network, not playing

    uint32_t socket = 0;
    other.accepted = 0;
    EXPECT(StreamConnect(ActiveRoutes().empty() ? 0 : ActiveRoutes()[0].address, &socket));
    EXPECT(PortOwns(socket));
    EXPECT(PumpBoth(other, [&] { return other.accepted != 0 && CoopPeerPresent(); }));
    EXPECT(PeerCoopFrameRate() == 30);
    EXPECT(std::string(MultiplayerModeName()) == "System Link");

    CloseSocket(socket);
    other.sockets.Close(other.accepted);
    StopNetwork();
    EXPECT(!SystemLinkOpen() && !SessionSocketsOpen() && !CoopPeerPresent());
    EXPECT(PumpBoth(other, [&] { return other.lan.Peers().empty(); }));
  }

  StartNetwork(false);
  StartNetwork(true);
  EXPECT(!SystemLinkOpen());
  StartNetwork(false, NetworkFailsStandIn);
  EXPECT(!SystemLinkOpen());
  EXPECT(g_service->Count("pm.host") == hosted);
  EXPECT(g.Logged("error=10051") == 0);
  SetSystemLinkOptions({});
}

// ---- The host's own search poll ----

constexpr uint32_t kSearchKey = 0x4D5307DC;
constexpr uint32_t kPollDone = 0x00C0FFEE;
constexpr uint32_t kUnmapped = 0x5C500001;  // where the first System Link build wrote the source address
constexpr uint32_t kSocketFault = 10014;

struct SearchPoll {
  bool joined = false;
  bool replied = false;
  uint16_t family = 0;
  uint16_t port = 0;
  uint32_t address = 0;
  std::vector<uint8_t> query;
};
SearchPoll g_poll;

void MapGlobal(uint32_t address) {
  const uint32_t page = address & ~0xFFFFu;
  rex::kernel::BaseHeap* heap = rex::kernel::ThreadState::Get()->GetAddressSpace()->LookupHeap(page);
  uint32_t protect = 0;
  uint32_t state = 0;
  if (heap->QueryProtect(page, &protect, &state) && (state & rex::kernel::kMemoryAllocationCommit)) return;
  EXPECT(heap->AllocFixed(page, 0x10000, 0x10000,
                          rex::kernel::kMemoryAllocationReserve | rex::kernel::kMemoryAllocationCommit,
                          rex::kernel::kMemoryProtectRead | rex::kernel::kMemoryProtectWrite));
}

uint32_t GameSocket(bool stream, uint16_t port) {
  PPCContext socket = Registers(2, stream ? 1 : 2);
  socket.r5.u64 = stream ? 6 : 17;
  sock_socket(socket, g.base);
  const uint32_t name = g.Allocate(16);
  StoreBE16(g.At(name), 0, 2);
  StoreBE16(g.At(name), 2, port);
  PPCContext bind = Registers(socket.r3.u32, name);
  bind.r5.u64 = 16;
  sock_bind(bind, g.base);
  EXPECT(bind.r3.u32 == 0);
  if (stream) {
    PPCContext listen = Registers(socket.r3.u32, 4);
    sock_listen(listen, g.base);
    EXPECT(listen.r3.u32 == 0);
  }
  return socket.r3.u32;
}

size_t Queued(uint32_t socket) {
  auto lock = SocketsLock();
  return Sockets().queued(socket);
}

uint32_t LastSocketError() {
  PPCContext ctx = Registers(0);
  sock_last_error(ctx, g.base);
  return ctx.r3.u32;
}

// recvfrom as the title calls it, with r9 holding the socket as the game's own code leaves it.
uint32_t ReceiveFrom(uint32_t socket, uint32_t buffer, uint32_t length, uint32_t from, uint32_t from_length) {
  PPCContext ctx = Registers(socket, buffer);
  ctx.r5.u64 = length;
  ctx.r6.u64 = 0;
  ctx.r7.u64 = from;
  ctx.r8.u64 = from_length;
  ctx.r9.u64 = socket;
  ctx.r10.u64 = socket;
  sock_recvfrom(ctx, g.base);
  return ctx.r3.u32;
}

// The hosting copy's search poll is the game's own function: select, recvfrom of the 16-byte search into its stack and
// the reply to the source address, all through the production socket hooks.
void TestHostAnswersASearchThroughTheGame() {
  SetSystemLinkOptions(LanOptions());
  MapGlobal(lan_manager_global);
  MapGlobal(lan_result_global);
  OtherPc other;
  EXPECT(other.Search(30));
  for (uint32_t round = 0; round < 2; ++round) {
    StartNetwork(false);
    const uint32_t search = GameSocket(false, 1001);
    const uint32_t listener = GameSocket(true, 1002);
    const uint32_t manager = g.Allocate(256);
    g.Store(manager, kSearchKey);
    g.Store(manager + 120, search);
    g.Store(manager + 124, listener);
    g.At(manager)[16] = 1;
    g.Store(lan_manager_global, manager);
    g.Store(lan_result_global, kPollDone);

    const std::vector<uint8_t> query = other.SendSearch(kSearchKey, round);
    EXPECT(PumpBoth(other, [&] { return Queued(search) != 0 && !ActiveRoutes().empty(); }));
    g_poll = {};
    const uint32_t result = g.Allocate(4);
    PPCContext ctx = Registers(result, manager);
    ctx.lr = 0x82000100;
    const uint64_t saved[] = {0x2626, 0x2727, 0x2828, 0x2929, 0x3030, 0x3131};
    ctx.r26.u64 = saved[0];
    ctx.r27.u64 = saved[1];
    ctx.r28.u64 = saved[2];
    ctx.r29.u64 = saved[3];
    ctx.r30.u64 = saved[4];
    ctx.r31.u64 = saved[5];
    lan_search_poll(ctx, g.base);
    EXPECT(g_poll.replied && !g_poll.joined);
    EXPECT(g_poll.family == 2 && g_poll.port == 1001);
    EXPECT(!ActiveRoutes().empty() && g_poll.address == ActiveRoutes()[0].address);
    // The game moves the search's nonce to the front of its copy before answering.
    std::vector<uint8_t> answered(query.begin() + 4, query.begin() + 12);
    answered.insert(answered.end(), query.begin() + 8, query.end());
    EXPECT(g_poll.query == answered);
    EXPECT(g.Load(result) == kPollDone);
    EXPECT(ctx.r1.u32 == g.stack && ctx.lr == 0x82000100);
    EXPECT(ctx.r26.u64 == saved[0] && ctx.r27.u64 == saved[1] && ctx.r28.u64 == saved[2] && ctx.r29.u64 == saved[3] &&
           ctx.r30.u64 == saved[4] && ctx.r31.u64 == saved[5]);
    EXPECT(Queued(search) == 0);

    // Arguments the title could pass wrong are refused before the datagram is taken.
    other.SendSearch(kSearchKey, 100 + round);
    EXPECT(PumpBoth(other, [&] { return Queued(search) != 0; }));
    const size_t waiting = Queued(search);
    const uint32_t buffer = g.Allocate(1024);
    const uint32_t from = g.Allocate(16);
    const uint32_t from_length = g.Allocate(4);
    g.Store(from_length, 16);
    EXPECT(ReceiveFrom(search, buffer, 1024, kUnmapped, from_length) == 0xFFFFFFFF && LastSocketError() == kSocketFault);
    EXPECT(ReceiveFrom(search, kUnmapped, 1024, from, from_length) == 0xFFFFFFFF && LastSocketError() == kSocketFault);
    EXPECT(ReceiveFrom(search, buffer, 1024, from, 0) == 0xFFFFFFFF && LastSocketError() == kSocketFault);
    EXPECT(ReceiveFrom(search, buffer, 1024, from, kUnmapped) == 0xFFFFFFFF && LastSocketError() == kSocketFault);
    g.Store(from_length, 8);
    EXPECT(ReceiveFrom(search, buffer, 1024, from, from_length) == 0xFFFFFFFF && LastSocketError() == kSocketFault);
    g.Store(from_length, 16);
    EXPECT(Queued(search) == waiting);
    EXPECT(ReceiveFrom(search, buffer, 1024, from, from_length) == 16);
    EXPECT(g.Load(from_length) == 16 && LoadBE16(g.At(from), 2) == 1001 && LoadBE32(g.At(buffer), 0) == 1001);
    EXPECT(ReceiveFrom(search, buffer, 1024, 0, 0) == 0xFFFFFFFF && LastSocketError() == kWouldBlock);
    EXPECT(ReceiveFrom(0x100, buffer, 1024, from, from_length) == 0xFFFFFFFF);

    CloseSocket(search);
    CloseSocket(listener);
    StopNetwork();
    EXPECT(!SystemLinkOpen() && !PortOwns(search) && !PortOwns(listener));
  }
  SetSystemLinkOptions({});
}

// Local Network beside online play: the popup says why the online options are unavailable, and a LAN session leaves
// the signed-in profile and an online match as they were.
void TestLanBesideOnline() {
  EXPECT(std::string(OnlineUnavailableReason(false, false)) == "online_off");
  EXPECT(std::string(OnlineUnavailableReason(false, true)) == "online_off");
  EXPECT(std::string(OnlineUnavailableReason(true, false)) == "online_unavailable");
  EXPECT(OnlineUnavailableReason(true, true) == nullptr);

  const auto build_menu = [](uint32_t handler) {
    PPCContext ctx = Registers(g.Allocate(64));
    ctx.r5.u64 = uint64_t(handler) << 32;
    hooks::MultiplayerMenuBuilt(ctx, g.base, NetworkStandIn);
  };
  ClearNotices();
  const int menus = g.Logged("multiplayer menu");
  build_menu(0x82000000);
  EXPECT(g.Logged("multiplayer menu") == menus);
  build_menu(SelectedGuest().calls->lan_menu_handler);
  EXPECT(g.Logged("multiplayer menu online=available") == 1 && LastNotice().empty());

  const uint64_t live = CurrentLive().xuid;
  EXPECT(LiveNow() && live != 0);
  SetSystemLinkOptions(LanOptions());
  StartNetwork(false);
  EXPECT(SystemLinkOpen() && LiveNow());
  PPCContext xuid = Registers(kOnlineUser, g.Allocate(8));
  hooks::LiveGetXuid(xuid, g.base, NetworkStandIn);
  EXPECT(LoadBE64(g.At(xuid.r4.u32), 0) == SystemLinkXuid() && SystemLinkXuid() != live);
  StopNetwork();
  EXPECT(!SystemLinkOpen() && LiveNow() && CurrentLive().xuid == live);
  hooks::LiveGetXuid(xuid, g.base, NetworkStandIn);
  EXPECT(LoadBE64(g.At(xuid.r4.u32), 0) == live);
  SetSystemLinkOptions({});
  HostRound(90, kPeers[0], kPublic);
  JoinRound(91, kPeers[1]);
}

void TestTwentyCyclesLeaveNothingBehind() {
  for (int round = 1; round <= 20; ++round) {
    // Same peer twice running, another peer, then the roles reversed.
    const std::string& peer = kPeers[(round / 3) % kPeers.size()];
    if ((round / 2) % 2) {
      HostRound(round, peer, round % 4 < 2 ? kPrivate : kPublic);
    } else {
      JoinRound(round, peer);
    }
  }
}

void TestAnEarlierSessionsCallsLeaveTheCurrentOne() {
  const uint32_t first = NewSession(kHostFlags);
  Open(first);
  const uint32_t second = NewSession(kHostFlags);
  Open(second);
  EXPECT(Handle(first) != Handle(second));
  const int started = g.Logged("[XSESSION] start");
  const int ended = g.Logged("[XSESSION] end");
  Start(first);
  End(first);
  EXPECT(g.Logged("[XSESSION] start") == started && g.Logged("[XSESSION] end") == ended);
  Start(second);
  Leave(second);
  EXPECT(Await(second) == 0);
  End(second);
  EXPECT(g.Logged("[XSESSION] start") == started + 1 && g.Logged("[XSESSION] end") == ended + 1);
  EXPECT(LiveSessionOpen());
  Delete(first);
  EXPECT(Await(first) == 0);
  EXPECT(LiveSessionOpen());
  Delete(second);
  EXPECT(Await(second) == 0);
  g_service->Reply("pm.host", "\"session\":\"" + SessionId(30) + "\"," + Access(30, 1, kPeers[0]));
  ExpectNothingLeft();
}

void TestCancelWhileJoiningThenHost() {
  Search(31, kPeers[0]);
  const uint32_t joining = NewJoin(31);
  Open(joining);
  EXPECT(Result(joining) == kIoPending);
  Delete(joining);
  EXPECT(Await(joining) == 0);
  const uint32_t hosting = NewSession(kHostFlags);
  Open(hosting);
  EXPECT(LiveSessionOpen() && LiveSessionHost());
  // The abandoned join is answered only now.
  g_service->Reply("pm.join", {}, "not_found");
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  EXPECT(LiveSessionOpen() && LiveSessionHost());
  EXPECT(g_service->service->snapshot().player_match.hosting);
  EXPECT(Result(joining) == 0);  // the delete's result, not the abandoned join's
  Delete(hosting);
  EXPECT(Await(hosting) == 0);
  ExpectNothingLeft();
}

void TestRefusedJoinThenSuccessfulJoin() {
  Search(32, kPeers[0]);
  const uint32_t refused = NewJoin(32);
  Open(refused);
  g_service->Reply("pm.join", {}, "party_full");
  EXPECT(Await(refused) != 0);
  EXPECT(!LiveSessionOpen());
  Delete(refused);
  EXPECT(Await(refused) == 0);
  ExpectNothingLeft();
  JoinRound(33, kPeers[1]);
}

void TestUnansweredJoinThenReconnect() {
  Search(34, kPeers[0]);
  const uint32_t unanswered = NewJoin(34);
  Open(unanswered);
  EXPECT(Await(unanswered, std::chrono::seconds(12)) != 0);
  EXPECT(!LiveSessionOpen());
  Delete(unanswered);
  EXPECT(Await(unanswered) == 0);
  const int left = g_service->Count("party.leave");
  g_service->Reply("pm.join", "\"session\":\"" + SessionId(34) + "\"," + Access(34, 2, kPeers[0]));
  EXPECT(g_service->Count("party.leave") == left + 1);
  ExpectNothingLeft();
  JoinRound(35, kPeers[0]);
}

void TestDisconnectsThenAnotherMatch() {
  // The host disappears from a joined match.
  Search(36, kPeers[0]);
  const uint32_t joined = NewJoin(36);
  Open(joined);
  g_service->Reply("pm.join", "\"session\":\"" + SessionId(36) + "\"," + Access(36, 2, kPeers[0]));
  EXPECT(Await(joined) == 0);
  g_service->Feed("{\"ev\":\"party.ended\",\"match\":\"" + MatchId(36) + "\",\"reason\":\"host_left\"}");
  EXPECT(ActiveRoutes().empty());
  Delete(joined);
  EXPECT(Await(joined) == 0);
  ExpectNothingLeft();

  // The guest disappears from a hosted match.
  SetPrivacy(kPrivate);
  const uint32_t hosting = NewSession(kHostFlags);
  Open(hosting);
  g_service->Reply("pm.host", "\"session\":\"" + SessionId(37) + "\"," + Access(37, 1, kPeers[1]));
  EXPECT(RoutedOnlyTo(kPeers[1]));
  g_service->Feed("{\"ev\":\"party.update\",\"party\":{\"match\":\"" + MatchId(37) + "\",\"diag\":\"" + kDiag +
                  "\",\"host\":\"" + g_service->me + "\",\"generation\":2,\"session\":\"\",\"members\":[" +
                  Member(1, g_service->me) + "],\"invited\":[]}}");
  EXPECT(ActiveRoutes().empty());
  EXPECT(LiveSessionOpen());
  Delete(hosting);
  EXPECT(Await(hosting) == 0);
  ExpectNothingLeft();
  JoinRound(38, kPeers[1]);
}

void TestCancelledInvitationThenHost() {
  g_service->Feed("{\"ev\":\"invite\",\"invite\":\"i1\",\"from\":{\"player\":\"" + kPeers[0] +
                  "\",\"name\":\"P\"},\"session\":\"" + SessionId(39) + "\"}");
  EXPECT(g_service->service->AcceptPartyInvite("i1"));
  g_service->Reply("invite.accept", Access(39, 2, kPeers[0]));
  g_service->Tick();
  g_service->Reply("pm.search", "\"sessions\":[{\"session\":\"" + SessionId(39) + "\",\"player\":\"" + kPeers[0] +
                                    "\",\"name\":\"P\",\"guest\":\"base\",\"build\":2,\"requires\":0,\"slots\":2,\"rules\":{},"
                                    "\"qos\":\"4352414b\"}]");
  const uint32_t joining = NewJoin(39);
  Open(joining);
  EXPECT(Result(joining) == kIoPending);
  const int left = g_service->Count("party.leave");
  Delete(joining);
  EXPECT(Await(joining) == 0);
  EXPECT(g_service->Count("party.leave") == left + 1);
  g_service->Reply("pm.join", "\"session\":\"" + SessionId(39) + "\"");
  ExpectNothingLeft();
  HostRound(40, kPeers[1], kPrivate);
}

#ifdef dlc_covers
constexpr uint32_t kStreetRacing = 1u << 5;
constexpr uint32_t kAgentFeature = 1u << 0;
constexpr uint32_t kFourPlayResources = 1;
constexpr uint32_t kFreeForAllResources = 3;

// The title's feature object as its constructor fills it: feature 0 comes with capability 0, features 1-10 with 1.
uint32_t NewDlcFeatures() {
  const uint32_t object = g.Allocate(128);
  const uint32_t lists = g.Allocate(32);
  g.At(object)[104] = 1;
  g.Store(object + 56, lists);
  for (uint32_t capability = 0; capability < 2; ++capability) {
    const uint32_t first = capability ? 1 : 0;
    const uint32_t count = capability ? 10 : 1;
    const uint32_t ids = g.Allocate(count * 4);
    for (uint32_t i = 0; i < count; ++i) g.Store(ids + i * 4, first + i);
    g.Store(lists + capability * 16 + 4, ids);
    g.Store(lists + capability * 16 + 8, ids + count * 4);
  }
  return object;
}

void SetLocalDlc(uint32_t in_use, uint32_t resources) {
  g.Store(g.dlc_features + 4, in_use);
  g.Store(g.dlc_features + 16, resources);
}

void SearchDlcHost(int round, const std::string& peer, uint32_t in_use, uint32_t resources) {
  const std::string attributes =
      EncodeSessionValues({{kDlcFeaturesProperty, in_use}, {kDlcResourcesProperty, resources}});
  g_service->service->AskPlayerMatchSearch();
  g_service->Reply("pm.search", "\"sessions\":[{\"session\":\"" + SessionId(round) + "\",\"player\":\"" + peer +
                                    "\",\"name\":\"P\",\"guest\":\"tu6\",\"build\":2,\"requires\":0,\"slots\":2,\"rules\":{},"
                                    "\"attributes\":\"" + attributes + "\"}]");
}

void TestDlcCompatibility() {
  struct Case {
    uint32_t host_in_use, host_resources, my_in_use, my_resources;
    bool joins;
  };
  const Case cases[] = {
      {0, kFreeForAllResources, 0, 0, true},
      {kStreetRacing, kFreeForAllResources, 0, 0, false},
      {kStreetRacing, kFreeForAllResources, 0, kFourPlayResources, false},
      {kStreetRacing, kFreeForAllResources, 0, kFreeForAllResources, true},
      {kAgentFeature, kFourPlayResources, 0, kFreeForAllResources, true},
      {kAgentFeature, kFourPlayResources, 0, 0, false},
      {0, 0, kAgentFeature, kFourPlayResources, false},
      {0, kFourPlayResources, kAgentFeature, kFourPlayResources, true},
  };
  int round = 50;
  for (const Case& c : cases) {
    SetLocalDlc(c.my_in_use, c.my_resources);
    SearchDlcHost(++round, kPeers[0], c.host_in_use, c.host_resources);
    const int joins = g_service->Count("pm.join");
    const uint32_t session = NewJoin(round);
    Open(session);
    if (c.joins) {
      g_service->Reply("pm.join", "\"session\":\"" + SessionId(round) + "\"," + Access(round, 2, kPeers[0]));
      EXPECT(Await(session) == 0);
      EXPECT(RoutedOnlyTo(kPeers[0]));
    } else {
      EXPECT(Await(session) != 0);
      EXPECT(g_service->Count("pm.join") == joins);
      EXPECT(!LiveSessionOpen());
      EXPECT(Contains(g_service->service->snapshot().notice, "downloadable content"));
    }
    Delete(session);
    EXPECT(Await(session) == 0);
    ExpectNothingLeft();
  }

  // An invitation to such a host leaves its party instead of keeping it.
  SetLocalDlc(0, 0);
  g_service->Feed("{\"ev\":\"invite\",\"invite\":\"i2\",\"from\":{\"player\":\"" + kPeers[1] +
                  "\",\"name\":\"P\"},\"session\":\"" + SessionId(70) + "\"}");
  EXPECT(g_service->service->AcceptPartyInvite("i2"));
  g_service->Reply("invite.accept", Access(70, 2, kPeers[1]));
  g_service->Tick();
  g_service->Reply("pm.search", "\"sessions\":[{\"session\":\"" + SessionId(70) + "\",\"player\":\"" + kPeers[1] +
                                    "\",\"name\":\"P\",\"guest\":\"tu6\",\"build\":2,\"requires\":0,\"slots\":2,\"rules\":{},"
                                    "\"qos\":\"4352414b\",\"attributes\":\"" +
                                    EncodeSessionValues({{kDlcFeaturesProperty, kStreetRacing},
                                                         {kDlcResourcesProperty, kFreeForAllResources}}) +
                                    "\"}]");
  const uint32_t invited = NewJoin(70);
  Open(invited);
  EXPECT(Await(invited) != 0);
  Delete(invited);
  EXPECT(Await(invited) == 0);
  ExpectNothingLeft();
}
#endif

void TestContentCompatibility() {
  using on::kContentFourPlay;
  using on::kContentFreeForAll;
  using on::kContentGettingBusy;
  using on::kContentKeysToTheCity;
  constexpr int kFfa = kContentFreeForAll | kContentKeysToTheCity;
  struct Case {
    uint32_t mine;
    int host;
    const char* refusal;
  };
  const Case cases[] = {
      {0, 0, ""},
      {kFfa, kFfa, ""},
      {kFfa | kContentFourPlay, kFfa | kContentFourPlay, ""},
      {0, kFfa, "content_missing"},
      {kContentFourPlay, kFfa, "content_missing"},
      {kFfa, 0, "content_mismatch"},
      {kFfa | kContentFourPlay, kFfa, "content_mismatch"},
      {kFfa, kFfa | kContentGettingBusy, "getting_busy_mismatch"},
      {kFfa | kContentGettingBusy, kFfa, "getting_busy_mismatch"},
      {0, -1, "content_unknown"},
      {kFfa, -1, "content_unknown"},
      {on::kContentUnverified, 0, "content_unverified"},
      {kFfa | on::kContentUnverified, kFfa, "content_unverified"},
  };
#ifdef dlc_covers
  SetLocalDlc(0, 0);
#endif
  int round = 120;
  for (const std::string language : {"en-US", "pt-BR", "ja-JP", "ko-KR"}) {
    SetActiveLanguage(language);
    for (const Case& c : cases) {
      g_service->SetContent(c.mine);
      ClearNotices();
      SearchContent(++round, kPeers[0], c.host);
      const int joins = g_service->Count("pm.join");
      const uint32_t session = NewJoin(round);
      Open(session);
      if (std::string_view(c.refusal).empty()) {
        g_service->Reply("pm.join", "\"session\":\"" + SessionId(round) + "\"," + Access(round, 2, kPeers[0]));
        EXPECT(Await(session) == 0);
        EXPECT(LastNotice().empty());
      } else {
        EXPECT(Await(session) != 0);
        EXPECT(g_service->Count("pm.join") == joins);
        EXPECT(!LiveSessionOpen());
        const std::string expected = RefusalNotice(c.refusal, language, CurrentNoticeFont());
        EXPECT(!expected.empty());
        EXPECT(LastNotice() == expected);
        if (language == "en-US") EXPECT(LastNotice() == RefusalText(c.refusal, "en-US"));
        if (language == "pt-BR") EXPECT(LastNotice() == RefusalText(c.refusal, "pt-BR"));
      }
      Delete(session);
      EXPECT(Await(session) == 0);
      ExpectNothingLeft();
    }
  }
  SetActiveLanguage("en-US");
  g_service->SetContent(0);
  ClearNotices();
}

class HostApp final : public rex::app::App {
 public:
  HostApp() : App("crackdown_session_lifecycle_runtime_tests") {}
};

void SetUpWorld(rex::kernel::TitleRuntime& runtime) {
  g.runtime = &runtime;
  g.base = runtime.GetMembase().GetBase();
  g.stack = g.Allocate(0x10000) + 0xF000;
  g.settings = g.Allocate(128);
  const uint32_t arbitration = g.Allocate(32);
  g.Store(arbitration + 20, 1);
  g.Store(g.settings + 84, arbitration);
  const uint32_t options = g.Allocate(64);
  g.privacy_node = g.Allocate(32);
  g.Store(g.privacy_node + 4, g.privacy_node);
  g.At(g.privacy_node)[21] = 1;
  g.Store(options + 36, g.privacy_node);
  g.Store(g.settings + 92, options);
  g.profile = g.Allocate(128);
  g.At(g.profile)[64] = 1;
  g.netobject = g.Allocate(256);
  const uint32_t page = connect_error_global & ~0xFFFFu;
  EXPECT(rex::kernel::ThreadState::Get()->GetAddressSpace()->LookupHeap(page)->AllocFixed(
      page, 0x10000, 0x10000, rex::kernel::kMemoryAllocationReserve | rex::kernel::kMemoryAllocationCommit,
      rex::kernel::kMemoryProtectRead | rex::kernel::kMemoryProtectWrite));
  g.Store(connect_error_global, kConnectError);
#ifdef dlc_covers
  g.dlc_features = NewDlcFeatures();
#endif
}

std::string FriendRow(const std::string& code, bool compatible) {
  return "{\"player\":\"" + code + "\",\"name\":\"Zed\",\"online\":true,\"state\":\"online\",\"platform\":\"Windows\"," +
         "\"version\":\"0.2.2\",\"guest\":\"base\",\"compatible\":" + (compatible ? "true" : "false") + ",\"game_open\":true}";
}

// The game's own Invite Friend call, through the production hook: one friend, one overlapped, answered by the service.
uint32_t SendInvite(const std::string& friend_code) {
  const uint32_t xuids = g.Allocate(16);
  const uint32_t overlapped = g.Allocate(32);
  StoreBE64(g.At(xuids), 0, VirtualXuid(friend_code));
  PPCContext ctx = Registers(kOnlineUser, 1);
  ctx.r5.u64 = xuids;
  ctx.r6.u64 = 0;
  ctx.r7.u64 = overlapped;
  invite_send(ctx, g.base);
  return overlapped;
}

bool WaitForRequest(const char* op, int count) {
  const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  while (g_service->Count(op) < count && std::chrono::steady_clock::now() < until) {
    g_service->Tick(0.001);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  return g_service->Count(op) >= count;
}

uint32_t AwaitOverlapped(uint32_t overlapped) {
  const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(15);
  while (g.Load(overlapped) == kIoPending && std::chrono::steady_clock::now() < until) {
    g_service->Tick(0.001);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  return g.Load(overlapped);
}

size_t NoticeCount() {
  std::lock_guard<std::mutex> lock(g_notice_mutex);
  return g_notices.size();
}

void TestRefusedInviteIsPresentedAtOnceAndTheSessionStaysUsable() {
  constexpr const char* kFriend = "BBBB-2222";
  SetActiveLanguage("en-US");
  g_service->service->CreateParty();
  g_service->Reply("party.create", "\"match\":\"" + MatchId(80) + "\",\"diag\":\"" + kDiag + "\",\"slot\":1,\"join_token\":\"" +
                                       kJoinToken + "\",\"generation\":0,\"party\":{\"match\":\"" + MatchId(80) +
                                       "\",\"diag\":\"" + kDiag + "\",\"host\":\"" + g_service->me +
                                       "\",\"generation\":1,\"session\":\"\",\"members\":[" + Member(1, g_service->me) +
                                       "],\"invited\":[]}");
  g_service->Reply("friends.list", "\"friends\":[" + FriendRow(kFriend, true) + "]");
  EXPECT(g_service->service->CanInvite());

  ClearNotices();
  const uint32_t refused = SendInvite(kFriend);
  EXPECT(WaitForRequest("invite.send", 1));
  g_service->Reply("invite.send", {}, "content_missing");
  const std::string expected = RefusalNotice("content_missing", "en-US", CurrentNoticeFont());
  EXPECT(!expected.empty() && LastNotice() == expected);
  EXPECT(AwaitOverlapped(refused) == 1627);
  EXPECT(g.Load(refused + 24) == 0);
  EXPECT(NoticeCount() == 1);

  ClearNotices();
  const int refusals = g_service->Count("invite.send");
  const uint32_t again = SendInvite(kFriend);
  EXPECT(WaitForRequest("invite.send", refusals + 1));
  g_service->Reply("invite.send", {}, "content_missing");
  EXPECT(AwaitOverlapped(again) == 1627 && g.Load(again + 24) == 0);
  EXPECT(NoticeCount() == 1);

  ClearNotices();
  const int before_transient = g_service->Count("invite.send");
  const uint32_t busy = SendInvite(kFriend);
  EXPECT(WaitForRequest("invite.send", before_transient + 1));
  g_service->Reply("invite.send", {}, "busy");
  for (int i = 0; i < 40; ++i) {
    g_service->Tick(0.001);
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  EXPECT(g.Load(busy) == kIoPending);
  EXPECT(AwaitOverlapped(busy) == 1627 && g.Load(busy + 24) == 1627);
  EXPECT(NoticeCount() == 1);

  ClearNotices();
  g_service->Feed("{\"ev\":\"friend.status\",\"friend\":" + FriendRow(kFriend, false) + "}");
  const int sent = g_service->Count("invite.send");
  const uint32_t mismatched = SendInvite(kFriend);
  EXPECT(AwaitOverlapped(mismatched) == 1627);
  EXPECT(g_service->Count("invite.send") == sent);
  EXPECT(LastNotice() == RefusalNotice("version_mismatch", "en-US", CurrentNoticeFont()));
  EXPECT(NoticeCount() == 1);

  ClearNotices();
  g_service->Feed("{\"ev\":\"friend.status\",\"friend\":" + FriendRow(kFriend, true) + "}");
  EXPECT(g_service->service->party().has_value() && g_service->service->CanInvite());
  const uint32_t accepted = SendInvite(kFriend);
  EXPECT(WaitForRequest("invite.send", sent + 1));
  g_service->Reply("invite.send", "\"invite\":\"i80\"");
  EXPECT(AwaitOverlapped(accepted) == 0);
  EXPECT(NoticeCount() == 0);

  g_service->service->LeaveParty();
  g_service->Tick(0.1);
  ClearNotices();
}

void RunScenarios() {
  g_service = std::make_unique<Service>();
  g_service->SignIn();
  EXPECT(LiveNow());
  TestSystemLinkStaysWithTheRuntime();
  TestTwentyCyclesLeaveNothingBehind();
  TestAnEarlierSessionsCallsLeaveTheCurrentOne();
  TestCancelWhileJoiningThenHost();
  TestRefusedJoinThenSuccessfulJoin();
  TestUnansweredJoinThenReconnect();
  TestDisconnectsThenAnotherMatch();
  TestCancelledInvitationThenHost();
#ifdef dlc_covers
  TestDlcCompatibility();
#endif
  TestContentCompatibility();
  TestSystemLinkNeedsNoService();
  TestHostAnswersASearchThroughTheGame();
  TestLanBesideOnline();
  TestRefusedInviteIsPresentedAtOnceAndTheSessionStaysUsable();
  StopOnlineNetwork();
}

void SessionOptionsStandIn(PPCContext& ctx, uint8_t*) { ctx.r3.u64 = g.settings; }
void OptionValueStandIn(PPCContext& ctx, uint8_t* base) { privacy_of_option(ctx, base); }
#ifdef dlc_covers
void DlcFeaturesStandIn(PPCContext& ctx, uint8_t*) { ctx.r3.u64 = g.dlc_features; }
void DlcCoversOriginal(PPCContext& ctx, uint8_t* base) { dlc_covers(ctx, base); }
constexpr hooks::GuestFunction kDlcFeatures = DlcFeaturesStandIn;
constexpr hooks::GuestFunction kDlcCovers = DlcCoversOriginal;
#else
constexpr crackdown::hooks::GuestFunction kDlcFeatures = nullptr;
constexpr crackdown::hooks::GuestFunction kDlcCovers = nullptr;
#endif

}  // namespace

// ---- What the production sources need from the rest of the program ----

namespace crackdown {

online::OnlineService& Online() { return *g_service->service; }
LocalPlay CurrentLocalPlay() { return {online::kGuestBase, 0, 60}; }
bool OnlineRunning() { return g_service != nullptr; }
void PumpOnlineService() { g_service->Tick(0.001); }
void StopOnline() {}
double OnlineNowSeconds() { return g_service->now; }
netplay::OnlineGameSocket& GameSocket() {
  static netplay::OnlineGameSocket socket;
  return socket;
}
void ShowNotice(const std::string& text) {
  std::lock_guard<std::mutex> lock(g_notice_mutex);
  g_notices.push_back(text);
}
std::filesystem::path BundledFontFolder() { return {}; }
void WriteOnlineLog(LogBudget&, std::string_view prefix, std::string_view text, OnlineLogKind) {
  g.log.push_back(std::string(prefix) + " " + std::string(text));
}
const GuestImage& SelectedGuest() {
  static const hooks::GuestCalls calls{nullptr,            nullptr,      SessionOptionsStandIn,
                                       OptionValueStandIn, kDlcFeatures, kDlcCovers,
                                       nullptr,            nullptr,      nullptr,
                                       0x82663C68u};
  static const GuestImage image{content::GuestBuild::kBase, "test", nullptr, nullptr, &calls};
  return image;
}
bool OpenInvitePicker() { return false; }
bool OpenGamercard(uint64_t) { return false; }

}  // namespace crackdown

// ---- The guest's hooks and what they reach ----

void GuestUnexpected(const char* symbol) {
  std::fprintf(stderr, "FAIL: the guest took a path the test does not provide: %s\n", symbol);
  std::exit(1);
}

void GuestIndirectCall(PPCContext& ctx, u8* base, u32 target) {
  if (target == kLocalFlags) {
    local_session_flags(ctx, base);
  } else if (target == kHostFlags) {
    host_session_flags(ctx, base);
  } else if (target == kClientFlags) {
    client_session_flags(ctx, base);
  } else {
    std::fprintf(stderr, "FAIL: unexpected virtual call %08X\n", target);
    std::exit(1);
  }
}

#define CRACKDOWN_TEST_HOOK(role, hook) \
  REX_EXTERN(role) { crackdown::hooks::hook(ctx, base, role##_original); }

CRACKDOWN_TEST_HOOK(session_create, LiveSessionCreate)
CRACKDOWN_TEST_HOOK(session_delete, LiveSessionDelete)
CRACKDOWN_TEST_HOOK(session_leave, LiveSessionLeave)
CRACKDOWN_TEST_HOOK(session_start, LiveSessionStart)
CRACKDOWN_TEST_HOOK(session_end, LiveSessionEnd)
CRACKDOWN_TEST_HOOK(register_key, NetKeyRegistration)
CRACKDOWN_TEST_HOOK(sock_socket, SockSocket)
CRACKDOWN_TEST_HOOK(sock_close, SockClose)
CRACKDOWN_TEST_HOOK(sock_ioctl, SockIoctl)
CRACKDOWN_TEST_HOOK(sock_bind, SockBind)
CRACKDOWN_TEST_HOOK(sock_connect, SockConnect)
CRACKDOWN_TEST_HOOK(sock_listen, SockListen)
CRACKDOWN_TEST_HOOK(sock_select, SockSelect)
CRACKDOWN_TEST_HOOK(sock_recvfrom, SockRecvFrom)
CRACKDOWN_TEST_HOOK(invite_send, LiveInviteSend)

REX_EXTERN(sock_last_error) {
  crackdown::hooks::SockLastError(ctx, base, sock_last_error_original);
  g.last_error = ctx.r3.u32 == kWouldBlock ? 0 : ctx.r3.u32;
}

REX_EXTERN(session_settings) { ctx.r3.u64 = g.settings; }
REX_EXTERN(slot_count) { ctx.r3.u64 = 2; }
REX_EXTERN(profile_manager) { ctx.r3.u64 = g.profile; }
REX_EXTERN(session_state_step) {}
REX_EXTERN(get_last_error) { ctx.r3.u64 = 0; }
REX_EXTERN(session_error) {}
REX_EXTERN(session_done) {}
REX_EXTERN(trace) {}
REX_EXTERN(nat_type) { ctx.r3.u64 = 1; }
REX_EXTERN(signin_state) { ctx.r3.u64 = 2; }
REX_EXTERN(close_handle) {}
REX_EXTERN(xam_socket) { ctx.r3.u64 = g.next_socket++; }
REX_EXTERN(xam_close) { ctx.r3.u64 = 0; }
REX_EXTERN(xam_ioctl) { ctx.r3.u64 = 0; }
REX_EXTERN(xam_bind) { ctx.r3.u64 = 0; }
REX_EXTERN(xam_connect) {
  g.runtime_connects.push_back(LoadBE32(base + ctx.r5.u32, 4));
  ctx.r3.u64 = 0xFFFFFFFF;
}
REX_EXTERN(xam_last_error) { ctx.r3.u64 = kWouldBlock; }
// As the runtime's stub: r3 is left as it came.
REX_EXTERN(xam_register_key) {}
REX_EXTERN(xam_recvfrom) { ctx.r3.u64 = 0xFFFFFFFF; }

// (manager, read, write, except): the listener and the search socket are watched for reading.
REX_EXTERN(fd_sets) {
  const uint32_t manager = ctx.r3.u32;
  StoreBE32(base + ctx.r4.u32, 0, 2);
  StoreBE32(base + ctx.r4.u32, 4, LoadBE32(base + manager, 124));
  StoreBE32(base + ctx.r4.u32, 8, LoadBE32(base + manager, 120));
  StoreBE32(base + ctx.r5.u32, 0, 0);
  StoreBE32(base + ctx.r6.u32, 0, 0);
}
// (socket, fd_set*). The runtime's import leaves the socket in r9 and r10, which the call to recvfrom then carries.
REX_EXTERN(fd_isset) {
  const uint32_t socket = ctx.r3.u32;
  const uint32_t set = ctx.r4.u32;
  const uint32_t count = std::min(LoadBE32(base + set, 0), 64u);
  uint32_t found = 0;
  for (uint32_t i = 0; i < count; ++i) found |= LoadBE32(base + set, 4 + i * 4) == socket ? 1u : 0u;
  ctx.r3.u64 = found;
  ctx.r9.u64 = socket;
  ctx.r10.u64 = socket;
}
REX_EXTERN(lan_join) {
  g_poll.joined = true;
  StoreBE32(base + ctx.r3.u32, 0, kConnectError);
}
// (result, manager, sockaddr* from, search*)
REX_EXTERN(lan_search_reply) {
  g_poll.replied = true;
  g_poll.family = LoadBE16(base + ctx.r5.u32, 0);
  g_poll.port = LoadBE16(base + ctx.r5.u32, 2);
  g_poll.address = LoadBE32(base + ctx.r5.u32, 4);
  g_poll.query.assign(base + ctx.r6.u32, base + ctx.r6.u32 + 16);
}
REX_EXTERN(copy_bytes) { std::memmove(base + ctx.r3.u32, base + ctx.r4.u32, ctx.r5.u32); }

int main() {
  const auto user_data = std::filesystem::temp_directory_path() / "crackdown_session_lifecycle_runtime_tests";
  std::filesystem::create_directories(user_data);
  HostApp app;
  EXPECT(app.Init(rex::CLIArgList::Parse(std::vector<std::string>{"--app.root=" + user_data.string()})));
  EXPECT(crackdown::SetSettingText("title.entry", ""));

  static const PPCFuncMapping kEmptyMappings[] = {{0, nullptr}};
  rex::ppc::PPCImage image{};
  image.code_base = 0x82000000;
  image.code_size = 0x1000;
  image.image_base = 0x82000000;
  image.image_size = 0x10000;
  image.func_mappings = kEmptyMappings;
  rex::kernel::RecompiledModule code("crackdown_test_code", image);
  auto runtime = crackdown::test::MakeTitleRuntime(code);
  EXPECT(runtime);
  if (!runtime) {
    return 1;
  }
  EXPECT(runtime->Load());
  if (runtime->IsLoaded()) {
    auto body = [&runtime] {
      SetUpWorld(*runtime);
      RunScenarios();
    };
    auto thread = std::make_unique<rex::kernel::KernelThread>(*runtime, 256 * 1024, 0, [&body]() -> int {
      body();
      return 0;
    });
    auto launched = runtime->GetThreadRegistry().Launch(std::move(thread));
    EXPECT(launched);
    if (launched) {
      runtime->GetThreadRegistry().GetObjectWaiter().WaitGuestObject(*launched, 0, 0, 0, nullptr);
      rex::kernel::CloseOwned(runtime->GetObjectTable(), *launched);
    }
    for (const uint32_t block : g.blocks) runtime->GetGuestHeap().SystemHeapFree(block);
    g_service.reset();
    runtime->Unload(rex::kernel::TitleUnloadReason::kTitleExit);
  }

  std::printf("session_lifecycle_runtime_tests: %s (%d checks, %d failures)\n", g_failures ? "FAILED" : "OK", g_checks,
              g_failures);
  return g_failures ? 1 : 0;
}

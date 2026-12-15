// The title's XNet and socket imports while a LIVE or System Link session is open: peers are synthetic XNet addresses,
// and the session's sockets are GuestSockets handles whose traffic goes through online_bridge.cpp.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <format>
#include <map>
#include <mutex>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <rex/kernel/heap.h>
#include <rex/kernel/title_runtime.h>

#include "be_bytes.h"
#include "guest_checked_memory.h"
#include "guest_hooks.h"
#include "guest_layout.h"
#include "lockstep_monitor.h"
#include "coop_sync_trace.h"
#include "lockstep_timing.h"
#include "online_bridge.h"
#include "online_log.h"
#include "online_runtime.h"
#include "player_match.h"
#include "player_match_net.h"
#include "socket_select.h"
#include "socket_trace.h"
#include "sync_checksum_dump.h"
#include "system_link.h"

namespace crackdown {
namespace {

namespace np = netplay;
using hooks::GuestFunction;

constexpr uint32_t kSocketError = 0xFFFFFFFF;
constexpr uint32_t kSockStream = 1;
constexpr uint32_t kSockDgram = 2;
constexpr uint32_t kTcp = 6;
constexpr uint32_t kUdp = 17;
constexpr uint32_t kVdp = 254;
constexpr uint32_t kTooManySockets = 10024;  // WSAEMFILE
constexpr uint32_t kWsaFault = 10014;
constexpr uint32_t kSockaddrBytes = 16;
constexpr uint32_t kFionbio = 0x8004667E;
constexpr uint32_t kFionread = 0x4004667F;
constexpr uint32_t kConnectStatusPending = 1;
constexpr uint32_t kConnectStatusConnected = 2;
constexpr uint32_t kConnectStatusLost = 3;
constexpr uint32_t kXnAddrOnline = 0x80;
constexpr uint32_t kQosSetData = 0x4;
// Longer than the service needs to place a joined guest, shorter than the title's own join timeout.
constexpr std::chrono::seconds kRouteWait(10);

uint8_t* Host(uint8_t* base, uint32_t address) { return base + address; }

thread_local uint32_t t_last_error = 0;

uint32_t Fail(uint32_t error) {
  t_last_error = error;
  return kSocketError;
}

// Winsock's rules: the data buffer is writable, and a source address wants a writable length of at least a sockaddr_in.
bool RecvFromArgumentsValid(const guest::CheckedMemory& memory, uint32_t buffer, uint32_t length, uint32_t from_name,
                            uint32_t from_length) {
  if (!memory || (length && !memory.Writable(buffer, length))) return false;
  if (!from_name) return true;
  const std::optional<uint32_t> room = from_length ? memory.Load32(from_length) : std::nullopt;
  return room && *room >= kSockaddrBytes && memory.Writable(from_length, 4) && memory.Writable(from_name, kSockaddrBytes);
}

bool Owns(uint32_t handle) {
  if (!handle || handle == kSocketError) return false;
  auto lock = SocketsLock();
  return Sockets().Owns(handle);
}

std::vector<np::NetRoute> Routes() { return NetRoutesOf(ActiveRoutes()); }

void WriteSockaddr(uint8_t* base, uint32_t name, uint32_t name_length, uint32_t address, uint16_t port) {
  if (name) {
    uint8_t* sockaddr = Host(base, name);
    std::memset(sockaddr, 0, 16);
    StoreBE16(sockaddr, 0, 2);
    StoreBE16(sockaddr, 2, port);
    StoreBE32(sockaddr, 4, address);
  }
  if (name_length) StoreBE32(Host(base, name_length), 0, 16);
}

SocketTrace g_trace;
// Only the main thread runs frames.
LockstepMonitor g_lockstep_monitor;

std::string TrafficText() {
  const SocketTrace::Totals totals = g_trace.Sum();
  return std::format("sent={}/{} received={}/{}", totals.sends, totals.sent_bytes, totals.receives,
                     totals.received_bytes);
}

const char* LockstepEventName(LockstepMonitor::Event event) {
  switch (event) {
    case LockstepMonitor::Event::kStarted:
      return "started";
    case LockstepMonitor::Event::kStalled:
      return "stalled";
    case LockstepMonitor::Event::kResumed:
      return "resumed";
    case LockstepMonitor::Event::kProgress:
      return "running";
    case LockstepMonitor::Event::kEnded:
      return "ended";
  }
  return "";
}

// Sizes and the first two bytes only: the rest of a message may name a player.
void TraceTransfer(uint32_t handle, bool send, const uint8_t* data, int64_t bytes) {
  if (bytes <= 0) return;
  const std::optional<uint32_t> number = g_trace.Note(handle, send, size_t(bytes));
  if (!number) return;
  bool stream = false;
  {
    auto lock = SocketsLock();
    stream = Sockets().IsStream(handle);
  }
  CRACKDOWN_ONLINE_LOG("[XNET]", "game {} {} handle={:08X} number={} bytes={} head={:02X}{:02X}",
                       stream ? "stream" : "vdp", send ? "sent" : "received", handle, *number, bytes, data[0],
                       bytes > 1 ? data[1] : 0);
}

// The host's route for a guest's every tagged XNADDR: a guest only ever talks to its host, and a public session's
// search row names no friend code to match.
std::optional<uint32_t> WaitForHostAddress() {
  const auto limit = std::chrono::steady_clock::now() + kRouteWait;
  for (;;) {
    const std::vector<PeerRoute> routes = ActiveRoutes();
    if (const PeerRoute* host = HostRoute(routes)) return host->address;
    if (!LiveSessionOpen() || std::chrono::steady_clock::now() >= limit) return std::nullopt;
    PumpWhileWaiting();
  }
}

std::mutex g_connect_mutex;
std::map<uint32_t, std::chrono::steady_clock::time_point> g_connects;
std::set<uint32_t> g_linked;  // logged once each

std::mutex g_qos_mutex;
std::set<uint32_t> g_qos_results;

}  // namespace

// (XNKID*, XNKEY*)
void hooks::NetCreateKey(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const uint32_t id = ctx.r3.u32;
  const uint32_t key = ctx.r4.u32;
  if (!id || !key || !SessionSocketsOpen()) {
    original(ctx, base);
    return;
  }
  std::random_device entropy;
  MakeNetKey((uint64_t(entropy()) << 32) | entropy(), Host(base, id), Host(base, key));
  ctx.r3.u64 = 0;
}

// XNetRegisterKey and XNetUnregisterKey: the keys secure nothing on synthetic addresses.
void hooks::NetKeyRegistration(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  if (!SessionSocketsOpen()) {
    original(ctx, base);
    return;
  }
  ctx.r3.u64 = 0;
}

// (XNADDR*, XNKID*, IN_ADDR*)
void hooks::NetXnAddrToInAddr(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const uint32_t xnaddr = ctx.r3.u32;
  const uint32_t out = ctx.r5.u32;
  const std::optional<uint64_t> xuid =
      xnaddr && out && (LiveNow() || SystemLinkOpen()) ? XnAddrXuid(Host(base, xnaddr)) : std::nullopt;
  if (!xuid) {
    original(ctx, base);
    return;
  }
  std::optional<uint32_t> address;
  if (LiveSessionOpen() && !LiveSessionHost()) {
    address = WaitForHostAddress();
  } else {
    const std::vector<PeerRoute> routes = ActiveRoutes();
    const PeerRoute* route = RouteForXuid(routes, *xuid);
    address = route ? route->address : ActiveSyntheticAddress(*xuid);
  }
  if (!address) {
    CRACKDOWN_ONLINE_EVENT("[XNET]", "no route to host");
    ctx.r3.u64 = np::kWsaNetUnreachable;
    return;
  }
  StoreBE32(Host(base, out), 0, *address);
  ctx.r3.u64 = 0;
}

// (IN_ADDR, XNADDR*, XNKID*)
void hooks::NetInAddrToXnAddr(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const uint32_t address = ctx.r3.u32;
  const uint32_t xnaddr = ctx.r4.u32;
  const uint32_t kid = ctx.r5.u32;
  const PeerRoute* route = nullptr;
  std::vector<PeerRoute> routes;
  if (xnaddr && IsSyntheticAddress(address) && SessionSocketsOpen()) {
    routes = ActiveRoutes();
    route = RouteForAddress(routes, address);
  }
  if (!route) {
    original(ctx, base);
    return;
  }
  WriteXnAddr(Host(base, xnaddr), route->xuid, route->address);
  if (kid) std::memset(Host(base, kid), 0, kXnkidBytes);
  ctx.r3.u64 = 0;
}

// (IN_ADDR)
void hooks::NetConnect(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const uint32_t address = ctx.r3.u32;
  if (!IsSyntheticAddress(address) || !SessionSocketsOpen()) {
    original(ctx, base);
    return;
  }
  {
    std::lock_guard<std::mutex> lock(g_connect_mutex);
    g_connects[address] = std::chrono::steady_clock::now();
    g_linked.erase(address);
  }
  CRACKDOWN_ONLINE_LOG("[XNET]", "secure link requested address={:08X}", address);
  ctx.r3.u64 = 0;
}

// (IN_ADDR). The title spins on this without sleeping, so while the route is coming the spin pumps the network.
void hooks::NetConnectStatus(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const uint32_t address = ctx.r3.u32;
  if (!IsSyntheticAddress(address) || !SessionSocketsOpen()) {
    original(ctx, base);
    return;
  }
  if (RouteForAddress(ActiveRoutes(), address)) {
    bool first = false;
    {
      std::lock_guard<std::mutex> lock(g_connect_mutex);
      first = g_linked.insert(address).second;
    }
    if (first) CRACKDOWN_ONLINE_LOG("[XNET]", "secure link up address={:08X}", address);
    ctx.r3.u64 = kConnectStatusConnected;
    return;
  }
  std::chrono::steady_clock::time_point started;
  {
    std::lock_guard<std::mutex> lock(g_connect_mutex);
    const auto it = g_connects.find(address);
    started = it == g_connects.end() ? std::chrono::steady_clock::now() - kRouteWait : it->second;
  }
  if (std::chrono::steady_clock::now() - started >= kRouteWait) {
    CRACKDOWN_ONLINE_EVENT("[XNET]", "connect lost address={:08X}", address);
    ctx.r3.u64 = kConnectStatusLost;
    return;
  }
  PumpWhileWaiting();
  ctx.r3.u64 = kConnectStatusPending;
}

// (XNADDR*)
void hooks::NetTitleXnAddr(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const uint32_t xnaddr = ctx.r3.u32;
  original(ctx, base);
  if (const uint64_t local = xnaddr ? SystemLinkXuid() : 0) {
    WriteXnAddr(Host(base, xnaddr), local, SystemLinkAddress(local));
    return;
  }
  const LiveProfile live = xnaddr ? CurrentLive() : LiveProfile{};
  if (!live.available) return;
  WriteXnAddr(Host(base, xnaddr), live.xuid, ActiveSyntheticAddress(live.xuid));
  ctx.r3.u64 = ctx.r3.u32 | kXnAddrOnline;
}

// (XNKID*, data, size, bits per second, flags)
void hooks::NetQosListen(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const uint32_t data = ctx.r4.u32;
  const uint32_t size = ctx.r5.u32;
  const uint32_t flags = ctx.r7.u32;
  if (!SessionSocketsOpen()) {
    original(ctx, base);
    return;
  }
  if (LiveSessionOpen() && (flags & kQosSetData) && data && size && size <= 512) {
    const uint8_t* bytes = Host(base, data);
    Online().SetPlayerMatchQos(std::vector<uint8_t>(bytes, bytes + size));
  }
  ctx.r3.u64 = 0;
}

// (count, XNADDR**, XNKID**, XNKEY**, ..., [100] event, [108] XNQOS**)
void hooks::NetQosLookup(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const uint32_t count = ctx.r3.u32;
  const uint32_t xnaddrs = ctx.r4.u32;
  const uint32_t stack = ctx.r1.u32;
  const uint32_t event = LoadBE32(Host(base, stack), 100);
  const uint32_t result_ptr = LoadBE32(Host(base, stack), 108);
  if (SystemLinkOpen() || !LiveNow() || !xnaddrs || !result_ptr || count == 0 || count > 64) {
    original(ctx, base);
    return;
  }
  const std::vector<online::PlayerMatchAd> ads = Online().PlayerMatchResults();
  std::vector<QosTarget> targets;
  bool ours = false;
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t xnaddr = LoadBE32(Host(base, xnaddrs), i * 4);
    if (!xnaddr) {
      targets.emplace_back();
      continue;
    }
    ours = ours || XnAddrXuid(Host(base, xnaddr)).has_value();
    targets.push_back(QosTargetFor(Host(base, xnaddr), ads));
  }
  rex::kernel::TitleRuntime* runtime = REX_RUNTIME();
  if (!ours || !runtime) {
    original(ctx, base);
    return;
  }
  const uint32_t bytes = QosResultBytes(targets);
  const uint32_t address = runtime->GetGuestHeap().SystemHeapAlloc(bytes);
  if (!address) {
    original(ctx, base);
    return;
  }
  {
    std::lock_guard<std::mutex> lock(g_qos_mutex);
    g_qos_results.insert(address);
  }
  WriteQosResult(Host(base, address), address, targets);
  const auto with_data = std::count_if(targets.begin(), targets.end(), [](const QosTarget& t) { return !t.data.empty(); });
  CRACKDOWN_ONLINE_LOG("[XNET]", "qos lookup targets={} with_host_data={}", targets.size(), with_data);
  StoreBE32(Host(base, result_ptr), 0, address);
  SetGuestEvent(event, true);
  ctx.r3.u64 = 0;
}

// (XNQOS*)
void hooks::NetQosRelease(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const uint32_t qos = ctx.r3.u32;
  bool ours = false;
  {
    std::lock_guard<std::mutex> lock(g_qos_mutex);
    ours = g_qos_results.erase(qos) != 0;
  }
  if (!ours) {
    original(ctx, base);
    return;
  }
  if (rex::kernel::TitleRuntime* runtime = REX_RUNTIME()) runtime->GetGuestHeap().SystemHeapFree(qos);
  ctx.r3.u64 = 0;
}

// (af, type, protocol): the session's TCP streams and VDP datagrams, and System Link's UDP search socket.
void hooks::SockSocket(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  t_last_error = 0;
  const uint32_t type = ctx.r4.u32;
  const uint32_t protocol = ctx.r5.u32;
  const bool stream = type == kSockStream && protocol == kTcp;
  const bool datagram = type == kSockDgram && (protocol == kVdp || (protocol == kUdp && SystemLinkOpen()));
  if ((!stream && !datagram) || !SessionSocketsOpen()) {
    original(ctx, base);
    return;
  }
  uint32_t handle = 0;
  {
    auto lock = SocketsLock();
    handle = Sockets().Create(stream);
  }
  ctx.r3.u64 = handle ? handle : Fail(kTooManySockets);
  if (handle) CRACKDOWN_ONLINE_LOG("[XNET]", "socket {} handle={:08X}", stream ? "stream" : "vdp", handle);
}

void hooks::SockClose(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  t_last_error = 0;
  const uint32_t handle = ctx.r3.u32;
  if (!Owns(handle)) {
    original(ctx, base);
    return;
  }
  {
    auto lock = SocketsLock();
    Sockets().Close(handle);
  }
  if (const std::optional<SocketTrace::Totals> totals = g_trace.Close(handle)) {
    CRACKDOWN_ONLINE_LOG("[XNET]", "game socket closed handle={:08X} sent={}/{} received={}/{}", handle, totals->sends,
                         totals->sent_bytes, totals->receives, totals->received_bytes);
  }
  PumpSockets();
  ctx.r3.u64 = 0;
}

// (socket, how)
void hooks::SockShutdown(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  t_last_error = 0;
  const uint32_t handle = ctx.r3.u32;
  if (!Owns(handle)) {
    original(ctx, base);
    return;
  }
  uint32_t error = 0;
  {
    auto lock = SocketsLock();
    error = Sockets().Shutdown(handle, ctx.r4.u32);
  }
  PumpSockets();
  ctx.r3.u64 = error ? Fail(error) : 0;
}

// (socket, command, u_long*): non-blocking is the only mode the taken-over sockets have.
void hooks::SockIoctl(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  t_last_error = 0;
  const uint32_t handle = ctx.r3.u32;
  if (!Owns(handle)) {
    original(ctx, base);
    return;
  }
  const uint32_t command = ctx.r4.u32;
  const uint32_t argument = ctx.r5.u32;
  if (command == kFionread && argument) {
    auto lock = SocketsLock();
    StoreBE32(Host(base, argument), 0, uint32_t(Sockets().queued(handle)));
  } else if (command != kFionbio) {
    ctx.r3.u64 = Fail(np::kWsaInvalid);
    return;
  }
  ctx.r3.u64 = 0;
}

// setsockopt (socket, level, name, value, length): nothing to change on a taken-over socket.
void hooks::SockSetOption(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  t_last_error = 0;
  if (!Owns(ctx.r3.u32)) {
    original(ctx, base);
    return;
  }
  ctx.r3.u64 = 0;
}

// getsockopt (socket, level, name, value, int* length): every option reads 0, SO_ERROR included.
void hooks::SockGetOption(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  t_last_error = 0;
  if (!Owns(ctx.r3.u32)) {
    original(ctx, base);
    return;
  }
  const uint32_t value = ctx.r6.u32;
  const uint32_t length = ctx.r7.u32;
  if (value && length && LoadBE32(Host(base, length), 0) >= 4) {
    StoreBE32(Host(base, value), 0, 0);
    StoreBE32(Host(base, length), 0, 4);
  }
  ctx.r3.u64 = 0;
}

// (socket, sockaddr*, int*)
void hooks::SockGetName(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  t_last_error = 0;
  const uint32_t handle = ctx.r3.u32;
  if (!Owns(handle)) {
    original(ctx, base);
    return;
  }
  uint16_t port = 0;
  {
    auto lock = SocketsLock();
    port = Sockets().LocalPort(handle);
  }
  const LiveProfile live = CurrentLive();
  const uint64_t local = SystemLinkOpen() ? SystemLinkXuid() : live.available ? live.xuid : 0;
  WriteSockaddr(base, ctx.r4.u32, ctx.r5.u32, local ? ActiveSyntheticAddress(local) : 0, port);
  ctx.r3.u64 = 0;
}

void hooks::SockGetPeerName(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  t_last_error = 0;
  const uint32_t handle = ctx.r3.u32;
  if (!Owns(handle)) {
    original(ctx, base);
    return;
  }
  uint32_t address = 0;
  uint16_t port = 0;
  bool connected = false;
  {
    auto lock = SocketsLock();
    connected = Sockets().PeerName(handle, address, port);
  }
  if (!connected) {
    ctx.r3.u64 = Fail(np::kWsaNotConnected);
    return;
  }
  WriteSockaddr(base, ctx.r4.u32, ctx.r5.u32, address, port);
  ctx.r3.u64 = 0;
}

// (socket, sockaddr*, length)
void hooks::SockBind(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  t_last_error = 0;
  const uint32_t handle = ctx.r3.u32;
  if (!Owns(handle)) {
    original(ctx, base);
    return;
  }
  const uint16_t port = ctx.r4.u32 ? LoadBE16(Host(base, ctx.r4.u32), 2) : 0;
  uint32_t error = 0;
  {
    auto lock = SocketsLock();
    error = Sockets().Bind(handle, port);
  }
  ctx.r3.u64 = error ? Fail(error) : 0;
}

// (socket, sockaddr*, length)
void hooks::SockConnect(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  t_last_error = 0;
  const uint32_t handle = ctx.r3.u32;
  if (!Owns(handle)) {
    original(ctx, base);
    return;
  }
  const uint32_t to = ctx.r4.u32;
  if (!to) {
    ctx.r3.u64 = Fail(np::kWsaInvalid);
    return;
  }
  const uint32_t address = LoadBE32(Host(base, to), 4);
  const uint16_t port = LoadBE16(Host(base, to), 2);
  const std::vector<np::NetRoute> routes = Routes();
  uint32_t error = 0;
  {
    auto lock = SocketsLock();
    error = Sockets().Connect(handle, address, port, OnlineNowSeconds(), routes);
  }
  PumpSockets();
  CRACKDOWN_ONLINE_LOG("[XNET]", "connect handle={:08X} to={:08X}:{} error={} caller={:08X}", handle, address, port,
                       error, uint32_t(ctx.lr));
  ctx.r3.u64 = error ? Fail(error) : 0;
}

void NoteLockstepFrame(bool active, uint32_t frame) {
  const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now().time_since_epoch());
  if (const auto report = g_lockstep_monitor.Observe(active, frame, now.count())) {
    CRACKDOWN_ONLINE_EVENT("[XSESSION]", "co-op lockstep {} mode={} frame={} still_ms={} {}",
                           LockstepEventName(report->event), MultiplayerModeName(), report->frame, report->still_ms,
                           TrafficText());
  }
}

// (network manager, error type). Type 2 is the lockstep timeout, "The other player's system is not responding".
void hooks::NetworkErrorRaised(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  CRACKDOWN_ONLINE_EVENT("[XSESSION]", "game network error mode={} type={} frame={} {}", MultiplayerModeName(),
                         ctx.r4.u32, lockstep::LogicalTick(base, Layout()), TrafficText());
  // Type 8 is the sync check: the players' checksums differ. The first one of a run is dumped so the two players'
  // logs can be compared tick by tick.
  static std::atomic<bool> dumped{false};
  if (ctx.r4.u32 == 8 && !dumped.exchange(true)) {
    coop::LogSyncTrace(base);
    const guest::CheckedMemory memory = guest::CheckedMemory::ForGuestThread();
    const GuestBytes read = [&](uint32_t address, uint32_t length, uint8_t* out) {
      const uint8_t* view = memory ? memory.View(address, length, false) : nullptr;
      if (view) std::memcpy(out, view, length);
      return view != nullptr;
    };
    static LogBudget dump_budget(1024, 1000);
    for (const std::string& line : FormatSyncChecksum(ReadSyncChecksum(Layout().sync_checksum_manager, read, 256), 8)) {
      WriteOnlineLog(dump_budget, "[XSESSION]", line, OnlineLogKind::kEvent);
    }
  }
  original(ctx, base);
}

// The host's abort of the network game: it sends message 173, which the other player raises as network error 0.
void hooks::HostNetworkGameAborted(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  CRACKDOWN_ONLINE_EVENT("[XSESSION]", "host aborts the network game mode={} caller={:08X} frame={} {}",
                         MultiplayerModeName(), uint32_t(ctx.lr), lockstep::LogicalTick(base, Layout()), TrafficText());
  original(ctx, base);
}

// The frontend network screens' leave virtual, which aborts the network game while it is still running. The caller
// and the screen's state (+120), cleanup flag (+60) and network object (+56, its +140 flag) name what made it leave.
void hooks::NetworkScreenLeave(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const guest::CheckedMemory memory = guest::CheckedMemory::ForGuestThread();
  const uint32_t screen = ctx.r3.u32;
  const auto state = memory ? memory.Load32(screen + 120) : std::nullopt;
  const auto cleaned = memory ? memory.Load32(screen + 60) : std::nullopt;
  const auto network = memory ? memory.Load32(screen + 56) : std::nullopt;
  const auto flag = network && *network ? memory.Load32(*network + 140) : std::nullopt;
  CRACKDOWN_ONLINE_EVENT("[XSESSION]", "network screen leaves mode={} caller={:08X} state={} cleanup={} object={:08X} "
                         "object_flag={} frame={}",
                         MultiplayerModeName(), uint32_t(ctx.lr), state.value_or(0xFFFFFFFF),
                         cleaned.value_or(0xFFFFFFFF), network.value_or(0), flag.value_or(0xFFFFFFFF),
                         lockstep::LogicalTick(base, Layout()));
  original(ctx, base);
}

void hooks::HostAbortReceived(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  CRACKDOWN_ONLINE_EVENT("[XSESSION]", "the host ended the network game (message 173) mode={} frame={} {}",
                         MultiplayerModeName(), lockstep::LogicalTick(base, Layout()), TrafficText());
  original(ctx, base);
}

// (socket, backlog)
void hooks::SockListen(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  t_last_error = 0;
  const uint32_t handle = ctx.r3.u32;
  if (!Owns(handle)) {
    original(ctx, base);
    return;
  }
  uint32_t error = 0;
  {
    auto lock = SocketsLock();
    error = Sockets().Listen(handle);
  }
  ctx.r3.u64 = error ? Fail(error) : 0;
}

// (socket, sockaddr*, int*)
void hooks::SockAccept(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  t_last_error = 0;
  const uint32_t handle = ctx.r3.u32;
  if (!Owns(handle)) {
    original(ctx, base);
    return;
  }
  PumpSockets();
  const std::vector<np::NetRoute> routes = Routes();
  uint32_t error = 0;
  std::optional<np::GuestSockets::Accepted> accepted;
  {
    auto lock = SocketsLock();
    accepted = Sockets().Accept(handle, routes, error);
  }
  if (!accepted) {
    ctx.r3.u64 = Fail(error ? error : np::kWsaWouldBlock);
    return;
  }
  WriteSockaddr(base, ctx.r4.u32, ctx.r5.u32, accepted->address, accepted->port);
  CRACKDOWN_ONLINE_LOG("[XNET]", "accepted handle={:08X} from={:08X}:{}", accepted->handle, accepted->address,
                       accepted->port);
  ctx.r3.u64 = accepted->handle;
}

// (socket, buffer, length, flags)
void hooks::SockSend(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  t_last_error = 0;
  const uint32_t handle = ctx.r3.u32;
  if (!Owns(handle)) {
    original(ctx, base);
    return;
  }
  const std::vector<np::NetRoute> routes = Routes();
  uint32_t error = 0;
  int64_t sent = 0;
  {
    auto lock = SocketsLock();
    sent = Sockets().Send(handle, Host(base, ctx.r4.u32), ctx.r5.u32, routes, Link(), error);
  }
  TraceTransfer(handle, true, Host(base, ctx.r4.u32), sent);
  PumpSockets();
  ctx.r3.u64 = sent < 0 ? Fail(error) : uint32_t(sent);
}

// (socket, buffer, length, flags, sockaddr*, length)
void hooks::SockSendTo(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  t_last_error = 0;
  const uint32_t handle = ctx.r3.u32;
  if (!Owns(handle)) {
    original(ctx, base);
    return;
  }
  const uint32_t to = ctx.r7.u32;
  const std::vector<np::NetRoute> routes = Routes();
  uint32_t error = 0;
  int64_t sent = 0;
  {
    auto lock = SocketsLock();
    if (to) {
      sent = Sockets().SendTo(handle, LoadBE32(Host(base, to), 4), LoadBE16(Host(base, to), 2), Host(base, ctx.r4.u32),
                              ctx.r5.u32, routes, Link(), error);
    } else {
      sent = Sockets().Send(handle, Host(base, ctx.r4.u32), ctx.r5.u32, routes, Link(), error);
    }
  }
  TraceTransfer(handle, true, Host(base, ctx.r4.u32), sent);
  PumpSockets();
  ctx.r3.u64 = sent < 0 ? Fail(error) : uint32_t(sent);
}

// (socket, buffer, length, flags)
void hooks::SockRecv(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  t_last_error = 0;
  const uint32_t handle = ctx.r3.u32;
  if (!Owns(handle)) {
    original(ctx, base);
    return;
  }
  PumpSockets();
  uint32_t error = 0;
  int64_t received = 0;
  {
    auto lock = SocketsLock();
    received = Sockets().Recv(handle, Host(base, ctx.r4.u32), ctx.r5.u32, error);
  }
  TraceTransfer(handle, false, Host(base, ctx.r4.u32), received);
  ctx.r3.u64 = received < 0 ? Fail(error) : uint32_t(received);
}

// (socket, buffer, length, flags, sockaddr* from, int* fromlen): the sixth argument is r8, and r9 holds whatever the
// caller left in it.
void hooks::SockRecvFrom(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  t_last_error = 0;
  const uint32_t handle = ctx.r3.u32;
  if (!Owns(handle)) {
    original(ctx, base);
    return;
  }
  const uint32_t buffer = ctx.r4.u32;
  const uint32_t length = ctx.r5.u32;
  const uint32_t from_name = ctx.r7.u32;
  const uint32_t from_length = ctx.r8.u32;
  if (!RecvFromArgumentsValid(guest::CheckedMemory::ForGuestThread(), buffer, length, from_name, from_length)) {
    ctx.r3.u64 = Fail(kWsaFault);
    return;
  }
  PumpSockets();
  uint32_t error = 0;
  int64_t received = 0;
  np::GuestSockets::Received from;
  {
    auto lock = SocketsLock();
    received = Sockets().Recv(handle, Host(base, buffer), length, error, &from);
  }
  if (received < 0) {
    ctx.r3.u64 = Fail(error);
    return;
  }
  TraceTransfer(handle, false, Host(base, buffer), received);
  if (from_name) WriteSockaddr(base, from_name, from_length, from.address, from.port);
  ctx.r3.u64 = uint32_t(received);
}

// (socket, event, network events)
void hooks::SockEventSelect(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  t_last_error = 0;
  const uint32_t handle = ctx.r3.u32;
  if (!Owns(handle)) {
    original(ctx, base);
    return;
  }
  np::EventLevel level;
  {
    auto lock = SocketsLock();
    level = Sockets().EventSelect(handle, ctx.r4.u32, ctx.r5.u32);
  }
  SetGuestEvent(level.event, level.signaled);
  ctx.r3.u64 = 0;
}

void hooks::SockLastError(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  if (t_last_error) {
    ctx.r3.u64 = t_last_error;
    return;
  }
  original(ctx, base);
}

// (count, events, wait all, milliseconds, alertable). Data for the taken-over sockets arrives only when something
// pumps, which a thread blocked in one long wait would never do; the wait is cut into short slices instead.
void hooks::SockWaitForEvents(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  if (!SessionSocketsOpen()) {
    original(ctx, base);
    return;
  }
  WaitForEventsInSlices(ctx, [] { PumpSockets(); }, [&] { original(ctx, base); });
}

namespace {

constexpr uint32_t kFdSetMaxHandles = 64;

std::vector<uint32_t> FdHandles(uint8_t* base, uint32_t set) {
  std::vector<uint32_t> handles;
  if (!set) return handles;
  const uint32_t count = std::min(LoadBE32(Host(base, set), 0), kFdSetMaxHandles);
  for (uint32_t i = 0; i < count; ++i) handles.push_back(LoadBE32(Host(base, set), 4 + i * 4));
  return handles;
}

void StoreFdHandles(uint8_t* base, uint32_t set, const std::vector<uint32_t>& handles) {
  if (!set) return;
  StoreBE32(Host(base, set), 0, uint32_t(handles.size()));
  for (size_t i = 0; i < handles.size(); ++i) StoreBE32(Host(base, set), 4 + i * 4, handles[i]);
}

// A guest timeval that stays zero, for polling the real select when the caller passed no timeout.
uint32_t PollTimeoutScratch() {
  static const uint32_t address = [] {
    rex::kernel::TitleRuntime* runtime = REX_RUNTIME();
    return runtime ? runtime->GetGuestHeap().SystemHeapAlloc(8) : 0u;
  }();
  return address;
}

}  // namespace

// (nfds, read, write, except, timeval*): taken-over sockets are answered from GuestSockets, real ones by the
// original select, polled without waiting.
void hooks::SockSelect(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  t_last_error = 0;
  const uint32_t read_set = ctx.r4.u32;
  const uint32_t write_set = ctx.r5.u32;
  const uint32_t except_set = ctx.r6.u32;
  const uint32_t timeout_pointer = ctx.r7.u32;
  const FdSets requested{FdHandles(base, read_set), FdHandles(base, write_set), FdHandles(base, except_set)};
  const auto owned = [](uint32_t handle) { return Owns(handle); };
  const bool any_ours = std::any_of(requested.read.begin(), requested.read.end(), owned) ||
                        std::any_of(requested.write.begin(), requested.write.end(), owned) ||
                        std::any_of(requested.except.begin(), requested.except.end(), owned);
  const uint32_t zero_timeout = timeout_pointer ? timeout_pointer : PollTimeoutScratch();
  if (!any_ours || !zero_timeout) {
    original(ctx, base);
    return;
  }
  SelectTimeout timeout;
  if (!timeout_pointer) {
    timeout.infinite = true;
  } else {
    timeout.milliseconds = LoadBE32(Host(base, timeout_pointer), 0) * 1000 + LoadBE32(Host(base, timeout_pointer), 4) / 1000;
  }
  const PPCContext saved = ctx;
  uint8_t saved_timeout[8] = {};
  std::memcpy(saved_timeout, Host(base, zero_timeout), sizeof saved_timeout);
  const auto real_select = [&](FdSets& sets) {
    StoreFdHandles(base, read_set, sets.read);
    StoreFdHandles(base, write_set, sets.write);
    StoreFdHandles(base, except_set, sets.except);
    std::memset(Host(base, zero_timeout), 0, sizeof saved_timeout);
    ctx = saved;
    ctx.r7.u64 = zero_timeout;
    original(ctx, base);
    const int ready = ctx.r3.s32;
    sets = {FdHandles(base, read_set), FdHandles(base, write_set), FdHandles(base, except_set)};
    return ready;
  };
  const auto ready = [](uint32_t handle) {
    auto lock = SocketsLock();
    const np::Readiness r = Sockets().Ready(handle);
    return ShimReadiness{r.readable, r.writable, r.except};
  };
  const auto now = [] {
    return uint32_t(std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now().time_since_epoch())
                        .count());
  };
  const auto pause = [] {
    PumpSockets();
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  };
  PumpSockets();
  const SelectOutcome outcome = SelectMixed(requested, owned, ready, real_select, timeout, now, pause);
  std::memcpy(Host(base, zero_timeout), saved_timeout, sizeof saved_timeout);
  ctx = saved;
  StoreFdHandles(base, read_set, outcome.ready.read);
  StoreFdHandles(base, write_set, outcome.ready.write);
  StoreFdHandles(base, except_set, outcome.ready.except);
  ctx.r3.u64 = uint32_t(outcome.count);
}

}  // namespace crackdown

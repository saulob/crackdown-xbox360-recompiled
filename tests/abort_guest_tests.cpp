// The game's own network-game abort (tests/guest/abort_*.guest): the host's abort routine, the message 173 it sends
// and the other player's handler that turns it into network error 0. The send, sleep and signal calls are stand-ins.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "be_bytes.h"
#include "check.h"
#include "guest/guest_world.h"

using namespace crackdown;
using namespace guest_test;

namespace {

constexpr uint32_t kSender = 196;
constexpr uint32_t kAborted = 757;
constexpr uint32_t kSenderId = 48;
constexpr uint32_t kSenderRole = 68;
constexpr uint32_t kSenderBytes = 4;
constexpr uint32_t kHostConnection = 812;
constexpr uint32_t kLanSignal = 128;
constexpr uint32_t kSessionState = 1240;
constexpr uint32_t kHostLeft = 319;
constexpr uint32_t kAbortMessage = 173;

struct Sent {
  bool broadcast = false;
  std::vector<uint8_t> bytes;
};

struct World {
  uint8_t* base = nullptr;
  uint32_t next = kHeap;
  uint32_t network = 0;
  uint32_t sender = 0;
  uint32_t session = 0;
  uint32_t lan = 0;
  std::vector<Sent> sent;
  std::vector<uint32_t> sleeps;
  std::vector<uint32_t> errors;
  uint32_t signals = 0;

  uint8_t* At(uint32_t address) const { return base + address; }
  uint32_t Load(uint32_t address) const { return LoadBE32(At(address), 0); }
  void Store(uint32_t address, uint32_t value) const { StoreBE32(At(address), 0, value); }
  uint32_t Allocate(uint32_t bytes) {
    const uint32_t block = next;
    next += (bytes + 127) & ~127u;
    std::memset(At(block), 0, bytes);
    return block;
  }
};

World g;

// A running network game: role 1 is the host, 0 a joined player.
void Reset(uint32_t role, bool running = true) {
  std::memset(g.At(kHeap), 0, kHeapBytes);
  std::memset(g.At(kImage), 0, kImageBytes);
  uint8_t* const base = g.base;
  g = World{};
  g.base = base;
  g.network = g.Allocate(0x800);
  g.sender = g.Allocate(0x100);
  g.session = g.Allocate(0x400);
  g.lan = g.Allocate(0x200);
  g.Store(kNetworkGlobal, g.network);
  g.Store(g.network + kSender, g.sender);
  g.Store(g.sender + kSenderId, 0x1234);
  g.Store(g.sender + kSenderRole, role);
  g.Store(kNetworkRunning, running ? 1 : 0);
  g.Store(kSessionGlobal, g.session);
  g.Store(kLanManagerGlobal, g.lan);
  g.Store(g.lan + kLanSignal, 0x5A);
}

void Abort() {
  PPCContext ctx = Registers(0);
  host_abort(ctx, g.base);
}

uint32_t Receive(uint32_t network, bool host_left) {
  const uint32_t state = g.Allocate(0x200);
  g.Store(network + kSessionState, state);
  *g.At(state + kHostLeft) = host_left ? 1 : 0;
  const uint32_t message = g.Allocate(0x100);
  g.Store(message + 64, network);
  const uint32_t handler = g.Allocate(0x10);
  PPCContext ctx = Registers(handler, message);
  abort_received(ctx, g.base);
  return g.Load(handler);
}

void TestHostAbortBroadcastsOnce() {
  std::printf("the host's abort broadcasts one 5-byte message 173, waits 30 ms and marks the game aborted\n");
  Reset(1);
  Abort();
  CHECK(g.sent.size() == 1 && g.sent[0].broadcast && g.sent[0].bytes.size() == 5);
  CHECK(g.sent[0].bytes[0] == kAbortMessage);
  CHECK(g.sleeps == std::vector<uint32_t>{30});
  CHECK(g.signals == 1 && g.Load(g.lan + kLanSignal) == 0);
  CHECK(*g.At(g.network + kAborted) == 1);
  CHECK(g.Load(g.sender + kSenderBytes) == 5);
}

void TestJoinedPlayerAbortGoesToTheHost() {
  std::printf("a joined player's abort goes to the host's connection, and nowhere without one\n");
  Reset(0);
  const uint32_t connection = g.Allocate(0x100);
  g.Store(g.session + kHostConnection, connection);
  Abort();
  CHECK(g.sent.size() == 1 && !g.sent[0].broadcast && g.sent[0].bytes[0] == kAbortMessage);
  Reset(0);
  Abort();
  CHECK(g.sent.empty() && *g.At(g.network + kAborted) == 1);
}

void TestAbortWithoutANetworkGameSendsNothing() {
  std::printf("without a running network game the abort sends nothing and only marks the game aborted\n");
  Reset(1, false);
  Abort();
  CHECK(g.sent.empty() && g.sleeps.empty() && g.signals == 0 && *g.At(g.network + kAborted) == 1);
  Reset(1);
  g.Store(g.network + kSender, 0);
  Abort();
  CHECK(g.sent.empty() && g.sleeps.size() == 1 && *g.At(g.network + kAborted) == 1);
}

void TestMessage173IsNetworkErrorZero() {
  std::printf("message 173 is network error 0 on the other player, 1 once the host has left\n");
  Reset(0);
  CHECK(Receive(g.network, false) == 1);
  CHECK(g.errors == std::vector<uint32_t>{0});
  Receive(g.network, true);
  CHECK(g.errors == (std::vector<uint32_t>{0, 1}));
}

// Attempt 1 of logs 136/137: the host's abort reaches the joined player, which raises error 0 and nothing else.
void TestHostAbortReachesTheJoinedPlayer() {
  std::printf("the host's abort, delivered to the joined player, raises exactly one error 0\n");
  Reset(1);
  Abort();
  CHECK(g.sent.size() == 1 && g.sent[0].bytes[0] == kAbortMessage);
  const uint32_t guest_network = g.Allocate(0x800);
  Receive(guest_network, false);
  CHECK(g.errors == std::vector<uint32_t>{0});
  CHECK(*g.At(guest_network + kAborted) == 0);
}

}  // namespace

void GuestIndirectCall(PPCContext&, u8*, u32 target) {
  std::printf("unexpected indirect call to %08X\n", target);
  std::exit(1);
}

void GuestUnexpected(const char* symbol) {
  std::printf("unexpected guest call %s\n", symbol);
  std::exit(1);
}

REX_EXTERN(guest_sleep) { g.sleeps.push_back(ctx.r3.u32); }
REX_EXTERN(lan_signal) { ++g.signals; }
REX_EXTERN(broadcast) {
  g.sent.push_back({true, std::vector<uint8_t>(g.At(ctx.r7.u32), g.At(ctx.r7.u32) + ctx.r8.u32)});
}
REX_EXTERN(send_to_host) {
  g.sent.push_back({false, std::vector<uint8_t>(g.At(ctx.r8.u32), g.At(ctx.r8.u32) + ctx.r9.u32)});
}
REX_EXTERN(network_error) { g.errors.push_back(ctx.r4.u32); }

int main() {
  g.base = ReserveGuestMemory();
  if (!g.base) return 1;
  TestHostAbortBroadcastsOnce();
  TestJoinedPlayerAbortGoesToTheHost();
  TestAbortWithoutANetworkGameSendsNothing();
  TestMessage173IsNetworkErrorZero();
  TestHostAbortReachesTheJoinedPlayer();
  return check::Finish(kTitleUpdate6 ? "abort_guest_tu6_tests" : "abort_guest_base_tests");
}

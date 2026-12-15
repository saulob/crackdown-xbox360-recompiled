// Leaving a co-op game whose network failed (tests/guest/exit_*.guest): the game's own gate, error raise, message
// 173, error dialog OK, quit flow, screen pop and abort, driven frame by frame as the main loop drives them. The world
// update, the pump, the lockstep wait and the network tick's teardown are stand-ins.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "check.h"
#include "guest/guest_world.h"
#include "session_exit.h"

using namespace crackdown;
using namespace guest_test;

namespace {

constexpr uint32_t kScreen = 12;          // screen stack
constexpr uint32_t kScreenState = 120;    // network screen
constexpr uint32_t kVtableLeave = 36;
constexpr uint32_t kGameplayState = 12;
constexpr uint32_t kQuitPending = 4;      // quit flow
constexpr double kFrame = 1.0 / 60.0;

struct World {
  uint8_t* base = nullptr;
  uint32_t next = kHeap;
  uint32_t manager = 0, network = 0, session = 0, timing = 0, stack = 0, dialog = 0, flow = 0, flow_state = 0;
  uint32_t scratch = 0;
  bool peer = true;
  uint32_t world_ticks = 0, menus = 0, teardowns = 0, aborts_seen = 0;
  std::vector<uint32_t> errors;
  double now = 0.0;
  SessionExit exit;
  std::vector<SessionExit::Step> steps;

  uint8_t* At(uint32_t address) const { return base + address; }
  uint32_t Load(uint32_t address) const { return LoadBE32(At(address), 0); }
  void Store(uint32_t address, uint32_t value) const { StoreBE32(At(address), 0, value); }
  uint8_t Byte(uint32_t address) const { return *At(address); }
  uint32_t Allocate(uint32_t bytes) {
    const uint32_t block = next;
    next += (bytes + 127) & ~127u;
    std::memset(At(block), 0, bytes);
    return block;
  }
};

World g;

const GuestLayout& Build() {
  return LayoutFor(kTitleUpdate6 ? content::GuestBuild::kTitleUpdate6 : content::GuestBuild::kBase);
}

// A co-op game in play: both players ready and the network screen current.
void StartSession(bool in_game) {
  const GuestLayout& layout = Build();
  g.manager = g.Allocate(0x800);
  g.network = g.Allocate(0x400);
  g.session = g.Allocate(0x100);
  g.timing = g.Allocate(0x100);
  g.stack = g.Allocate(0x100);
  g.dialog = g.Allocate(0x300);
  g.flow = g.Allocate(0x100);
  g.flow_state = g.Allocate(0x100);
  g.scratch = g.Allocate(0x800);
  const uint32_t screen = g.Allocate(0x200);
  const uint32_t vtable = g.Allocate(0x80);
  g.Store(vtable + kVtableLeave, kScreenLeaveTarget);
  g.Store(screen, vtable);
  g.Store(screen + kScreenState, kGameplayState);
  g.Store(g.stack + kScreen, screen);
  g.Store(layout.network_manager, g.manager);
  g.Store(layout.network_session, g.network);
  g.Store(layout.coop_session, g.session);
  g.Store(layout.timing_object, g.timing);
  g.Store(layout.player_controller, in_game ? g.scratch : 0);
  g.Store(kNetworkRunning, 1);
  g.peer = true;
}

void Reset(bool in_game = true) {
  std::memset(g.At(kHeap), 0, kHeapBytes);
  std::memset(g.At(kImage), 0, kImageBytes);
  uint8_t* const base = g.base;
  g = World{};
  g.base = base;
  StartSession(in_game);
}

// One main-loop frame: the session exit check, then the simulation update.
void Frame(bool with_exit = true) {
  PPCContext ctx = Registers(0);
  if (with_exit) {
    static const hooks::GuestCalls calls = [] {
      hooks::GuestCalls c{};
      c.network_error_dialog = &error_dialog;
      c.accept_network_error = &accept_error;
      c.leave_network_game = &leave_to_menu;
      return c;
    }();
    const SessionExit::Step step = g.exit.Run(ctx, g.base, Build(), calls, g.now);
    if (step != SessionExit::Step::kNone) g.steps.push_back(step);
  }
  g.now += kFrame;
  PPCContext update = Registers(0);
  update.f1.f64 = kFrame;
  simulation_update(update, g.base);
}

void Frames(double seconds, bool with_exit = true) {
  for (int i = 0; i < int(seconds / kFrame); ++i) Frame(with_exit);
}

bool Held() { return lockstep::Suspended(g.base, Build()); }
bool Coop() { return lockstep::Active(g.base, Build()); }

// The other player's abort arrives: message 173.
void ReceiveAbort() {
  const uint32_t state = g.Allocate(0x200);
  g.Store(g.manager + 1240, state);
  const uint32_t message = g.Allocate(0x100);
  g.Store(message + 64, g.manager);
  const uint32_t handler = g.Allocate(0x10);
  PPCContext ctx = Registers(handler, message);
  abort_received(ctx, g.base);
  g.peer = false;
}

void TestAHealthyGameIsLeftAlone() {
  std::printf("a game with its peer runs every tick and is never left\n");
  Reset();
  Frames(30.0);
  CHECK(!Held() && Coop() && g.errors.empty() && g.steps.empty() && g.world_ticks > 0);
}

// Logs 138/139: error 0 from message 173, error 3 from every held frame, and nothing that ends the session.
void TestWithoutTheExitTheGameHangs() {
  std::printf("without the exit, the host's abort leaves the other player held for good\n");
  Reset();
  ReceiveAbort();
  const uint32_t ticks = g.world_ticks;
  Frames(60.0, false);
  CHECK(Held() && Coop() && g.world_ticks == ticks && g.teardowns == 0 && g.menus == 0);
  CHECK(g.Byte(g.manager + SessionExit::kNetworkLeavingOffset) == 0);
  CHECK(g.errors.size() > 2 && g.errors[0] == 0 && g.errors[1] == 3 && g.errors.back() == 3);
}

void CheckLeft() {
  CHECK(!Coop() && g.teardowns == 1 && g.menus == 1 && g.aborts_seen == 1);
  CHECK(g.Load(g.stack + kScreen) == 0);
}

void TestTheHostsAbortLeavesTheGame(bool in_game) {
  std::printf("the host's abort ends the session through the game's own %s\n",
              in_game ? "quit flow" : "leave to the main menu");
  Reset(in_game);
  Frames(1.0);
  ReceiveAbort();
  Frames(SessionExit::kGraceSeconds - 0.1);
  CHECK(Held() && Coop() && g.steps.empty());
  Frames(0.5);
  CHECK(g.steps == std::vector<SessionExit::Step>{SessionExit::Step::kAccept});
  CheckLeft();
  const size_t errors = g.errors.size();
  Frames(30.0);
  CHECK(!Held() && g.steps.size() == 1 && g.teardowns == 1 && g.menus == 1 && g.errors.size() == errors);
}

// The net thread marks the session failed when the connection drops; no message and no raised error.
void TestALostConnectionLeavesTheGame() {
  std::printf("a lost connection or a vanished peer ends the session the same way\n");
  Reset();
  *g.At(g.network + SessionExit::kNetworkFailedOffset) = 1;
  g.peer = false;
  Frames(3.0);
  CheckLeft();
}

void TestASlowPeerIsWaitedFor() {
  std::printf("a held game whose network has not failed keeps waiting\n");
  Reset();
  g.peer = false;
  Frames(60.0);
  CHECK(Held() && Coop() && g.steps.empty());
  g.peer = true;
  Frames(1.0);
  CHECK(!Held() && g.steps.empty());
}

void TestADialogOnScreenIsLeftToThePlayer() {
  std::printf("a dialog on screen is not answered for the player\n");
  Reset();
  g.Store(g.dialog + SessionExit::kDialogStateOffset, SessionExit::kDialogShown);
  ReceiveAbort();
  Frames(30.0);
  CHECK(Coop() && g.steps.empty());
  g.Store(g.dialog + SessionExit::kDialogStateOffset, 1);
  Frames(0.2);
  CheckLeft();
}

void TestAPlayersOwnQuitIsNotRepeated() {
  std::printf("a game already leaving on its own is not left twice\n");
  Reset();
  PPCContext ctx = Registers(0);
  host_abort(ctx, g.base);
  *g.At(g.network + SessionExit::kNetworkFailedOffset) = 1;
  g.peer = false;
  Frames(5.0);
  CHECK(!Coop() && g.teardowns == 1 && g.steps.empty() && g.menus == 0);
}

void TestAStalledQuitFallsBackToTheMenu() {
  std::printf("a quit flow that does not finish is followed by the leave to the main menu\n");
  Reset();
  *g.At(g.flow + kQuitPending) = 1;  // the flow ignores a second request
  ReceiveAbort();
  Frames(3.0);
  CHECK(Coop() && g.steps == std::vector<SessionExit::Step>{SessionExit::Step::kAccept});
  Frames(SessionExit::kFallbackSeconds);
  CHECK((g.steps == std::vector<SessionExit::Step>{SessionExit::Step::kAccept, SessionExit::Step::kLeave}));
  CheckLeft();
  Frames(30.0);
  CHECK(g.steps.size() == 2 && g.menus == 1);
}

void TestDuplicateAndConsecutiveSessions() {
  std::printf("repeated messages end one session once, and the next session is left again\n");
  Reset();
  for (int round = 0; round < 3; ++round) {
    if (round) StartSession(round % 2 == 0);
    Frames(1.0);
    CHECK(Coop() && !Held());
    ReceiveAbort();
    ReceiveAbort();
    Frames(3.0);
    CHECK(!Coop() && !Held());
    CHECK(g.teardowns == uint32_t(round + 1) && g.steps.size() == size_t(round + 1));
  }
}

}  // namespace

void GuestIndirectCall(PPCContext& ctx, u8* base, u32 target) {
  if (target != kScreenLeaveTarget) {
    std::printf("unexpected indirect call to %08X\n", target);
    std::exit(1);
  }
  ++g.aborts_seen;
  screen_leave(ctx, base);
}

void GuestUnexpected(const char* symbol) {
  std::printf("unexpected guest call %s\n", symbol);
  std::exit(1);
}

// Once the session has failed every pump fails.
REX_EXTERN(pump_network) {
  const uint32_t network = g.Load(Build().network_session);
  g.Store(ctx.r3.u32, network && g.Byte(network + SessionExit::kNetworkFailedOffset) ? 0xFFFFFFFF : 0);
  const uint32_t result = ctx.r3.u32;
  if (static_cast<int32_t>(g.Load(result)) < 0) g.errors.push_back(3);
}
REX_EXTERN(lockstep_ready) { ctx.r3.u64 = g.peer ? 1 : 0; }
// The title's own teardown once its manager is marked as leaving.
REX_EXTERN(network_tick) {
  const GuestLayout& layout = Build();
  const uint32_t manager = g.Load(layout.network_manager);
  if (!manager || !g.Byte(manager + SessionExit::kNetworkLeavingOffset) || !g.Load(layout.coop_session)) return;
  g.Store(layout.coop_session, 0);
  g.Store(layout.network_session, 0);
  g.Store(kNetworkRunning, 0);
  ++g.teardowns;
}
REX_EXTERN(error_dialog) { ctx.r3.u64 = g.dialog; }
REX_EXTERN(dialog_pending) {
  if (ctx.r4.u32 == 0) g.errors.push_back(0);
}
REX_EXTERN(screen_stack) { ctx.r3.u64 = g.stack; }
REX_EXTERN(screen_release) {}
REX_EXTERN(main_menu_object) { ctx.r3.u64 = g.scratch; }
REX_EXTERN(open_main_menu) { ++g.menus; }
REX_EXTERN(flow_singleton) { ctx.r3.u64 = g.flow; }
REX_EXTERN(flow_state) { ctx.r3.u64 = g.flow_state; }
REX_EXTERN(profile_object) { ctx.r3.u64 = g.scratch; }
REX_EXTERN(storage_object) { ctx.r3.u64 = g.scratch; }
REX_EXTERN(storage_ready) { ctx.r3.u64 = 0; }
REX_EXTERN(session_object) { ctx.r3.u64 = g.scratch; }
REX_EXTERN(sleep_ms) {}
REX_EXTERN(quit_stop_audio) {}
REX_EXTERN(quit_fade) {}
REX_EXTERN(world_1) {}
REX_EXTERN(world_2) {}
REX_EXTERN(world_3) {}
REX_EXTERN(world_4) {}
REX_EXTERN(ui_manager) { ctx.r3.u64 = g.scratch; }
REX_EXTERN(world_5) { ++g.world_ticks; }
REX_EXTERN(world_6) { ++g.world_ticks; }
REX_EXTERN(world_7) {}
REX_EXTERN(world_8) {}
REX_EXTERN(world_9) {}
REX_EXTERN(gate_tail) {}
#if defined(gate_tail_2)
REX_EXTERN(gate_tail_2) {}
REX_EXTERN(gate_tail_3) {}
#endif

int main() {
  g.base = ReserveGuestMemory();
  if (!g.base) return 1;
  TestAHealthyGameIsLeftAlone();
  TestWithoutTheExitTheGameHangs();
  TestTheHostsAbortLeavesTheGame(true);
  TestTheHostsAbortLeavesTheGame(false);
  TestALostConnectionLeavesTheGame();
  TestASlowPeerIsWaitedFor();
  TestADialogOnScreenIsLeftToThePlayer();
  TestAPlayersOwnQuitIsNotRepeated();
  TestAStalledQuitFallsBackToTheMenu();
  TestDuplicateAndConsecutiveSessions();
  return check::Finish(kTitleUpdate6 ? "session_exit_guest_tu6_tests" : "session_exit_guest_base_tests");
}

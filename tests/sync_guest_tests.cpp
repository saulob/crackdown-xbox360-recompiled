// Two peers run the game's own co-op lockstep (input send and receive, readiness, the frame gate and the timing update)
// through the production timing hook, exchanging the messages the game sends.
// The functions named `host` in tests/guest/sync_*.guest are stand-ins.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <vector>

#include "be_bytes.h"
#include "check.h"
#include "guest/guest_world.h"
#include "lockstep_monitor.h"
#include "lockstep_timing.h"

using namespace crackdown;
using namespace guest_test;

namespace {

constexpr uint32_t kPeerBytes = 0x4000;
constexpr uint32_t kShared = kHeap + 0x20000;
constexpr uint32_t kProviderBlock = kShared;
constexpr uint32_t kSettings = kShared + 0x200;
constexpr uint32_t kIgnoredTable = kShared + 0x600;
constexpr uint32_t kMessage = kShared + 0x1000;
constexpr uint32_t kInputManager = kHeap + 0x30000;
constexpr uint32_t kBlocks = kHeap + 0x100000;
constexpr uint32_t kIgnoredCall = 0x20;
constexpr uint32_t kTimeoutError = 2;
constexpr uint32_t kFrameMs = 33;

const GuestLayout& kLayout = kTitleUpdate6 ? kLayoutTitleUpdate6 : kLayoutBase;

using Message = std::vector<uint8_t>;

struct Peer {
  bool host = false;
  uint32_t memory = 0;
  uint32_t sync = 0;
  uint32_t timing = 0;
  double fraction = 0.0;
  std::deque<Message> inbox;
  std::vector<uint32_t> errors;

  uint32_t network() const { return memory + 0x100; }
  uint32_t level() const { return memory + 0x500; }
  uint32_t session() const { return memory + 0x800; }
  uint32_t role() const { return memory + 0xC00; }
  uint32_t node(uint32_t i) const { return memory + 0xD00 + i * 0x20; }
  uint32_t member(uint32_t i) const { return memory + 0xE00 + i * 0x80; }
};

struct World {
  uint8_t* base = nullptr;
  uint32_t now = 1000;
  uint32_t next_block = kBlocks;
  Peer peers[2];
  Peer* current = nullptr;
  // What a peer's game sends while it is the current one.
  std::vector<Message> sent;

  uint8_t* At(uint32_t address) const { return base + address; }
  uint32_t Load(uint32_t address) const { return LoadBE32(At(address), 0); }
  void Store(uint32_t address, uint32_t value) const { StoreBE32(At(address), 0, value); }
  uint32_t Allocate(uint32_t bytes) {
    const uint32_t block = next_block;
    next_block += (bytes + 31) & ~15u;
    CHECK(next_block < kHeap + kHeapBytes);
    std::memset(At(block), 0, bytes);
    return block;
  }
};

World g;

uint32_t HostId() { return kShared + 0x800; }
uint32_t GuestId() { return kShared + 0x900; }

void Become(Peer& peer) {
  g.current = &peer;
  g.Store(kLayout.coop_session, peer.sync);
  g.Store(kLayout.timing_object, peer.timing);
  g.Store(kLayout.player_controller, peer.host ? HostId() : GuestId());
  g.Store(kSessionGlobal, peer.session());
  g.Store(kNetworkGlobal, peer.network());
  g.Store(kLevelGlobal, peer.level());
}

uint32_t Frame(const Peer& peer) { return g.Load(peer.timing + lockstep::kLogicalTickOffset); }

// A session of two ready members, with the sync object built and set up by the game.
void StartSession() {
  g.next_block = kBlocks;
  std::memset(g.At(kHeap), 0, kHeapBytes);
  g.Store(kInputManagerGlobal, kInputManager);
  g.Store(kIgnoredTable + 76, kIgnoredCall);
  g.Store(kInputManager + 15400, kIgnoredTable);
  g.Store(kInputManager + 17332, kIgnoredTable);
  for (uint32_t i = 0; i < 2; ++i) {
    Peer& peer = g.peers[i];
    peer = Peer{};
    peer.host = i == 0;
    peer.memory = kHeap + 0x1000 + i * kPeerBytes;
    peer.timing = g.Allocate(64);
    *g.At(peer.timing + lockstep::kFixedStepOffset) = 1;
    *g.At(peer.level() + 469) = 1;
    *g.At(peer.session() + 8) = peer.host ? 1 : 0;
    g.Store(peer.session() + 700, peer.node(0));
    g.Store(peer.session() + 808, peer.role());
    *g.At(peer.role() + 80) = peer.host ? 0 : 1;
    for (uint32_t m = 0; m < 2; ++m) {
      g.Store(peer.node(m) + 4, m == 0 ? peer.node(1) : 0);
      g.Store(peer.node(m) + 12, peer.member(m));
      *g.At(peer.member(m) + 83) = 1;
    }
    Become(peer);
    peer.sync = g.Allocate(kSyncBytes);
    PPCContext ctx = Registers(peer.sync);
    sync_construct(ctx, g.base);
    g.Store(kLayout.coop_session, peer.sync);
    ctx = Registers(peer.sync);
    sync_setup(ctx, g.base);
    g.Store(peer.sync + 124, HostId());
    g.Store(peer.sync + 128, GuestId());
  }
}

struct FrameRateCase {
  // Whether the port knows it is in co-op, and so keeps the shipped timing.
  bool lockstep_aware;
  // Whether the player chose a rate above 30.
  bool high_rate;
  // The frame's length in the game's 1/30 s steps, as the port measures it.
  double (*steps)(uint32_t turn);
};

// One main-loop frame of one peer, with the port's frame pacing around the game's functions.
void RunFrame(Peer& peer, const FrameRateCase& rate, uint32_t turn) {
  Become(peer);
  while (!peer.inbox.empty()) {
    const Message message = peer.inbox.front();
    peer.inbox.pop_front();
    std::memcpy(g.At(kMessage), message.data(), message.size());
    PPCContext ctx = Registers(0, kMessage);
    sync_receive(ctx, g.base);
  }
  GuestLayout seen = kLayout;
  // A layout whose session global is empty is the hook as it was before it knew about co-op.
  if (!rate.lockstep_aware) seen.coop_session = kShared + 0xA00;
  const bool coop = lockstep::Active(g.base, seen);
  if (rate.high_rate && !coop) *g.At(peer.timing + lockstep::kFixedStepOffset) = 0;
  if (rate.high_rate && coop) lockstep::RestoreShippedTiming(g.base, seen);
  *g.At(peer.timing + lockstep::kSuspendedOffset) = 0;
  PPCContext gate = Registers(0);
  sync_gate(gate, g.base);
  lockstep::UpdateLogicalTick(g.base, seen, rate.steps(turn), peer.fraction, [&] {
    PPCContext ctx = Registers(0);
    timing_update(ctx, g.base);
  });
}

// Both peers, each receiving what the other sent in its last frame. Returns the frames run until an error.
uint32_t Run(const FrameRateCase& rate, uint32_t turns, bool deliver_guest = true) {
  for (uint32_t turn = 0; turn < turns; ++turn) {
    for (uint32_t i = 0; i < 2; ++i) {
      g.sent.clear();
      RunFrame(g.peers[i], rate, turn);
      if (i == 1 && !deliver_guest) continue;
      for (Message& message : g.sent) g.peers[1 - i].inbox.push_back(std::move(message));
    }
    g.now += kFrameMs;
    if (!g.peers[0].errors.empty() || !g.peers[1].errors.empty()) return turn;
  }
  return turns;
}

double OnTime30(uint32_t) { return 1.0; }
double OnTime60(uint32_t) { return 0.5; }
double OnTime120(uint32_t) { return 0.25; }
// A slow frame every second, as loading and heavy scenes produce.
double SlowFrames30(uint32_t turn) { return turn % 30 == 29 ? 3.0 : 1.0; }
double SlowFrames60(uint32_t turn) { return turn % 30 == 29 ? 3.0 : 0.5; }

void CheckRunsInStep(const FrameRateCase& rate, const char* name) {
  constexpr uint32_t kTurns = 1800;
  StartSession();
  const uint32_t turns = Run(rate, kTurns);
  const uint32_t host = Frame(g.peers[0]);
  const uint32_t guest = Frame(g.peers[1]);
  std::printf("%s: %u turns, host frame %u, guest frame %u, errors %zu/%zu\n", name, turns, host, guest,
              g.peers[0].errors.size(), g.peers[1].errors.size());
  CHECK(turns == kTurns);
  CHECK(host > kTurns / 2 && guest > kTurns / 2);
}

void CheckStalls(const FrameRateCase& rate, const char* name) {
  StartSession();
  const uint32_t turns = Run(rate, 3000);
  std::printf("%s: error after %u turns at host frame %u, guest frame %u\n", name, turns, Frame(g.peers[0]),
              Frame(g.peers[1]));
  CHECK(turns < 3000);
  for (const Peer& peer : g.peers) {
    for (const uint32_t error : peer.errors) CHECK(error == kTimeoutError);
  }
  CHECK(!g.peers[0].errors.empty() || !g.peers[1].errors.empty());
}

void TestShippedTimingKeepsPeersInStep() {
  CheckRunsInStep({true, false, OnTime30}, "30 FPS");
  CheckRunsInStep({true, false, SlowFrames30}, "30 FPS with slow frames");
  CheckRunsInStep({true, true, OnTime60}, "60 FPS selected");
  CheckRunsInStep({true, true, SlowFrames60}, "60 FPS selected with slow frames");
  CheckRunsInStep({true, true, OnTime120}, "120 FPS selected");
}

// A slow frame makes the port's pacing skip a frame number, and neither peer ever sends input for it.
void TestPortPacedFrameNumberStalls() {
  CheckStalls({false, false, SlowFrames30}, "unaware, 30 FPS with slow frames");
  CheckStalls({false, true, SlowFrames60}, "unaware, 60 FPS with slow frames");
  // A steady higher rate skips nothing, but runs the game twice on each frame number.
  StartSession();
  CHECK(Run({false, true, OnTime60}, 600) == 600);
  CHECK(Frame(g.peers[0]) == 300);
}

// A peer whose input never arrives: the game gives up 30 s after the last advance below frame 10, 10 s from then on.
void TestTimeoutCondition() {
  const FrameRateCase shipped{true, false, OnTime30};
  StartSession();
  const uint32_t early = Run(shipped, 2000, false);
  CHECK(!g.peers[0].errors.empty() && g.peers[0].errors.front() == kTimeoutError);
  CHECK(Frame(g.peers[0]) < 10);
  CHECK(early * kFrameMs > 30'000 && early * kFrameMs < 31'000);

  StartSession();
  CHECK(Run(shipped, 100) == 100);
  const uint32_t late = Run(shipped, 2000, false);
  CHECK(!g.peers[0].errors.empty() && g.peers[0].errors.front() == kTimeoutError);
  CHECK(Frame(g.peers[0]) >= 10);
  CHECK(late * kFrameMs > 10'000 && late * kFrameMs < 11'000);
}

void TestRepeatedSessionsStartClean() {
  const FrameRateCase high{true, true, OnTime60};
  for (int session = 0; session < 5; ++session) {
    StartSession();
    CHECK(Frame(g.peers[0]) == 0 && Frame(g.peers[1]) == 0);
    CHECK(Run(high, 120) == 120);
    CHECK(Frame(g.peers[0]) > 60);
  }
}

// The timing outside co-op is unchanged: the frame number follows the measured steps.
void TestTimingOutsideCoopIsUnchanged() {
  StartSession();
  Peer& peer = g.peers[0];
  Become(peer);
  g.Store(kLayout.coop_session, 0);
  *g.At(peer.timing + lockstep::kFixedStepOffset) = 0;
  *g.At(peer.timing + lockstep::kSuspendedOffset) = 0;
  const uint32_t before = Frame(peer);
  for (uint32_t i = 0; i < 100; ++i) {
    lockstep::UpdateLogicalTick(g.base, kLayout, 0.5, peer.fraction, [] {
      PPCContext ctx = Registers(0);
      timing_update(ctx, g.base);
    });
  }
  CHECK(Frame(peer) == before + 50);
  CHECK(*g.At(peer.timing + lockstep::kFixedStepOffset) == 0);
  lockstep::RestoreShippedTiming(g.base, kLayout);
  CHECK(*g.At(peer.timing + lockstep::kFixedStepOffset) == 1);
  CHECK(g.Load(kLayout.limiter_frame_rate) == 32);
}

void TestMonitorReportsStartStallResumeEnd() {
  LockstepMonitor monitor;
  using Event = LockstepMonitor::Event;
  CHECK(!monitor.Observe(false, 0, 0));
  CHECK(monitor.Observe(true, 0, 0)->event == Event::kStarted);
  CHECK(!monitor.Observe(true, 1, 33));
  CHECK(!monitor.Observe(true, 1, 1000));
  const auto stall = monitor.Observe(true, 1, 2100);
  CHECK(stall->event == Event::kStalled && stall->frame == 1 && stall->still_ms == 2067);
  CHECK(!monitor.Observe(true, 1, 9000));
  CHECK(monitor.Observe(true, 2, 9033)->event == Event::kResumed);
  uint32_t lines = 0;
  for (int64_t now = 9066; now < 600'000; now += 33) {
    if (const auto report = monitor.Observe(true, uint32_t(now), now)) {
      CHECK(report->event == Event::kProgress);
      ++lines;
    }
  }
  CHECK(lines >= 14 && lines <= 16);
  CHECK(monitor.Observe(false, 0, 600'000)->event == Event::kEnded);
  CHECK(!monitor.Observe(false, 0, 600'033));
}

}  // namespace

void GuestIndirectCall(PPCContext&, u8*, u32 target) {
  if (target != kIgnoredCall) {
    std::printf("unexpected indirect call to %08X\n", target);
    std::exit(1);
  }
}

void GuestUnexpected(const char* symbol) {
  std::printf("unexpected guest call %s\n", symbol);
  std::exit(1);
}

REX_EXTERN(settings_object) { ctx.r3.u64 = kSettings; }
REX_EXTERN(alloc) { ctx.r3.u64 = g.Allocate(ctx.r3.u32); }
// The Base build has a second allocator; Title Update 6 uses one.
#ifdef alloc_sized
REX_EXTERN(alloc_sized) { ctx.r3.u64 = g.Allocate(ctx.r3.u32); }
#endif
REX_EXTERN(free_a) {}
REX_EXTERN(free_b) {}
REX_EXTERN(network_error) { g.current->errors.push_back(ctx.r4.u32); }
REX_EXTERN(input_provider) { ctx.r3.u64 = kProviderBlock; }
REX_EXTERN(guest_time) { ctx.r3.u64 = g.now; }
// (result*, session, type, mode, flags, buffer, length)
REX_EXTERN(peer_send) {
  Message message{uint8_t(ctx.r5.u32)};
  const uint8_t* data = g.At(ctx.r8.u32);
  message.insert(message.end(), data, data + ctx.r9.u32);
  g.sent.push_back(std::move(message));
  StoreBE32(g.At(ctx.r3.u32), 0, 0);
}
REX_EXTERN(input_pump) {
  PPCContext call = ctx;
  call.r3.u64 = g.current->sync;
  call.r4.u64 = 1;
  sync_send_input(call, base);
}
REX_EXTERN(loading_poll) {}
REX_EXTERN(level_pause) {}
REX_EXTERN(movie_busy) { ctx.r3.u64 = 0; }
REX_EXTERN(desync_record) {}
REX_EXTERN(desync_flush) {}
REX_EXTERN(hud_notice) {}
REX_EXTERN(replay_note) {}
REX_EXTERN(frame_note_a) {}
REX_EXTERN(frame_note_b) {}
REX_EXTERN(session_request_step) { GuestUnexpected("session request step"); }
REX_EXTERN(guest_sleep) {}
#ifdef tu6_hud_a
REX_EXTERN(tu6_hud_a) {}
REX_EXTERN(tu6_hud_b) {}
REX_EXTERN(tu6_timing_note) {}
#endif

int main() {
  g.base = ReserveGuestMemory();
  if (!g.base) return 1;
  TestShippedTimingKeepsPeersInStep();
  TestPortPacedFrameNumberStalls();
  TestTimeoutCondition();
  TestRepeatedSessionsStartClean();
  TestTimingOutsideCoopIsUnchanged();
  TestMonitorReportsStartStallResumeEnd();
  return check::Finish(kTitleUpdate6 ? "sync_guest_tu6_tests" : "sync_guest_base_tests");
}

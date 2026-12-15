// Two peers run the game's own co-op lockstep (input send and receive, readiness, the frame gate and the timing update)
// through the production timing hook, exchanging the messages the game sends.
// The functions named `host` in tests/guest/sync_*.guest are stand-ins.
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <random>
#include <vector>

#include "be_bytes.h"
#include "check.h"
#include "coop_fps.h"
#include "coop_sync_trace.h"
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

uint32_t Mix(uint32_t value) {
  value ^= value >> 16;
  value *= 0x7FEB352Du;
  value ^= value >> 15;
  value *= 0x846CA68Bu;
  return value ^ (value >> 16);
}

// A stand-in for the world one title tick changes. Step is the simulation update's world step; PostTick is the per-tick
// part of the main loop's post-update work, which the title skips while the frame is held. Step reads what PostTick
// wrote, as the title's per-tick post-update state feeds the next update.
struct WorldModel {
  uint32_t random = 12345;
  float position = 0.0f;
  float velocity = 0.0f;
  float previous = 0.0f;
  std::array<float, 2> history{};
  uint32_t parity = 0;
  uint32_t post_ticks = 0;
  std::map<uint32_t, int> updates;

  void Step(uint32_t tick, float step) {
    ++updates[tick];
    const uint32_t input = Mix(tick + 1);
    random = random * 1664525u + 1013904223u;
    velocity += (float(input & 0xFF) - 127.5f) * step * 0.01f - history[parity] * 0.25f + float(post_ticks) * 1e-6f;
    position += velocity * step + float(random >> 24) * 1e-5f + float(coop::FrameMsForTick(tick)) * 1e-6f;
  }

  void PostTick() {
    history[parity] = position - previous;
    previous = position;
    parity ^= 1;
    ++post_ticks;
  }

  double Checksum() const { return double(position) + double(velocity) + double(random & 0xFFFF); }
};

struct Timed {
  double at = 0.0;
  Message message;
};

struct Peer {
  bool host = false;
  uint32_t memory = 0;
  uint32_t sync = 0;
  uint32_t timing = 0;
  double fraction = 0.0;
  std::deque<Message> inbox;
  std::vector<uint32_t> errors;
  // The checksum the game compares lives at one guest address; each peer keeps its own copy there while it runs.
  uint64_t checksum_bits = 0;
  WorldModel world;
  coop::SyncTrace trace;
  std::vector<coop::SyncTick> ticks;
  std::deque<Timed> wire;
  double last_arrival = 0.0;
  uint32_t frames = 0;
  uint32_t held = 0;
  uint32_t max_updates_in_frame = 0;
  uint32_t extra_attempts = 0;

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
  StoreBE64(g.At(kLayout.sync_checksum_manager + coop::kChecksumValue), 0, peer.checksum_bits);
}

void Leave(Peer& peer) { peer.checksum_bits = LoadBE64(g.At(kLayout.sync_checksum_manager + coop::kChecksumValue), 0); }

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
  // The shared simulation rate both peers negotiated.
  int session_rate;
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
  const bool coop = lockstep::Active(g.base, seen);
  if (coop) lockstep::ApplyCoopTiming(g.base, seen, rate.session_rate);
  *g.At(peer.timing + lockstep::kSuspendedOffset) = 0;
  PPCContext gate = Registers(0);
  sync_gate(gate, g.base);
  lockstep::UpdateLogicalTick(g.base, seen, rate.steps(turn), peer.fraction, rate.session_rate, [&] {
    PPCContext ctx = Registers(0);
    timing_update(ctx, g.base);
  });
  Leave(peer);
}

// Both peers, each receiving what the other sent in its last frame. Returns the frames run until an error.
uint32_t Run(const FrameRateCase& rate, uint32_t turns, bool deliver_guest = true, uint32_t frame_ms = kFrameMs) {
  for (uint32_t turn = 0; turn < turns; ++turn) {
    for (uint32_t i = 0; i < 2; ++i) {
      g.sent.clear();
      RunFrame(g.peers[i], rate, turn);
      if (i == 1 && !deliver_guest) continue;
      for (Message& message : g.sent) g.peers[1 - i].inbox.push_back(std::move(message));
    }
    g.now += frame_ms;
    if (!g.peers[0].errors.empty() || !g.peers[1].errors.empty()) return turn;
  }
  return turns;
}

double OnTime30(uint32_t) { return 1.0; }
double OnTime60(uint32_t) { return 0.5; }
// A slow frame every second, as loading and heavy scenes produce.
double SlowFrames30(uint32_t turn) { return turn % 30 == 29 ? 3.0 : 1.0; }

bool SameFrame(uint32_t a, uint32_t b) { return a == b || (a > b ? a - b <= 1 : b - a <= 1); }

void CheckRunsInStep(const FrameRateCase& rate, const char* name, uint32_t frame_ms = kFrameMs) {
  constexpr uint32_t kTurns = 1800;
  StartSession();
  const uint32_t turns = Run(rate, kTurns, true, frame_ms);
  const uint32_t host = Frame(g.peers[0]);
  const uint32_t guest = Frame(g.peers[1]);
  std::printf("%s: %u turns, host frame %u, guest frame %u, errors %zu/%zu\n", name, turns, host, guest,
              g.peers[0].errors.size(), g.peers[1].errors.size());
  CHECK(turns == kTurns);
  CHECK(host > kTurns / 2 && guest > kTurns / 2);
  CHECK(SameFrame(host, guest));
}

void TestSharedTimingKeepsPeersInStep() {
  CheckRunsInStep({30, OnTime30}, "30 FPS shared");
  CheckRunsInStep({30, SlowFrames30}, "30 FPS shared with slow frames");
  CheckRunsInStep({60, OnTime60}, "60 FPS shared", 16);
}

// One logical frame per simulation update, so a second of 60 Hz turns advances 60 frame numbers on both peers.
void TestSharedTickSpeed() {
  StartSession();
  CHECK(Run({30, OnTime30}, 300, true, 33) == 300);
  CHECK(Frame(g.peers[0]) >= 295 && SameFrame(Frame(g.peers[0]), Frame(g.peers[1])));

  StartSession();
  CHECK(Run({60, OnTime60}, 600, true, 16) == 600);
  const uint32_t host = Frame(g.peers[0]);
  CHECK(host >= 590 && SameFrame(host, Frame(g.peers[1])));
}

// A peer whose input never arrives: the game gives up 30 s after the last advance below frame 10, 10 s from then on.
void TestTimeoutCondition() {
  const FrameRateCase shared{30, OnTime30};
  StartSession();
  const uint32_t early = Run(shared, 2000, false);
  CHECK(!g.peers[0].errors.empty() && g.peers[0].errors.front() == kTimeoutError);
  CHECK(Frame(g.peers[0]) < 10);
  CHECK(early * kFrameMs > 30'000 && early * kFrameMs < 31'000);

  StartSession();
  CHECK(Run(shared, 100) == 100);
  const uint32_t late = Run(shared, 2000, false);
  CHECK(!g.peers[0].errors.empty() && g.peers[0].errors.front() == kTimeoutError);
  CHECK(Frame(g.peers[0]) >= 10);
  CHECK(late * kFrameMs > 10'000 && late * kFrameMs < 11'000);
}

void TestRepeatedSessionsStartClean() {
  const FrameRateCase shared{60, OnTime60};
  for (int session = 0; session < 5; ++session) {
    StartSession();
    CHECK(Frame(g.peers[0]) == 0 && Frame(g.peers[1]) == 0);
    CHECK(Run(shared, 120, true, 16) == 120);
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
    lockstep::UpdateLogicalTick(g.base, kLayout, 0.5, peer.fraction, 60, [] {
      PPCContext ctx = Registers(0);
      timing_update(ctx, g.base);
    });
  }
  CHECK(Frame(peer) == before + 50);
  CHECK(*g.At(peer.timing + lockstep::kFixedStepOffset) == 0);
  lockstep::ApplyCoopTiming(g.base, kLayout, 30);
  CHECK(*g.At(peer.timing + lockstep::kFixedStepOffset) == 1);
  CHECK(g.Load(kLayout.limiter_frame_rate) == 32);
  lockstep::ApplyCoopTiming(g.base, kLayout, 60);
  CHECK(*g.At(peer.timing + lockstep::kFixedStepOffset) == 0);
  CHECK(g.Load(kLayout.limiter_frame_rate) == 64);
  lockstep::ApplyShippedTiming(g.base, kLayout);
  CHECK(*g.At(peer.timing + lockstep::kFixedStepOffset) == 1);
  CHECK(g.Load(kLayout.limiter_frame_rate) == 32);
}

// A one-frame input delay: each peer runs once before the other's input arrives, so the gate suspends and resumes. Both
// must still advance the same frame number, and the delay must not change the negotiated rate or time out.
void TestInputDelayKeepsLockstep() {
  const FrameRateCase shared{60, OnTime60};
  StartSession();
  std::deque<Message> held[2];
  constexpr uint32_t kTurns = 600;
  for (uint32_t turn = 0; turn < kTurns; ++turn) {
    for (uint32_t i = 0; i < 2; ++i) {
      while (!held[i].empty()) {
        g.peers[i].inbox.push_back(std::move(held[i].front()));
        held[i].pop_front();
      }
      g.sent.clear();
      RunFrame(g.peers[i], shared, turn);
      for (Message& message : g.sent) held[1 - i].push_back(std::move(message));
    }
    g.now += 16;
    CHECK(g.peers[0].errors.empty() && g.peers[1].errors.empty());
  }
  const uint32_t host = Frame(g.peers[0]);
  CHECK(SameFrame(host, Frame(g.peers[1])));
  CHECK(host > kTurns - 10);
}

// Whole main-loop frames of two peers, each on its own frame clock, over a network with latency, jitter and resends.

enum class Path {
  kProduction,
  // The removed catch-up: extra simulation updates inside one frame, without the rest of the frame between them.
  kInnerCatchUp,
  // The removed wait for the session rate: the update skipped without holding the frame.
  kUnheldWait,
};

struct PeerClock {
  std::function<double(uint32_t frame)> frame_ms;
  double start_ms = 0.0;
  // Frames [not_ready_from, not_ready_from + not_ready_frames) wait for the session rate.
  uint32_t not_ready_from = 0;
  uint32_t not_ready_frames = 0;
};

struct Network {
  double latency_ms = 1.0;
  double jitter_ms = 0.0;
  double loss = 0.0;
  double resend_ms = 200.0;
};

struct Scenario {
  const char* name = "";
  int rate = coop::kSharedRate;
  PeerClock clocks[2];
  Network network;
  uint32_t ticks = 3000;
  Path path = Path::kProduction;
  int catch_up_peer = 1;
};

std::mt19937 g_random;

constexpr double k60 = 1000.0 / 60.0;

void Deliver(Peer& peer, double now) {
  while (!peer.wire.empty() && peer.wire.front().at <= now) {
    const Message& message = peer.wire.front().message;
    std::memcpy(g.At(kMessage), message.data(), message.size());
    PPCContext ctx = Registers(0, kMessage);
    sync_receive(ctx, g.base);
    peer.wire.pop_front();
  }
}

// The stream keeps its order: a lost packet is resent and everything behind it waits.
void Send(Peer& to, Message&& message, double now, const Network& network) {
  std::uniform_real_distribution<double> unit(0.0, 1.0);
  double at = now + network.latency_ms + network.jitter_ms * unit(g_random);
  if (unit(g_random) < network.loss) at += network.resend_ms;
  at = std::max(at, to.last_arrival);
  to.last_arrival = at;
  to.wire.push_back({at, std::move(message)});
}

uint64_t ChecksumBits() { return LoadBE64(g.At(kLayout.sync_checksum_manager + coop::kChecksumValue), 0); }

// The title's simulation update: it clears the hold and runs the lockstep gate; only a tick it may run steps the world
// and leaves the checksum the game sends.
void TitleSimulation(Peer& peer, float step) {
  *g.At(peer.timing + lockstep::kSuspendedOffset) = 0;
  PPCContext gate = Registers(0);
  sync_gate(gate, g.base);
  if (lockstep::Suspended(g.base, kLayout)) return;
  peer.world.Step(Frame(peer), step);
  StoreBE64(g.At(kLayout.sync_checksum_manager + coop::kChecksumValue), 0,
            std::bit_cast<uint64_t>(peer.world.Checksum()));
}

void RecordTick(Peer& peer, uint32_t tick, float step) {
  coop::SyncTick t;
  t.tick = tick;
  t.step_bits = std::bit_cast<uint32_t>(step);
  t.frame_ms = coop::FrameMsForTick(tick);
  t.sum_bits = ChecksumBits();
  t.held_before = peer.held;
  peer.held = 0;
  peer.trace.Record(t);
  peer.ticks.push_back(t);
}

// One main-loop frame with the port's co-op hooks: the production update rule, the post-update work the title gates on
// the hold byte, then the timing update.
void MainLoopFrame(Peer& peer, const Scenario& s, double frame_ms, double now) {
  const int index = peer.host ? 0 : 1;
  Become(peer);
  Deliver(peer, now);
  lockstep::ApplyCoopTiming(g.base, kLayout, s.rate);
  const FrameStep frame_step = FixedFrameStep(s.rate);
  const float step = frame_step.seconds_f;
  const PeerClock& clock = s.clocks[index];
  const bool ready = peer.frames < clock.not_ready_from || peer.frames >= clock.not_ready_from + clock.not_ready_frames;
  const uint32_t tick = Frame(peer);
  bool ran = false;
  if (s.path != Path::kUnheldWait || ready) {
    lockstep::CoopSimulationUpdate(g.base, kLayout, ready, [&] {
      ran = true;
      TitleSimulation(peer, step);
    });
  }
  uint32_t updates = 0;
  const bool held = lockstep::Suspended(g.base, kLayout);
  if (held) ++peer.held;
  if (ran && !held) {
    ++updates;
    RecordTick(peer, tick, step);
    if (s.path == Path::kInnerCatchUp && index == s.catch_up_peer) {
      for (int extra = std::clamp(int(std::lround(frame_ms / k60)) - 1, 0, 2); extra > 0; --extra) {
        ++peer.extra_attempts;
        const uint32_t next = Frame(peer) + 1;
        StoreBE32(g.At(peer.timing + lockstep::kLogicalTickOffset), 0, next);
        TitleSimulation(peer, step);
        if (lockstep::Suspended(g.base, kLayout)) break;
        ++updates;
        RecordTick(peer, next, step);
      }
    }
  }
  if (!lockstep::Suspended(g.base, kLayout)) peer.world.PostTick();
  lockstep::UpdateLogicalTick(g.base, kLayout, frame_step.original_steps, peer.fraction, s.rate, [&] {
    PPCContext ctx = Registers(0);
    timing_update(ctx, g.base);
  });
  peer.max_updates_in_frame = std::max(peer.max_updates_in_frame, updates);
  ++peer.frames;
  Leave(peer);
}

struct Outcome {
  uint32_t host_ticks = 0;
  uint32_t guest_ticks = 0;
  double seconds = 0.0;
  bool type8 = false;
  bool errors = false;
  coop::Divergence divergence;
};

Outcome RunScenario(const Scenario& s) {
  StartSession();
  g_random.seed(1234);
  const uint32_t start = g.now;
  double next[2] = {s.clocks[0].start_ms, s.clocks[1].start_ms};
  double now = 0.0;
  while (true) {
    const int i = next[0] <= next[1] ? 0 : 1;
    now = next[i];
    g.now = start + uint32_t(now);
    Peer& peer = g.peers[i];
    const double frame_ms = s.clocks[i].frame_ms(peer.frames);
    g.sent.clear();
    MainLoopFrame(peer, s, frame_ms, now);
    for (Message& message : g.sent) Send(g.peers[1 - i], std::move(message), now, s.network);
    next[i] += frame_ms;
    if (!g.peers[0].errors.empty() || !g.peers[1].errors.empty()) break;
    if (Frame(g.peers[0]) >= s.ticks && Frame(g.peers[1]) >= s.ticks) break;
    if (now > s.ticks * 200.0) break;
  }
  Outcome o;
  o.host_ticks = Frame(g.peers[0]);
  o.guest_ticks = Frame(g.peers[1]);
  o.seconds = (now - std::max(s.clocks[0].start_ms, s.clocks[1].start_ms)) / 1000.0;
  for (const Peer& peer : g.peers) {
    o.errors = o.errors || !peer.errors.empty();
    o.type8 = o.type8 || std::find(peer.errors.begin(), peer.errors.end(), 8u) != peer.errors.end();
  }
  o.divergence = coop::Compare(g.peers[0].ticks, g.peers[1].ticks);
  std::printf("%s: ticks %u/%u in %.1f s, held %u/%u, errors %zu/%zu%s, compared %zu, first divergent %s\n", s.name,
              o.host_ticks, o.guest_ticks, o.seconds, g.peers[0].held, g.peers[1].held, g.peers[0].errors.size(),
              g.peers[1].errors.size(), o.type8 ? " (type 8)" : "", o.divergence.compared,
              o.divergence.first_divergent ? std::to_string(*o.divergence.first_divergent).c_str() : "none");
  return o;
}

bool EveryTickRanOnce(const Peer& peer) {
  uint32_t expected = 0;
  for (const auto& [tick, count] : peer.world.updates) {
    if (tick != expected++ || count != 1) return false;
  }
  return !peer.world.updates.empty();
}

// expected_rate: the tick rate the slower peer sets, 0 when the scenario has no steady rate.
void CheckDeterministic(const Scenario& s, double expected_rate) {
  const Outcome o = RunScenario(s);
  CHECK(!o.errors);
  CHECK(o.host_ticks >= s.ticks && o.guest_ticks >= s.ticks);
  CHECK(!o.divergence.first_divergent);
  CHECK(o.divergence.compared + 8 >= s.ticks);
  for (const Peer& peer : g.peers) {
    CHECK(EveryTickRanOnce(peer));
    CHECK(peer.max_updates_in_frame == 1);
  }
  if (expected_rate > 0.0) {
    const double rate = std::min(o.host_ticks, o.guest_ticks) / o.seconds;
    CHECK(std::fabs(rate / expected_rate - 1.0) < 0.06);
  }
}

std::function<double(uint32_t)> Steady(double fps) {
  return [fps](uint32_t) { return 1000.0 / fps; };
}

// Logs 126/127: the guest averaged 57.4 FPS, mostly on the vblank with a missed one every so often.
std::function<double(uint32_t)> MissedVblanks() {
  return [](uint32_t frame) {
    const uint32_t roll = Mix(frame * 2654435761u);
    return roll % 100 < 5 ? 2.0 * k60 : k60 + double(roll >> 24) / 255.0 * 0.6;
  };
}

// Two seconds at 30 FPS every ten seconds.
std::function<double(uint32_t)> DipsTo30() {
  return [](uint32_t frame) { return (frame / 120) % 5 == 4 ? 2.0 * k60 : k60; };
}

// Frames one, two and three vblanks long in turn.
std::function<double(uint32_t)> OneTwoThreeVblanks() {
  return [](uint32_t frame) { return k60 * double(1 + frame % 3); };
}

void TestWholeFramesStayDeterministic() {
  std::printf("whole main-loop frames keep both peers' ticks identical\n");
  Scenario s;
  s.name = "60/60";
  s.clocks[0].frame_ms = Steady(60.0);
  s.clocks[1].frame_ms = Steady(60.0);
  CheckDeterministic(s, 60.0);

  s.name = "host 60, guest 45";
  s.clocks[1].frame_ms = Steady(45.0);
  CheckDeterministic(s, 45.0);

  s.name = "host 45, guest 60";
  s.clocks[0].frame_ms = Steady(45.0);
  s.clocks[1].frame_ms = Steady(60.0);
  CheckDeterministic(s, 45.0);

  s.name = "dips to 30";
  s.clocks[0].frame_ms = DipsTo30();
  s.clocks[1].frame_ms = Steady(60.0);
  CheckDeterministic(s, 0.0);

  s.name = "one, two and three vblank frames";
  s.clocks[0].frame_ms = Steady(60.0);
  s.clocks[1].frame_ms = OneTwoThreeVblanks();
  CheckDeterministic(s, 30.0);

  s.name = "logs 126/127: host 60, guest 57.4 with missed vblanks";
  s.clocks[1].frame_ms = MissedVblanks();
  s.ticks = 4000;
  CheckDeterministic(s, 0.0);

  s.name = "latency 80 ms, jitter 30 ms, 2% resent";
  s.clocks[0].frame_ms = MissedVblanks();
  s.clocks[1].frame_ms = DipsTo30();
  s.network = {80.0, 30.0, 0.02, 200.0};
  s.ticks = 3000;
  CheckDeterministic(s, 0.0);

  s.name = "the guest starts two seconds later";
  s.clocks[0].frame_ms = Steady(60.0);
  s.clocks[1].frame_ms = Steady(60.0);
  s.clocks[1].start_ms = 2000.0;
  s.network = Network{};
  CheckDeterministic(s, 0.0);

  s.name = "the host waits eight frames for the rate";
  s.clocks[1].start_ms = 0.0;
  s.clocks[0].not_ready_frames = 8;
  CheckDeterministic(s, 0.0);

  s.name = "the host waits eight frames for the rate mid-session";
  s.clocks[0].not_ready_from = 300;
  CheckDeterministic(s, 0.0);

  s.name = "shared 30 FPS";
  s.rate = coop::kCompatibilityRate;
  s.clocks[0] = PeerClock{Steady(30.0)};
  s.clocks[1] = PeerClock{MissedVblanks()};
  s.ticks = 1500;
  CheckDeterministic(s, 0.0);
}

// The removed mechanisms reproduce the logs' failure: the game's own check raises type 8.
void TestRemovedMechanismsRaiseTheSyncError() {
  std::printf("the removed catch-up and wait diverge and the game raises type 8\n");
  Scenario s;
  s.name = "removed catch-up, logs 126/127";
  s.clocks[0].frame_ms = Steady(60.0);
  s.clocks[1].frame_ms = MissedVblanks();
  s.path = Path::kInnerCatchUp;
  const Outcome catch_up = RunScenario(s);
  CHECK(catch_up.type8);
  CHECK(catch_up.divergence.first_divergent.has_value());
  CHECK(g.peers[1].extra_attempts > 0);

  s.name = "removed wait without a hold";
  s.clocks[1].frame_ms = Steady(60.0);
  s.clocks[0].not_ready_from = 300;
  s.clocks[0].not_ready_frames = 8;
  s.path = Path::kUnheldWait;
  // Without the hold the 60 Hz timing update also moves the shared tick, so the waiting peer skips ticks outright.
  const Outcome wait = RunScenario(s);
  CHECK(wait.type8);
  CHECK(Frame(g.peers[0]) > g.peers[0].world.updates.size());
}

void TestWaitingFrameIsHeld() {
  std::printf("a frame waiting for the rate is held and runs no update\n");
  StartSession();
  Peer& peer = g.peers[0];
  Become(peer);
  *g.At(peer.timing + lockstep::kSuspendedOffset) = 0;
  bool ran = false;
  lockstep::CoopSimulationUpdate(g.base, kLayout, false, [&] { ran = true; });
  CHECK(!ran && lockstep::Suspended(g.base, kLayout));
  lockstep::CoopSimulationUpdate(g.base, kLayout, true, [&] { ran = true; });
  CHECK(ran);
  const uint32_t before = Frame(peer);
  *g.At(peer.timing + lockstep::kSuspendedOffset) = 1;
  lockstep::UpdateLogicalTick(g.base, kLayout, 0.5, peer.fraction, coop::kSharedRate, [] {
    PPCContext ctx = Registers(0);
    timing_update(ctx, g.base);
  });
  CHECK(Frame(peer) == before);
  Leave(peer);
}

void TestTraceRingAndCompare() {
  std::printf("the sync trace keeps the last ticks and finds the first divergent one\n");
  coop::SyncTrace trace;
  for (uint32_t i = 0; i < coop::SyncTrace::kCapacity + 50; ++i) trace.Record(coop::SyncTick{.tick = i});
  const std::vector<coop::SyncTick> recent = trace.Recent(10);
  CHECK(recent.size() == 10 && recent.front().tick == coop::SyncTrace::kCapacity + 40 &&
        recent.back().tick == coop::SyncTrace::kCapacity + 49);
  CHECK(trace.Recent(100000).size() == coop::SyncTrace::kCapacity);
  std::vector<coop::SyncTick> a, b;
  for (uint32_t i = 0; i < 20; ++i) {
    a.push_back({.tick = i, .sum_bits = i});
    b.push_back({.tick = i, .sum_bits = i == 13 ? 99u : i, .held_before = i});
  }
  const coop::Divergence d = coop::Compare(a, b);
  CHECK(d.last_equal == 12u && d.first_divergent == 13u);
  CHECK(coop::SyncTickText(a[3]).find(" | held=0") != std::string::npos);
  for (uint32_t i = 0; i < 20; ++i) {
    a[i].water = b[i].water = coop::WaterState{i, i, i & 1};
    b[i].sum_bits = i;
  }
  b[7].water->time_bits = 0x3F800000;
  const coop::Divergence water = coop::Compare(a, b);
  CHECK(water.last_equal == 6u && water.first_divergent == 7u);
  CHECK(coop::SyncTickText(b[7]).find(" water=00000007,3F800000,1 |") != std::string::npos);
  b[7].water = a[7].water;
  a[9].delta_bits = 1;
  CHECK(coop::Compare(a, b).first_divergent == 9u);
  a[9].delta_bits = 0;
  b[11].water.reset();
  CHECK(coop::Compare(a, b).first_divergent == 11u);
  const auto pairs = coop::PairEntries({{5, 1}, {6, 2}}, {{5, 1}, {6, 3}});
  CHECK(pairs.size() == 2 && pairs[0].remote == 1u && pairs[1].remote == 3u && pairs[1].local == 2u);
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
  TestSharedTimingKeepsPeersInStep();
  TestSharedTickSpeed();
  TestTimeoutCondition();
  TestRepeatedSessionsStartClean();
  TestTimingOutsideCoopIsUnchanged();
  TestInputDelayKeepsLockstep();
  TestWaitingFrameIsHeld();
  TestTraceRingAndCompare();
  TestWholeFramesStayDeterministic();
  TestRemovedMechanismsRaiseTheSyncError();
  TestMonitorReportsStartStallResumeEnd();
  return check::Finish(kTitleUpdate6 ? "sync_guest_tu6_tests" : "sync_guest_base_tests");
}

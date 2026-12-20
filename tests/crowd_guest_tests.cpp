// Executes the game's own ambient crowd update, its move request queue, the request applier and the position
// integrator against the production crowd move hook, and measures how far pedestrians travel.
// The functions named `host` in tests/guest/crowd_*.guest and the world around the crowd are stand-ins.
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "be_bytes.h"
#include "check.h"
#include "crowd_move_step.h"
#include "crowd_timing.h"
#include "frame_timing.h"
#include "guest/crowd_image_words.h"
#include "guest/guest_world.h"

using namespace crackdown;
using namespace guest_test;

namespace {

struct Layout {
  uint32_t world_slot;
  uint32_t player_offset;
  uint32_t crowd;
  uint32_t clock;
  uint32_t ped_stride;
  uint32_t id, position, velocity, target, eta, step, speed, walk, run, state, clip, flags, anim;
  // The fields below live in a block the pedestrian points to, or on the pedestrian when the pointer is 0.
  uint32_t extra_pointer;
  uint32_t ramp, startled, stamp, skip;
  // The threat list inside the zone block: the offset of its first entry and of its entries' flag byte.
  uint32_t threat_first;
  uint32_t threat_flag;
};

constexpr Layout kBase = {0x82DE27E4, 476, 0x82E61D30, 0x83071084, 672, 658, 128, 112, 64, 176, 180, 184, 192, 196,
                          648,        652, 663,        584,        0,   188, 200, 208, 288, 1648, 56};
constexpr Layout kUpdate6 = {0x82E79C44, 484, 0x82EF8010, 0x8300EE90, 352, 342, 112, 96, 64, 156, 160, 164, 168, 172,
                             332,        336, 346,        300,        152, 296, 300, 304, 48, 1648, 52};
const Layout& kLayout = kTitleUpdate6 ? kUpdate6 : kBase;

constexpr uint32_t kNearCount = 9036;
constexpr uint32_t kNearTable = 6024;
constexpr uint32_t kPedArray = 9056;
constexpr uint32_t kQueueBegin = 112;
constexpr uint32_t kQueueEntries = 128;
constexpr uint32_t kApplyQueue = 32128;
constexpr uint32_t kApplyEntries = 32144;
constexpr uint32_t kRequestBytes = 64;
constexpr uint32_t kThreatStride = 96;
constexpr uint32_t kBlocks = kHeap + 0x100000;
constexpr float kWalkSpeed = 1.4f;
constexpr float kRunSpeed = 1.75f;
constexpr double kWalkMetersPerSecond = kWalkSpeed;
constexpr double kRunMetersPerSecond = 2.0 * kRunSpeed;
constexpr double kUpdateSeconds = 1.0 / kOriginalFrameRate;
constexpr uint32_t kPanic = 1;

struct Ped {
  uint32_t core = 0;
  uint32_t extra = 0;
};

// kOriginal runs the title untouched, kMoveOnly adds the move hook alone, kCorrected adds every crowd hook.
enum class Mode { kOriginal, kMoveOnly, kCorrected };

struct World {
  uint8_t* base = nullptr;
  uint32_t next_block = kBlocks;
  uint32_t manager = 0;
  uint32_t zones = 0;
  uint32_t queue = 0;
  double steps = 1.0;
  Mode mode = Mode::kCorrected;
  std::unique_ptr<CrowdTiming> timing = std::make_unique<CrowdTiming>();
  double clock = 100.0;
  uint32_t arrivals = 0;
  uint32_t events = 0;
  std::vector<Ped> peds;

  uint8_t* At(uint32_t address) const { return base + address; }
  uint32_t Load(uint32_t address) const { return LoadBE32(At(address), 0); }
  void Store(uint32_t address, uint32_t value) const { StoreBE32(At(address), 0, value); }
  float LoadF(uint32_t address) const { return std::bit_cast<float>(Load(address)); }
  void StoreF(uint32_t address, float value) const { Store(address, std::bit_cast<uint32_t>(value)); }
  uint32_t Allocate(uint32_t bytes) {
    const uint32_t block = next_block;
    next_block += (bytes + 31) & ~15u;
    CHECK(next_block < kHeap + kHeapBytes);
    std::memset(At(block), 0, bytes);
    return block;
  }
};

World g;

struct Vector3 {
  float x, y, z;
};

uint32_t ExtraField(const Ped& ped, uint32_t offset) { return (kLayout.extra_pointer ? ped.extra : ped.core) + offset; }

Vector3 LoadVector(uint32_t at) { return {g.LoadF(at), g.LoadF(at + 4), g.LoadF(at + 8)}; }

void StoreVector(uint32_t at, Vector3 value) {
  g.StoreF(at, value.x);
  g.StoreF(at + 4, value.y);
  g.StoreF(at + 8, value.z);
}

Vector3 Position(const Ped& ped) { return LoadVector(ped.core + kLayout.position); }
uint32_t State(const Ped& ped) { return g.Load(ped.core + kLayout.state); }
void SetState(const Ped& ped, uint32_t state) { g.Store(ped.core + kLayout.state, state); }
void StoreClock() { g.StoreF(kLayout.clock, float(g.clock)); }

void StampPanic(const Ped& ped) { g.StoreF(ExtraField(ped, kLayout.stamp), float(g.clock)); }

// Pedestrians walking along +x towards a far target, with a player well outside the crowd's near distance.
void Reset(uint32_t pedestrians) {
  std::memset(g.At(kHeap), 0, kHeapBytes);
  std::memset(g.At(kImage), 0, kImageBytes);
  g.next_block = kBlocks;
  g.peds.clear();
  g.steps = 1.0;
  g.mode = Mode::kCorrected;
  g.timing = std::make_unique<CrowdTiming>();
  g.clock = 100.0;
  g.arrivals = 0;
  g.events = 0;
  const ImageWord* words = kTitleUpdate6 ? kTitleUpdate6ImageWords : kBaseImageWords;
  const size_t count = kTitleUpdate6 ? std::size(kTitleUpdate6ImageWords) : std::size(kBaseImageWords);
  for (size_t i = 0; i < count; ++i) g.Store(words[i].address, words[i].bits);
  StoreClock();

  const uint32_t world = g.Allocate(0x1000);
  const uint32_t manager_block = g.Allocate(0x1000);
  const uint32_t player = g.Allocate(0x1000);
  const uint32_t position_holder = g.Allocate(0x400);
  g.Store(kLayout.world_slot, world);
  g.Store(world + 1048, manager_block);
  g.Store(manager_block + kLayout.player_offset, player);
  g.Store(player + 292, position_holder);
  StoreVector(position_holder - 32 + 320, {0.0f, 0.0f, 500.0f});

  g.manager = g.Allocate(0x100);
  const uint32_t controller = g.Allocate(0x1000);
  g.queue = g.Allocate(kApplyEntries + 500 * kRequestBytes + 0x100);
  g.zones = g.Allocate(0x2000);
  g.Store(g.manager + 8, g.zones);
  g.Store(g.manager + 12, controller);
  g.Store(g.manager + 16, g.queue);
  if (kTitleUpdate6) g.Store(g.zones + 1632, g.zones + 1648);
  g.Store(controller + 128, controller + 144);
  g.Store(g.queue + kQueueBegin, g.queue + kQueueEntries);
  g.Store(g.queue + kApplyQueue, g.queue + kApplyEntries);

  g.Store(kLayout.crowd + kNearCount, pedestrians);
  for (uint32_t i = 0; i < pedestrians; ++i) {
    Ped ped;
    ped.core = kLayout.crowd + kPedArray + i * kLayout.ped_stride;
    ped.extra = kLayout.extra_pointer ? g.Allocate(0x400) : 0;
    if (kLayout.extra_pointer) g.Store(ped.core + kLayout.extra_pointer, ped.extra);
    g.Store(kLayout.crowd + kNearTable + 4 * i, ped.core);
    StoreBE16(g.At(ped.core), kLayout.id, uint16_t(i));
    StoreVector(ped.core + kLayout.position, {0.0f, 0.0f, 10.0f * float(i)});
    StoreVector(ped.core + kLayout.target, {5000.0f, 0.0f, 10.0f * float(i)});
    g.StoreF(ped.core + kLayout.walk, kWalkSpeed);
    g.StoreF(ped.core + kLayout.run, kRunSpeed);
    g.StoreF(ped.core + kLayout.speed, 1.0f);
    g.StoreF(ExtraField(ped, kLayout.ramp), -1.0f);
    g.Store(ped.core + kLayout.anim, g.Allocate(0x80));
    g.peds.push_back(ped);
    StampPanic(ped);
  }
}

// A danger the ped at the origin is inside the radius of: it runs from the title's own threat check.
void AddThreat(float x, float z) {
  const uint32_t entry = g.zones + kLayout.threat_first;
  StoreVector(entry + 16, {x, 0.0f, z});
  StoreVector(entry + 32, {-1.5f, 0.0f, 0.0f});
  *g.At(entry + kLayout.threat_flag) = 1;
  if (kTitleUpdate6) g.Store(g.zones + 1632, entry + kThreatStride);
}

void Call(PPCFunc* function, PPCContext ctx) { function(ctx, g.base); }

struct Options {
  bool steer = true;
  bool integrate = true;
  uint32_t applies = 1;
};

// One game update of the given length in the title's 1/30 s steps: the crowd update, the hand-off of its requests, the
// request applier and the integrator.
void Update(double steps, Options options = {}) {
  g.steps = steps;
  g.clock += steps * kUpdateSeconds;
  StoreClock();
  if (options.steer) Call(crowd_update, Registers(g.manager));
  const uint32_t pending = (g.Load(g.queue + kQueueBegin) - g.queue - kQueueEntries) / kRequestBytes;
  uint32_t out = g.Load(g.queue + kApplyQueue);
  for (uint32_t i = 0; i < pending; ++i, out += kRequestBytes) {
    std::memcpy(g.At(out), g.At(g.queue + kQueueEntries + i * kRequestBytes), kRequestBytes);
  }
  g.Store(g.queue + kApplyQueue, out);
  g.Store(g.queue + kQueueBegin, g.queue + kQueueEntries);
  for (uint32_t i = 0; i < options.applies; ++i) Call(crowd_apply, Registers(g.queue));
  g.Store(g.queue + kApplyQueue, g.queue + kApplyEntries);
  if (options.integrate) {
    for (const Ped& ped : g.peds) Call(crowd_integrate, Registers(ped.core));
  }
}

uint64_t StateHash() {
  uint64_t hash = 1469598103934665603ull;
  const auto mix = [&hash](uint32_t at, uint32_t bytes) {
    for (uint32_t i = 0; i < bytes; ++i) hash = (hash ^ *g.At(at + i)) * 1099511628211ull;
  };
  for (const Ped& ped : g.peds) {
    mix(ped.core, kLayout.ped_stride);
    if (ped.extra) mix(ped.extra, 0x400);
  }
  return hash;
}

struct Run {
  double seconds = 0.0;
  double distance = 0.0;
  double speed() const { return seconds > 0.0 ? distance / seconds : 0.0; }
};

double Distance(Vector3 from, Vector3 to) {
  return std::hypot(double(to.x) - from.x, double(to.z) - from.z);
}

Run Measure(const Ped& ped, const std::vector<double>& schedule, Options options = {}) {
  const Vector3 start = Position(ped);
  Run run;
  for (const double steps : schedule) {
    Update(steps, options);
    run.seconds += steps * kUpdateSeconds;
  }
  run.distance = Distance(start, Position(ped));
  return run;
}

// The step lengths the production pacing produces for a rate over a span of seconds. `cost` is how long a frame really
// took beyond its slot: 0 when the PC keeps up.
using FrameCost = double (*)(uint32_t frame);

double OnTime(uint32_t) { return 0.0; }

// Unlimited frames of 2.5 ms to 30 ms.
double VariableFrame(uint32_t frame) {
  uint32_t seed = (frame + 1) * 2654435761u;
  seed ^= seed >> 15;
  seed *= 2246822519u;
  seed ^= seed >> 13;
  return 0.0025 + 0.0275 * double(seed >> 8) / double(1u << 24);
}

// A frame that misses its slot by one, two or three slots now and then.
double SlowFrame(uint32_t frame) {
  if (frame % 41 == 40) return 3.0;
  if (frame % 17 == 16) return 2.0;
  if (frame % 7 == 6) return 1.0;
  return 0.0;
}

std::vector<double> Schedule(int rate, double seconds, FrameCost cost = OnTime) {
  std::vector<double> steps;
  double total = 0.0;
  if (rate == kFrameRateUnlimited || rate > kGuestVblankRate) {
    FramePacer pacer;
    int64_t now = 0;
    pacer.Next(rate, now);
    const double slot = rate ? 1.0 / rate : 0.0;
    for (uint32_t frame = 0; total < seconds; ++frame) {
      const FramePacer::Frame next = pacer.Next(rate, now);
      steps.push_back(next.step.original_steps);
      total += next.step.seconds;
      const double extra = rate ? cost(frame) * slot : cost(frame);
      now = std::max(now, next.release_ns) + int64_t(extra * 1e9);
    }
  } else {
    CompensatedStepClock clock;
    const double slot = 1.0 / rate;
    for (uint32_t frame = 0; total < seconds; ++frame) {
      const double interval = slot * (1.0 + cost(frame));
      const double taken = clock.Take(interval, slot).seconds;
      steps.push_back(StepFromSeconds(taken).original_steps);
      total += taken;
    }
  }
  return steps;
}

const char* Build() { return kTitleUpdate6 ? "TU6 " : "Base"; }

const int kRates[] = {30, 60, 120, 240, kFrameRateUnlimited};

std::string RateName(int rate) { return rate ? std::to_string(rate) + " FPS" : "Unlimited"; }

FrameCost CostFor(int rate) { return rate == kFrameRateUnlimited ? VariableFrame : OnTime; }

Run Walk(uint32_t state, const std::vector<double>& schedule, Mode mode) {
  Reset(1);
  g.mode = mode;
  SetState(g.peds[0], state);
  return Measure(g.peds[0], schedule);
}

// The speed over the last two seconds, after the pedestrian's velocity smoothing has settled.
double SettledSpeed(uint32_t state, int rate, Mode mode) {
  Reset(1);
  g.mode = mode;
  SetState(g.peds[0], state);
  const FrameCost cost = CostFor(rate);
  Measure(g.peds[0], Schedule(rate, 8.0, cost));
  return Measure(g.peds[0], Schedule(rate, 2.0, cost)).speed();
}

// The distance a pedestrian falls behind its settled speed while its velocity smoothing of 0.05 per 1/30 s update
// catches up from rest, in updates of `rate` per second.
double SmoothingLag(int rate) { return 19.0 / rate; }

const char* ModeName(Mode mode) {
  return mode == Mode::kOriginal ? "original " : mode == Mode::kMoveOnly ? "move-only" : "corrected";
}

void TestOriginalDefectAndCorrection() {
  for (const uint32_t state : {0u, kPanic}) {
    const char* label = state ? "running" : "walking";
    double reference[3] = {0.0, 0.0, 0.0};
    for (const Mode mode : {Mode::kOriginal, Mode::kMoveOnly, Mode::kCorrected}) {
      const int index = int(mode);
      for (const int rate : kRates) {
        const Run run = Walk(state, Schedule(rate, 10.0, CostFor(rate)), mode);
        if (rate == 30) reference[index] = run.speed();
        const double ratio = run.speed() / reference[index];
        std::printf("%s %s %-8s %-10s distance %9.4f m in %7.4f s  speed %8.5f m/s  ratio to 30 FPS %7.4f\n",
                    ModeName(mode), Build(), label, RateName(rate).c_str(), run.distance, run.seconds, run.speed(),
                    ratio);
        CHECK(run.distance > 0.0);
        CHECK(g.events == 0);
        if (rate == 30) continue;
        const double cruise = state ? kRunMetersPerSecond : kWalkMetersPerSecond;
        if (mode == Mode::kOriginal && rate != kFrameRateUnlimited) {
          CHECK(std::fabs(ratio - rate / 30.0) < 0.12 * rate / 30.0);
        }
        if (mode == Mode::kOriginal && rate == kFrameRateUnlimited) CHECK(ratio > 1.5);
        if (mode == Mode::kMoveOnly && rate != kFrameRateUnlimited) {
          const double model = (10.0 - SmoothingLag(rate)) / (10.0 - SmoothingLag(30));
          CHECK(std::fabs(ratio - model) < 0.004);
        }
        if (mode == Mode::kCorrected && rate != kFrameRateUnlimited) {
          CHECK(std::fabs(ratio - 1.0) < 0.004);
          CHECK(run.distance < cruise * run.seconds);
        }
        if (mode == Mode::kCorrected && rate == kFrameRateUnlimited) CHECK(std::fabs(ratio - 1.0) < 0.02);
      }
    }
  }
}

void TestSettledSpeed() {
  for (const uint32_t state : {0u, kPanic}) {
    const double cruise = state ? kRunMetersPerSecond : kWalkMetersPerSecond;
    for (const int rate : kRates) {
      const double original = SettledSpeed(state, rate, Mode::kOriginal);
      const double corrected = SettledSpeed(state, rate, Mode::kCorrected);
      std::printf("%s settled %-7s %-10s original %8.5f m/s (x%.4f)  corrected %8.5f m/s (x%.4f)\n", Build(),
                  state ? "running" : "walking", RateName(rate).c_str(), original, original / cruise, corrected,
                  corrected / cruise);
      const double tolerance = rate == kFrameRateUnlimited ? 0.02 : 0.003;
      CHECK(std::fabs(corrected / cruise - 1.0) < tolerance);
      if (rate == 30) CHECK(original == corrected);
      if (rate != kFrameRateUnlimited) CHECK(std::fabs(original / cruise - rate / 30.0) < 0.003 * rate / 30.0);
    }
  }
}

void TestWalkingToRunning() {
  const double reference = [] {
    Reset(1);
    const Ped& ped = g.peds[0];
    Measure(ped, Schedule(30, 4.0));
    SetState(ped, kPanic);
    Measure(ped, Schedule(30, 4.0));
    return Measure(ped, Schedule(30, 2.0)).speed();
  }();
  CHECK(std::fabs(reference / kRunMetersPerSecond - 1.0) < 0.003);
  for (const int rate : kRates) {
    Reset(1);
    const Ped& ped = g.peds[0];
    const FrameCost cost = CostFor(rate);
    Measure(ped, Schedule(rate, 4.0, cost));
    const double walking = Measure(ped, Schedule(rate, 2.0, cost)).speed();
    SetState(ped, kPanic);
    Measure(ped, Schedule(rate, 4.0, cost));
    const double running = Measure(ped, Schedule(rate, 2.0, cost)).speed();
    std::printf("%s transition %-10s walking %8.5f m/s  running %8.5f m/s\n", Build(), RateName(rate).c_str(), walking,
                running);
    const double tolerance = rate == kFrameRateUnlimited ? 0.02 : 0.003;
    CHECK(std::fabs(walking / kWalkMetersPerSecond - 1.0) < tolerance);
    CHECK(std::fabs(running / reference - 1.0) < tolerance);
  }
}

void TestFleeingFromThreat() {
  for (const int rate : kRates) {
    Reset(1);
    AddThreat(2.0f, 0.0f);
    const Ped& ped = g.peds[0];
    CHECK(State(ped) == 0);
    const FrameCost cost = CostFor(rate);
    Update(Schedule(rate, 0.1, cost)[0]);
    CHECK(State(ped) == kPanic);
    const Vector3 start = Position(ped);
    double length = 0.0;
    double seconds = 0.0;
    Vector3 last = start;
    for (const double steps : Schedule(rate, 3.0, cost)) {
      Update(steps);
      seconds += steps * kUpdateSeconds;
      length += Distance(last, Position(ped));
      last = Position(ped);
    }
    const double speed = length / seconds;
    std::printf("%s fleeing    %-10s path %8.4f m in %6.3f s  speed %8.5f m/s\n", Build(), RateName(rate).c_str(),
                length, seconds, speed);
    CHECK(g.events == 0);
    CHECK(speed > 0.5 * kRunMetersPerSecond);
    CHECK(speed < 1.25 * kRunMetersPerSecond);
  }
}

// The distance left to a near target when the integrator first reports the arrival.
void TestArrivalDistance() {
  double reference = 0.0;
  for (const int rate : kRates) {
    Reset(1);
    const Ped& ped = g.peds[0];
    StoreVector(ped.core + kLayout.target, {12.0f, 0.0f, 0.0f});
    SetState(ped, kPanic);
    uint32_t frames = 0;
    const FrameCost cost = CostFor(rate);
    double left = 12.0;
    for (const double steps : Schedule(rate, 12.0, cost)) {
      Update(steps);
      left = Distance(Position(ped), {12.0f, 0.0f, 0.0f});
      if (g.arrivals) break;
      ++frames;
    }
    std::printf("%s arrival    %-10s %4u updates, %7.4f m left at the first arrival report\n", Build(),
                RateName(rate).c_str(), frames, left);
    CHECK(g.arrivals > 0);
    if (rate == 30) reference = left;
    CHECK(std::fabs(left - reference) < 2.0 * kRunSpeed * 2.0 / kOriginalFrameRate);
  }
}

// A pedestrian that stops being steered keeps its last request: how far it gets before the title's arrival count of
// updates runs out.
// A pedestrian that stops being steered keeps its last request: how far it gets before the title's arrival count of
// updates runs out. Steering lasts the same time at every rate, and the count is in the title's 1/30 s steps.
void TestUnsteeredPedestrian() {
  constexpr double kSteeredSteps = 90.0;
  double reference_x = 0.0;
  double reference_seconds = 0.0;
  for (const int rate : kRates) {
    Reset(1);
    const Ped& ped = g.peds[0];
    StoreVector(ped.core + kLayout.target, {40.0f, 0.0f, 0.0f});
    SetState(ped, kPanic);
    const std::vector<double> schedule = Schedule(rate, 30.0, CostFor(rate));
    size_t i = 0;
    double steered = 0.0;
    for (; i < schedule.size() && steered < kSteeredSteps; ++i) {
      Update(schedule[i]);
      steered += schedule[i];
    }
    const uint32_t eta = g.Load(ped.core + kLayout.eta);
    double seconds = 0.0;
    for (; i < schedule.size() && !g.arrivals; ++i) {
      Update(schedule[i], {.steer = false});
      seconds += schedule[i] * kUpdateSeconds;
    }
    const double x = Position(ped).x;
    if (rate == 30) {
      reference_x = x;
      reference_seconds = seconds;
    }
    std::printf("%s unsteered  %-10s count %4u steps, arrival after %7.4f of 40 m, %7.4f s unsteered\n", Build(),
                RateName(rate).c_str(), eta, x, seconds);
    CHECK(eta > 0);
    CHECK(g.arrivals > 0);
    CHECK(g.events == 0);
    CHECK(std::fabs(seconds - reference_seconds) < 2.0 * kUpdateSeconds * kMaxCompensatedSteps);
    CHECK(std::fabs(x - reference_x) < 0.02 * reference_x);
  }
}

// The pedestrians the crowd does not steer (distant ones) keep integrating their last request: with the move hook alone
// the arrival count still runs out per update, so the distance covered shrinks with the rate.
void TestUnsteeredWithMoveHookOnly() {
  double reference = 0.0;
  for (const int rate : {30, 60, 120, 240}) {
    Reset(1);
    g.mode = Mode::kMoveOnly;
    const Ped& ped = g.peds[0];
    StoreVector(ped.core + kLayout.target, {40.0f, 0.0f, 0.0f});
    SetState(ped, kPanic);
    const std::vector<double> schedule = Schedule(rate, 30.0);
    size_t i = 0;
    for (double steered = 0.0; i < schedule.size() && steered < 90.0; ++i) {
      Update(schedule[i]);
      steered += schedule[i];
    }
    for (; i < schedule.size() && !g.arrivals; ++i) Update(schedule[i], {.steer = false});
    const double x = Position(ped).x;
    if (rate == 30) reference = x;
    std::printf("move-only %s unsteered  %-10s arrival after %7.4f of 40 m\n", Build(), RateName(rate).c_str(), x);
    if (rate > 30) CHECK(x < 0.7 * reference);
  }
}

// The arrival count end to end with the integrator alone: a count of 100 steps of 1/30 s expires after those steps at
// every rate, with skipped updates and slow frames, and a pedestrian covers the same ground.
void TestArrivalCounterLifecycle() {
  constexpr uint32_t kCount = 100;
  constexpr float kPerStep = 0.05f;
  struct Case {
    int rate;
    FrameCost cost;
  };
  const Case cases[] = {{30, OnTime},  {60, OnTime},  {120, OnTime}, {240, OnTime},
                        {60, SlowFrame}, {120, SlowFrame}, {kFrameRateUnlimited, VariableFrame}};
  for (const Case& test : cases) {
    Reset(1);
    const Ped& ped = g.peds[0];
    const std::vector<double> schedule = Schedule(test.rate, 8.0, test.cost);
    g.Store(ped.core + kLayout.eta, kCount);
    StoreVector(ped.core + kLayout.velocity, {kPerStep * float(schedule[0]), 0.0f, 0.0f});
    StoreVector(ped.core + kLayout.position, {0.0f, 0.0f, 0.0f});
    double native_steps = 0.0;
    double longest = 0.0;
    size_t updates = 0;
    for (const double steps : schedule) {
      Update(steps, {.steer = false});
      ++updates;
      longest = std::max(longest, steps);
      if (g.arrivals) break;
      native_steps += steps;
    }
    const double x = Position(ped).x;
    std::printf("%s arrival count %-10s%s %4zu updates, expired after %8.4f steps, %7.4f m of %.2f m\n", Build(),
                RateName(test.rate).c_str(), test.cost == OnTime ? "          " : " slow frames", updates, native_steps,
                x, kCount * double(kPerStep));
    CHECK(g.arrivals == 1);
    CHECK(g.Load(ped.core + kLayout.eta) == 0);
    CHECK(std::fabs(native_steps - kCount) <= 1.0 + longest);
    CHECK(std::fabs(x - kCount * double(kPerStep)) <= double(kPerStep) * (1.0 + longest));
  }
}

void TestSkippedAndRepeatedUpdates() {
  for (const int rate : {30, 60, 120}) {
    Reset(1);
    const Ped& ped = g.peds[0];
    const std::vector<double> schedule = Schedule(rate, 10.0);
    for (size_t i = 0; i < schedule.size(); ++i) Update(schedule[i], {.steer = i % 3 == 0});
    const Run skipped{10.0, Distance({0, 0, 0}, Position(ped))};
    Reset(1);
    for (size_t i = 0; i < schedule.size(); ++i) Update(schedule[i], {.applies = 2});
    const Run repeated{10.0, Distance({0, 0, 0}, Position(g.peds[0]))};
    Reset(1);
    const Run normal = Measure(g.peds[0], schedule);
    std::printf("%s skipped/repeated %-10s normal %8.4f m  steered every third update %8.4f m  applied twice %8.4f m\n",
                Build(), RateName(rate).c_str(), normal.distance, skipped.distance, repeated.distance);
    CHECK(skipped.distance <= normal.distance && skipped.distance > 0.8 * normal.distance);
    CHECK(repeated.distance == normal.distance);
  }
}

void TestSlowFramesAndAccumulatedSteps() {
  for (const int rate : {60, 120, 240, kFrameRateUnlimited}) {
    Reset(1);
    const std::vector<double> schedule = Schedule(rate, 12.0, rate == kFrameRateUnlimited ? VariableFrame : SlowFrame);
    const double longest = *std::max_element(schedule.begin(), schedule.end());
    const Run run = Measure(g.peds[0], schedule);
    const double expected = kWalkMetersPerSecond * (run.seconds - SmoothingLag(30));
    std::printf("%s slow frames %-10s %4zu updates, longest %5.2f steps: %8.4f m in %7.4f s (%+6.2f%% of cruise)\n",
                Build(), RateName(rate).c_str(), schedule.size(), longest, run.distance, run.seconds,
                100.0 * (run.distance / (kWalkMetersPerSecond * run.seconds) - 1.0));
    CHECK(run.distance > 0.9 * expected);
    CHECK(run.distance < 1.1 * kWalkMetersPerSecond * run.seconds);
  }
}

void TestPauseAndResume() {
  for (const int rate : {30, 60, 240}) {
    Reset(1);
    const Ped& ped = g.peds[0];
    const FrameCost cost = CostFor(rate);
    Measure(ped, Schedule(rate, 6.0, cost));
    const Vector3 paused_at = Position(ped);
    g.clock += 30.0;
    StoreClock();
    const Vector3 after_pause = Position(ped);
    CHECK(after_pause.x == paused_at.x && after_pause.z == paused_at.z);
    const double resumed = Measure(ped, Schedule(rate, 4.0, cost)).speed();
    const double settled = Measure(ped, Schedule(rate, 2.0, cost)).speed();
    std::printf("%s pause      %-10s resumed %8.5f m/s  settled %8.5f m/s\n", Build(), RateName(rate).c_str(), resumed,
                settled);
    CHECK(std::fabs(settled / kWalkMetersPerSecond - 1.0) < 0.003);
  }
}

// The title's own 30 Hz lockstep: the production hook leaves every byte of the crowd as the title wrote it.
std::vector<uint64_t> LockstepTrace(Mode mode, uint32_t updates) {
  Reset(4);
  g.mode = mode;
  SetState(g.peds[1], kPanic);
  SetState(g.peds[2], kPanic);
  AddThreat(2.0f, 0.0f);
  std::vector<uint64_t> trace;
  const double steps = FixedFrameStep(kOriginalFrameRate).original_steps;
  for (uint32_t i = 0; i < updates; ++i) {
    if (i == 90) SetState(g.peds[0], kPanic);
    if (i == 150) SetState(g.peds[1], 0);
    Update(steps);
    trace.push_back(StateHash());
  }
  return trace;
}

void TestLockstepIsBitIdentical() {
  const std::vector<uint64_t> original = LockstepTrace(Mode::kOriginal, 450);
  const std::vector<uint64_t> corrected = LockstepTrace(Mode::kCorrected, 450);
  const std::vector<uint64_t> peer = LockstepTrace(Mode::kCorrected, 450);
  CHECK(FixedFrameStep(kOriginalFrameRate).original_steps == 1.0);
  CHECK(original.size() == 450);
  CHECK(corrected == original);
  CHECK(peer == corrected);
  const auto run_at_60 = [](bool lockstep) {
    Reset(4);
    g.mode = Mode::kCorrected;
    g.timing->SetLockstep(lockstep);
    std::vector<uint64_t> trace;
    for (const double steps : Schedule(60, 15.0)) {
      Update(steps);
      trace.push_back(StateHash());
    }
    g.timing->SetLockstep(false);
    return trace;
  };
  const std::vector<uint64_t> high = run_at_60(true);
  CHECK(high.size() == 900);
  CHECK(run_at_60(true) == high);
  CHECK(run_at_60(false) == high);  // co-op at 60 FPS keeps the single player speed
  std::printf("%s lockstep   %zu updates: original, corrected and second peer traces identical = %d\n", Build(),
              original.size(), int(corrected == original && peer == corrected));
}

// The pool hands a slot to a new pedestrian through the title's own allocator, which the production hook watches.
void Respawn(const Ped& ped) {
  g.Store(kLayout.crowd + 24, ped.core);
  g.Store(kLayout.crowd + 9024, 1);
  g.Store(kLayout.crowd + 9028, 0);
  g.Store(kLayout.crowd + 9032, 0);
  Call(crowd_alloc, Registers(0));
}

struct Probe {
  float x;
  float velocity;
  uint32_t eta;
  friend bool operator==(const Probe&, const Probe&) = default;
};

void Arm(const Ped& ped) {
  StoreVector(ped.core + kLayout.position, {0.0f, 0.0f, 0.0f});
  StoreVector(ped.core + kLayout.velocity, {2.0f, 0.0f, 0.0f});
  g.Store(ped.core + kLayout.eta, 1000);
}

Probe IntegrateOnce(const Ped& ped, double steps) {
  g.steps = steps;
  Call(crowd_integrate, Registers(ped.core));
  return {g.LoadF(ped.core + kLayout.position), g.LoadF(ped.core + kLayout.velocity), g.Load(ped.core + kLayout.eta)};
}

void Dirty(const Ped& ped, const std::vector<double>& schedule) {
  Arm(ped);
  for (const double steps : schedule) IntegrateOnce(ped, steps);
}

std::vector<double> Repeat(double steps, size_t count) { return std::vector<double>(count, steps); }

// Whatever a pedestrian's slot held before, the pedestrian the pool hands it to integrates like a first one.
void ExpectCleanAfterSpawn(const std::vector<double>& schedule, uint32_t idle_updates, bool control) {
  Reset(4);
  const double probe = schedule.back() * 2.0;
  for (size_t i = 0; i < 3; ++i) Dirty(g.peds[i], schedule);
  for (uint32_t i = 0; i < idle_updates; ++i) Update(1.0, {.steer = false, .integrate = false});
  if (control) {
    Arm(g.peds[0]);
    Arm(g.peds[3]);
    CHECK(!(IntegrateOnce(g.peds[0], probe) == IntegrateOnce(g.peds[3], probe)));
    Dirty(g.peds[0], schedule);
  }
  for (const Ped& ped : g.peds) Respawn(ped);
  for (const Ped& ped : g.peds) Arm(ped);
  const Probe fresh = IntegrateOnce(g.peds[3], probe);
  CHECK(fresh.velocity == 2.0f);
  for (size_t i = 0; i < 3; ++i) CHECK(IntegrateOnce(g.peds[i], probe) == fresh);
}

void TestSpawnedPedestrianStartsClean() {
  for (const double dirty : {1.0 / 3.0, 0.25, 0.5, 1.0, 2.0}) {
    for (const uint32_t idle : {0u, 1u, 239u, 241u, 3000u}) ExpectCleanAfterSpawn(Repeat(dirty, 5), idle, true);
  }
  for (const int rate : {60, 120, 240, kFrameRateUnlimited}) {
    const FrameCost cost = CostFor(rate);
    std::vector<double> schedule = Schedule(rate, 1.0, cost);
    ExpectCleanAfterSpawn(schedule, 0, false);
  }
}

void TestSlotReuseOnlyResetsTheReusedPedestrian() {
  Reset(2);
  Dirty(g.peds[0], Repeat(1.0 / 3.0, 5));
  Dirty(g.peds[1], Repeat(1.0 / 3.0, 5));
  Respawn(g.peds[0]);
  Arm(g.peds[0]);
  Arm(g.peds[1]);
  const Probe kept = IntegrateOnce(g.peds[1], 2.0 / 3.0);
  const Probe reset = IntegrateOnce(g.peds[0], 2.0 / 3.0);
  CHECK(!(kept == reset));
  CHECK(reset.velocity == 2.0f);
  CHECK(kept.velocity == 4.0f);
}

void TestStateSurvivesAPause() {
  Reset(2);
  Dirty(g.peds[0], Repeat(1.0 / 3.0, 5));
  Dirty(g.peds[1], Repeat(1.0 / 3.0, 5));
  g.clock += 600.0;
  StoreClock();
  for (uint32_t i = 0; i < 20000; ++i) Update(1.0, {.steer = false, .integrate = false});
  Arm(g.peds[0]);
  Arm(g.peds[1]);
  CHECK(IntegrateOnce(g.peds[0], 2.0 / 3.0) == IntegrateOnce(g.peds[1], 2.0 / 3.0));
}

void TestLockstepStandsAsideAndDropsState() {
  Reset(2);
  Dirty(g.peds[0], Repeat(0.5, 5));
  g.timing->SetLockstep(true);
  Arm(g.peds[0]);
  Arm(g.peds[1]);
  const Probe title = IntegrateOnce(g.peds[1], 1.0);
  CHECK(IntegrateOnce(g.peds[0], 1.0) == title);
  CHECK(title.velocity == 2.0f);
  g.timing->SetLockstep(false);
  Arm(g.peds[0]);
  Arm(g.peds[1]);
  CHECK(IntegrateOnce(g.peds[0], 0.5) == IntegrateOnce(g.peds[1], 0.5));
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

struct TestMemory {
  uint32_t Load32(uint32_t at) const { return g.Load(at); }
  void Store32(uint32_t at, uint32_t value) const { g.Store(at, value); }
  float LoadFloat(uint32_t at) const { return g.LoadF(at); }
  void StoreFloat(uint32_t at, float value) const { g.StoreF(at, value); }
};

void crackdown_crowd_move_step(PPCRegister& move) {
  if (g.mode != Mode::kOriginal) ApplyCrowdMoveStep(move.f64, g.steps);
}

void crackdown_crowd_ped_spawn(PPCRegister& ped) {
  if (g.mode == Mode::kCorrected) g.timing->Spawned(ped);
}

void crackdown_crowd_smoothing_step(PPCContext& ctx) {
  if (g.mode == Mode::kCorrected) g.timing->Smooth(ctx, g.steps);
}

void crackdown_crowd_integrate_step(PPCContext& ctx) {
  if (g.mode == Mode::kCorrected) g.timing->Integrate(ctx, TestMemory{}, kLayout.velocity, kLayout.eta, g.steps);
}

REX_EXTERN(crowd_zone) { ctx.r3.u64 = 0; }
REX_EXTERN(crowd_path_check) { ctx.r3.u64 = 0; }
REX_EXTERN(crowd_ground_ray) { ctx.f1.f64 = 100.0; }
REX_EXTERN(crowd_ray_begin) {}
REX_EXTERN(crowd_ray_cast) { StoreBE32(g.At(ctx.r4.u32 + 148), 0, 0); }
REX_EXTERN(crowd_ray_end_a) {}
REX_EXTERN(crowd_ray_end_b) {}
REX_EXTERN(crowd_event) { ++g.events; }
REX_EXTERN(crowd_arrival_a) { ++g.arrivals; }
REX_EXTERN(crowd_arrival_b) {}
#if defined(CRACKDOWN_CROWD_CRITICAL)
REX_EXTERN(crowd_critical_enter) {}
REX_EXTERN(crowd_critical_leave) {}
#endif

int main() {
  g.base = ReserveGuestMemory();
  if (!g.base) return 1;
  TestOriginalDefectAndCorrection();
  TestSettledSpeed();
  TestWalkingToRunning();
  TestFleeingFromThreat();
  TestArrivalDistance();
  TestUnsteeredPedestrian();
  TestUnsteeredWithMoveHookOnly();
  TestArrivalCounterLifecycle();
  TestSkippedAndRepeatedUpdates();
  TestSlowFramesAndAccumulatedSteps();
  TestPauseAndResume();
  TestSpawnedPedestrianStartsClean();
  TestSlotReuseOnlyResetsTheReusedPedestrian();
  TestStateSurvivesAPause();
  TestLockstepStandsAsideAndDropsState();
  TestLockstepIsBitIdentical();
  return check::Finish(kTitleUpdate6 ? "crowd_guest_tu6_tests" : "crowd_guest_base_tests");
}

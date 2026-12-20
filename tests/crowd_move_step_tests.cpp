#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

#include "check.h"
#include "crowd_move_step.h"
#include "crowd_timing.h"
#include "frame_timing.h"

using namespace crackdown;

namespace {

// One 1/30 s move of a walking and a panicked running pedestrian.
constexpr float kWalkMove = 1.25f / 30.0f;
constexpr float kRunMove = 2.0f * kWalkMove;

double DistanceAtRate(float move, int rate) {
  const FrameStep step = FixedFrameStep(rate);
  double total = 0.0;
  for (int frame = 0; frame < rate; ++frame) {
    total += ScaleCrowdMove(move, step.original_steps);
  }
  return total;
}

void TestThirtyFpsUnchanged() {
  CHECK(FixedFrameStep(30).original_steps == 1.0);
  for (const float move : {0.0f, kWalkMove, kRunMove, 0.123456f}) {
    CHECK(ScaleCrowdMove(move, 1.0) == move);
  }
}

void TestEqualDistanceAtFixedRates() {
  for (const int rate : {30, 60, 90, 120, 144, 165, 240}) {
    CHECK(std::fabs(DistanceAtRate(kWalkMove, rate) - 30.0 * kWalkMove) < 1e-4);
    CHECK(std::fabs(DistanceAtRate(kRunMove, rate) - 30.0 * kRunMove) < 1e-4);
  }
}

void TestVariableFrameTimes() {
  // A second of Unlimited frames at 60, 120 and 240 FPS, including slow 30 FPS frames.
  std::vector<double> intervals;
  intervals.insert(intervals.end(), 10, 1.0 / 30.0);
  intervals.insert(intervals.end(), 40, 1.0 / 120.0);
  intervals.insert(intervals.end(), 80, 1.0 / 240.0);
  double total = 0.0;
  for (const double interval : intervals) {
    total += ScaleCrowdMove(kRunMove, StepFromSeconds(interval).original_steps);
  }
  CHECK(std::fabs(total - 30.0 * kRunMove) < 1e-4);
}

void TestSkippedAndCaughtUpUpdates() {
  // A 1/15 s update is two 1/30 s steps, and a caught-up 3/30 s update is three.
  CHECK(std::fabs(ScaleCrowdMove(kWalkMove, StepFromSeconds(1.0 / 15.0).original_steps) - 2.0f * kWalkMove) <
        1e-7f);
  CHECK(std::fabs(ScaleCrowdMove(kWalkMove, StepFromSeconds(3.0 / 30.0).original_steps) - 3.0f * kWalkMove) <
        1e-7f);
}

void TestDegenerateStepsPassThrough() {
  CHECK(ScaleCrowdMove(kWalkMove, 0.0) == kWalkMove);
  CHECK(ScaleCrowdMove(kWalkMove, -1.0) == kWalkMove);
  const float unchanged = ScaleCrowdMove(kWalkMove, std::numeric_limits<double>::quiet_NaN());
  CHECK(unchanged == kWalkMove);
}

void TestSmoothingBlend() {
  constexpr float kAlpha = 0.05f;
  CHECK(BlendPerOriginalStep(kAlpha, 1.0) == kAlpha);
  for (const double steps : {0.0, -1.0, std::numeric_limits<double>::quiet_NaN()}) {
    CHECK(BlendPerOriginalStep(kAlpha, steps) == kAlpha);
  }
  CHECK(BlendPerOriginalStep(0.0f, 0.5) == 0.0f && BlendPerOriginalStep(1.0f, 0.5) == 1.0f);
  for (const float alpha : {0.05f, 0.3f, 0.9f}) {
    CHECK(BlendPerOriginalStep(alpha, 0.5) == float(1.0 - std::sqrt(1.0 - double(alpha))));
  }
  // Blending toward a steady target for N updates leaves the same gap whatever the update length.
  for (const double steps : {0.125, 0.25, 0.5, 2.0, 3.0}) {
    const float alpha = BlendPerOriginalStep(kAlpha, steps);
    CHECK(alpha > 0.0f && alpha < 1.0f);
    const double updates = 30.0 / steps;
    CHECK(std::fabs(std::pow(1.0 - alpha, updates) - std::pow(1.0 - kAlpha, 30.0)) < 1e-6);
  }
}

void TestArrivalCountConsumption() {
  CrowdStepBook book;
  CrowdStepBook::Ped& ped = book.For(0x82E61D40);
  for (uint32_t remaining = 10; remaining; --remaining) CHECK(TakeArrivalSteps(ped, 1.0, remaining) == 1);
  CHECK(TakeArrivalSteps(ped, 1.0, 0) == 0);

  // Half steps consume one count every second update, a third of a step every third.
  uint32_t used = 0;
  for (int i = 0; i < 60; ++i) used += TakeArrivalSteps(ped, 0.5, 1000);
  CHECK(used == 30);
  used = 0;
  for (int i = 0; i < 90; ++i) used += TakeArrivalSteps(ped, 1.0 / 3.0, 1000);
  CHECK(used == 30);

  // A caught-up update takes several counts but never more than remain, and never leaves a debt behind.
  CHECK(TakeArrivalSteps(ped, 3.0, 1000) == 3);
  CHECK(TakeArrivalSteps(ped, 3.0, 2) == 2);
  CHECK(TakeArrivalSteps(ped, 1.0, 5) == 1);
  CHECK(TakeArrivalSteps(ped, 0.5, 5) == 0);
}

void TestVelocityRatioAndBook() {
  CrowdStepBook book;
  CrowdStepBook::Ped& ped = book.For(0x82E61D40);
  CHECK(TakeVelocityRatio(ped, 0.5) == 1.0);
  CHECK(TakeVelocityRatio(ped, 0.5) == 1.0);
  CHECK(TakeVelocityRatio(ped, 0.25) == 0.5);
  CHECK(TakeVelocityRatio(ped, 1.0) == 4.0);
  CHECK(TakeVelocityRatio(ped, 0.0) == 1.0 && TakeVelocityRatio(ped, -2.0) == 1.0);
  CHECK(&book.For(0x82E61D40) == &ped);
  for (uint32_t i = 0; i < 20000; ++i) book.For(0x82000000 + i * 672).eta_carry = 0.5;
  CHECK(book.For(0x83FFFFF0).id == 0x83FFFFF0);
}

struct FakeRegister {
  uint32_t u32;
};

struct FakeVector {
  float f32[4];
};

struct FakeContext {
  FakeRegister r31;
  FakeVector v0, v12, v13;
};

constexpr uint32_t kPed = 0x82E61D40;
constexpr uint32_t kVelocityOffset = 100;

struct FakeMemory {
  mutable uint32_t eta = 0;
  mutable float velocity[3] = {0.0f, 0.0f, 0.0f};
  uint32_t Load32(uint32_t) const { return eta; }
  void Store32(uint32_t, uint32_t value) const { eta = value; }
  float LoadFloat(uint32_t at) const { return velocity[(at - kPed - kVelocityOffset) / 4]; }
  void StoreFloat(uint32_t at, float value) const { velocity[(at - kPed - kVelocityOffset) / 4] = value; }
};

// A pedestrian whose velocity and arrival count are fresh, integrated for one update of `steps`.
float VelocityAfter(CrowdTiming& timing, double steps) {
  FakeMemory memory;
  memory.eta = 1000;
  memory.velocity[0] = 2.0f;
  FakeContext ctx{};
  ctx.r31.u32 = kPed;
  timing.Integrate(ctx, memory, kVelocityOffset, 0, steps);
  return memory.velocity[0];
}

void TestPoolAddressesNeverEvict() {
  for (const uint32_t stride : {672u, 352u}) {
    CrowdStepBook book;
    for (uint32_t i = 0; i < 1500; ++i) book.For(0x82E64090 + i * stride).eta_carry = double(i + 1);
    for (uint32_t i = 0; i < 1500; ++i) CHECK(book.For(0x82E64090 + i * stride).eta_carry == double(i + 1));
  }
}

void TestReleaseDropsOnlyThatPedestrian() {
  CrowdStepBook book;
  book.For(kPed).steps = 0.5;
  book.For(kPed + 672).steps = 0.25;
  book.Release(kPed);
  CHECK(book.For(kPed).steps == 0.0 && book.For(kPed).eta_carry == 0.0);
  CHECK(book.For(kPed + 672).steps == 0.25);
  book.Release(0x12345670);
  CHECK(book.For(kPed + 672).steps == 0.25);
}

void TestTimingSpawnStartsClean() {
  FakeRegister ped{kPed};
  CrowdTiming dirty;
  CrowdTiming fresh;
  VelocityAfter(dirty, 0.5);
  CHECK(VelocityAfter(dirty, 1.0) != VelocityAfter(fresh, 1.0));
  VelocityAfter(dirty, 0.5);
  dirty.Spawned(ped);
  CHECK(VelocityAfter(dirty, 1.0) == VelocityAfter(fresh, 1.0));
}

void TestTimingStandsAsideInLockstep() {
  CrowdTiming timing;
  FakeRegister ped{kPed};
  VelocityAfter(timing, 0.5);
  timing.SetLockstep(true);
  CHECK(VelocityAfter(timing, 1.0) == 2.0f);
  timing.Spawned(ped);
  FakeContext ctx{};
  ctx.r31.u32 = kPed;
  ctx.v13 = {{0.05f, 0.05f, 0.05f, 0.05f}};
  timing.Smooth(ctx, 1.0);
  CHECK(ctx.v13.f32[0] == 0.05f);
  timing.SetLockstep(false);
  CrowdTiming fresh;
  CHECK(VelocityAfter(timing, 1.0) == VelocityAfter(fresh, 1.0));
}

// Co-op at 60 FPS: the crowd keeps the title's speed, and two PCs that start a session alike stay bit identical.
void TestTimingCorrectsTheLockstepHalfStep() {
  CrowdTiming host;
  CrowdTiming joiner;
  VelocityAfter(joiner, 0.25);
  host.SetLockstep(true);
  joiner.SetLockstep(true);
  VelocityAfter(joiner, 0.5);
  host.Clear();
  joiner.Clear();
  CrowdTiming solo;
  for (int update = 0; update < 4; ++update) {
    const float expected = VelocityAfter(solo, 0.5);
    CHECK(VelocityAfter(host, 0.5) == expected);
    CHECK(VelocityAfter(joiner, 0.5) == expected);
  }
  FakeContext ctx{};
  ctx.r31.u32 = kPed;
  ctx.v13 = {{0.05f, 0.05f, 0.05f, 0.05f}};
  host.Smooth(ctx, 0.5);
  CHECK(std::fabs(ctx.v13.f32[0] - BlendPerOriginalStep(0.05f, 0.5)) < 1e-7f);
}

void TestTimingLockstepTransitionsDropState() {
  CrowdTiming timing;
  CrowdTiming fresh;
  VelocityAfter(timing, 0.5);
  timing.SetLockstep(true);
  timing.SetLockstep(true);
  timing.SetLockstep(false);
  CHECK(VelocityAfter(timing, 1.0) == VelocityAfter(fresh, 1.0));
}

}  // namespace

int main() {
  TestPoolAddressesNeverEvict();
  TestReleaseDropsOnlyThatPedestrian();
  TestTimingSpawnStartsClean();
  TestTimingStandsAsideInLockstep();
  TestTimingLockstepTransitionsDropState();
  TestTimingCorrectsTheLockstepHalfStep();
  TestSmoothingBlend();
  TestArrivalCountConsumption();
  TestVelocityRatioAndBook();
  TestThirtyFpsUnchanged();
  TestEqualDistanceAtFixedRates();
  TestVariableFrameTimes();
  TestSkippedAndCaughtUpUpdates();
  TestDegenerateStepsPassThrough();
  return check::Finish("crowd_move_step_tests");
}

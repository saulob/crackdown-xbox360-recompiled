#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>

#include "crowd_move_step.h"

namespace crackdown {

// Per-pedestrian timing state of the crowd hooks. They stand aside for lockstep's 1/30 s update, which is the title's
// own. The state is dropped on entering and leaving lockstep and when its rate is agreed, so both PCs start alike.
class CrowdTiming {
 public:
  template <typename Register>
  void Spawned(Register& ped) {
    const std::lock_guard lock(mutex_);
    book_.Release(ped.u32);
  }

  template <typename Context, typename Memory>
  void Integrate(Context& ctx, const Memory& memory, uint32_t velocity_offset, uint32_t arrival_offset, double steps) {
    if (StandsAside(steps)) return;
    const std::lock_guard lock(mutex_);
    ApplyCrowdIntegration(book_, memory, ctx.r31.u32, velocity_offset, arrival_offset, steps);
  }

  template <typename Context>
  void Smooth(Context& ctx, double steps) {
    if (StandsAside(steps)) return;
    const std::lock_guard lock(mutex_);
    ApplyCrowdSmoothing(book_, ctx.r31.u32, ctx.v0.f32, ctx.v12.f32, ctx.v13.f32, steps);
  }

  void SetLockstep(bool active) {
    if (lockstep_.load(std::memory_order_relaxed) == active) return;
    const std::lock_guard lock(mutex_);
    lockstep_.store(active, std::memory_order_relaxed);
    book_.Clear();
  }

  void Clear() {
    const std::lock_guard lock(mutex_);
    book_.Clear();
  }

 private:
  bool StandsAside(double steps) const { return steps == 1.0 && lockstep_.load(std::memory_order_relaxed); }

  std::mutex mutex_;
  std::atomic<bool> lockstep_{false};
  CrowdStepBook book_;
};

}  // namespace crackdown

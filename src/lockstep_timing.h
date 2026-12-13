#pragma once

#include <algorithm>
#include <cstdint>

#include <rex/ppc/hook.h>

#include "be_bytes.h"
#include "frame_timing.h"
#include "guest_layout.h"

namespace crackdown::lockstep {

inline constexpr uint32_t kFixedStepOffset = 13;
inline constexpr uint32_t kSuspendedOffset = 14;
inline constexpr uint32_t kLogicalTickOffset = 16;

inline uint8_t* At(uint8_t* base, uint32_t address) {
  return rex::memory::GuestPtr<uint8_t*>(base, address);
}

inline uint32_t Session(uint8_t* base, const GuestLayout& layout) {
  return LoadBE32(At(base, layout.coop_session), 0);
}

inline bool Active(uint8_t* base, const GuestLayout& layout) { return Session(base, layout) != 0; }

// The timing object, 0 before the title creates one.
inline uint32_t TimingObject(uint8_t* base, const GuestLayout& layout) {
  return LoadBE32(At(base, layout.timing_object), 0);
}

// The frame number, 0 without a timing object.
inline uint32_t LogicalTick(uint8_t* base, const GuestLayout& layout) {
  const uint32_t timing = TimingObject(base, layout);
  return timing ? LoadBE32(At(base, timing + kLogicalTickOffset), 0) : 0;
}

// The title sets this byte inside the simulation update when it cannot run one, the peer's input for the tick not being
// in yet; the frame still draws and the tick is retried on the next one. The rest of the frame (the post-update work of
// the main loop and the timing update) skips its per-tick part while it is set.
inline bool Suspended(uint8_t* base, const GuestLayout& layout) {
  const uint32_t timing = TimingObject(base, layout);
  return timing && *At(base, timing + kSuspendedOffset) != 0;
}

inline void Hold(uint8_t* base, const GuestLayout& layout) {
  if (const uint32_t timing = TimingObject(base, layout)) *At(base, timing + kSuspendedOffset) = 1;
}

// One co-op simulation update. A tick of the title is the whole main-loop frame, not the simulation update alone, so a
// frame runs exactly one update; before the session rate is agreed the frame is held as the title holds one.
template <typename Original>
void CoopSimulationUpdate(uint8_t* base, const GuestLayout& layout, bool ready, Original&& original) {
  if (!ready) {
    Hold(base, layout);
    return;
  }
  original();
}

// Co-op runs the title's own step at the negotiated session rate: the shipped fixed 1/30 s step, or its variable-step
// 1/60 s path. The limiter is the same one single-player uses for that rate.
inline void ApplyShippedTiming(uint8_t* base, const GuestLayout& layout) {
  if (const uint32_t timing = TimingObject(base, layout)) {
    *At(base, timing + kFixedStepOffset) = 1;
  }
  StoreBE32(At(base, layout.limiter_frame_rate), 0, LimiterFrameRateFor(kOriginalFrameRate));
}

inline void ApplyCoopTiming(uint8_t* base, const GuestLayout& layout, int rate) {
  if (rate == kOriginalFrameRate) {
    ApplyShippedTiming(base, layout);
    return;
  }
  if (const uint32_t timing = TimingObject(base, layout)) {
    *At(base, timing + kFixedStepOffset) = 0;
  }
  StoreBE32(At(base, layout.limiter_frame_rate), 0, LimiterFrameRateFor(rate));
}

// The timing update around its original. Outside co-op, +16 counts the title's 1/30 s steps: this tops what the original
// added up to the frame's real step. In co-op the frame number advances exactly once per simulation update: the fixed
// 30 Hz path does that itself, the 60 Hz variable-step path does not, so this adds it before the rest of the update.
template <typename Original>
void UpdateLogicalTick(uint8_t* base, const GuestLayout& layout, double original_steps, double& fraction,
                       int session_rate, Original&& original) {
  const uint32_t timing = TimingObject(base, layout);
  if (timing && Active(base, layout)) {
    fraction = 0.0;
    *At(base, timing + kFixedStepOffset) = session_rate == kOriginalFrameRate ? 1 : 0;
    const bool suspended = *At(base, timing + kSuspendedOffset) != 0;
    if (!suspended && session_rate != kOriginalFrameRate) {
      StoreBE32(At(base, timing + kLogicalTickOffset), 0, LoadBE32(At(base, timing + kLogicalTickOffset), 0) + 1);
    }
    original();
    return;
  }
  const bool counting = timing && !*At(base, timing + kSuspendedOffset);
  const uint32_t before = counting ? LoadBE32(At(base, timing + kLogicalTickOffset), 0) : 0;
  original();
  if (!counting) return;
  const uint32_t after = LoadBE32(At(base, timing + kLogicalTickOffset), 0);
  fraction = std::max(0.0, fraction + original_steps - double(after - before));
  if (const uint32_t whole = TakeWhole(fraction)) StoreBE32(At(base, timing + kLogicalTickOffset), 0, after + whole);
}

}  // namespace crackdown::lockstep

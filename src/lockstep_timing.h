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

// Co-op is lockstep: each peer keys its input to the timing object's frame number and waits for the other's input of the
// same number, so the title's shipped timing must drive that number while the session object exists.
inline bool Active(uint8_t* base, const GuestLayout& layout) {
  return LoadBE32(At(base, layout.coop_session), 0) != 0;
}

// The frame number, 0 without a timing object.
inline uint32_t LogicalTick(uint8_t* base, const GuestLayout& layout) {
  const uint32_t timing = LoadBE32(At(base, layout.timing_object), 0);
  return timing ? LoadBE32(At(base, timing + kLogicalTickOffset), 0) : 0;
}

// Undoes the variable-step mode of a higher frame rate.
inline void RestoreShippedTiming(uint8_t* base, const GuestLayout& layout) {
  if (const uint32_t timing = LoadBE32(At(base, layout.timing_object), 0)) *At(base, timing + kFixedStepOffset) = 1;
  StoreBE32(At(base, layout.limiter_frame_rate), 0, LimiterFrameRateFor(kOriginalFrameRate));
}

// The timing update around its original. Outside lockstep, +16 counts the title's 1/30 s steps: this tops what the
// original added up to the frame's real step. The fraction never goes negative, so a granted tick is never taken back.
template <typename Original>
void UpdateLogicalTick(uint8_t* base, const GuestLayout& layout, double original_steps, double& fraction,
                       Original&& original) {
  const uint32_t timing = LoadBE32(At(base, layout.timing_object), 0);
  if (timing && Active(base, layout)) {
    *At(base, timing + kFixedStepOffset) = 1;
    fraction = 0.0;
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

#pragma once

#include <bit>
#include <cstdint>

#include <rex/ppc/context.h>

#include "be_bytes.h"
#include "guest_layout.h"
#include "lockstep_timing.h"

namespace crackdown::ocean {

inline constexpr int32_t kOceanRegion = -1;
inline constexpr uint32_t kSurfaceHeight = 260;

// The water height query (r4 = position, r5 = region, result in f1). For the ocean it adds two wave layers sampled
// from GPU-rendered textures, which the renderer copies back without waiting for the GPU, so two PCs read different
// bytes for the same position. Title Update 6's own query skips those layers in its multiplayer modes and answers the
// calm surface; co-op takes that same answer on both builds so the shared simulation never reads GPU output.
template <typename Original>
void LockstepHeight(PPCContext& ctx, uint8_t* base, const GuestLayout& layout, Original&& original) {
  const uint32_t water = LoadBE32(lockstep::At(base, layout.water_manager), 0);
  if (!water || static_cast<int32_t>(ctx.r5.u32) != kOceanRegion || !lockstep::Active(base, layout)) {
    original();
    return;
  }
  ctx.f1.f64 = double(std::bit_cast<float>(LoadBE32(lockstep::At(base, water + kSurfaceHeight), 0)));
}

}  // namespace crackdown::ocean

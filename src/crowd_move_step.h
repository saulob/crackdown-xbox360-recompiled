#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

#include "frame_timing.h"

namespace crackdown {

// The ambient crowd moves a pedestrian once per update by a step the title sized for its 1/30 s update; scale that
// displacement to the update's length so walk, run and panic keep their world speed at every frame rate.
constexpr float ScaleCrowdMove(float move, double steps) {
  return ScalePerOriginalStep(move, steps);
}

// The register the hook rewrites holds the move as a double; an update of the title's own length leaves it untouched.
inline void ApplyCrowdMoveStep(double& move_register, double steps) {
  if (steps != 1.0) {
    move_register = double(ScaleCrowdMove(float(move_register), steps));
  }
}

// Per pedestrian: the update length its velocity was sized for and the unconsumed fraction of an arrival-count step.
// Keyed by guest address; the title's pool reuses addresses, so the spawn hook releases the entry.
class CrowdStepBook {
 public:
  struct Ped {
    uint32_t id = 0;
    double steps = 0.0;
    double eta_carry = 0.0;
  };

  Ped& For(uint32_t id) {
    const size_t first = FirstSlot(id);
    Ped* free_slot = nullptr;
    for (size_t probe = 0; probe < kProbes; ++probe) {
      Ped& slot = slots_[(first + probe) & (kSlots - 1)];
      if (slot.id == id) return slot;
      if (!free_slot && slot.id == 0) free_slot = &slot;
    }
    Ped& taken = free_slot ? *free_slot : slots_[first];
    taken = Ped{.id = id};
    return taken;
  }

  void Release(uint32_t id) {
    const size_t first = FirstSlot(id);
    for (size_t probe = 0; probe < kProbes; ++probe) {
      Ped& slot = slots_[(first + probe) & (kSlots - 1)];
      if (slot.id == id) {
        slot = Ped{};
        return;
      }
    }
  }

  void Clear() { slots_ = {}; }

 private:
  static constexpr size_t kSlots = 4096;
  static constexpr size_t kProbes = 16;

  static size_t FirstSlot(uint32_t id) { return (size_t(id >> 4) * 2654435761u) & (kSlots - 1); }

  std::array<Ped, kSlots> slots_{};
};

// The arrival count is whole 1/30 s updates; the remainder of `steps` carries. Exactly one at the title's own length.
inline uint32_t TakeArrivalSteps(CrowdStepBook::Ped& ped, double steps, uint32_t remaining) {
  if (steps == 1.0 || !(steps > 0.0)) {
    ped.eta_carry = 0.0;
    return remaining ? 1 : 0;
  }
  constexpr double kRoundingSlack = 1e-9;
  ped.eta_carry += steps;
  const double whole = std::floor(ped.eta_carry + kRoundingSlack);
  ped.eta_carry = std::max(ped.eta_carry - whole, 0.0);
  if (whole >= remaining) {
    ped.eta_carry = 0.0;
    return remaining;
  }
  return uint32_t(whole);
}

// The velocity is a displacement per update; the ratio moves it into the length of the update that integrates it.
inline double TakeVelocityRatio(CrowdStepBook::Ped& ped, double steps) {
  if (!(steps > 0.0)) return 1.0;
  const double ratio = ped.steps > 0.0 && ped.steps != steps ? steps / ped.steps : 1.0;
  ped.steps = steps;
  return ratio;
}

// Before the integrator loads the velocity: rescales it and makes the integrator's own `count - 1` leave
// `count - consumed`.
template <typename Memory>
void ApplyCrowdIntegration(CrowdStepBook& book, Memory& memory, uint32_t ped, uint32_t velocity_offset,
                           uint32_t eta_offset, double steps) {
  const uint32_t remaining = memory.Load32(ped + eta_offset);
  if (remaining == 0 || remaining > 0x7FFFFFFFu) return;
  CrowdStepBook::Ped& state = book.For(ped);
  const double ratio = TakeVelocityRatio(state, steps);
  if (ratio != 1.0) {
    for (uint32_t axis = 0; axis < 3; ++axis) {
      const uint32_t at = ped + velocity_offset + axis * 4;
      memory.StoreFloat(at, float(double(memory.LoadFloat(at)) * ratio));
    }
  }
  const uint32_t consumed = TakeArrivalSteps(state, steps, remaining);
  if (consumed != 1) memory.Store32(ped + eta_offset, remaining + 1 - consumed);
}

// After the smoothing factor is splatted: moves the previous velocity and its gap into this update's length and takes
// the factor that closes the same share of the gap in `steps` updates.
inline void ApplyCrowdSmoothing(CrowdStepBook& book, uint32_t ped, float (&previous)[4], float (&gap)[4],
                                float (&factor)[4], double steps) {
  const double ratio = TakeVelocityRatio(book.For(ped), steps);
  if (ratio != 1.0) {
    // A recompiled vector register holds the guest's words reversed: x, y, z are lanes 3, 2, 1 and w is lane 0.
    for (size_t axis = 1; axis < 4; ++axis) {
      const float before = previous[axis];
      previous[axis] = float(double(before) * ratio);
      gap[axis] += before - previous[axis];
    }
  }
  for (float& lane : factor) lane = BlendPerOriginalStep(lane, steps);
}

}  // namespace crackdown

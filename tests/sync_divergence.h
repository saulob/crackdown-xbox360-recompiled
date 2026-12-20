#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace crackdown::coop {

struct SyncTick {
  uint32_t tick = 0;
  uint32_t step_bits = 0;
  uint32_t frame_ms = 0;
  uint64_t sum_bits = 0;
  uint32_t held_before = 0;
};

struct Divergence {
  std::optional<uint32_t> last_equal;
  std::optional<uint32_t> first_divergent;
  size_t compared = 0;
};

inline bool SameTick(const SyncTick& a, const SyncTick& b) {
  return a.tick == b.tick && a.step_bits == b.step_bits && a.frame_ms == b.frame_ms && a.sum_bits == b.sum_bits;
}

// Two peers' ticks matched by tick number: the last tick both recorded alike before the first one they did not.
inline Divergence Compare(const std::vector<SyncTick>& a, const std::vector<SyncTick>& b) {
  std::map<uint32_t, const SyncTick*> other;
  for (const SyncTick& t : b) other[t.tick] = &t;
  std::map<uint32_t, const SyncTick*> ordered;
  for (const SyncTick& t : a) ordered[t.tick] = &t;
  Divergence result;
  for (const auto& [tick, mine] : ordered) {
    const auto it = other.find(tick);
    if (it == other.end()) continue;
    ++result.compared;
    if (!SameTick(*mine, *it->second)) {
      result.first_divergent = tick;
      return result;
    }
    result.last_equal = tick;
  }
  return result;
}

}  // namespace crackdown::coop

#pragma once

// DEBUG_SAULO: temporary co-op desync trace. Remove once shared 60 FPS co-op is validated.

#include <array>
#include <cstdint>
#include <cstdio>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <rex/ppc/context.h>

namespace crackdown::coop {

// The co-op sync checksum is the x, y and z of both players' bodies, summed into a double from tick 11 on. The players
// sit at these network manager offsets; each body's +32 interface returns the position from its slot 12.
inline constexpr std::array<uint32_t, 2> kPlayerSlots = {1048, 1052};
inline constexpr uint32_t kBodyInterface = 32;
inline constexpr uint32_t kBodyPositionSlot = 12;
inline constexpr uint32_t kChecksumValue = 56;
// The sync object's (frame, checksum) lists: the check compares received +52 with local +92 and received +72 with
// local +112. A node links on at +4 and holds its frame at +8 and its checksum at +16.
inline constexpr std::array<std::array<uint32_t, 2>, 2> kSyncListPairs = {{{92, 52}, {112, 72}}};
inline constexpr uint32_t kNodeNext = 4;
inline constexpr uint32_t kNodeFrame = 8;
inline constexpr uint32_t kNodeValue = 16;
// The ocean's wave time for the next frame and for this one, and the wave buffer the height query reads.
inline constexpr uint32_t kWaterNextTime = 280;
inline constexpr uint32_t kWaterTime = 284;
inline constexpr uint32_t kWaterBuffer = 360;

struct WaterState {
  uint32_t next_bits = 0;
  uint32_t time_bits = 0;
  uint32_t buffer = 0;
  friend bool operator==(const WaterState&, const WaterState&) = default;
};

struct SyncTick {
  uint32_t tick = 0;
  uint32_t step_bits = 0;
  uint32_t frame_ms = 0;
  uint32_t delta_bits = 0;  // the frame delta the title reads this tick
  uint64_t sum_bits = 0;
  bool bodies = false;
  std::array<uint32_t, 6> body_bits{};
  std::optional<WaterState> water{};
  uint32_t held_before = 0;  // local only: held frames since the previous tick
};

// Everything before " |" is the same on both players when the tick matched; the rest is this player's own pacing.
inline std::string SyncTickText(const SyncTick& t) {
  char line[320];
  int n = std::snprintf(line, sizeof(line), "tick=%u step=%08X ms=%u delta=%08X sum=%016llX", t.tick, t.step_bits,
                        t.frame_ms, t.delta_bits, static_cast<unsigned long long>(t.sum_bits));
  if (t.bodies) {
    n += std::snprintf(line + n, sizeof(line) - n, " p1=%08X,%08X,%08X p2=%08X,%08X,%08X", t.body_bits[0],
                       t.body_bits[1], t.body_bits[2], t.body_bits[3], t.body_bits[4], t.body_bits[5]);
  }
  if (t.water) {
    n += std::snprintf(line + n, sizeof(line) - n, " water=%08X,%08X,%u", t.water->next_bits, t.water->time_bits,
                       t.water->buffer);
  }
  std::snprintf(line + n, sizeof(line) - n, " | held=%u", t.held_before);
  return line;
}

inline bool SameTick(const SyncTick& a, const SyncTick& b) {
  return a.tick == b.tick && a.step_bits == b.step_bits && a.frame_ms == b.frame_ms && a.delta_bits == b.delta_bits &&
         a.sum_bits == b.sum_bits && a.bodies == b.bodies && (!a.bodies || a.body_bits == b.body_bits) &&
         a.water == b.water;
}

class SyncTrace {
 public:
  static constexpr size_t kCapacity = 600;

  void Record(const SyncTick& tick) {
    ring_[next_ % kCapacity] = tick;
    ++next_;
  }

  std::vector<SyncTick> Recent(size_t count) const {
    const size_t stored = next_ < kCapacity ? next_ : kCapacity;
    count = count < stored ? count : stored;
    std::vector<SyncTick> out;
    for (size_t i = next_ - count; i < next_; ++i) out.push_back(ring_[i % kCapacity]);
    return out;
  }

  void Reset() { next_ = 0; }

 private:
  std::array<SyncTick, kCapacity> ring_{};
  size_t next_ = 0;
};

struct Divergence {
  std::optional<uint32_t> last_equal;
  std::optional<uint32_t> first_divergent;
  size_t compared = 0;
};

// Two players' ticks matched by tick number: the last tick both recorded alike before the first one they did not.
inline Divergence Compare(const std::vector<SyncTick>& a, const std::vector<SyncTick>& b) {
  std::map<uint32_t, const SyncTick*> other;
  for (const SyncTick& t : b) other[t.tick] = &t;
  Divergence result;
  std::map<uint32_t, const SyncTick*> ordered;
  for (const SyncTick& t : a) ordered[t.tick] = &t;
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

struct SyncEntry {
  uint32_t frame = 0;
  uint64_t local = 0;
  std::optional<uint64_t> remote;
};

// The game's own local and received checksums by frame, oldest first; the first entry with a different received value
// is the frame the sync check failed on.
inline std::vector<SyncEntry> PairEntries(const std::map<uint32_t, uint64_t>& local,
                                          const std::map<uint32_t, uint64_t>& remote) {
  std::vector<SyncEntry> out;
  for (const auto& [frame, value] : local) {
    SyncEntry entry{frame, value, std::nullopt};
    if (const auto it = remote.find(frame); it != remote.end()) entry.remote = it->second;
    out.push_back(entry);
  }
  return out;
}

void RecordSyncTick(PPCContext& ctx, uint8_t* base, uint32_t tick, float step, float delta);
void NoteHeldFrame();
void LogSyncTrace(uint8_t* base);

}  // namespace crackdown::coop

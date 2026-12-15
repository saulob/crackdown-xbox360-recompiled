// DEBUG_SAULO: temporary co-op desync trace. Remove once shared 60 FPS co-op is validated.

#include "coop_sync_trace.h"

#include <bit>
#include <cstring>
#include <format>

#include <rex/logging/log_category.h>
#include <rex/ppc/context.h>
#include <rex/ppc/recompiled_code.h>

#include "guest_checked_memory.h"
#include "guest_layout.h"
#include "lockstep_timing.h"

namespace crackdown::coop {
namespace {

constexpr size_t kLoggedTicks = 240;
constexpr size_t kLoggedEntries = 120;
constexpr uint32_t kMaxListNodes = 4096;
constexpr uint32_t kChecksumFirstTick = 10;

SyncTrace g_trace;
uint32_t g_held = 0;
uint32_t g_session = 0;

std::optional<uint64_t> Load64(const guest::CheckedMemory& memory, uint32_t address) {
  const auto high = memory.Load32(address);
  const auto low = memory.Load32(address + 4);
  if (!high || !low) return std::nullopt;
  return uint64_t(*high) << 32 | *low;
}

// The body position as the game's checksum reads it: the interface's slot 12 called with a result buffer.
std::optional<std::array<uint32_t, 3>> BodyPosition(PPCContext& ctx, uint8_t* base, const guest::CheckedMemory& memory,
                                                   uint32_t player) {
  const auto body = memory.Load32(player + Layout().player_sync_body);
  if (!body || !*body) return std::nullopt;
  const uint32_t face = *body + kBodyInterface;
  const auto vtable = memory.Load32(face);
  const auto slot = vtable ? memory.Load32(*vtable + kBodyPositionSlot) : std::nullopt;
  PPCFunc* position = slot ? rex::ppc::ResolveFunction(*slot) : nullptr;
  if (!position) return std::nullopt;
  const PPCContext saved = ctx;
  const uint32_t buffer = (ctx.r1.u32 - 0x100) & ~0xFu;
  ctx.r1.u64 = buffer - 0x100;
  ctx.r3.u64 = buffer;
  ctx.r4.u64 = face;
  position(ctx, base);
  const uint32_t result = ctx.r3.u32;
  ctx = saved;
  std::array<uint32_t, 3> out{};
  for (uint32_t i = 0; i < 3; ++i) {
    const auto lane = memory.Load32(result + 4 * i);
    if (!lane) return std::nullopt;
    out[i] = *lane;
  }
  return out;
}

std::map<uint32_t, uint64_t> ReadList(const guest::CheckedMemory& memory, uint32_t head) {
  std::map<uint32_t, uint64_t> entries;
  auto node = memory.Load32(head);
  for (uint32_t n = 0; node && *node && n < kMaxListNodes; ++n) {
    const auto frame = memory.Load32(*node + kNodeFrame);
    const auto value = Load64(memory, *node + kNodeValue);
    if (!frame || !value) break;
    entries[*frame] = *value;
    node = memory.Load32(*node + kNodeNext);
  }
  return entries;
}

}  // namespace

void NoteHeldFrame() { ++g_held; }

void RecordSyncTick(PPCContext& ctx, uint8_t* base, uint32_t tick, float step, float delta) {
  const GuestLayout& layout = Layout();
  const uint32_t session = lockstep::Session(base, layout);
  if (session != g_session) {
    g_session = session;
    g_trace.Reset();
  }
  const guest::CheckedMemory memory = guest::CheckedMemory::ForGuestThread();
  if (!memory) return;
  SyncTick t;
  t.tick = tick;
  t.step_bits = std::bit_cast<uint32_t>(step);
  const uint8_t* measured = memory.View(layout.measured_frame_valid, 1, false);
  if (measured && *measured) t.frame_ms = memory.Load32(layout.measured_frame_ms).value_or(0);
  t.delta_bits = std::bit_cast<uint32_t>(delta);
  t.sum_bits = Load64(memory, layout.sync_checksum_manager + kChecksumValue).value_or(0);
  if (const auto water = memory.Load32(layout.water_manager); water && *water) {
    const auto next = memory.Load32(*water + kWaterNextTime);
    const auto time = memory.Load32(*water + kWaterTime);
    const auto buffer = memory.Load32(*water + kWaterBuffer);
    if (next && time && buffer) t.water = WaterState{*next, *time, *buffer};
  }
  t.held_before = g_held;
  g_held = 0;
  const auto network = memory.Load32(layout.network_manager);
  if (tick > kChecksumFirstTick && network && *network) {
    t.bodies = true;
    for (size_t p = 0; p < kPlayerSlots.size() && t.bodies; ++p) {
      const auto player = memory.Load32(*network + kPlayerSlots[p]);
      const auto position = player && *player ? BodyPosition(ctx, base, memory, *player) : std::nullopt;
      if (!position) {
        t.bodies = false;
        break;
      }
      std::memcpy(&t.body_bits[3 * p], position->data(), sizeof(*position));
    }
  }
  g_trace.Record(t);
}

void LogSyncTrace(uint8_t* base) {
  const guest::CheckedMemory memory = guest::CheckedMemory::ForGuestThread();
  REXLOG_INFO("[DEBUG_SAULO] co-op sync trace: last {} ticks, then the game's local/received checksums by frame",
              kLoggedTicks);
  for (const SyncTick& t : g_trace.Recent(kLoggedTicks)) {
    REXLOG_INFO("[DEBUG_SAULO] sync {}", SyncTickText(t));
  }
  const uint32_t sync = lockstep::Session(base, Layout());
  if (!memory || !sync) return;
  for (const auto& [local, remote] : kSyncListPairs) {
    const std::vector<SyncEntry> entries = PairEntries(ReadList(memory, sync + local), ReadList(memory, sync + remote));
    const size_t first = entries.size() > kLoggedEntries ? entries.size() - kLoggedEntries : 0;
    for (size_t i = first; i < entries.size(); ++i) {
      const SyncEntry& e = entries[i];
      REXLOG_INFO("[DEBUG_SAULO] sync entry list={} frame={} local={:016X} received={}{}", local, e.frame, e.local,
                  e.remote ? std::format("{:016X}", *e.remote) : std::string("-"),
                  e.remote && *e.remote != e.local ? " MISMATCH" : "");
    }
  }
}

}  // namespace crackdown::coop

// Two co-op peers run the game's own water height query and wave clock (tests/guest/ocean_*.guest) through the
// production co-op hook. The wave textures stand in for the GPU's output: the game reads them back from rendered
// textures, so their bytes follow each peer's own wave time and GPU timing and cannot be executed here.
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <span>

#include "be_bytes.h"
#include "check.h"
#include "coop_ocean.h"
#include "guest/guest_world.h"

using namespace crackdown;
using namespace guest_test;

namespace {

const GuestLayout& kLayout = kTitleUpdate6 ? kLayoutTitleUpdate6 : kLayoutBase;

struct ImageWord {
  uint32_t address;
  uint32_t bits;
};

// The query's layer table, sample scales and floor constants, as the images hold them.
constexpr ImageWord kBaseImage[] = {
    {0x82CFEBECu, 0x3D2AAB04u}, {0x82CFEBF0u, 0x3EB33333u}, {0x82CFEC08u, 0x3C7487FDu}, {0x82CFEC0Cu, 0x3F333333u},
    {0x820ED560u, 0x43000000u}, {0x8206F3D4u, 0x3B808081u}, {0x8207047Cu, 0x3F000000u}, {0x82063D20u, 0x43ABC16Du},
    {0x82063D24u, 0x674EC800u}, {0x820ED510u, 0x3FF00000u}, {0x820ED514u, 0x00000000u},
};
constexpr ImageWord kTitleUpdate6Image[] = {
    {0x82D920DCu, 0x3D2AAB04u}, {0x82D920E0u, 0x3EB33333u}, {0x82D920F8u, 0x3C7487FDu}, {0x82D920FCu, 0x3F333333u},
    {0x820F7EE0u, 0x43000000u}, {0x8206F434u, 0x3B808081u}, {0x82070594u, 0x3F000000u}, {0x82063DC0u, 0x43ABC16Du},
    {0x82063DC4u, 0x674EC800u}, {0x820F7E98u, 0x3FF00000u}, {0x820F7E9Cu, 0x00000000u},
};

// The wave clock's message id, its time factor (set by the level at run time) and the timing object.
constexpr uint32_t kClockMessage = kTitleUpdate6 ? 0x831CBE00u : 0x831A4680u;
constexpr uint32_t kClockFactor = kTitleUpdate6 ? 0x82C3788Cu : 0x82BA7278u;
constexpr uint32_t kClockInterface = 24;
constexpr uint32_t kWaveTime = 284;
constexpr uint32_t kNextWaveTime = 280;
constexpr uint32_t kWaveBuffer = 360;
constexpr uint32_t kWaveTextures = 344;
constexpr uint32_t kTexelBytes = 128 * 128 * 4;
constexpr float kSurface = -0.125f;

struct Peer {
  uint32_t manager = 0;
  uint32_t timing = 0;
  uint32_t message = 0;
  std::array<uint32_t, 4> textures{};
  float frame_delta = 0.0f;
};

struct World {
  uint8_t* base = nullptr;
  uint32_t next = kHeap;
  uint32_t position = 0;
  Peer peers[2];
  Peer* current = nullptr;

  uint8_t* At(uint32_t address) const { return base + address; }
  uint32_t Load(uint32_t address) const { return LoadBE32(At(address), 0); }
  void Store(uint32_t address, uint32_t value) const { StoreBE32(At(address), 0, value); }
  float LoadF(uint32_t address) const { return std::bit_cast<float>(Load(address)); }
  void StoreF(uint32_t address, float value) const { Store(address, std::bit_cast<uint32_t>(value)); }
  uint32_t Allocate(uint32_t bytes) {
    const uint32_t block = next;
    next += (bytes + 127) & ~127u;
    CHECK(next < kHeap + kHeapBytes);
    std::memset(At(block), 0, bytes);
    return block;
  }
};

World g;

void Reset() {
  std::memset(g.At(kHeap), 0, kHeapBytes);
  std::memset(g.At(kImage), 0, kImageBytes);
  g.next = kHeap;
  for (const ImageWord& w : kTitleUpdate6 ? std::span<const ImageWord>(kTitleUpdate6Image)
                                         : std::span<const ImageWord>(kBaseImage)) {
    g.Store(w.address, w.bits);
  }
  g.Store(kClockMessage, 0x5741u);
  g.StoreF(kClockFactor, 1.0f);
  if (kTitleUpdate6) g.Store(kMultiplayerObjectGlobal, g.Allocate(0x800));
  g.position = g.Allocate(16);
  for (Peer& peer : g.peers) {
    peer = Peer{};
    peer.manager = g.Allocate(0x400);
    peer.timing = g.Allocate(0x40);
    peer.message = g.Allocate(0x10);
    g.Store(peer.message, 0x5741u);
    g.StoreF(peer.manager + ocean::kSurfaceHeight, kSurface);
    g.StoreF(peer.manager + 264, 2.0f);
    g.StoreF(peer.manager + 272, 0.75f);
    g.StoreF(peer.manager + kWaveTime, 3.14159274f);
    g.StoreF(peer.manager + kNextWaveTime, 3.14159274f);
    for (uint32_t i = 0; i < 4; ++i) {
      peer.textures[i] = g.Allocate(kTexelBytes);
      g.Store(peer.manager + kWaveTextures + 4 * i, peer.textures[i]);
    }
  }
}

// Each peer owns the globals while it runs, as each PC has its own.
void Become(Peer& peer, bool coop) {
  g.current = &peer;
  g.Store(kLayout.water_manager, peer.manager);
  g.Store(kLayout.timing_object, peer.timing);
  g.Store(kLayout.coop_session, coop ? 0x40700000u : 0u);
}

// A stand-in for the GPU's wave textures: a function of the wave time the renderer drew them with, plus a skew for the
// readback the renderer copies back without waiting for the GPU.
void DrawWaves(Peer& peer, float wave_time, uint32_t readback_skew) {
  const uint32_t set = g.Load(peer.manager + kWaveBuffer) ^ 1;
  const uint32_t time = std::bit_cast<uint32_t>(wave_time);
  for (uint32_t layer = 0; layer < 2; ++layer) {
    uint8_t* texels = g.At(peer.textures[set * 2 + layer]);
    for (uint32_t i = 0; i < 128 * 128; ++i) {
      uint32_t v = (i + layer * 0x10000u) * 0x9E3779B9u ^ time;
      v = (v ^ (v >> 15)) * 0x2C1B3C6Du;
      texels[i * 4] = uint8_t(v >> 24) ^ uint8_t(readback_skew & 1);
    }
  }
}

PPCContext Query(Peer& peer, bool coop, float x, float y, float z, int32_t region) {
  Become(peer, coop);
  g.StoreF(g.position, x);
  g.StoreF(g.position + 4, y);
  g.StoreF(g.position + 8, z);
  return Registers(peer.manager, g.position, uint32_t(region));
}

float Height(Peer& peer, bool coop, float x, float y, float z, int32_t region = ocean::kOceanRegion) {
  PPCContext ctx = Query(peer, coop, x, y, z, region);
  ocean_height(ctx, g.base);
  return float(ctx.f1.f64);
}

float OriginalHeight(Peer& peer, float x, float y, float z) {
  PPCContext ctx = Query(peer, false, x, y, z, ocean::kOceanRegion);
  ocean_height_original(ctx, g.base);
  return float(ctx.f1.f64);
}

// One main-loop frame of the water: the game's clock, then the main-loop tail that publishes the time and flips the set.
void WaterFrame(Peer& peer, bool coop, float frame_delta) {
  Become(peer, coop);
  peer.frame_delta = frame_delta;
  PPCContext ctx = Registers(peer.manager + kClockInterface, peer.message);
  wave_clock(ctx, g.base);
  g.Store(peer.manager + kWaveTime, g.Load(peer.manager + kNextWaveTime));
  g.Store(peer.manager + kWaveBuffer, g.Load(peer.manager + kWaveBuffer) ^ 1);
}

void TestGpuBytesMoveTheGameHeight() {
  std::printf("the game's own query reads the wave textures: other bytes or the other set give another height\n");
  Reset();
  DrawWaves(g.peers[0], 1.0f, 0);
  DrawWaves(g.peers[1], 1.0f, 0);
  CHECK(Height(g.peers[0], false, 10.0f, 0.1f, 20.0f) == Height(g.peers[1], false, 10.0f, 0.1f, 20.0f));
  DrawWaves(g.peers[1], 1.0f, 1);
  uint32_t different = 0;
  for (int i = 0; i < 200; ++i) {
    const float x = float(i) * 3.1f, z = float(i) * 1.7f;
    if (Height(g.peers[0], false, x, 0.1f, z) != Height(g.peers[1], false, x, 0.1f, z)) ++different;
  }
  CHECK(different > 150);
  DrawWaves(g.peers[1], 1.0f, 0);
  g.Store(g.peers[1].manager + kWaveBuffer, 1);
  DrawWaves(g.peers[1], 9.0f, 0);
  CHECK(Height(g.peers[0], false, 10.0f, 0.1f, 20.0f) != Height(g.peers[1], false, 10.0f, 0.1f, 20.0f));
  const float above = Height(g.peers[0], false, 10.0f, 2.5f, 20.0f);
  CHECK(above == 0.75f);
}

void TestPreLockstepHistoryDivergesWithoutTheHook() {
  std::printf("120 and 240 FPS before a 60 FPS session leave different wave times; co-op heights still agree\n");
  Reset();
  for (int frame = 0; frame < 3 * 120; ++frame) WaterFrame(g.peers[0], false, 1.0f / 120.0f);
  for (int frame = 0; frame < 3 * 240 + 7; ++frame) WaterFrame(g.peers[1], false, 1.0f / 240.0f);
  CHECK(g.Load(g.peers[0].manager + kWaveTime) != g.Load(g.peers[1].manager + kWaveTime));
  uint32_t old_divergent_ticks = 0;
  uint32_t first_old_divergence = 0;
  for (uint32_t tick = 0; tick < 12000; ++tick) {
    for (Peer& peer : g.peers) {
      WaterFrame(peer, true, 1.0f / 60.0f);
      DrawWaves(peer, g.LoadF(peer.manager + kWaveTime), 0);
    }
    // A vehicle driving along a pier, its wheels at the waterline.
    const float x = 1500.0f + float(tick) * 0.05f, z = -1150.0f + std::sin(float(tick) * 0.01f) * 30.0f;
    const float y = 0.2f + 0.3f * std::sin(float(tick) * 0.003f);
    const float host = Height(g.peers[0], true, x, y, z);
    const float guest = Height(g.peers[1], true, x, y, z);
    CHECK(host == guest && host == kSurface);
    if (OriginalHeight(g.peers[0], x, y, z) != OriginalHeight(g.peers[1], x, y, z)) {
      if (!old_divergent_ticks) first_old_divergence = tick;
      ++old_divergent_ticks;
    }
  }
  std::printf("  without the hook %u of 12000 ticks differ, the first at tick %u\n", old_divergent_ticks,
              first_old_divergence);
  CHECK(old_divergent_ticks > 1000);
}

void TestSameTimeDifferentReadback() {
  std::printf("equal wave time but a late readback on one PC: co-op heights still agree\n");
  Reset();
  for (uint32_t tick = 0; tick < 10000; ++tick) {
    for (Peer& peer : g.peers) WaterFrame(peer, true, 1.0f / 60.0f);
    CHECK(g.Load(g.peers[0].manager + kWaveTime) == g.Load(g.peers[1].manager + kWaveTime));
    DrawWaves(g.peers[0], g.LoadF(g.peers[0].manager + kWaveTime), 0);
    DrawWaves(g.peers[1], g.LoadF(g.peers[1].manager + kWaveTime), tick % 97 == 0);
    const float x = float(tick % 400) * 2.5f, z = float(tick / 400) * 4.0f;
    CHECK(Height(g.peers[0], true, x, 0.0f, z) == Height(g.peers[1], true, x, 0.0f, z));
  }
}

void TestSinglePlayerAndOtherRegionsKeepTheGame() {
  std::printf("single-player and the other regions keep the game's own query\n");
  Reset();
  DrawWaves(g.peers[0], 2.0f, 0);
  for (int i = 0; i < 500; ++i) {
    const float x = float(i) * 7.3f, y = -1.0f + float(i % 40) * 0.1f, z = float(i) * -2.9f;
    CHECK(std::bit_cast<uint32_t>(Height(g.peers[0], false, x, y, z)) ==
          std::bit_cast<uint32_t>(OriginalHeight(g.peers[0], x, y, z)));
  }
  CHECK(Height(g.peers[0], true, 1.0f, 0.0f, 1.0f, -2) == Height(g.peers[0], false, 1.0f, 0.0f, 1.0f, -2));
  CHECK(Height(g.peers[0], true, 1.0f, 0.0f, 1.0f, -3) == Height(g.peers[0], false, 1.0f, 0.0f, 1.0f, -3));
}

void TestTitleUpdate6MultiplayerModesAnswerTheSameSurface() {
  if (!kTitleUpdate6) return;
  std::printf("Title Update 6's own multiplayer-mode path answers the calm surface the co-op hook answers\n");
  Reset();
  DrawWaves(g.peers[0], 4.0f, 0);
  for (uint32_t mode = 1; mode <= 4; ++mode) {
    g.Store(kGameModeGlobal, mode);
    CHECK(OriginalHeight(g.peers[0], 33.0f, 0.1f, 44.0f) == kSurface);
    CHECK(OriginalHeight(g.peers[0], 33.0f, 2.5f, 44.0f) == kSurface);
  }
  g.Store(kGameModeGlobal, 0);
  CHECK(OriginalHeight(g.peers[0], 33.0f, 0.1f, 44.0f) != kSurface);
  CHECK(Height(g.peers[0], true, 33.0f, 0.1f, 44.0f) == kSurface);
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

REX_EXTERN(ocean_height) {
  ocean::LockstepHeight(ctx, base, kLayout, [&] { ocean_height_original(ctx, base); });
}
REX_EXTERN(frame_delta) { ctx.f1.f64 = double(g.current->frame_delta); }
REX_EXTERN(wave_setup) {}

int main() {
  g.base = ReserveGuestMemory();
  if (!g.base) return 1;
  TestGpuBytesMoveTheGameHeight();
  TestPreLockstepHistoryDivergesWithoutTheHook();
  TestSameTimeDifferentReadback();
  TestSinglePlayerAndOtherRegionsKeepTheGame();
  TestTitleUpdate6MultiplayerModesAnswerTheSameSurface();
  return check::Finish(kTitleUpdate6 ? "ocean_guest_tu6_tests" : "ocean_guest_base_tests");
}

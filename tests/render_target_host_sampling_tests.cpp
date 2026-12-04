// Host sampling of guest MSAA render targets: the guest sample count keeps the EDRAM layout, the host sample count
// only sets what the host render targets hold. The production helpers in gpu/xenos/render_target_sampling.h decide
// the host sample count, the 2x emulation and the sample a single-sample render target stands for; a reference EDRAM
// model built on them checks what those decisions mean for dumps, loads, transfers and aliasing.

#include <algorithm>
#include <cstdint>
#include <set>
#include <vector>

#include <rex/xenos/state.h>

#include "check.h"
#include "gpu/xenos/render_target_sampling.h"

namespace {

using rex::xenos::MSAASamples;
namespace rts = rex::gpu::render_target_sampling;

constexpr MSAASamples kAllSamples[] = {MSAASamples::k1X, MSAASamples::k2X, MSAASamples::k4X};
constexpr uint32_t kTileWidth = rex::xenos::kEDRAMTileWidthSamples;
constexpr uint32_t kTileHeight = rex::xenos::kEDRAMTileHeightSamples;

uint32_t GuestSampleCount(MSAASamples samples) { return 1u << static_cast<uint32_t>(samples); }

// A guest surface: its EDRAM layout, at the draw resolution scale of the host.
struct Layout {
  MSAASamples msaa;
  uint32_t pitch_pixels;
  uint32_t height_pixels;
  uint32_t base_tiles;
  uint32_t scale;
};

uint32_t PitchTiles(const Layout& layout) {
  return rex::xenos::GetSurfacePitchTiles(layout.pitch_pixels, layout.msaa, false);
}

uint32_t FootprintTiles(const Layout& layout) {
  const uint32_t rows = ((layout.height_pixels << rts::GetSampleCountLog2Y(layout.msaa)) + kTileHeight - 1) / kTileHeight;
  return PitchTiles(layout) * rows;
}

// Where the guest sample k of a pixel is within the pixel's samples: 4x has the horizontal sample in bit 0.
uint32_t SampleX(MSAASamples msaa, uint32_t k) { return msaa >= MSAASamples::k4X ? (k & 1) : 0; }
uint32_t SampleY(MSAASamples msaa, uint32_t k) {
  return msaa >= MSAASamples::k4X ? (k >> 1) : (msaa == MSAASamples::k2X ? k : 0);
}

// The host sample index of a guest sample, as Direct3D 10.1 numbers them; 2x is emulated with samples 0 and 3 of 4x.
uint32_t HostSampleIndex(MSAASamples msaa, bool native_2x, uint32_t k) {
  if (msaa == MSAASamples::k2X) {
    return native_2x ? (k ? 0 : 1) : (k ? 3 : 0);
  }
  return k;
}

uint64_t EdramIndex(const Layout& layout, uint32_t sample_x, uint32_t sample_y) {
  const uint32_t tile_width = kTileWidth * layout.scale;
  const uint32_t tile_height = kTileHeight * layout.scale;
  const uint64_t tile = layout.base_tiles + uint64_t(sample_y / tile_height) * PitchTiles(layout) + sample_x / tile_width;
  return tile * tile_width * tile_height + uint64_t(sample_y % tile_height) * tile_width + sample_x % tile_width;
}

uint64_t SampleIndex(const Layout& layout, uint32_t x, uint32_t y, uint32_t k) {
  return EdramIndex(layout, (x << rts::GetSampleCountLog2X(layout.msaa)) | SampleX(layout.msaa, k),
                    (y << rts::GetSampleCountLog2Y(layout.msaa)) | SampleY(layout.msaa, k));
}

struct HostTarget {
  Layout layout;
  bool single;
  bool native_2x;
  std::vector<uint32_t> data;

  HostTarget(const Layout& l, bool single_sample, bool native_2x_msaa) : layout(l), single(single_sample), native_2x(native_2x_msaa) {
    data.assign(Width() * Height() * Stride(), 0);
  }
  uint32_t Width() const { return layout.pitch_pixels * layout.scale; }
  uint32_t Height() const { return layout.height_pixels * layout.scale; }
  uint32_t Stride() const { return rts::GetBackendSampleCount(rts::GetHostSamples(layout.msaa, single), native_2x); }
  uint32_t& At(uint32_t x, uint32_t y, uint32_t host_sample) { return data[(y * Width() + x) * Stride() + host_sample]; }
};

class Edram {
 public:
  uint32_t& At(uint64_t index) {
    if (index >= samples_.size()) {
      samples_.resize(index + 1, 0);
    }
    return samples_[index];
  }

 private:
  std::vector<uint32_t> samples_;
};

// What the dump shaders do: every EDRAM sample of the guest layout gets the host sample it covers, or the pixel of a
// single-sample host target.
void Dump(HostTarget& target, Edram& edram, std::set<uint64_t>* written = nullptr) {
  const MSAASamples msaa = target.layout.msaa;
  for (uint32_t y = 0; y < target.Height(); ++y) {
    for (uint32_t x = 0; x < target.Width(); ++x) {
      for (uint32_t k = 0; k < GuestSampleCount(msaa); ++k) {
        const uint64_t index = SampleIndex(target.layout, x, y, k);
        edram.At(index) = target.At(x, y, target.single ? 0 : HostSampleIndex(msaa, target.native_2x, k));
        if (written) {
          written->insert(index);
        }
      }
    }
  }
}

// What the transfer shaders do: a multisampled host target gets every sample, a single-sample one the sample the
// helper names as the representative of its pixel.
void Load(HostTarget& target, Edram& edram) {
  const MSAASamples msaa = target.layout.msaa;
  const uint32_t representative = rts::GetRepresentativeSample(msaa, target.native_2x);
  for (uint32_t y = 0; y < target.Height(); ++y) {
    for (uint32_t x = 0; x < target.Width(); ++x) {
      for (uint32_t k = 0; k < GuestSampleCount(msaa); ++k) {
        const uint32_t host_sample = HostSampleIndex(msaa, target.native_2x, k);
        if (target.single) {
          if (host_sample == representative) {
            target.At(x, y, 0) = edram.At(SampleIndex(target.layout, x, y, k));
          }
        } else {
          target.At(x, y, host_sample) = edram.At(SampleIndex(target.layout, x, y, k));
        }
      }
    }
  }
}

uint32_t Mix(uint32_t value) {
  value ^= value >> 16;
  value *= 0x7FEB352Du;
  value ^= value >> 15;
  value *= 0x846CA68Bu;
  return value ^ (value >> 16);
}

// Distinct values for every host sample; depth and stencil dwords use all 32 bits.
void Fill(HostTarget& target, uint32_t seed) {
  const MSAASamples msaa = target.layout.msaa;
  for (uint32_t y = 0; y < target.Height(); ++y) {
    for (uint32_t x = 0; x < target.Width(); ++x) {
      for (uint32_t k = 0; k < (target.single ? 1u : GuestSampleCount(msaa)); ++k) {
        target.At(x, y, target.single ? 0 : HostSampleIndex(msaa, target.native_2x, k)) =
            Mix(seed + (y * target.Width() + x) * 8 + k);
      }
    }
  }
}

Layout MakeLayout(MSAASamples msaa, uint32_t base_tiles, uint32_t scale) { return {msaa, 120, 56, base_tiles, scale}; }

void TestHostSampleSelection() {
  for (MSAASamples guest : kAllSamples) {
    CHECK(rts::GetHostSamples(guest, false) == guest);
    CHECK(rts::GetHostSamples(guest, true) == MSAASamples::k1X);
    CHECK(rts::IsHostMultisampled(guest, false) == (guest != MSAASamples::k1X));
    CHECK(!rts::IsHostMultisampled(guest, true));
  }
}

void TestBackendSampleCountAndMask() {
  CHECK(rts::GetBackendSampleCount(MSAASamples::k1X, true) == 1 && rts::GetBackendSampleCount(MSAASamples::k1X, false) == 1);
  CHECK(rts::GetBackendSampleCount(MSAASamples::k2X, true) == 2);
  CHECK(rts::GetBackendSampleCount(MSAASamples::k2X, false) == 4);
  CHECK(rts::GetBackendSampleCount(MSAASamples::k4X, true) == 4 && rts::GetBackendSampleCount(MSAASamples::k4X, false) == 4);
  CHECK(rts::GetBackendSampleMask(MSAASamples::k2X, false) == 0b1001);
  CHECK(rts::GetBackendSampleMask(MSAASamples::k2X, true) == UINT32_MAX);
  CHECK(rts::GetBackendSampleMask(MSAASamples::k4X, false) == UINT32_MAX);
  CHECK(rts::GetBackendSampleMask(MSAASamples::k1X, false) == UINT32_MAX);
  // Off: whatever the guest sets, the host target and its pipelines have one sample and no mask.
  for (MSAASamples guest : kAllSamples) {
    for (bool native_2x : {true, false}) {
      const MSAASamples host = rts::GetHostSamples(guest, true);
      CHECK(rts::GetBackendSampleCount(host, native_2x) == 1);
      CHECK(rts::GetBackendSampleMask(host, native_2x) == UINT32_MAX);
    }
  }
}

void TestRepresentativeSampleIsGuestSampleZero() {
  for (MSAASamples msaa : kAllSamples) {
    for (bool native_2x : {true, false}) {
      CHECK(rts::GetRepresentativeSample(msaa, native_2x) == HostSampleIndex(msaa, native_2x, 0));
    }
  }
  CHECK(rts::GetRepresentativeSample(MSAASamples::k2X, true) == 1);
  CHECK(rts::GetRepresentativeSample(MSAASamples::k2X, false) == 0);
}

// The EDRAM addresses and the pitch come from the guest layout alone, so the tiles a surface covers do not change
// with the host sample count; a layout of another sample count covers other tiles.
void TestEdramLayoutIsTheGuestsOnly() {
  for (uint32_t scale : {1u, 2u}) {
    for (MSAASamples msaa : kAllSamples) {
      for (bool native_2x : {true, false}) {
        const Layout layout = MakeLayout(msaa, 7, scale);
        HostTarget multisampled(layout, false, native_2x);
        HostTarget single(layout, true, native_2x);
        Fill(multisampled, 1);
        Fill(single, 1);
        Edram a, b;
        std::set<uint64_t> written_multisampled, written_single;
        Dump(multisampled, a, &written_multisampled);
        Dump(single, b, &written_single);
        CHECK(written_multisampled == written_single);
        const uint64_t samples = uint64_t(layout.pitch_pixels * scale) * layout.height_pixels * scale * GuestSampleCount(msaa);
        CHECK(written_single.size() == samples);
        const uint64_t tile_samples = uint64_t(kTileWidth) * kTileHeight * scale * scale;
        CHECK(*written_single.begin() >= uint64_t(layout.base_tiles) * tile_samples);
        CHECK(*written_single.rbegin() < uint64_t(layout.base_tiles + FootprintTiles(layout)) * tile_samples);
      }
    }
  }
  const Layout at_2x = MakeLayout(MSAASamples::k2X, 0, 1);
  const Layout at_1x = MakeLayout(MSAASamples::k1X, 0, 1);
  CHECK(FootprintTiles(at_2x) > FootprintTiles(at_1x));
  CHECK(PitchTiles(MakeLayout(MSAASamples::k4X, 0, 1)) > PitchTiles(at_1x));
}

// Laying a 2x or 4x surface out as a single-sample one moves its samples to EDRAM addresses the game's layout never
// reads; the guest layout keeps every sample where the game's resolves and other surfaces expect it.
void TestSubstitutedLayoutMovesSamples() {
  for (MSAASamples msaa : {MSAASamples::k2X, MSAASamples::k4X}) {
    const Layout guest = MakeLayout(msaa, 0, 1);
    Layout substituted = guest;
    substituted.msaa = MSAASamples::k1X;
    CHECK(FootprintTiles(substituted) < FootprintTiles(guest));
    uint32_t moved = 0, total = 0;
    for (uint32_t y = 0; y < guest.height_pixels; ++y) {
      for (uint32_t x = 0; x < guest.pitch_pixels; ++x) {
        for (uint32_t k = 0; k < GuestSampleCount(msaa); ++k) {
          ++total;
          moved += SampleIndex(guest, x, y, k) != SampleIndex(substituted, x, y, 0);
        }
      }
    }
    CHECK(moved * 2 > total);
  }
}

// The color target and the depth target the game places right after it keep their own EDRAM samples whether the host
// target is single-sample or not.
void TestSurfacesPlacedBackToBackDoNotOverlap() {
  for (MSAASamples msaa : {MSAASamples::k2X, MSAASamples::k4X}) {
    for (bool single : {false, true}) {
      for (bool native_2x : {true, false}) {
        const Layout color{msaa, 96, 40, 0, 1};
        const Layout depth{msaa, 96, 40, FootprintTiles(color), 1};
        HostTarget color_target(color, single, native_2x);
        HostTarget depth_target(depth, single, native_2x);
        Fill(color_target, 3);
        Fill(depth_target, 4);
        Edram edram;
        std::set<uint64_t> color_samples, depth_samples;
        Dump(color_target, edram, &color_samples);
        Dump(depth_target, edram, &depth_samples);
        for (uint64_t index : color_samples) {
          CHECK(!depth_samples.count(index));
        }
        HostTarget color_back(color, single, native_2x);
        Load(color_back, edram);
        CHECK(color_back.data == color_target.data);
      }
    }
  }
}

// Dump then load of the same layout gives the target back, per sample when multisampled; a single-sample target
// keeps every dword, including the stencil bits of a depth dword.
void TestDumpAndLoadRoundTrip() {
  for (uint32_t scale : {1u, 2u}) {
    for (MSAASamples msaa : kAllSamples) {
      for (bool single : {false, true}) {
        for (bool native_2x : {true, false}) {
          const Layout layout = MakeLayout(msaa, 3, scale);
          HostTarget source(layout, single, native_2x);
          Fill(source, 11 + scale);
          Edram edram;
          Dump(source, edram);
          HostTarget back(layout, single, native_2x);
          Load(back, edram);
          CHECK(back.data == source.data);
        }
      }
    }
  }
}

// A single-sample dump gives all the samples of a pixel the pixel's value.
void TestSingleSampleDumpFillsEverySample() {
  for (MSAASamples msaa : kAllSamples) {
    const Layout layout = MakeLayout(msaa, 0, 1);
    HostTarget target(layout, true, true);
    Fill(target, 5);
    Edram edram;
    Dump(target, edram);
    for (uint32_t y = 0; y < target.Height(); ++y) {
      for (uint32_t x = 0; x < target.Width(); ++x) {
        for (uint32_t k = 0; k < GuestSampleCount(msaa); ++k) {
          CHECK(edram.At(SampleIndex(layout, x, y, k)) == target.At(x, y, 0));
        }
      }
    }
  }
}

// A transfer between layouts through shared EDRAM tiles: the single-sample destination is the first guest sample
// plane of what a multisampled destination of the same layout receives, whatever the source layout and host mode.
void TestTransferBetweenLayouts() {
  for (MSAASamples source_msaa : kAllSamples) {
    for (MSAASamples dest_msaa : kAllSamples) {
      for (bool source_single : {false, true}) {
        for (bool native_2x : {true, false}) {
          const Layout source_layout = MakeLayout(source_msaa, 5, 1);
          const Layout dest_layout = MakeLayout(dest_msaa, 5, 1);
          HostTarget source(source_layout, source_single, native_2x);
          Fill(source, 21);
          Edram edram;
          Dump(source, edram);
          HostTarget dest_multisampled(dest_layout, false, native_2x);
          HostTarget dest_single(dest_layout, true, native_2x);
          Load(dest_multisampled, edram);
          Load(dest_single, edram);
          for (uint32_t y = 0; y < dest_single.Height(); ++y) {
            for (uint32_t x = 0; x < dest_single.Width(); ++x) {
              const uint32_t representative = rts::GetRepresentativeSample(dest_msaa, native_2x);
              CHECK(dest_single.At(x, y, 0) == dest_multisampled.At(x, y, representative));
            }
          }
        }
      }
    }
  }
}

// The second dword of a 64bpp destination sample, read from a 32bpp source: an EDRAM dword column of a 4x source is a
// horizontal sample of the same pixel, in 1x and 2x it is the next pixel.
void TestSecondDwordOfA64bppDestination() {
  for (MSAASamples source : kAllSamples) {
    for (uint32_t pixel_x = 0; pixel_x < kTileWidth / 2; ++pixel_x) {
      const uint32_t first_column = pixel_x * 2;
      const uint32_t first_pixel = first_column >> rts::GetSampleCountLog2X(source);
      const uint32_t second_pixel = (first_column + 1) >> rts::GetSampleCountLog2X(source);
      CHECK(second_pixel == first_pixel + (rts::SecondDwordIsNextPixel(source) ? 1 : 0));
    }
  }
}

}  // namespace

int main() {
  TestHostSampleSelection();
  TestBackendSampleCountAndMask();
  TestRepresentativeSampleIsGuestSampleZero();
  TestEdramLayoutIsTheGuestsOnly();
  TestSubstitutedLayoutMovesSamples();
  TestSurfacesPlacedBackToBackDoNotOverlap();
  TestDumpAndLoadRoundTrip();
  TestSingleSampleDumpFillsEverySample();
  TestTransferBetweenLayouts();
  TestSecondDwordOfA64bppDestination();
  return check::Finish("render_target_host_sampling_tests");
}

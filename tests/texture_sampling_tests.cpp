// Issue #41: level of detail and fetch constant decoding with the words the game ships and the reporter's log shows.

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

#include <rex/xenos/fetch.h>
#include <rex/xenos/texture.h>
#include <rex/xenos/ucode.h>

#include "gpu/xenos/pipeline/shader/title_lod_bias.h"
#include "gpu/xenos/pipeline/texture/sampler_min_level.h"

#include "check.h"

namespace {

using namespace rex::xenos;

struct Words3 {
  uint32_t word[3];
};
struct Words6 {
  uint32_t word[6];
};

// The five fetches of the terrain pixel shader in RTWUberShader.bin, and its first one with the bias cleared.
constexpr Words3 kTerrainBase{{0x1018A001, 0x1F1FFE88, 0x00004180}};
constexpr Words3 kTerrainDetail{{0xB878B061, 0x1F1FFE88, 0x000041B8}};
constexpr Words3 kTerrainLayerB{{0x1068C061, 0x1F1FF688, 0x00004180}};
constexpr Words3 kTerrainLayerA{{0xB8489001, 0x1F1FF688, 0x00004180}};
constexpr Words3 kTerrainLightmap{{0x10384081, 0x9F1FFFC7, 0x80004180}};
constexpr Words3 kUnbiased{{0x1018A001, 0x1F1FFE88, 0x00004000}};

struct Subresources {
  uint32_t base_page, mip_page, mip_min, mip_max;
};

Subresources Resolve(const TextureFetch& fetch) {
  rex::u32 base_page = 0, mip_page = 0, mip_min = 0, mip_max = 0;
  GetSubresourcesFromFetchConstant(fetch, nullptr, nullptr, nullptr, &base_page, &mip_page, &mip_min, &mip_max);
  return {base_page, mip_page, mip_min, mip_max};
}

TextureFetch Texture2D(uint32_t size, uint32_t last_mip) {
  TextureFetch fetch = std::bit_cast<TextureFetch>(Words6{});
  fetch.type = FetchConstantType::kTexture;
  fetch.dimension = DataDimension::k2DOrStacked;
  fetch.size_2d.width = size - 1;
  fetch.size_2d.height = size - 1;
  fetch.base_address = 0x100;
  fetch.mip_address = 0x200;
  fetch.mip_max_level = last_mip;
  fetch.packed_mips = 1;
  return fetch;
}

// Texels of the selected level between neighboring pixels: above 1, texels are skipped and the image aliases.
double SelectedTexelStep(double guest_texels_per_pixel, int render_scale, double bias) {
  const double step = guest_texels_per_pixel / render_scale;
  const double lod = std::max(0.0, std::log2(step) + bias);
  return step / std::exp2(lod);
}

void TestTitleAuthorsTheBias() {
  for (const Words3& words : {kTerrainBase, kTerrainLayerA, kTerrainLayerB, kTerrainLightmap}) {
    const auto fetch = std::bit_cast<ucode::TextureFetchInstruction>(words);
    CHECK(fetch.GetOpcode() == ucode::FetchOpcode::kTextureFetch);
    CHECK(fetch.IsComputedLODUsed() && !fetch.IsRegisterLODUsed() && !fetch.HasRegisterGradients());
    CHECK(!fetch.HasMipFilter() && !fetch.HasAnisoFilter());
    CHECK(fetch.GetLODBias() == -2.0f);
  }
  CHECK(std::bit_cast<ucode::TextureFetchInstruction>(kTerrainDetail).GetLODBias() == -1.125f);
  CHECK(std::bit_cast<ucode::TextureFetchInstruction>(kUnbiased).GetLODBias() == 0.0f);
}

void TestBiasAliasesAtEveryRenderScale() {
  const double bias = std::bit_cast<ucode::TextureFetchInstruction>(kTerrainBase).GetLODBias();
  const double no_bias = std::bit_cast<ucode::TextureFetchInstruction>(kUnbiased).GetLODBias();
  for (int scale = 1; scale <= 4; ++scale) {
    CHECK(std::abs(SelectedTexelStep(64.0, scale, bias) - 4.0) < 1e-9);
    CHECK(std::abs(SelectedTexelStep(64.0, scale, no_bias) - 1.0) < 1e-9);
  }
}

double AuthoredBias(const Words3& words) {
  return std::bit_cast<ucode::TextureFetchInstruction>(words).GetLODBias();
}

double CorrectedBias(const Words3& words) {
  const auto fetch = std::bit_cast<ucode::TextureFetchInstruction>(words);
  return rex::gpu::TitleTextureLODBias(rex::gpu::kTerrainPixelShaders[0], fetch.GetFetchConstantIndex(),
                                       fetch.GetLODBias());
}

void TestOnlyTerrainSurfaceLayersAreLimited() {
  using rex::gpu::TitleTextureLODBias;
  for (rex::u64 terrain : rex::gpu::kTerrainPixelShaders) {
    for (rex::u32 slot = 0; slot < 40; ++slot) {
      const bool surface = slot == 1 || slot == 4 || slot == 6 || slot == 7;
      CHECK(TitleTextureLODBias(terrain, slot, -2.0f) == (surface ? -0.5f : -2.0f));
      CHECK(TitleTextureLODBias(terrain, slot, -1.125f) == (surface ? -0.5f : -1.125f));
      for (float kept : {-0.5f, -0.25f, 0.0f, 1.0f}) CHECK(TitleTextureLODBias(terrain, slot, kept) == kept);
    }
  }
  for (const Words3& layer : {kTerrainBase, kTerrainDetail, kTerrainLayerA, kTerrainLayerB}) {
    CHECK(CorrectedBias(layer) == -0.5);
  }
  CHECK(CorrectedBias(kTerrainLightmap) == -2.0);

  // The title's other biased shaders: building LODs (alpha holes), neon (+1) and light map fetches.
  constexpr rex::u64 kOthers[] = {
      0x55A04E5077519191, 0x4230CC7AB31C5227, 0xCABD5545C34935C3, 0x3AB93C0BA33E6292, 0x6BD6284ADF5DE8BF,
      0x6F205A27CB696FA7, 0x8AAC9F325786E87D, 0x2ACE0A6315C5D144, 0xC86995FBB7FF76F9, 0xBE0A732F368ED583,
      0xE7A36AB4B6DAAED7, 0xA12FBF721DD26DBF, 0xE65E7D449AE4D91F, 0};
  for (rex::u64 shader : kOthers) {
    for (rex::u32 slot = 0; slot < 32; ++slot) {
      for (float bias : {-2.0f, -1.125f, 0.0f, 1.0f}) CHECK(TitleTextureLODBias(shader, slot, bias) == bias);
    }
  }
}

using Strip = std::vector<double>;

// One row of a surface texture: independent texels, or octaves of them for a natural spectrum.
std::vector<Strip> MipChain(int octaves) {
  constexpr int kTexels = 1 << 14;
  std::vector<Strip> levels{Strip(kTexels)};
  uint64_t state = 7;
  for (int octave = 0; octave < octaves; ++octave) {
    Strip noise(kTexels >> octave);
    for (double& texel : noise) {
      state = state * 6364136223846793005u + 1442695040888963407u;
      texel = double(state >> 40) / (1 << 24) - 0.5;
    }
    for (int i = 0; i < kTexels; ++i) levels[0][i] += noise[i >> octave];
  }
  while (levels.back().size() > 1) {
    const Strip& above = levels.back();
    Strip level(above.size() / 2);
    for (size_t i = 0; i < level.size(); ++i) level[i] = (above[2 * i] + above[2 * i + 1]) / 2;
    levels.push_back(std::move(level));
  }
  return levels;
}

double Linear(const Strip& level, double position) {
  const double at = position - 0.5, floor = std::floor(at);
  const long size = long(level.size()), left = (long(floor) % size + size) % size;
  return level[left] * (1 - (at - floor)) + level[(left + 1) % size] * (at - floor);
}

struct Motion {
  double flicker;  // Change between frames, relative to the area average of each pixel's footprint.
  double detail;   // Contrast, relative to the same average.
};

// A surface minified by `step` texels per pixel slides one pixel in 16 frames under a trilinear sampler.
Motion Slide(const std::vector<Strip>& levels, double step, double bias) {
  const double lod = std::clamp(std::log2(step) + bias, 0.0, double(levels.size() - 2));
  const int level = int(lod);
  const double blend = lod - level;
  const int taps = std::max(8, int(step * 4));
  double change = 0, ideal_change = 0, energy = 0, ideal_energy = 0;
  for (int pixel = 1; pixel <= 200; ++pixel) {
    double last = 0, ideal_last = 0;
    for (int frame = 0; frame <= 16; ++frame) {
      const double position = (pixel + frame / 16.0) * step;
      const double value = Linear(levels[level], position / (1 << level)) * (1 - blend) +
                           Linear(levels[level + 1], position / (2 << level)) * blend;
      double ideal = 0;
      for (int tap = 0; tap < taps; ++tap) {
        ideal += levels[0][size_t(position + ((tap + 0.5) / taps - 0.5) * step) % levels[0].size()] / taps;
      }
      energy += value * value;
      ideal_energy += ideal * ideal;
      if (frame) {
        change += (value - last) * (value - last);
        ideal_change += (ideal - ideal_last) * (ideal - ideal_last);
      }
      last = value;
      ideal_last = ideal;
    }
  }
  return {std::sqrt(change / ideal_change), std::sqrt(energy / ideal_energy)};
}

void TestMotionStabilityAndDetail() {
  for (int octaves : {1, 7}) {
    const std::vector<Strip> levels = MipChain(octaves);
    for (double step : {3.0, 4.0, 6.0, 16.0, 64.0}) {
      const Motion authored = Slide(levels, step, AuthoredBias(kTerrainBase));
      const Motion corrected = Slide(levels, step, CorrectedBias(kTerrainBase));
      const Motion unbiased = Slide(levels, step, 0.0);
      CHECK(authored.flicker > 1.8);
      CHECK(corrected.flicker < 1.1);
      CHECK(corrected.flicker < authored.flicker * 0.6);
      CHECK(corrected.detail > unbiased.detail);
      CHECK(corrected.detail > 0.9 && corrected.detail < 1.1);
    }
    // Up to one texel per pixel every bias samples level 0.
    for (double step : {0.25, 0.5, 1.0}) {
      const Motion authored = Slide(levels, step, AuthoredBias(kTerrainBase));
      const Motion corrected = Slide(levels, step, CorrectedBias(kTerrainBase));
      CHECK(authored.flicker == corrected.flicker && authored.detail == corrected.detail);
    }
  }
}

struct GroundSample {
  double texels_per_tap;  // Along the line of anisotropy.
  double lod;
};

// Ground seen from 2 m up, 256 texels per metre, `rows` pixels below a 60 degree view's horizon.
GroundSample SampleGround(double row_fraction, double height_pixels, double max_anisotropy, double bias) {
  const double focal = height_pixels / (2 * std::tan(3.14159265358979 / 6));
  const double row = row_fraction * height_pixels;
  const double distance = 2.0 * focal / row;
  const double across = 256 * distance / focal, along = 256 * distance / row;
  const double major = std::max(across, along), minor = std::min(across, along);
  const double taps = std::clamp(major / minor, 1.0, max_anisotropy);
  const double lod = std::max(0.0, std::log2(major / taps) + bias);
  return {major / taps / std::exp2(lod), lod};
}

void TestInclinedGroundAtEveryResolution() {
  for (double anisotropy : {1.0, 4.0, 16.0}) {
    for (int scale = 1; scale <= 4; ++scale) {
      for (double internal_resolution : {0.5, 0.75, 1.0}) {
        const double height = 720 * scale * internal_resolution;
        double previous_lod = 0;
        bool aliased = false;
        for (double row : {0.5, 0.3, 0.1, 0.05, 0.02, 0.01, 0.005}) {
          const GroundSample authored = SampleGround(row, height, anisotropy, AuthoredBias(kTerrainBase));
          const GroundSample corrected = SampleGround(row, height, anisotropy, CorrectedBias(kTerrainBase));
          aliased |= authored.texels_per_tap > 3.9;
          CHECK(corrected.texels_per_tap <= std::sqrt(2.0) + 1e-9);
          CHECK(corrected.lod >= authored.lod && corrected.lod >= previous_lod);
          previous_lod = corrected.lod;
        }
        CHECK(aliased);
      }
    }
  }
}

void TestSamplerMinLevel() {
  using rex::gpu::SamplerMinLevel;
  TextureFetch fetch = Texture2D(512, 9);
  for (uint32_t first : {0u, 2u, 5u}) {
    fetch.mip_min_level = first;
    const Subresources range = Resolve(fetch);
    CHECK(range.base_page == 0x100 && range.mip_min == first && range.mip_max == 9);
    CHECK(SamplerMinLevel(true, range.base_page, range.mip_min) == 0);
    CHECK(SamplerMinLevel(false, range.base_page, range.mip_min) == first);
  }
  // Without a base level the base map filter starts at the first stored mip.
  fetch.base_address = 0;
  fetch.mip_min_level = 0;
  const Subresources mips_only = Resolve(fetch);
  CHECK(SamplerMinLevel(true, mips_only.base_page, mips_only.mip_min) == 1);

  const std::filesystem::path gpu = std::filesystem::path(CRACKDOWN_SDK_SRC_DIR) / "src/gpu/xenos";
  for (const char* backend : {"d3d12/texture_cache.cpp", "vulkan/texture_cache.cpp"}) {
    CHECK(check::ReadText(gpu / backend).find("mip_min_level = SamplerMinLevel(") != std::string::npos);
  }
}

void TestBlockCompressedMipLayouts() {
  for (bool tiled : {true, false}) {
    for (TextureFormat format : {TextureFormat::k_DXT1, TextureFormat::k_DXT4_5}) {
      const uint32_t block_bytes = format == TextureFormat::k_DXT1 ? 8 : 16;
      const GuestTextureLayout layout = GetGuestTextureLayout(DataDimension::k2DOrStacked, 512 / 32, 512, 512, 1, tiled,
                                                              format, true, true, 9);
      CHECK(layout.max_level == 9 && layout.packed_level == 5);
      CHECK(layout.base.x_extent_blocks == 128 && layout.base.y_extent_blocks == 128);
      CHECK(layout.base.row_pitch_bytes == 128 * block_bytes);
      for (uint32_t level = 1; level < layout.packed_level; ++level) {
        const auto& mip = layout.mips[level];
        CHECK(mip.x_extent_blocks == 128u >> level && mip.y_extent_blocks == 128u >> level);
        CHECK(mip.row_pitch_bytes >= mip.x_extent_blocks * block_bytes);
        CHECK(layout.mip_offsets_bytes[level + 1] >= layout.mip_offsets_bytes[level] + mip.level_data_extent_bytes);
      }
    }
  }
  for (uint32_t log2_bytes : {3u, 4u}) {
    std::set<int> offsets;
    for (int y = 0; y < 64; ++y) {
      for (int x = 0; x < 64; ++x) offsets.insert(GetTiledOffset2D(x, y, 64, log2_bytes));
    }
    CHECK(offsets.size() == 64 * 64 && *offsets.begin() == 0);
    CHECK(*offsets.rbegin() == ((64 * 64 - 1) << log2_bytes));
  }
}

void TestUnboundSlotFromTheLog() {
  Words6 words{{0, 0, 0, 0x01280000, 0x00000003, 0}};
  auto fetch = std::bit_cast<TextureFetch>(words);
  CHECK(fetch.type == FetchConstantType::kInvalidTexture);
  // No base and no mip address: there is nothing to sample even when the type check is bypassed.
  const Subresources none = Resolve(fetch);
  CHECK(none.base_page == 0 && none.mip_page == 0);

  const Subresources bound = Resolve(Texture2D(512, 9));
  CHECK(bound.base_page == 0x100 && bound.mip_page == 0x200);
}

void TestFetchConstantBias() {
  TextureFetch fetch = Texture2D(512, 9);
  fetch.lod_bias = -64;
  CHECK(std::bit_cast<Words6>(fetch).word[4] >> 12 << 22 == uint32_t(-64) << 22);
  CHECK(fetch.lod_bias == -64 && fetch.mip_max_level == 9);
  CHECK(fetch.grad_exp_adjust_h == 0 && fetch.grad_exp_adjust_v == 0);
}

void TestMipRange() {
  const Subresources full = Resolve(Texture2D(512, 9));
  CHECK(full.mip_min == 0 && full.mip_max == 9);
  CHECK(Resolve(Texture2D(512, 15)).mip_max == 9);
  CHECK(Resolve(Texture2D(512, 0)).mip_page == 0);

  TextureFetch no_mips = Texture2D(512, 9);
  no_mips.mip_address = 0;
  CHECK(Resolve(no_mips).mip_max == 0);

  TextureFetch no_base = Texture2D(512, 9);
  no_base.base_address = 0;
  CHECK(Resolve(no_base).mip_min == 1);
}

void TestBothTranslatorsApplyBothBiases() {
  const std::filesystem::path shader = std::filesystem::path(CRACKDOWN_SDK_SRC_DIR) / "src/gpu/xenos/pipeline/shader";
  const std::string dxbc = check::ReadText(shader / "dxbc_translator_fetch.cpp");
  const std::string spirv = check::ReadText(shader / "spirv_translator_fetch.cpp");
  CHECK(dxbc.find("a_.OpIBFE(lod_dest, dxbc::Src::LU(10), dxbc::Src::LU(12)") != std::string::npos);
  CHECK(dxbc.find("dxbc::Src::LF(instr.attributes.lod_bias)") != std::string::npos);
  CHECK(spirv.find("fetch_constant_word_4_signed, builder_->makeUintConstant(12)") != std::string::npos);
  CHECK(spirv.find("builder_->makeFloatConstant(instr.attributes.lod_bias)") != std::string::npos);
}

}  // namespace

int main() {
  TestTitleAuthorsTheBias();
  TestBiasAliasesAtEveryRenderScale();
  TestOnlyTerrainSurfaceLayersAreLimited();
  TestMotionStabilityAndDetail();
  TestInclinedGroundAtEveryResolution();
  TestSamplerMinLevel();
  TestBlockCompressedMipLayouts();
  TestUnboundSlotFromTheLog();
  TestFetchConstantBias();
  TestMipRange();
  TestBothTranslatorsApplyBothBiases();
  return check::Finish("texture_sampling_tests");
}

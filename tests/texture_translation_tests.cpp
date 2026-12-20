// Issue #41 and patches 0192/0193: the SDK's own DXBC and SPIR-V translators run over small shaders that carry the
// game's texture fetch instructions, and the translated binaries are compared.

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include <rex/string/text.h>

#include "gpu/xenos/draw_state.h"
#include "gpu/xenos/host/graphics_provider.h"
#include "gpu/xenos/pipeline/shader/dxbc.h"
#include "gpu/xenos/pipeline/shader/dxbc_translator.h"
#include "gpu/xenos/pipeline/shader/spirv.h"
#include "gpu/xenos/pipeline/shader/spirv_translator.h"
#include "gpu/xenos/pipeline/shader/title_lod_bias.h"
#include "gpu/xenos/xenos_settings.h"
#include "tests/unit/gpu/ucode_corpus.h"

#include "check.h"

namespace {

using namespace rex::gpu;
namespace corpus = rex::test::ucode_corpus_detail;
using rex::u32;
using rex::u64;
using rex::u8;
using Fetch = std::array<u32, 3>;
using Bytes = std::vector<u8>;

constexpr u64 kUnrelatedShader = 0x55A04E5077519191;  // Building LOD shader: authors -2 to avoid alpha holes.

// The terrain shader's fetches: surface layers 1, 4, 6 and 7, then the light map 3.
constexpr Fetch kLayer1{0x1018A001, 0x1F1FFE88, 0x00004180};
constexpr Fetch kLayer4{0xB8489001, 0x1F1FF688, 0x00004180};
constexpr Fetch kLayer6{0x1068C061, 0x1F1FF688, 0x00004180};
constexpr Fetch kLayer7{0xB878B061, 0x1F1FFE88, 0x000041B8};
constexpr Fetch kLightMap{0x10384081, 0x9F1FFFC7, 0x80004180};
constexpr u32 kPredicated = 0x80000000;

// The same fetch with another LOD bias, in sixteenths, and without the predicate bits.
Fetch WithBias(Fetch fetch, std::optional<int> sixteenths) {
  fetch[1] &= ~kPredicated;
  fetch[2] &= ~kPredicated;
  if (sixteenths) {
    fetch[2] = (fetch[2] & ~(0x7Fu << 2)) | (uint32_t(*sixteenths) & 0x7F) << 2;
  }
  return fetch;
}

float BiasOf(const Fetch& fetch) {
  return std::bit_cast<rex::xenos::ucode::TextureFetchInstruction>(fetch).GetLODBias();
}

std::vector<u32> PixelShader(const Fetch& fetch) {
  corpus::Instruction instruction{};
  instruction.is_fetch = true;
  std::copy(fetch.begin(), fetch.end(), instruction.words.begin());
  const u32 dest = fetch[0] >> 12 & 0x3F;
  return corpus::AssembleExecs({instruction, corpus::Export(0, dest)});
}

// The shader store keeps the hash and the guest ucode, so entries written before 0192 translate to the corrected shader.
void CheckStoredUcode(const Shader& shader, u64 hash, const std::vector<u32>& ucode) {
  CHECK(shader.GetUcodeDataHash() == hash);
  CHECK(std::ranges::equal(shader.GetUcodeData(), ucode));
}

struct Settings : XenosSettings {};

Bytes TranslateDxbc(u64 hash, const std::vector<u32>& ucode) {
  static Settings settings;
  DXBCShaderTranslator translator(settings, DXBCOptions{}, GraphicsProvider::GPUVendorID::kNvidia, true, false);
  DXBCShader shader(rex::xenos::ShaderType::kPixel, hash, ucode.data(), ucode.size(), std::endian::native);
  rex::string::StringBuffer text;
  shader.AnalyzeUcode(text, "");
  const u64 modification =
      translator.GetDefaultPixelShaderModification(shader.GetDynamicAddressableRegisterCount(2));
  auto* translation = shader.GetOrCreateTranslation(modification);
  CHECK(translator.TranslateAnalyzedShader(*translation) && translation->IsValid());
  CheckStoredUcode(shader, hash, ucode);
  return translation->GetTranslatedBinary();
}

Bytes TranslateSpirv(u64 hash, const std::vector<u32>& ucode) {
  SPIRVShaderTranslator translator(SPIRVShaderTranslator::Features(true), true, true, false);
  SPIRVShader shader(rex::xenos::ShaderType::kPixel, hash, ucode.data(), ucode.size(), std::endian::native);
  rex::string::StringBuffer text;
  shader.AnalyzeUcode(text, "");
  const u64 modification =
      translator.GetDefaultPixelShaderModification(shader.GetDynamicAddressableRegisterCount(2));
  auto* translation = shader.GetOrCreateTranslation(modification);
  CHECK(translator.TranslateAnalyzedShader(*translation) && translation->IsValid());
  CheckStoredUcode(shader, hash, ucode);
  return translation->GetTranslatedBinary();
}

using Translate = Bytes (*)(u64, const std::vector<u32>&);
constexpr Translate kBackends[] = {TranslateDxbc, TranslateSpirv};

void TestTerrainLayersUseTheLimitedBias(Translate translate) {
  for (u64 terrain : kTerrainPixelShaders) {
    for (const Fetch& layer : {kLayer1, kLayer4, kLayer6, kLayer7}) {
      const Bytes corrected = translate(terrain, PixelShader(WithBias(layer, {})));
      CHECK(!corrected.empty());
      CHECK(corrected == translate(kUnrelatedShader, PixelShader(WithBias(layer, -8))));
      CHECK(corrected != translate(kUnrelatedShader, PixelShader(WithBias(layer, {}))));
      CHECK(corrected != translate(kUnrelatedShader, PixelShader(WithBias(layer, 0))));
    }
  }
}

void TestTheRestKeepsTheAuthoredBias(Translate translate) {
  CHECK(BiasOf(kLightMap) == -2.0f);
  const Bytes light_map = translate(kTerrainPixelShaders[0], PixelShader(WithBias(kLightMap, {})));
  CHECK(light_map == translate(kUnrelatedShader, PixelShader(WithBias(kLightMap, {}))));
  CHECK(light_map != translate(kUnrelatedShader, PixelShader(WithBias(kLightMap, -8))));

  // A bias at or above the limit is not lowered to it.
  for (int sixteenths : {-8, -4, 0, 16}) {
    const std::vector<u32> ucode = PixelShader(WithBias(kLayer1, sixteenths));
    CHECK(translate(kTerrainPixelShaders[0], ucode) == translate(kUnrelatedShader, ucode));
  }
  // One bit away from a terrain hash is another shader.
  const std::vector<u32> ucode = PixelShader(WithBias(kLayer1, {}));
  CHECK(translate(kTerrainPixelShaders[0] ^ 1, ucode) == translate(kUnrelatedShader, ucode));
}

// A tfetch3D with the given filters between the layers of a stacked texture.
std::vector<u32> LayerShader(bool mag_linear, bool min_linear) {
  corpus::Instruction fetch = corpus::TextureFetch2D(1, 0, 0);
  fetch.words[1] = (fetch.words[1] & ~(0xFu << 24)) | u32(mag_linear) << 24 | u32(min_linear) << 26;
  fetch.words[2] = (fetch.words[2] & ~(3u << 14)) | u32(rex::xenos::FetchOpDimension::k3DOrStacked) << 14;
  return corpus::AssembleExecs({fetch, corpus::Export(0, 1)});
}

std::vector<u32> Words(const Bytes& bytes) {
  std::vector<u32> words(bytes.size() / 4);
  std::memcpy(words.data(), bytes.data(), words.size() * 4);
  return words;
}

// Whether the translated shader picks linear filtering between layers for a gradient, in layers per pixel.
using LayerFilter = std::function<bool(float)>;

LayerFilter SpirvLayerFilter(const Bytes& binary) {
  constexpr u32 kConstantTrue = 41, kConstantFalse = 42, kConstant = 43, kSelect = 169;
  constexpr u32 kGreaterThan = 186, kLessThan = 184;
  const std::vector<u32> words = Words(binary);
  std::map<u32, bool> booleans;
  std::map<u32, u32> constants;
  std::map<u32, u32> comparisons;
  for (size_t at = 5; at < words.size() && words[at] >> 16;) {
    const u32 opcode = words[at] & 0xFFFF, length = words[at] >> 16;
    const u32* op = &words[at];
    if (opcode == kConstantTrue || opcode == kConstantFalse) booleans[op[2]] = opcode == kConstantTrue;
    if (opcode == kConstant && length == 4) constants[op[2]] = op[3];
    if ((opcode == kGreaterThan || opcode == kLessThan) && constants.contains(op[4]) &&
        constants[op[4]] == std::bit_cast<u32>(1.0f)) {
      comparisons[op[2]] = opcode;
    }
    if (opcode == kSelect && comparisons.contains(op[3]) && booleans.contains(op[4]) && booleans.contains(op[5])) {
      return [greater = comparisons[op[3]] == kGreaterThan, when_true = booleans[op[4]],
              when_false = booleans[op[5]]](float gradient) {
        return (greater ? gradient > 1.0f : gradient < 1.0f) ? when_true : when_false;
      };
    }
    at += length;
  }
  return {};
}

// DXBC: lt r, l(1.0), gradient, then the linear layer filter under if_nz r (minification) or if_z r.
LayerFilter DxbcLayerFilter(const Bytes& binary) {
  constexpr u32 kLessThan = 49, kIf = 31, kIfNonZero = 1 << 18, kScalarImmediate = 0x4001;
  const std::vector<u32> words = Words(binary);
  for (u32 chunk = 0; chunk < words[7]; ++chunk) {
    const size_t start = words[8 + chunk] / 4;
    if (words[start] != 0x58454853) continue;  // SHEX
    const size_t end = start + 2 + words[start + 3];
    for (size_t at = start + 4; at < end;) {
      const u32 opcode = words[at] & 0x7FF;
      const u32 length = opcode == 53 ? words[at + 1] : words[at] >> 24 & 0x7F;
      if (!length) break;
      if (opcode == kLessThan && words[at + 3] == kScalarImmediate && words[at + 4] == std::bit_cast<u32>(1.0f)) {
        CHECK((words[at + length] & 0x7FF) == kIf);
        const bool when_minifying = words[at + length] & kIfNonZero;
        return [when_minifying](float gradient) { return (1.0f < gradient) == when_minifying; };
      }
      at += length;
    }
  }
  return {};
}

void TestStackedLayerFilter() {
  for (bool min_linear : {false, true}) {
    const std::vector<u32> ucode = LayerShader(!min_linear, min_linear);
    for (const LayerFilter& linear :
         {DxbcLayerFilter(TranslateDxbc(1, ucode)), SpirvLayerFilter(TranslateSpirv(1, ucode))}) {
      CHECK(linear);
      if (!linear) continue;
      CHECK(linear(4.0f) == min_linear);
      CHECK(linear(0.25f) == !min_linear);
      CHECK(linear(1.0f) == !min_linear);
      CHECK(linear(std::numeric_limits<float>::quiet_NaN()) == !min_linear);
    }
  }
  // Equal filters need no choice, so neither translator compares the gradient.
  CHECK(!DxbcLayerFilter(TranslateDxbc(1, LayerShader(true, true))));
  CHECK(!SpirvLayerFilter(TranslateSpirv(1, LayerShader(true, true))));
}

// The log's "Incorrect resolve sample selected for 4-sample depth (6)": depth has no average, colour does.
void TestDepthResolveReadsOneSample() {
  using enum rex::xenos::CopySampleSelect;
  using rex::gpu::draw_state::SanitizeCopySampleSelect;
  constexpr auto k4X = rex::xenos::MSAASamples::k4X;
  CHECK(SanitizeCopySampleSelect(k0123, k4X, true) == k0);
  CHECK(SanitizeCopySampleSelect(k23, k4X, true) == k2);
  for (auto sample : {k0, k1, k2, k3}) CHECK(SanitizeCopySampleSelect(sample, k4X, true) == sample);
  CHECK(SanitizeCopySampleSelect(k0123, k4X, false) == k0123);
}

}  // namespace

int main() {
  for (Translate translate : kBackends) {
    TestTerrainLayersUseTheLimitedBias(translate);
    TestTheRestKeepsTheAuthoredBias(translate);
  }
  TestStackedLayerFilter();
  TestDepthResolveReadsOneSample();
  return check::Finish("texture_translation_tests");
}

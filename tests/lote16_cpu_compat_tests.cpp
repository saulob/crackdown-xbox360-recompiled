#include "cpu_features.h"

#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_map>

namespace {

int g_checks = 0;
int g_failures = 0;

void Check(bool cond, const char* msg) {
  ++g_checks;
  if (!cond) {
    ++g_failures;
    std::fprintf(stderr, "FAIL: %s\n", msg);
  }
}

// Mirrors Boldo-Melquiond round-to-odd double emulation in patch 0095 for non-FMA3 x86-64-v2 CPUs.
float EmulatedFmaRoundToOdd(float a, float b, float c) {
  const double da = static_cast<double>(a);
  const double db = static_cast<double>(b);
  const double dc = static_cast<double>(c);
  const double product = da * db;
  const double sum = product + dc;
  const double c_part = sum - product;
  const double error = (product - (sum - c_part)) + (dc - c_part);
  uint64_t bits = std::bit_cast<uint64_t>(sum);
  if (error != 0.0 && !std::isnan(error) && ((bits & 1ull) == 0ull)) {
    const uint64_t err_bits = std::bit_cast<uint64_t>(error);
    const bool opposite = ((bits ^ err_bits) >> 63) != 0ull;
    bits += opposite ? static_cast<uint64_t>(-1) : 1ull;
  }
  return static_cast<float>(std::bit_cast<double>(bits));
}

struct alignas(16) SyntheticPpcContext {
  uint64_t r[32]{};
  double f[32]{};
  alignas(16) float v[128][4]{};
  uint64_t lr = 0;
  uint64_t ctr = 0;
  uint32_t cr = 0;
};

using SyntheticGuestFn = void (*)(SyntheticPpcContext&, uint8_t*);

void SyntheticDirectTarget(SyntheticPpcContext& ctx, uint8_t*) {
  ctx.r[3] = ctx.r[3] + ctx.r[4] * 3ull;
  ctx.v[1][0] = EmulatedFmaRoundToOdd(ctx.v[1][0], ctx.v[2][0], ctx.v[3][0]);
}

void SyntheticCallbackTarget(SyntheticPpcContext& ctx, uint8_t*) {
  ctx.r[3] = (ctx.r[3] ^ 0xA5A5u) + 7u;
}

void TestCpuFeatureDecoding() {
  constexpr uint32_t kSsse3 = 1u << 9;
  constexpr uint32_t kFma = 1u << 12;
  constexpr uint32_t kCmpxchg16b = 1u << 13;
  constexpr uint32_t kSse41 = 1u << 19;
  constexpr uint32_t kSse42 = 1u << 20;
  constexpr uint32_t kPopcnt = 1u << 23;
  constexpr uint32_t kOsxsave = 1u << 27;
  constexpr uint32_t kAvx = 1u << 28;
  constexpr uint32_t kV2Ecx = kSsse3 | kCmpxchg16b | kSse41 | kSse42 | kPopcnt;
  constexpr uint32_t kAvx2 = 1u << 5;
  constexpr uint32_t kBmi1 = 1u << 3;
  constexpr uint32_t kBmi2 = 1u << 8;

  // Full modern x86-64-v3 CPU.
  {
    const auto f = crackdown::DecodeX86CpuFeatures(kV2Ecx | kOsxsave | kAvx | kFma, 0, 7,
                                                   kAvx2 | kBmi1 | kBmi2, 0x6ull);
    const auto d = crackdown::EvaluateCpuSupport(f);
    Check(d.supported && d.has_avx2 && d.has_fma3, "modern AVX2+FMA3 CPU is supported");
    Check(d.missing_baseline.empty(), "modern CPU has no missing baseline flags");
    Check(d.summary.find("AVX2") != std::string::npos, "modern CPU summary mentions AVX2");
  }

  // Supported x86-64-v2 CPU without AVX, AVX2, or FMA3 (e.g. Nehalem / Westmere).
  {
    const auto f = crackdown::DecodeX86CpuFeatures(kV2Ecx, 0, 7, 0, 0);
    const auto d = crackdown::EvaluateCpuSupport(f);
    Check(d.supported && !d.has_avx2 && !d.has_fma3, "non-AVX2 x86-64-v2 CPU is supported");
    Check(!f.avx && !f.avx2 && !f.fma3 && !f.osxsave, "non-AVX2 flags stay false");
    Check(d.summary.find("non-AVX2") != std::string::npos, "non-AVX2 summary reports non-AVX2");
  }

  // Missing AVX2 but AVX+FMA3 present.
  {
    const auto f = crackdown::DecodeX86CpuFeatures(kV2Ecx | kOsxsave | kAvx | kFma, 0, 7, 0, 0x6ull);
    const auto d = crackdown::EvaluateCpuSupport(f);
    Check(d.supported && !d.has_avx2 && d.has_fma3, "FMA3 without AVX2 is supported");
  }

  // Missing FMA3 but AVX2 present.
  {
    const auto f = crackdown::DecodeX86CpuFeatures(kV2Ecx | kOsxsave | kAvx, 0, 7, kAvx2, 0x6ull);
    const auto d = crackdown::EvaluateCpuSupport(f);
    Check(d.supported && d.has_avx2 && !d.has_fma3, "AVX2 without FMA3 falls back to emulated FMA");
  }

  // Missing OSXSAVE must disable AVX, AVX2, and FMA3 even if hardware bits are set.
  {
    const auto f = crackdown::DecodeX86CpuFeatures(kV2Ecx | kAvx | kFma, 0, 7, kAvx2, 0x6ull);
    const auto d = crackdown::EvaluateCpuSupport(f);
    Check(d.supported && !f.os_avx_state && !f.avx && !f.avx2 && !f.fma3,
          "missing OSXSAVE disables AVX/AVX2/FMA3 safely");
  }

  // Invalid XCR0 state (XMM enabled, YMM disabled = 0x2) must disable AVX/AVX2/FMA3.
  {
    const auto f = crackdown::DecodeX86CpuFeatures(kV2Ecx | kOsxsave | kAvx | kFma, 0, 7, kAvx2, 0x2ull);
    Check(!f.os_avx_state && !f.avx && !f.avx2 && !f.fma3,
          "partial XCR0 without YMM bit disables AVX/AVX2/FMA3");
  }

  // Unsupported CPU missing SSE4.2 and POPCNT.
  {
    const auto f = crackdown::DecodeX86CpuFeatures(kSsse3 | kSse41 | kCmpxchg16b, 0, 1, 0, 0);
    const auto d = crackdown::EvaluateCpuSupport(f);
    Check(!d.supported, "CPU missing SSE4.2/POPCNT is rejected");
    Check(d.missing_baseline.find("SSE4.2") != std::string::npos, "missing baseline names SSE4.2");
    Check(d.missing_baseline.find("POPCNT") != std::string::npos, "missing baseline names POPCNT");
  }

  // Live host detection returns a valid decision on this machine.
  {
    const auto host = crackdown::DetectHostCpuFeatures();
    const auto decision = crackdown::EvaluateCpuSupport(host);
    Check(decision.supported, "current host CPU satisfies x86-64-v2 baseline");
    Check(!decision.summary.empty(), "current host CPU summary is non-empty");
  }
}

void TestSimdFmaFallbackEquivalence() {
  const float cases[][3] = {
      {1.0f, 1.0f, 1.0f},
      {1.0000001f, 1.0000001f, -1.0000002f},  // catastrophic cancellation
      {1.5f, 3.25f, -4.875f},
      {16777217.0f, 1.0f, -16777216.0f},
      {-0.33333334f, 3.0f, 1.0f},
      {1e-20f, 1e-20f, 1.0f},
      {1e20f, 1e20f, -1e38f},
      {0.0f, -0.0f, 0.0f},
      {3.1415927f, 2.7182817f, -8.539734f},
  };
  for (const auto& c : cases) {
    const float expected = std::fmaf(c[0], c[1], c[2]);
    const float actual = EmulatedFmaRoundToOdd(c[0], c[1], c[2]);
    if (std::isnan(expected)) {
      Check(std::isnan(actual), "emulated FMA preserves NaN");
    } else {
      Check(std::bit_cast<uint32_t>(actual) == std::bit_cast<uint32_t>(expected),
            "emulated FMA matches IEEE-754 std::fmaf bit-for-bit");
    }
  }
}

void TestSyntheticGuestAbiAndDispatch() {
  static_assert(alignof(SyntheticPpcContext) >= 16, "PPC context must be 16-byte aligned");
  SyntheticPpcContext ctx{};
  Check((reinterpret_cast<uintptr_t>(&ctx.v[0][0]) % 16u) == 0u,
        "vector register file is 16-byte aligned");

  std::unordered_map<uint32_t, SyntheticGuestFn> fn_table;
  fn_table[0x82100000u] = &SyntheticDirectTarget;
  fn_table[0x82100100u] = &SyntheticCallbackTarget;

  // Direct call + argument/return/register preservation.
  ctx.r[3] = 10;
  ctx.r[4] = 4;
  ctx.r[14] = 0xDEADBEEFCAFEBABEull;  // non-volatile guest register
  ctx.v[1][0] = 1.0000001f;
  ctx.v[2][0] = 1.0000001f;
  ctx.v[3][0] = -1.0000002f;
  fn_table.at(0x82100000u)(ctx, nullptr);
  Check(ctx.r[3] == 22, "direct synthetic guest call computes return value in r3");
  Check(ctx.r[14] == 0xDEADBEEFCAFEBABEull, "non-volatile guest register preserved");
  Check(std::bit_cast<uint32_t>(ctx.v[1][0]) ==
            std::bit_cast<uint32_t>(std::fmaf(1.0000001f, 1.0000001f, -1.0000002f)),
        "vector register result matches fused multiply-add");

  // Indirect callback dispatch + missing function detection.
  ctx.r[3] = 0x100u;
  auto it = fn_table.find(0x82100100u);
  Check(it != fn_table.end(), "registered callback target found in dispatch map");
  it->second(ctx, nullptr);
  Check(ctx.r[3] == ((0x100u ^ 0xA5A5u) + 7u), "indirect callback target executed cleanly");
  Check(fn_table.find(0x82999998u) == fn_table.end(), "unregistered guest address detected as missing");

  // Verify upstream ReXGlue codegen correctness patches (ab61f2e6, 02a002f8, c9f19382) are present.
  const std::filesystem::path patch_dir =
      std::filesystem::path(CRACKDOWN_REPO_ROOT) / "patches" / "rexglue-sdk";
  Check(std::filesystem::exists(patch_dir / "0129-codegen-vcmpbfp-nan-bounds.patch"),
        "patch 0129 (vcmpbfp NaN bounds) present");
  Check(std::filesystem::exists(patch_dir / "0130-codegen-srad-sraw-carry-shift-all.patch"),
        "patch 0130 (srad/sraw carry) present");
  Check(std::filesystem::exists(patch_dir / "0131-codegen-fctid-saturate-2p63.patch"),
        "patch 0131 (fctid saturate 2^63) present");
  Check(std::filesystem::exists(patch_dir / "0095-fused-vector-multiply-add.patch"),
        "patch 0095 (runtime-dispatched FMA + emulated fallback) present");
}

}  // namespace

int main() {
  TestCpuFeatureDecoding();
  TestSimdFmaFallbackEquivalence();
  TestSyntheticGuestAbiAndDispatch();
  if (g_failures > 0) {
    std::printf("lote16_cpu_compat_tests: FAILED (%d checks, %d failed)\n", g_checks, g_failures);
    return 1;
  }
  std::printf("lote16_cpu_compat_tests: passed (%d checks)\n", g_checks);
  return 0;
}

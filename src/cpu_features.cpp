#include "cpu_features.h"

#include <string>

#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
#include <immintrin.h>
#include <intrin.h>
#endif

namespace crackdown {

namespace {

constexpr uint32_t kLeaf1EcxSsse3 = 1u << 9;
constexpr uint32_t kLeaf1EcxFma = 1u << 12;
constexpr uint32_t kLeaf1EcxCmpxchg16b = 1u << 13;
constexpr uint32_t kLeaf1EcxSse41 = 1u << 19;
constexpr uint32_t kLeaf1EcxSse42 = 1u << 20;
constexpr uint32_t kLeaf1EcxPopcnt = 1u << 23;
constexpr uint32_t kLeaf1EcxOsxsave = 1u << 27;
constexpr uint32_t kLeaf1EcxAvx = 1u << 28;

constexpr uint32_t kLeaf7EbxBmi1 = 1u << 3;
constexpr uint32_t kLeaf7EbxAvx2 = 1u << 5;
constexpr uint32_t kLeaf7EbxBmi2 = 1u << 8;

// XCR0 bits 1 (XMM) and 2 (YMM) must both be enabled by the OS before VEX instructions execute.
constexpr uint64_t kXcr0AvxStateMask = 0x6ull;

void AppendComma(std::string& dst, const char* item) {
  if (!dst.empty()) {
    dst += ", ";
  }
  dst += item;
}

#if defined(__x86_64__) || defined(_M_X64)
void QueryCpuid(uint32_t leaf, uint32_t subleaf, uint32_t regs[4]) {
#if defined(_MSC_VER) && !defined(__clang__)
  int raw[4]{};
  __cpuidex(raw, static_cast<int>(leaf), static_cast<int>(subleaf));
  for (int i = 0; i < 4; ++i) {
    regs[i] = static_cast<uint32_t>(raw[i]);
  }
#else
  __asm__("cpuid"
          : "=a"(regs[0]), "=b"(regs[1]), "=c"(regs[2]), "=d"(regs[3])
          : "a"(leaf), "c"(subleaf));
#endif
}

uint64_t ReadXcr0() {
#if defined(_MSC_VER) && !defined(__clang__)
  return _xgetbv(0);
#else
  uint32_t lo = 0;
  uint32_t hi = 0;
  __asm__("xgetbv" : "=a"(lo), "=d"(hi) : "c"(0u));
  return (static_cast<uint64_t>(hi) << 32) | static_cast<uint64_t>(lo);
#endif
}
#endif

}  // namespace

CpuFeatures DecodeX86CpuFeatures(uint32_t leaf1_ecx, uint32_t leaf1_edx, uint32_t max_basic_leaf,
                                 uint32_t leaf7_ebx, uint64_t xcr0) {
  (void)leaf1_edx;
  CpuFeatures f{};
  f.is_x86_64 = true;
  f.ssse3 = (leaf1_ecx & kLeaf1EcxSsse3) != 0;
  f.sse4_1 = (leaf1_ecx & kLeaf1EcxSse41) != 0;
  f.sse4_2 = (leaf1_ecx & kLeaf1EcxSse42) != 0;
  f.popcnt = (leaf1_ecx & kLeaf1EcxPopcnt) != 0;
  f.cmpxchg16b = (leaf1_ecx & kLeaf1EcxCmpxchg16b) != 0;
  f.osxsave = (leaf1_ecx & kLeaf1EcxOsxsave) != 0;
  f.os_avx_state = f.osxsave && ((xcr0 & kXcr0AvxStateMask) == kXcr0AvxStateMask);
  f.avx = f.os_avx_state && ((leaf1_ecx & kLeaf1EcxAvx) != 0);
  f.fma3 = f.avx && ((leaf1_ecx & kLeaf1EcxFma) != 0);
  if (max_basic_leaf >= 7u) {
    f.avx2 = f.avx && ((leaf7_ebx & kLeaf7EbxAvx2) != 0);
    f.bmi1 = (leaf7_ebx & kLeaf7EbxBmi1) != 0;
    f.bmi2 = (leaf7_ebx & kLeaf7EbxBmi2) != 0;
  }
  return f;
}

CpuFeatures DetectHostCpuFeatures() {
#if defined(__x86_64__) || defined(_M_X64)
  uint32_t leaf0[4]{};
  QueryCpuid(0u, 0u, leaf0);
  const uint32_t max_basic = leaf0[0];
  uint32_t leaf1[4]{};
  if (max_basic >= 1u) {
    QueryCpuid(1u, 0u, leaf1);
  }
  uint32_t leaf7[4]{};
  if (max_basic >= 7u) {
    QueryCpuid(7u, 0u, leaf7);
  }
  uint64_t xcr0 = 0;
  if ((leaf1[2] & kLeaf1EcxOsxsave) != 0) {
    xcr0 = ReadXcr0();
  }
  return DecodeX86CpuFeatures(leaf1[2], leaf1[3], max_basic, leaf7[1], xcr0);
#else
  CpuFeatures f{};
  f.is_x86_64 = false;
  return f;
#endif
}

CpuSupportDecision EvaluateCpuSupport(const CpuFeatures& features) {
  CpuSupportDecision out{};
  if (!features.is_x86_64) {
    out.supported = true;
    out.summary = "non-x86-64 host";
    return out;
  }
  if (!features.ssse3) AppendComma(out.missing_baseline, "SSSE3");
  if (!features.sse4_1) AppendComma(out.missing_baseline, "SSE4.1");
  if (!features.sse4_2) AppendComma(out.missing_baseline, "SSE4.2");
  if (!features.popcnt) AppendComma(out.missing_baseline, "POPCNT");
  if (!features.cmpxchg16b) AppendComma(out.missing_baseline, "CMPXCHG16B");

  out.supported = out.missing_baseline.empty();
  out.has_avx2 = features.avx2;
  out.has_fma3 = features.fma3;
  out.summary = FormatCpuFeatureSummary(features);
  return out;
}

std::string FormatCpuFeatureSummary(const CpuFeatures& features) {
  if (!features.is_x86_64) {
    return "non-x86-64";
  }
  const bool v2 =
      features.ssse3 && features.sse4_1 && features.sse4_2 && features.popcnt && features.cmpxchg16b;
  if (!v2) {
    return "below x86-64-v2 (unsupported)";
  }
  if (features.avx2 && features.fma3) {
    return "x86-64-v2+ (AVX2, FMA3 active)";
  }
  if (features.fma3) {
    return "x86-64-v2 (FMA3 active, no AVX2)";
  }
  if (features.avx2) {
    return "x86-64-v2 (AVX2 present, emulated FMA)";
  }
  return "x86-64-v2 (non-AVX2, emulated FMA)";
}

}  // namespace crackdown

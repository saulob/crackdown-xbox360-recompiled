#pragma once

#include <cstdint>
#include <string>

namespace crackdown {

struct CpuFeatures {
  bool is_x86_64 = false;
  bool ssse3 = false;
  bool sse4_1 = false;
  bool sse4_2 = false;
  bool popcnt = false;
  bool cmpxchg16b = false;
  bool osxsave = false;
  bool os_avx_state = false;
  bool avx = false;
  bool avx2 = false;
  bool fma3 = false;
  bool bmi1 = false;
  bool bmi2 = false;
};

struct CpuSupportDecision {
  bool supported = false;
  bool has_avx2 = false;
  bool has_fma3 = false;
  std::string missing_baseline;
  std::string summary;
};

CpuFeatures DecodeX86CpuFeatures(uint32_t leaf1_ecx, uint32_t leaf1_edx, uint32_t max_basic_leaf,
                                 uint32_t leaf7_ebx, uint64_t xcr0);
CpuFeatures DetectHostCpuFeatures();
CpuSupportDecision EvaluateCpuSupport(const CpuFeatures& features);
std::string FormatCpuFeatureSummary(const CpuFeatures& features);

}  // namespace crackdown

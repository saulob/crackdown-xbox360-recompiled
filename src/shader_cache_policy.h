#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string_view>

namespace crackdown {

inline constexpr const char* PipelineWorkerCvarName() {
#if defined(_WIN32)
  return "d3d12_pipeline_creation_threads";
#else
  return "vulkan_pipeline_creation_threads";
#endif
}

inline bool IsSteamDeckOrHandheldHost() {
  for (const char* env_name : {"SteamDeck", "STEAM_DECK"}) {
#if defined(_WIN32)
    char* value = nullptr;
    size_t len = 0;
    const bool found = (_dupenv_s(&value, &len, env_name) == 0) && value != nullptr;
    const bool match = found && value[0] == '1' && value[1] == '\0';
    std::free(value);
    if (match) {
      return true;
    }
#else
    const char* value = std::getenv(env_name);
    if (value && value[0] == '1' && value[1] == '\0') {
      return true;
    }
#endif
  }
  return false;
}

// Bounds ReXGlue's auto pipeline creation workers so high-core hosts do not spawn dozens of
// compiler threads and low-RAM / Steam Deck devices avoid memory pressure.
inline uint32_t RecommendedPipelineWorkerCount(uint32_t logical_cpus, uint64_t total_ram_mib,
                                               bool low_memory_device) {
  if (logical_cpus <= 1u) {
    return 1u;
  }
  uint32_t cap = std::max(1u, (logical_cpus * 3u) / 4u);
  if (low_memory_device || (total_ram_mib > 0 && total_ram_mib <= 16384u)) {
    cap = std::min(cap, 4u);
  }
  if (total_ram_mib > 0 && total_ram_mib <= 8192u) {
    cap = std::min(cap, 2u);
  }
  return std::min(cap, 8u);
}

// Returns the capped worker count only when the cvar is at its auto default (-1 or empty),
// preserving explicit user overrides from command line or crackdown.toml.
inline std::optional<uint32_t> ResolvePipelineWorkerSetting(std::string_view current_value,
                                                            uint32_t logical_cpus,
                                                            uint64_t total_ram_mib,
                                                            bool low_memory_device) {
  if (!current_value.empty() && current_value != "-1") {
    return std::nullopt;
  }
  return RecommendedPipelineWorkerCount(logical_cpus, total_ram_mib, low_memory_device);
}

// gpu.xenos.async_shader_wait_ms for a frame rate (0 is unlimited): half a frame, 4 to 16 ms, so a pipeline that
// finishes within the frame is drawn instead of leaving a hole, without holding back a fast frame for long. Marvel:
// Ultimate Alliance's ShaderWaitMsFor.
inline constexpr int32_t ShaderWaitMsFor(int frame_rate) {
  return frame_rate <= 0 ? 4 : std::clamp(500 / frame_rate, 4, 16);
}

}  // namespace crackdown

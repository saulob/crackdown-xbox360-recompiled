#pragma once

#include <charconv>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace crackdown {

// Hardware adapter (DXGI on Windows, Vulkan physical device on Linux) indexed as ReXGlue counts it.
struct GraphicsAdapter {
  int index = 0;
  std::string name{};
  uint32_t vendor_id = 0;
  uint32_t device_id = 0;
  uint64_t dedicated_vram_bytes = 0;
  uint64_t available_vram_bytes = 0;
  std::string driver_version{};
};

// Hardware adapters in ReXGlue index order (d3d12_adapter on Windows, vulkan_device on Linux).
std::vector<GraphicsAdapter> ListGraphicsAdapters();
#if !defined(_WIN32)
// Enumerates non-CPU Vulkan physical devices from a specific Vulkan loader shared library (for testing).
std::vector<GraphicsAdapter> ListVulkanAdapters(const char* library);
#endif

// The adapter index a crackdown_graphics_adapter value names; empty for anything that is not an index, such as the
// retired "auto".
inline std::optional<int> ParseGraphicsAdapter(std::string_view setting) {
  int index = 0;
  const char* end = setting.data() + setting.size();
  const auto [stop, error] = std::from_chars(setting.data(), end, index);
  if (setting.empty() || error != std::errc() || stop != end || index < 0) {
    return std::nullopt;
  }
  return index;
}

// The adapter the setting names if it is present, else the first adapter. Empty only when there are no adapters.
inline std::optional<int> ResolveGraphicsAdapter(std::string_view setting, const std::vector<GraphicsAdapter>& adapters) {
  if (adapters.empty()) {
    return std::nullopt;
  }
  const std::optional<int> index = ParseGraphicsAdapter(setting);
  for (const GraphicsAdapter& adapter : adapters) {
    if (index && adapter.index == *index) {
      return adapter.index;
    }
  }
  return adapters.front().index;
}

// The Graphics card choices as {value, label}, one per adapter.
inline std::vector<std::pair<std::string, std::string>> GraphicsAdapterOptions(
    const std::vector<GraphicsAdapter>& adapters) {
  std::vector<std::pair<std::string, std::string>> options;
  for (const GraphicsAdapter& adapter : adapters) {
    int same_name = 0;
    for (const GraphicsAdapter& other : adapters) {
      same_name += other.name == adapter.name;
    }
    options.emplace_back(std::to_string(adapter.index),
                         same_name > 1 ? adapter.name + " (" + std::to_string(adapter.index) + ")" : adapter.name);
  }
  return options;
}

}  // namespace crackdown

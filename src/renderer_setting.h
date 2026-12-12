#pragma once

#include <string>
#include <string_view>

namespace crackdown {

#if defined(_WIN32)
inline constexpr bool kD3d12Available = true;
#else
inline constexpr bool kD3d12Available = false;
#endif

inline bool IsSupportedRendererName(std::string_view name, bool d3d12_available = kD3d12Available) {
  return name == "any" || name == "vulkan" || (name == "d3d12" && d3d12_available);
}

// Whether the gpu setting starts the Vulkan backend: the SDK resolves "any" (or an unset value) to Direct3D 12 where it
// exists, and a list starts with the first driver it names.
inline bool SelectsVulkan(std::string_view driver, bool d3d12_available = kD3d12Available) {
  driver = driver.substr(0, driver.find(','));
  while (!driver.empty() && (driver.front() == ' ' || driver.front() == '\t')) {
    driver.remove_prefix(1);
  }
  while (!driver.empty() && (driver.back() == ' ' || driver.back() == '\t')) {
    driver.remove_suffix(1);
  }
  if (driver.empty() || driver == "any") {
    return !d3d12_available;
  }
  return driver == "vulkan";
}

// A renderer name the runtime cannot select (empty, retired such as "xenos", or a backend this platform lacks) makes
// the graphics module fail at startup. The line is dropped so the default renderer applies; every other byte is kept.
inline std::string DropUnusableRendererSetting(const std::string& text, bool d3d12_available = kD3d12Available) {
  const auto trim = [](std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) {
      s.remove_prefix(1);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) {
      s.remove_suffix(1);
    }
    return s;
  };
  const auto unusable = [&](std::string_view line) {
    const size_t eq = line.find('=');
    if (eq == std::string_view::npos) {
      return false;
    }
    const std::string_view key = trim(line.substr(0, eq));
    if (key != "gpu" && key != "gpu.driver") {
      return false;
    }
    std::string_view value = line.substr(eq + 1);
    if (const size_t comment = value.find('#'); comment != std::string_view::npos) {
      value = value.substr(0, comment);
    }
    value = trim(value);
    if (value.size() < 2 || (value.front() != '"' && value.front() != '\'') || value.back() != value.front()) {
      return true;
    }
    value = value.substr(1, value.size() - 2);
    for (size_t start = 0; start <= value.size();) {
      const size_t comma = value.find(',', start);
      const size_t end = comma == std::string_view::npos ? value.size() : comma;
      if (!IsSupportedRendererName(trim(value.substr(start, end - start)), d3d12_available)) {
        return true;
      }
      start = end + 1;
    }
    return false;
  };

  std::string kept;
  bool dropped = false;
  for (size_t start = 0; start < text.size();) {
    const size_t end = text.find('\n', start);
    const size_t next = end == std::string::npos ? text.size() : end + 1;
    const std::string_view line(text.data() + start, next - start);
    if (unusable(line)) {
      dropped = true;
    } else {
      kept.append(line);
    }
    start = next;
  }
  return dropped ? kept : text;
}

}  // namespace crackdown

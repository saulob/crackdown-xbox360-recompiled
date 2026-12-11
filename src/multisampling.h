#pragma once

#include <string>
#include <string_view>

namespace crackdown {

// The launcher's Multisampling choice.
enum class Multisampling { kOff, k2x, k4x };

inline constexpr char kMultisamplingSetting[] = "crackdown_msaa_mode";
inline constexpr char kLegacyMsaaCompatibilitySetting[] = "crackdown_msaa_compatibility";

// Anything else is the default: a hand-edited or damaged value never turns multisampling off or up.
inline Multisampling ParseMultisampling(std::string_view text) {
  if (text == "off") {
    return Multisampling::kOff;
  }
  return text == "4x" ? Multisampling::k4x : Multisampling::k2x;
}

inline const char* MultisamplingText(Multisampling mode) {
  switch (mode) {
    case Multisampling::kOff:
      return "off";
    case Multisampling::k4x:
      return "4x";
    case Multisampling::k2x:
      break;
  }
  return "2x";
}

// gpu.xenos.native_2x_msaa: only 4x (Compatibility) draws the game's 2x surfaces with four host samples.
inline bool Native2xMsaaFor(Multisampling mode) {
  return mode != Multisampling::k4x;
}

// gpu.xenos.single_sample_surfaces.
inline bool SingleSampleSurfacesFor(Multisampling mode) {
  return mode == Multisampling::kOff;
}

// The host sample count of a surface the game draws with `guest_samples` (1, 2 or 4) when the host supports native 2x
// MSAA attachments or not.
inline int HostSampleCount(Multisampling mode, int guest_samples, bool native_2x_supported) {
  if (mode == Multisampling::kOff || guest_samples <= 1) {
    return 1;
  }
  if (guest_samples == 2) {
    return Native2xMsaaFor(mode) && native_2x_supported ? 2 : 4;
  }
  return 4;
}

// Rewrites the line of the retired boolean setting as the choice that means the same: false was 2x, true was 4x
// (Compatibility). An explicit choice already in the file wins and the retired line is dropped. Every other byte of the
// file is kept.
inline std::string MigrateLegacyMsaaSetting(const std::string& text) {
  const auto key_of = [](std::string_view line) {
    size_t begin = 0;
    while (begin < line.size() && (line[begin] == ' ' || line[begin] == '\t')) {
      ++begin;
    }
    const size_t eq = line.find('=', begin);
    if (eq == std::string_view::npos || line[begin] == '#') {
      return std::string_view{};
    }
    size_t end = eq;
    while (end > begin && (line[end - 1] == ' ' || line[end - 1] == '\t')) {
      --end;
    }
    return line.substr(begin, end - begin);
  };
  const auto value_of = [](std::string_view line) {
    std::string_view value = line.substr(line.find('=') + 1);
    const size_t comment = value.find('#');
    if (comment != std::string_view::npos) {
      value = value.substr(0, comment);
    }
    while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) {
      value.remove_prefix(1);
    }
    while (!value.empty() && (value.back() == ' ' || value.back() == '\t' || value.back() == '\r' ||
                              value.back() == '\n')) {
      value.remove_suffix(1);
    }
    return value;
  };

  bool has_choice = false;
  bool has_legacy = false;
  for (size_t start = 0; start < text.size();) {
    const size_t end = text.find('\n', start);
    const std::string_view line(text.data() + start, (end == std::string::npos ? text.size() : end) - start);
    has_choice = has_choice || key_of(line) == kMultisamplingSetting || key_of(line) == "crackdown.msaa_mode";
    has_legacy = has_legacy || key_of(line) == kLegacyMsaaCompatibilitySetting;
    start = end == std::string::npos ? text.size() : end + 1;
  }
  if (!has_legacy) {
    return text;
  }

  std::string migrated;
  for (size_t start = 0; start < text.size();) {
    const size_t end = text.find('\n', start);
    const size_t next = end == std::string::npos ? text.size() : end + 1;
    const std::string_view line(text.data() + start, next - start);
    if (key_of(line) != kLegacyMsaaCompatibilitySetting) {
      migrated.append(line);
    } else if (!has_choice && value_of(line) == "true") {
      migrated += std::string(kMultisamplingSetting) + " = \"4x\"";
      migrated += line.ends_with("\r\n") ? "\r\n" : line.ends_with("\n") ? "\n" : "";
    } else if (!has_choice && value_of(line) == "false") {
      migrated += std::string(kMultisamplingSetting) + " = \"2x\"";
      migrated += line.ends_with("\r\n") ? "\r\n" : line.ends_with("\n") ? "\n" : "";
    }
    start = next;
  }
  return migrated;
}

}  // namespace crackdown

#pragma once

#include <cmath>
#include <cstdlib>
#include <string>
#include <string_view>

#include "dpi.h"

namespace crackdown {

inline constexpr char kWindowSizeUnitsKey[] = "crackdown.window_size_units";
inline constexpr char kLegacyWindowSizeUnitsKey[] = "crackdown_window_size_units";
inline constexpr char kPhysicalWindowUnits[] = "physical";

// Whether a client area plus the window frame fits the display's work area.
constexpr bool ClientFitsWorkArea(DpiWindowSize client, DpiWindowSize work, DpiWindowSize frame) {
  return client.width > 0 && client.height > 0 && client.width + frame.width <= work.width &&
         client.height + frame.height <= work.height;
}

// Window system units are physical pixels on Windows, X11 and gamescope and points on Wayland, where `density`, the
// display's pixels per point, converts. A missing density is 1.
constexpr DpiWindowSize WindowUnitsToPhysical(DpiWindowSize units, float density) {
  const double d = density > 0.0f ? double(density) : 1.0;
  return {int(units.width * d + 0.5), int(units.height * d + 0.5)};
}

constexpr DpiWindowSize PhysicalToWindowUnits(DpiWindowSize physical, float density) {
  const double d = density > 0.0f ? double(density) : 1.0;
  return {int(physical.width / d + 0.5), int(physical.height / d + 0.5)};
}

namespace window_size_detail {

inline std::string_view Trim(std::string_view text) {
  while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) {
    text.remove_prefix(1);
  }
  while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r')) {
    text.remove_suffix(1);
  }
  return text;
}

inline std::string_view KeyOf(std::string_view line) {
  const std::string_view trimmed = Trim(line);
  const size_t eq = trimmed.find('=');
  if (trimmed.empty() || trimmed.front() == '#' || eq == std::string_view::npos) {
    return {};
  }
  return Trim(trimmed.substr(0, eq));
}

inline bool IsWindowSizeKey(std::string_view key) {
  return key == "window_width" || key == "window_height" || key == "ui.window_width" || key == "ui.window_height";
}

}  // namespace window_size_detail

// Window size was in logical pixels, which display scaling enlarged, until the file carried the units marker. Converts
// it to physical pixels at `scale`, the scaling of the display the game opens on, and adds the marker, so a file is
// converted once. A file that already has the marker is returned unchanged.
inline std::string MigrateWindowSizeUnits(const std::string& text, double scale) {
  using namespace window_size_detail;
  const std::string newline = text.find("\r\n") != std::string::npos ? "\r\n" : "\n";
  const bool rescale = scale > 0.0 && std::abs(scale - 1.0) > 0.001;
  std::string out;
  size_t first_table = std::string::npos;
  size_t pos = 0;
  while (pos < text.size()) {
    size_t end = text.find('\n', pos);
    const size_t next = end == std::string::npos ? text.size() : end + 1;
    std::string_view line(text.data() + pos, (end == std::string::npos ? text.size() : end) - pos);
    const std::string_view key = KeyOf(line);
    if (key == kWindowSizeUnitsKey || key == kLegacyWindowSizeUnitsKey) {
      return text;
    }
    if (first_table == std::string::npos && !Trim(line).empty() && Trim(line).front() == '[') {
      first_table = out.size();
    }
    std::string rewritten(text.data() + pos, next - pos);
    if (rescale && IsWindowSizeKey(key)) {
      const std::string_view value = Trim(line.substr(line.find('=') + 1));
      char* parse_end = nullptr;
      const std::string digits(value.substr(0, value.find('#')));
      const long logical = std::strtol(digits.c_str(), &parse_end, 10);
      if (logical > 0 && parse_end != digits.c_str() && Trim(std::string_view(parse_end)).empty()) {
        const long physical = std::lround(double(logical) * scale);
        rewritten = std::string(key) + " = " + std::to_string(physical) + (end == std::string::npos ? "" : newline);
      }
    }
    out += rewritten;
    pos = next;
  }
  if (!out.empty() && out.back() != '\n' && first_table == std::string::npos) {
    out += newline;
  }
  const std::string marker = std::string(kWindowSizeUnitsKey) + " = \"" + kPhysicalWindowUnits + "\"" + newline;
  if (first_table == std::string::npos) {
    out += marker;
  } else {
    out.insert(first_table, marker);
  }
  return out;
}

}  // namespace crackdown

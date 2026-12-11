#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

namespace crackdown {

inline constexpr char kGettingBusySetting[] = "crackdown_getting_busy_enabled";
inline constexpr char kStoredGettingBusySetting[] = "crackdown.getting_busy_enabled";

// The player's settings file, loaded over the shipped crackdown.toml.
inline std::filesystem::path PlayerSettingsPath(const std::filesystem::path& user_data_root) {
  return user_data_root / "settings.toml";
}

// Only an explicit false turns Getting Busy off: a missing or damaged value never takes the content away.
inline bool ParseGettingBusy(std::string_view text) {
  return text != "false";
}

// The choice stored in the player's settings file, on when it has none. The file is read as the launcher writes it: one
// `crackdown.getting_busy_enabled = value` line at the top level, or the v0.10 name of it in a file not yet migrated.
inline bool ReadSavedGettingBusy(const std::filesystem::path& settings_file) {
  constexpr uintmax_t kMaxBytes = 1u << 20;
  std::error_code ec;
  if (!std::filesystem::is_regular_file(settings_file, ec) || std::filesystem::file_size(settings_file, ec) > kMaxBytes ||
      ec) {
    return true;
  }
  std::ifstream in(settings_file, std::ios::binary);
  std::string line;
  bool enabled = true;
  while (std::getline(in, line)) {
    std::string_view text = line;
    const auto trim = [](std::string_view s) {
      while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) {
        s.remove_prefix(1);
      }
      while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) {
        s.remove_suffix(1);
      }
      return s;
    };
    const size_t equals = text.find('=');
    if (equals == std::string_view::npos || (trim(text.substr(0, equals)) != kGettingBusySetting && trim(text.substr(0, equals)) != kStoredGettingBusySetting)) {
      continue;
    }
    std::string_view value = trim(text.substr(equals + 1));
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
      value = value.substr(1, value.size() - 2);
    }
    enabled = ParseGettingBusy(value);
  }
  return enabled;
}

}  // namespace crackdown

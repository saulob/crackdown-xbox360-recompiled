#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace crackdown {

inline constexpr std::string_view kControllerDbFilename = "gamecontrollerdb.txt";

inline std::vector<std::filesystem::path> ResolveControllerDbCandidates(const std::filesystem::path& user_data_root,
                                                                        const std::filesystem::path& port_folder) {
  std::vector<std::filesystem::path> candidates;
  auto push_unique = [&candidates](const std::filesystem::path& dir) {
    if (dir.empty()) {
      return;
    }
    const std::filesystem::path file = (dir / kControllerDbFilename).lexically_normal();
    for (const auto& existing : candidates) {
      if (existing == file) {
        return;
      }
      std::error_code ec;
      if (std::filesystem::exists(existing, ec) && std::filesystem::exists(file, ec) &&
          std::filesystem::equivalent(existing, file, ec)) {
        return;
      }
    }
    candidates.push_back(file);
  };
  push_unique(user_data_root);
  push_unique(port_folder);
  return candidates;
}

inline std::optional<std::filesystem::path> FindFirstExistingControllerDb(
    const std::vector<std::filesystem::path>& candidates) {
  for (const auto& candidate : candidates) {
    std::error_code ec;
    if (std::filesystem::is_regular_file(candidate, ec) && !ec) {
      return candidate;
    }
  }
  return std::nullopt;
}

inline std::string SanitizeDeviceName(std::string_view name) {
  std::string clean;
  clean.reserve(name.size() < 95 ? name.size() : 95);
  for (char c : name) {
    if (clean.size() >= 95) {
      break;
    }
    const unsigned char uc = static_cast<unsigned char>(c);
    clean.push_back(uc < 0x20 || uc == 0x7f ? ' ' : c);
  }
  return clean;
}

// Formats an unmapped joystick diagnostic with name, GUID, optional VID:PID and instance ID (no serial numbers).
inline std::string FormatUnmappedJoystickDiagnostic(std::string_view name, std::string_view guid, uint16_t vendor,
                                                    uint16_t product, uint32_t instance_id) {
  const std::string clean = SanitizeDeviceName(name);
  char ids[24] = "";
  if (vendor != 0 || product != 0) {
    std::snprintf(ids, sizeof(ids), ", %04x:%04x", static_cast<unsigned>(vendor), static_cast<unsigned>(product));
  }
  char inst[24] = "";
  if (instance_id != 0) {
    std::snprintf(inst, sizeof(inst), ", instance %u", static_cast<unsigned>(instance_id));
  }
  std::string line = "Controller: unmapped joystick";
  if (!clean.empty()) {
    line += ": ";
    line += clean;
  }
  line += " (guid ";
  line += guid.empty() ? std::string_view("unknown") : guid;
  line += ids;
  line += inst;
  line += "); add an SDL mapping line to user_data/gamecontrollerdb.txt and restart";
  return line;
}

// Bounded deduplicating tracker for unmapped joysticks; forgets disconnected devices so reconnections log again.
class UnmappedJoystickTracker {
 public:
  static constexpr size_t kMaxTracked = 32;

  bool FirstSight(uint32_t instance_id) {
    for (size_t i = 0; i < count_; ++i) {
      if (ids_[i] == instance_id) {
        return false;
      }
    }
    if (count_ == kMaxTracked) {
      for (size_t i = 1; i < kMaxTracked; ++i) {
        ids_[i - 1] = ids_[i];
      }
      --count_;
    }
    ids_[count_++] = instance_id;
    return true;
  }

  void ForgetAbsent(const uint32_t* present, size_t present_count) {
    size_t kept = 0;
    for (size_t i = 0; i < count_; ++i) {
      bool found = false;
      for (size_t j = 0; j < present_count; ++j) {
        if (present[j] == ids_[i]) {
          found = true;
          break;
        }
      }
      if (found) {
        ids_[kept++] = ids_[i];
      }
    }
    count_ = kept;
  }

  size_t count() const { return count_; }

 private:
  std::array<uint32_t, kMaxTracked> ids_{};
  size_t count_ = 0;
};

struct ControllerDbLoadResult {
  bool attempted = false;
  bool succeeded = false;
  int mappings_added = 0;
  std::filesystem::path path;
  std::string error;
};

// Sets ReXGlue's hid.sdl.mappings_file setting to the highest-precedence existing gamecontrollerdb.txt,
// or empty when none exists so SDL built-in mappings apply without a missing-file warning.
std::optional<std::filesystem::path> ConfigureHidMappingsFile(const std::filesystem::path& user_data_root,
                                                              const std::filesystem::path& port_folder);

// Loads the highest-precedence existing gamecontrollerdb.txt into the current SDL instance.
// Requires SDL_INIT_GAMEPAD to be initialized first.
ControllerDbLoadResult LoadUserControllerDatabaseIntoSdl(const std::filesystem::path& user_data_root,
                                                         const std::filesystem::path& port_folder);

// Logs any connected SDL joysticks that have no gamepad mapping, deduplicated per connection.
void LogUnmappedSdlJoysticks(UnmappedJoystickTracker& tracker);

// Stores the active search roots so ImGuiGamepad can load the optional database on demand.
void SetControllerDbSearchRoots(const std::filesystem::path& user_data_root,
                                const std::filesystem::path& port_folder);
void LoadConfiguredControllerDatabaseIntoSdlOnce();

}  // namespace crackdown

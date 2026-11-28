#pragma once

#include <filesystem>
#include <string_view>

namespace crackdown {

inline std::filesystem::path LauncherImagePath(const std::filesystem::path& app_folder, std::string_view file) {
  return app_folder / "assets" / "launcher" / file;
}

inline std::filesystem::path LauncherHeaderArtPath(const std::filesystem::path& app_folder) {
  return LauncherImagePath(app_folder, "header-art.png");
}

inline std::filesystem::path LauncherSponsorHeartPath(const std::filesystem::path& app_folder) {
  return LauncherImagePath(app_folder, "sponsor-heart.png");
}

}  // namespace crackdown

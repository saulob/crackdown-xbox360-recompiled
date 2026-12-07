#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

#include "achievement_icons.h"
#include "launcher_achievements.h"

namespace rex::kernel {
class TitleRuntime;
}  // namespace rex::kernel

namespace rex::xam {
class IAchievementManager;
}  // namespace rex::xam

namespace crackdown {

struct AchievementLoadRequest {
  std::filesystem::path game_dir;
  std::filesystem::path user_dir;
  std::filesystem::path update_dir;
  bool game_ready = false;
  bool use_tu6 = false;
  uint32_t xbox_language = 1;
  bool portuguese = false;  // the port's translation of the English names and descriptions

  bool operator==(const AchievementLoadRequest&) const = default;
};

struct AchievementLoadDiagnostics {
  std::string source;
  std::string variant;
  uint32_t requested_language = 1;
  uint32_t resolved_language = 1;
  int definitions_loaded = 0;
  int gamerscore_total = 0;
  int icons_available = 0;
  std::string failure_reason;
};

// Loads Crackdown achievement metadata for the launcher without starting gameplay.
//
// With a loaded TitleRuntime (live_runtime, valid only until the title is unloaded) it reads that runtime's XDBF and
// achievement manager. Without one it reads the XDBF resource out of <game_dir>/default.xex through the SDK's
// IFileSystemFactory and the unlock state from <user_dir>/achievements/<TITLEID>.toml. Nothing is kept loaded.
//
// icons() creates textures inside a dialog's Draw (ImGui context current); Reset() drops them.
class LauncherAchievementsLoader {
 public:
  explicit LauncherAchievementsLoader(rex::kernel::TitleRuntime* live_runtime = nullptr);
  ~LauncherAchievementsLoader();

  LauncherAchievementsLoader(const LauncherAchievementsLoader&) = delete;
  LauncherAchievementsLoader& operator=(const LauncherAchievementsLoader&) = delete;

  void Invalidate(const char* reason = "state_changed");
  void Reset();

  // Refreshes only when the request changed or cache was invalidated; safe to call from UI draw.
  void EnsureLoaded(const AchievementLoadRequest& request);

  AchievementCatalogState state() const { return state_; }
  const std::vector<AchievementEntry>& entries() const { return entries_; }
  AchievementIconCache* icons() { return &icons_; }
  const AchievementLoadDiagnostics& diagnostics() const { return diag_; }
  uint64_t refresh_count() const { return refresh_count_; }

 private:
  void LoadFromLiveRuntime(const AchievementLoadRequest& request);
  void LoadFromGameFiles(const AchievementLoadRequest& request);
  bool Publish(std::vector<AchievementEntry> loaded);

  rex::kernel::TitleRuntime* live_runtime_ = nullptr;
  AchievementIconCache icons_;

  AchievementLoadRequest last_request_{};
  bool has_request_ = false;
  bool dirty_ = true;
  AchievementCatalogState state_ = AchievementCatalogState::kGameNotInstalled;
  std::vector<AchievementEntry> entries_;
  AchievementLoadDiagnostics diag_{};
  uint64_t refresh_count_ = 0;
};

// The Brazilian Portuguese name and descriptions of an achievement read in English, where the catalog has them for
// this exact English text.
void TranslateAchievement(rex::Achievement& info);

struct AchievementCatalogTranslation {
  int total = 0;
  int translated = 0;
  bool failed = false;
};

// Translates the runtime's achievement catalog in place, the one source of the title's achievement list, the unlock
// notification and the port's overlay. Unlock state is kept by the manager apart from the catalog.
AchievementCatalogTranslation TranslateAchievementCatalog(rex::xam::IAchievementManager& manager);

// Builds the entries of an XDBF reader in `language`, filling `icons`. `unlocked` answers per achievement id.
std::vector<AchievementEntry> ReadAchievementEntries(const rex::filesystem::IXDBFTitleData& xdbf,
                                                     uint32_t requested_language,
                                                     const std::function<bool(uint32_t)>& unlocked,
                                                     AchievementIconCache* icons, uint32_t* resolved_language,
                                                     int* icons_available);

}  // namespace crackdown

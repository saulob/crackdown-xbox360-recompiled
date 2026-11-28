#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "launcher_achievements.h"

namespace rex {
class Runtime;
namespace system {
class AchievementManager;
}  // namespace system
}  // namespace rex

namespace rex::ui {
class AchievementIconCache;
class ImmediateDrawer;
}  // namespace rex::ui

namespace crackdown {

struct AchievementLoadRequest {
  std::filesystem::path game_dir;
  std::filesystem::path user_dir;
  std::filesystem::path update_dir;
  bool game_ready = false;
  bool use_tu6 = false;
  uint32_t xbox_language = 1;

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
// Reuses an existing live Runtime when present; otherwise creates a short-lived tool_mode Runtime
// that must be released via Reset() before gameplay creates the full Runtime.
class LauncherAchievementsLoader {
 public:
  LauncherAchievementsLoader(rex::Runtime* external_runtime, rex::system::AchievementManager* external_manager,
                             rex::ui::ImmediateDrawer* immediate_drawer);
  ~LauncherAchievementsLoader();

  LauncherAchievementsLoader(const LauncherAchievementsLoader&) = delete;
  LauncherAchievementsLoader& operator=(const LauncherAchievementsLoader&) = delete;

  void Invalidate(const char* reason = "state_changed");
  void Reset();

  // Refreshes only when the request changed or cache was invalidated; safe to call from UI draw.
  void EnsureLoaded(const AchievementLoadRequest& request);

  AchievementCatalogState state() const { return state_; }
  const std::vector<AchievementEntry>& entries() const { return entries_; }
  rex::ui::AchievementIconCache* icons() const;
  const AchievementLoadDiagnostics& diagnostics() const { return diag_; }
  uint64_t refresh_count() const { return refresh_count_; }
  bool owns_temporary_runtime() const;

 private:
  struct TempRuntime;

  void LoadFromLiveRuntime(const AchievementLoadRequest& request);
  void LoadFromTemporaryRuntime(const AchievementLoadRequest& request);

  rex::Runtime* external_runtime_ = nullptr;
  rex::system::AchievementManager* external_manager_ = nullptr;
  rex::ui::ImmediateDrawer* immediate_drawer_ = nullptr;

  std::unique_ptr<TempRuntime> temp_;
  std::unique_ptr<rex::ui::AchievementIconCache> live_icons_;

  AchievementLoadRequest last_request_{};
  bool has_request_ = false;
  bool dirty_ = true;
  AchievementCatalogState state_ = AchievementCatalogState::kGameNotInstalled;
  std::vector<AchievementEntry> entries_;
  AchievementLoadDiagnostics diag_{};
  uint64_t refresh_count_ = 0;
};

}  // namespace crackdown

#pragma once

#include <string>
#include <vector>

#include <rex/system/achievement_store.h>

namespace crackdown {

struct AchievementEntry {
  rex::system::AchievementInfo info;
  bool unlocked = false;
};

struct AchievementTotals {
  int total = 0;
  int unlocked = 0;
  int gamerscore_total = 0;
  int gamerscore_earned = 0;
};

inline constexpr uint32_t kAchievementFlagTypeMask = 0x00000007u;
inline constexpr uint32_t kAchievementFlagShowUnachieved = 0x00000008u;

enum class AchievementCatalogState {
  kGameNotInstalled,
  kLoading,
  kMetadataUnavailable,
  kMetadataInvalid,
  kEmpty,
  kReady,
  kUnavailable = kGameNotInstalled,
};

AchievementCatalogState ClassifyAchievementCatalog(bool manager_available, size_t entry_count);
AchievementTotals TotalAchievements(const std::vector<AchievementEntry>& entries);
bool IsSecretLockedAchievement(const AchievementEntry& entry);

// Returns unlocked description once earned, secret placeholder for locked hidden XDBF entries,
// or unachieved description (falling back to description when absent).
const std::string& AchievementDescription(const AchievementEntry& entry);

}  // namespace crackdown

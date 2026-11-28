#include "launcher_achievements.h"

#include <unordered_set>

namespace crackdown {

AchievementCatalogState ClassifyAchievementCatalog(bool manager_available, size_t entry_count) {
  if (!manager_available) {
    return AchievementCatalogState::kUnavailable;
  }
  return entry_count == 0 ? AchievementCatalogState::kEmpty : AchievementCatalogState::kReady;
}

AchievementTotals TotalAchievements(const std::vector<AchievementEntry>& entries) {
  AchievementTotals totals;
  std::unordered_set<uint32_t> seen_ids;
  for (const AchievementEntry& entry : entries) {
    if (entry.info.id != 0 && !seen_ids.insert(entry.info.id).second) {
      continue;
    }
    const int gamerscore = static_cast<int>(entry.info.gamerscore);
    ++totals.total;
    totals.gamerscore_total += gamerscore;
    if (entry.unlocked) {
      ++totals.unlocked;
      totals.gamerscore_earned += gamerscore;
    }
  }
  return totals;
}

bool IsSecretLockedAchievement(const AchievementEntry& entry) {
  return !entry.unlocked && (entry.info.flags & kAchievementFlagTypeMask) != 0 &&
         (entry.info.flags & kAchievementFlagShowUnachieved) == 0;
}

const std::string& AchievementDescription(const AchievementEntry& entry) {
  if (entry.unlocked) {
    return entry.info.description;
  }
  if (!entry.info.unachieved_description.empty()) {
    return entry.info.unachieved_description;
  }
  if (IsSecretLockedAchievement(entry)) {
    static const std::string kSecret = "Secret achievement";
    return kSecret;
  }
  return entry.info.description;
}

}  // namespace crackdown

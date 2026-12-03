#pragma once

#include <string_view>
#include <vector>

#include <trg/launcher.h>

namespace crackdown {

class AchievementIconCache;
struct AchievementEntry;

// The launcher's Achievements page: the totals, a progress bar and one row per achievement. `icons` may be null.
void DrawAchievementsPage(trg::Ui& ui, const std::vector<AchievementEntry>& entries,
                          AchievementIconCache* icons, std::string_view player_name = {});

}  // namespace crackdown

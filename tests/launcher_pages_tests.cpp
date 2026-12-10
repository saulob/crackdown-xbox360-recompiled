#include <algorithm>
#include <array>

#include "check.h"
#include "launcher_pages.h"

using namespace crackdown;

namespace {

int IndexOf(LauncherPage page) {
  return int(std::find(kLauncherPageOrder.begin(), kLauncherPageOrder.end(), page) - kLauncherPageOrder.begin());
}

void TestPageOrder() {
  const std::array expected = {LauncherPage::kPlay,      LauncherPage::kDlc,      LauncherPage::kDisplay,
                               LauncherPage::kGraphics,  LauncherPage::kGameplay, LauncherPage::kCheats,
                               LauncherPage::kControls,  LauncherPage::kOnline,   LauncherPage::kAchievements,
                               LauncherPage::kBugReport, LauncherPage::kAbout};
  CHECK(kLauncherPageOrder == expected);
}

void TestDlcDirectlyAfterPlay() {
  CHECK(IndexOf(LauncherPage::kDlc) == IndexOf(LauncherPage::kPlay) + 1);
  CHECK(IndexOf(LauncherPage::kDisplay) == IndexOf(LauncherPage::kDlc) + 1);
}

void TestCheatsBetweenGameplayAndControls() {
  CHECK(IndexOf(LauncherPage::kCheats) == IndexOf(LauncherPage::kGameplay) + 1);
  CHECK(IndexOf(LauncherPage::kControls) == IndexOf(LauncherPage::kCheats) + 1);
}

void TestOnlineBetweenControlsAndAchievements() {
  CHECK(IndexOf(LauncherPage::kOnline) == IndexOf(LauncherPage::kControls) + 1);
  CHECK(IndexOf(LauncherPage::kAchievements) == IndexOf(LauncherPage::kOnline) + 1);
}

void TestAchievementsAndBugReportBeforeAbout() {
  CHECK(IndexOf(LauncherPage::kBugReport) == IndexOf(LauncherPage::kAchievements) + 1);
  CHECK(IndexOf(LauncherPage::kAbout) == IndexOf(LauncherPage::kBugReport) + 1);
}

}  // namespace

int main() {
  TestPageOrder();
  TestDlcDirectlyAfterPlay();
  TestCheatsBetweenGameplayAndControls();
  TestOnlineBetweenControlsAndAchievements();
  TestAchievementsAndBugReportBeforeAbout();
  return check::Finish("launcher_pages_tests");
}

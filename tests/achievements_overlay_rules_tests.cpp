#include <cmath>
#include <fstream>
#include <sstream>
#include <string>

#include "achievements_overlay_rules.h"
#include "check.h"

using namespace crackdown;

namespace {

constexpr uint16_t kNone = 0;

bool Near(float a, float b) { return std::fabs(a - b) < 1e-4f; }

void TestOpenOverlayHidesInputAndBClosesOnce() {
  AchievementsOverlayGate gate;
  gate.SetOpen(true);
  auto v = gate.Poll(0, kNone, 0);
  CHECK(v.hide_input && !v.close);
  v = gate.Poll(0, kXinputButtonB, 0);
  CHECK(v.close && v.hide_input);
  v = gate.Poll(0, kXinputButtonB, 0);
  CHECK(!v.close);
}

void TestHeldBAfterCloseIsRemovedUntilReleased() {
  AchievementsOverlayGate gate;
  gate.SetOpen(true);
  gate.Poll(0, kNone, 0);
  gate.Poll(0, kXinputButtonB, 0);
  gate.SetOpen(false);
  auto v = gate.Poll(0, kXinputButtonB, 0);
  CHECK(!v.close && v.clear_b && !v.hide_input);
  v = gate.Poll(0, kNone, 0);
  CHECK(!v.hide_input && !v.clear_b);
  CHECK(!gate.HoldsInput());
}

void TestClosingWithoutBReturnsInputAtOnce() {
  AchievementsOverlayGate gate;
  gate.SetOpen(true);
  gate.Poll(0, kNone, 0);
  gate.SetOpen(false);
  const auto v = gate.Poll(0, kNone, 0);
  CHECK(!v.hide_input && !v.clear_b && !v.close);
  CHECK(!gate.HoldsInput());
}

void TestNewBAfterCloseReachesGame() {
  AchievementsOverlayGate gate;
  gate.SetOpen(true);
  gate.Poll(0, kNone, 0);
  gate.Poll(0, kXinputButtonB, 0);
  gate.SetOpen(false);
  gate.Poll(0, kXinputButtonB, 0);
  gate.Poll(0, kNone, 0);
  const auto v = gate.Poll(0, kXinputButtonB, 0);
  CHECK(!v.clear_b && !v.hide_input && !v.close);
}

void TestBHeldWhenOpeningDoesNotClose() {
  AchievementsOverlayGate gate;
  gate.Poll(0, kXinputButtonB, 0);
  gate.SetOpen(true);
  auto v = gate.Poll(0, kXinputButtonB, 0);
  CHECK(!v.close && v.hide_input);
  gate.Poll(0, kNone, 0);
  v = gate.Poll(0, kXinputButtonB, 0);
  CHECK(v.close);
}

void TestBWhileClosedDoesNothing() {
  AchievementsOverlayGate gate;
  const auto v = gate.Poll(0, kXinputButtonB, 0);
  CHECK(!v.close && !v.hide_input);
}

void TestEveryControllerIsNeutralWhileOpen() {
  AchievementsOverlayGate gate;
  gate.SetOpen(true);
  gate.Poll(1, kNone, 0);
  CHECK(gate.Poll(1, kXinputButtonB, 0).close);
  CHECK(gate.Poll(3, kNone, 20000).hide_input);
}

void TestScrollingFromDpadAndStick() {
  AchievementsOverlayGate gate;
  gate.SetOpen(true);
  CHECK(gate.Poll(0, kXinputDpadDown, 0).scroll == 1.0f);
  CHECK(gate.Poll(0, kXinputDpadUp, 0).scroll == -1.0f);
  CHECK(Near(gate.Poll(0, kNone, 20000).scroll, -12000.0f / 24767.0f));
  CHECK(Near(gate.Poll(0, kNone, -20000).scroll, 12000.0f / 24767.0f));
  CHECK(gate.Poll(0, kNone, 5000).scroll == 0.0f);
  CHECK(gate.Poll(0, kNone, -32768).scroll == 1.0f);
  gate.SetOpen(false);
  CHECK(gate.Poll(0, kXinputDpadDown, 0).scroll == 0.0f);
}

void TestWindowExtentFitsTheViewport() {
  CHECK(Near(FitWindowExtent(1280, 420, 560), 560));
  CHECK(Near(FitWindowExtent(1920, 420, 560), 560));
  CHECK(Near(FitWindowExtent(720, 320, 460), 460));
  CHECK(Near(FitWindowExtent(1080, 320, 460), 460));
  CHECK(Near(FitWindowExtent(600, 420, 560), 420));
  CHECK(Near(FitWindowExtent(360, 320, 460), 320));
  CHECK(Near(FitWindowExtent(300, 320, 460), 268));
}

// 25% over the original window, icon and rows at 1080p, growing with the viewport, and never wider than the viewport.
void TestLayoutIsAQuarterLargerAndFollowsTheViewport() {
  const AchievementsLayout hd = MakeAchievementsLayout(1920, 1080);
  CHECK(Near(hd.scale, 1.25f));
  CHECK(Near(hd.width, FitWindowExtent(1920, 420 * 1.25f, 560 * 1.25f)));
  CHECK(Near(hd.height, FitWindowExtent(1080, 320 * 1.25f, 460 * 1.25f)));
  CHECK(Near(hd.width, 700) && Near(hd.height, 575));
  CHECK(Near(40.0f * hd.scale, 50));  // the icon

  // A 4K viewport in points (content scale 1) draws twice as large; a 2x display reports 1080 points and stays 1.25.
  CHECK(Near(MakeAchievementsLayout(3840, 2160).scale, 2.5f));
  CHECK(Near(MakeAchievementsLayout(1920, 1080).scale, 1.25f));
  CHECK(Near(MakeAchievementsLayout(7680, 4320).scale, 3.75f));

  // A viewport under 1080 tall keeps the 1.25 enlargement while the narrowest window fits...
  CHECK(Near(MakeAchievementsLayout(1280, 720).scale, 1.25f));
  // ...and gives it up, down to the original size, when it does not.
  const AchievementsLayout small = MakeAchievementsLayout(480, 800);
  CHECK(small.scale >= 1.0f && small.scale < 1.25f);
  CHECK(small.width <= 480 - 2 * kOverlayViewportMargin + 0.01f);
  const AchievementsLayout tiny = MakeAchievementsLayout(300, 200);
  CHECK(Near(tiny.scale, 1.0f));
  CHECK(tiny.width <= 300 - 2 * kOverlayViewportMargin + 0.01f && tiny.height <= 200 - 2 * kOverlayViewportMargin + 0.01f);
}

// The window title is the translated name; its id is the part after ## and so stays the same in every language.
void TestOverlayTitleIsTranslatedWithAStableId() {
  std::ifstream in(std::string(CRACKDOWN_SRC_DIR) + "/achievements_overlay.cpp");
  std::stringstream text;
  text << in.rdbuf();
  const std::string source = text.str();
  CHECK(!source.empty());
  CHECK(source.find("Tr(\"Achievements\")") != std::string::npos);
  CHECK(source.find("title + \"##overlay\"") != std::string::npos);
  CHECK(source.find("\"Achievements##overlay\"") == std::string::npos);
  CHECK(source.find("MakeAchievementsLayout(viewport.x, viewport.y)") != std::string::npos);
}

}  // namespace

int main() {
  TestLayoutIsAQuarterLargerAndFollowsTheViewport();
  TestOverlayTitleIsTranslatedWithAStableId();
  TestOpenOverlayHidesInputAndBClosesOnce();
  TestHeldBAfterCloseIsRemovedUntilReleased();
  TestClosingWithoutBReturnsInputAtOnce();
  TestNewBAfterCloseReachesGame();
  TestBHeldWhenOpeningDoesNotClose();
  TestBWhileClosedDoesNothing();
  TestEveryControllerIsNeutralWhileOpen();
  TestScrollingFromDpadAndStick();
  TestWindowExtentFitsTheViewport();
  return check::Finish("achievements_overlay_rules_tests");
}

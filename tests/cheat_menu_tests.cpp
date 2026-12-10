#include <cmath>
#include <cstring>

#include <algorithm>
#include <map>
#include <string>
#include <utility>

#include "cheat_menu_rules.h"
#include "cheat_online_lock.h"
#include "check.h"
#include "frame_counter.h"

using namespace crackdown;
using namespace crackdown::cheats;

namespace {

void TestMenuEntriesFollowTheSpecifiedLayout() {
  const char* expected[] = {"PLAYER",
                            "Infinite Health",
                            "Movement Speed",
                            "Jump Height",
                            "No Fall Damage",
                            "WEAPONS",
                            "Infinite Ammo",
                            "Infinite Grenades",
                            "VEHICLE",
                            "Infinite Vehicle Health",
                            "Vehicle Speed",
                            "MAP",
                            "Agility Orbs on Map",
                            "Hidden Orbs on Map"};
  CHECK(kMenuEntries.size() == std::size(expected));
  for (size_t i = 0; i < kMenuEntries.size(); ++i) {
    CHECK(std::strcmp(kMenuEntries[i].label, expected[i]) == 0);
  }
  CHECK(kMenuEntries[0].heading && !kMenuEntries[1].heading);
  CHECK(std::strcmp(kMenuTitle, "CHEATS") == 0);
  CHECK(std::strcmp(kMenuCloseHint, "F10 Close") == 0);
  CHECK(std::strcmp(kMenuNote, "Not saved to the launcher") == 0);
}

void TestCheatRowsKeepTheOrderOfTheCheatTable() {
  size_t row = 0;
  for (const MenuEntry& entry : kMenuEntries) {
    if (entry.heading) {
      continue;
    }
    CHECK(entry.cheat == kCheats[row].cheat);
    ++row;
  }
  CHECK(row == kCheatCount);
}

void TestJumpCyclesPast10xTo30xAndBack() {
  ResetSession();
  SetSavedValue(Cheat::JumpHeight, 0);
  const int expected[] = {2, 4, 6, 8, 10, 15, 20, 25, 30, 0};
  for (const int value : expected) {
    CHECK(Cycle(Cheat::JumpHeight) == value);
    CHECK(Factor(Cheat::JumpHeight) == (value ? value : 1));
  }
  CHECK(std::strcmp(ValueLabel(Kind::Multiplier, 30), "30x") == 0);
  for (const int value : {15, 20, 25, 30}) {
    CHECK(std::strlen(ValueLabel(Kind::Multiplier, value)) == 3 && ValueLabel(Kind::Multiplier, value)[2] == 'x');
  }
  ResetSession();
  SetSavedValue(Cheat::JumpHeight, 25);
  CHECK(Value(Cheat::JumpHeight) == 25);
  for (const int value : kJumpValues) {
    SetSavedValue(Cheat::JumpHeight, value);
    CHECK(Value(Cheat::JumpHeight) == value);
  }
  CHECK(kJumpValues.back() == 30 && kMovementValues.back() == 10);
  SetSavedValue(Cheat::JumpHeight, 12);
  CHECK(Value(Cheat::JumpHeight) == 0);
  ResetSession();
}

void TestMovementAndJumpCycleOffTo10xAndBack() {
  for (const Cheat cheat : {Cheat::MovementSpeed}) {
    ResetSession();
    SetSavedValue(cheat, 0);
    const int expected[] = {2, 4, 6, 8, 10, 0};
    const int factors[] = {2, 4, 6, 8, 10, 1};
    for (int i = 0; i < 6; ++i) {
      CHECK(Cycle(cheat) == expected[i]);
      CHECK(Factor(cheat) == factors[i]);
    }
    CHECK(!Enabled(cheat));
  }
  CHECK(std::strcmp(ValueLabel(Kind::Multiplier, 8), "8x") == 0);
  CHECK(std::strcmp(ValueLabel(Kind::Multiplier, 10), "10x") == 0);
  ResetSession();
}

void TestVehicleSpeedStopsAt6x() {
  ResetSession();
  SetSavedValue(Cheat::VehicleSpeed, 0);
  CHECK(Cycle(Cheat::VehicleSpeed) == 2);
  CHECK(Cycle(Cheat::VehicleSpeed) == 4);
  CHECK(Cycle(Cheat::VehicleSpeed) == 6);
  CHECK(Cycle(Cheat::VehicleSpeed) == 0);
  CHECK(Cycle(Cheat::VehicleSpeed) == 2);
  ResetSession();
  SetSavedValue(Cheat::VehicleSpeed, 8);
  CHECK(Value(Cheat::VehicleSpeed) == 0);
  CHECK(Cycle(Cheat::VehicleSpeed) == 2);
  ResetSession();
}

void TestToggleCyclesBetweenOffAndOn() {
  ResetSession();
  SetSavedValue(Cheat::InfiniteHealth, 0);
  CHECK(Cycle(Cheat::InfiniteHealth) == 1);
  CHECK(Enabled(Cheat::InfiniteHealth));
  CHECK(Cycle(Cheat::InfiniteHealth) == 0);
  CHECK(std::strcmp(ValueLabel(Kind::Toggle, 1), "On") == 0);
  CHECK(std::strcmp(ValueLabel(Kind::Toggle, 0), "Off") == 0);
  ResetSession();
}

void TestMapDisplayCyclesOffMinimapWorldAndBack() {
  for (const Cheat cheat : {Cheat::AgilityOrbsOnMap, Cheat::HiddenOrbsOnMap}) {
    ResetSession();
    SetSavedValue(cheat, kMapOff);
    CHECK(Cycle(cheat) == kMapMinimap);
    CHECK(Cycle(cheat) == kMapMinimapAndWorld);
    CHECK(Cycle(cheat) == kMapOff);
    CHECK(!Enabled(cheat));
    SetSavedValue(cheat, 3);  // not offered: counts as Off
    CHECK(Value(cheat) == kMapOff);
  }
  CHECK(std::strcmp(ValueLabel(Kind::MapDisplay, kMapOff), "Off") == 0);
  CHECK(std::strcmp(ValueLabel(Kind::MapDisplay, kMapMinimap), "Minimap") == 0);
  CHECK(std::strcmp(ValueLabel(Kind::MapDisplay, kMapMinimapAndWorld), "Minimap + World") == 0);
  ResetSession();
}

void TestSavedOnBecomesTheStartingValue() {
  ResetSession();
  SetSavedValue(Cheat::InfiniteAmmo, 1);
  SetSavedValue(Cheat::MovementSpeed, 6);
  CHECK(Enabled(Cheat::InfiniteAmmo));
  CHECK(Factor(Cheat::MovementSpeed) == 6);
  ResetSession();
}

void TestSessionChangeDoesNotChangeTheSavedValue() {
  ResetSession();
  SetSavedValue(Cheat::JumpHeight, 4);
  CHECK(Cycle(Cheat::JumpHeight) == 6);
  CHECK(Value(Cheat::JumpHeight) == 6);
  ResetSession();
  CHECK(Value(Cheat::JumpHeight) == 4);
}

void TestResetSessionRestoresTheSavedValue() {
  ResetSession();
  SetSavedValue(Cheat::VehicleSpeed, 2);
  SetSavedValue(Cheat::InfiniteAmmo, 0);
  Cycle(Cheat::VehicleSpeed);
  Cycle(Cheat::InfiniteAmmo);
  ResetSession();
  CHECK(Value(Cheat::VehicleSpeed) == 2);
  CHECK(Value(Cheat::InfiniteAmmo) == 0);
  CHECK(!TakeRefillRequest(Cheat::InfiniteAmmo));
}

void TestOnlineLockReadsOffAndDropsSessionChanges() {
  ResetSession();
  SetOnlineLocked(false);
  SetSavedValue(Cheat::MovementSpeed, 0);
  SetSavedValue(Cheat::JumpHeight, 4);
  SetSavedValue(Cheat::InfiniteAmmo, 1);
  CHECK(Cycle(Cheat::MovementSpeed) != 0);
  SetOnlineLocked(true);
  CHECK(OnlineLocked());
  for (const CheatInfo& info : kCheats) {
    CHECK(Value(info.cheat) == 0);
    CHECK(!Enabled(info.cheat));
    CHECK(Factor(info.cheat) == 1);
    CHECK(Cycle(info.cheat) == 0);
    CHECK(!TakeRefillRequest(info.cheat));
  }
  // The lock leaves no session change behind: the speed the player cycled does not return when it lifts.
  SetOnlineLocked(false);
  CHECK(!OnlineLocked());
  CHECK(Value(Cheat::MovementSpeed) == 0);
  SetSavedValue(Cheat::JumpHeight, 0);
  SetSavedValue(Cheat::InfiniteAmmo, 0);
  CHECK(!Enabled(Cheat::JumpHeight));
  CHECK(Cycle(Cheat::InfiniteAmmo) == 1);
  ResetSession();
}

void TestLockedSavedValuesStayOffAfterUnlock() {
  ResetSession();
  SetOnlineLocked(true);
  for (const CheatInfo& info : kCheats) {
    SetSavedValue(info.cheat, 0);
  }
  SetOnlineLocked(false);
  for (const CheatInfo& info : kCheats) {
    CHECK(Value(info.cheat) == 0);
  }
}

struct FakeStore {
  std::map<std::string, std::string> values;
  std::string Get(const std::string& key, const std::string& def) const {
    const auto found = values.find(key);
    return found == values.end() ? def : found->second;
  }
  void Set(const std::string& key, std::string value) { values[key] = std::move(value); }
};

void TestOnlinePlayWritesEverySavedCheatOff() {
  FakeStore store;
  for (const CheatInfo& info : kCheats) {
    store.Set(info.key, info.kind == Kind::Toggle ? "true" : "4");
  }
  store.Set("unrelated", "keep");
  CHECK(TurnOffSavedCheats(store));
  for (const CheatInfo& info : kCheats) {
    CHECK(store.Get(info.key, "") == (info.kind == Kind::Toggle ? "false" : "0"));
  }
  CHECK(store.Get("unrelated", "") == "keep");
  // A second pass has nothing to change, and a cheat that was never saved is not added.
  CHECK(!TurnOffSavedCheats(store));
  FakeStore empty;
  CHECK(!TurnOffSavedCheats(empty));
  CHECK(empty.values.empty());
}

void TestF10OpensTheMenuOrShowsTheOnlineNotice() {
  CHECK(MenuKeyPress(false, false) == MenuKeyAction::Open);
  CHECK(MenuKeyPress(true, false) == MenuKeyAction::Close);
  CHECK(MenuKeyPress(false, true) == MenuKeyAction::OnlineHint);
  CHECK(MenuKeyPress(true, true) == MenuKeyAction::Close);
  CHECK(std::strcmp(kOnlineLockoutText, "Cheats are disabled while Online Play is enabled") == 0);
}

void TestTurningOnRequestsARefillOnce() {
  ResetSession();
  SetSavedValue(Cheat::InfiniteAmmo, 0);
  Cycle(Cheat::InfiniteAmmo);
  CHECK(TakeRefillRequest(Cheat::InfiniteAmmo));
  CHECK(!TakeRefillRequest(Cheat::InfiniteAmmo));
  ResetSession();
}

void TestMenuWidthFollowsTheMeasuredText() {
  CHECK(kMenuWidthEm >= 18.0f && kMenuWidthEm <= 20.0f);
  CHECK(std::fabs(kMenuWidthEm - (17.138f + kMenuColumnGapEm + kMenuChromeEm)) < 0.1f);
  CHECK(std::fabs(kMenuMinScale / 1.51f - 0.95f) < 0.01f && kMenuColumnGapEm < 1.5f && kMenuChromeEm < 2.2f);
  CHECK(std::fabs(kMenuChromeEm - 2.0f * (kMenuWindowPadXEm + kMenuRowPadXEm)) < 1e-6f);
}

// Segoe UI advance widths in em of the longest rows, measured with the real font (GDI+ at 100 px).
void TestMeasuredRowsFitTheDefaultPanelInEnglishAndPortuguese() {
  struct Row {
    float label;
    float value;
  };
  const Row english[] = {{9.673f, 0.85f}, {8.865f, 7.837f}, {9.301f, 7.837f}, {7.499f, 0.85f}};
  const Row portuguese[] = {{12.669f, 8.852f}, {10.487f, 8.852f}};
  const float em = 14.0f * kMenuMinScale;
  float widest_english = 0.0f;
  for (const Row& row : english) {
    widest_english = std::max(widest_english, (row.label + row.value) * em);
  }
  float widest_portuguese = 0.0f;
  for (const Row& row : portuguese) {
    widest_portuguese = std::max(widest_portuguese, (row.label + row.value) * em);
  }
  const float footer = 15.01f * kMenuFooterShare * em;
  const float english_width = MenuPanelWidth(em, widest_english, footer, 5000.0f);
  const float portuguese_width = MenuPanelWidth(em, widest_portuguese, footer * 1.1f, 5000.0f);
  CHECK(english_width >= widest_english + em * kMenuColumnGapEm + em * kMenuChromeEm - 0.01f);
  CHECK(portuguese_width > english_width);
  CHECK(portuguese_width >= widest_portuguese + em * kMenuColumnGapEm);
  // The whole panel is about 5% smaller than at the previous 1.51 scale.
  const float previous_em = 14.0f * 1.51f;
  CHECK(std::fabs(em / previous_em - 0.95f) < 0.01f);
  CHECK(std::fabs(english_width / MenuPanelWidth(previous_em, widest_english / em * previous_em,
                                                 footer / em * previous_em, 5000.0f) - 0.95f) < 0.01f);
  CHECK(kMenuFooterShare < 1.0f && kMenuRowHeightEm > 1.2f);
}

void TestPanelWidthSeparatesLabelFromValue() {
  const float em = 20.0f;
  const float wide = MenuPanelWidth(em, 700.0f, 100.0f, 5000.0f);
  CHECK(wide == 700.0f + em * kMenuColumnGapEm + em * kMenuChromeEm);
  CHECK(MenuPanelWidth(em, 300.0f, 900.0f, 5000.0f) == 900.0f + em * kMenuChromeEm);
  CHECK(MenuPanelWidth(em, 700.0f, 100.0f, 500.0f) == 500.0f);
}

void TestSmallViewportsShrinkThePanelToFit() {
  const float em = 20.0f;
  const float needed = MenuNeededWidth(em, 700.0f, 300.0f);
  CHECK(MenuFitScale(needed, needed + 1.0f) == 1.0f);
  const float fit = MenuFitScale(needed, needed * 0.8f);
  CHECK(fit > 0.79f && fit < 0.81f);
  CHECK(MenuFitScale(needed, needed * 0.1f) == kMenuMinFit);
  CHECK(MenuFitScale(needed, 0.0f) == 1.0f);
  CHECK(MenuNeededWidth(em * fit, 700.0f * fit, 300.0f * fit) <= needed * 0.8f + 0.01f);
}

// The vertical layout DrawPanel produces: 4 headings, 10 rows and the two footer lines, item by item.
void TestPanelHeightCountsEveryLineIncludingBothFooterLines() {
  CHECK(CountSections() == 4 && kCheatCount == 10);
  const float items = 2 + 2 * 4 + 10 + 2 + 2;
  const float expected = 2 * kMenuPadYEm + 1.0f + kMenuFirstHeadingGapEm + 3 * kMenuHeadingGapEm + 4 * kMenuHeadingEm +
                         10 * kMenuRowHeightEm + kMenuFooterGapEm + 2 * kMenuFooterShare +
                         (items - 1) * kMenuItemSpacingEm;
  CHECK(std::fabs(MenuHeightEm() - expected) < 1e-4f);
  CHECK(std::fabs(MenuNeededHeight(20.0f) - (20.0f * expected + kMenuFixedPixels)) < 1e-3f);
  // Session 062: 1024x576 logical with the frame counter, em 21.1 px, needed about 550 px of 576 and clipped the footer.
  const float clipped_em = 14.0f * 1.51f;
  const float counter = FrameCounterBottom(FrameCounterFontSize(576.0f));
  CHECK(counter + clipped_em * 0.4f + MenuNeededHeight(clipped_em) + clipped_em * kMenuMarginEm > 576.0f);
}

// Physical 720p, 1080p, 1440p and 4K at 100%, 150% and 225% display scale, with and without the frame counter, in
// English and Portuguese: after the width and height fits the whole panel, both footer lines included, is on screen.
void TestPanelFitsEveryViewportAndDpiInEnglishAndPortuguese() {
  const float english_row = 17.138f;
  const float portuguese_row = 12.669f + 8.852f;
  const float english_footer = 15.01f * kMenuFooterShare;
  const float portuguese_footer = english_footer * 1.1f;
  for (const float physical : {720.0f, 1080.0f, 1440.0f, 2160.0f}) {
    for (const float dpi : {1.0f, 1.5f, 2.25f}) {
      const float height = physical / dpi;
      const float width = height * 16.0f / 9.0f;
      for (const bool counter_shown : {false, true}) {
        for (const auto& [row_em, footer_em] : {std::pair{english_row, english_footer},
                                                std::pair{portuguese_row, portuguese_footer}}) {
          float em = 14.0f * MenuScale(1.0f, width, 14.0f);
          const float room = width - 2.0f * em * kMenuMarginEm;
          const float counter = counter_shown ? FrameCounterBottom(FrameCounterFontSize(height)) : 0.0f;
          const float top_em = counter_shown ? kMenuMarginEm * 0.5f : kMenuMarginEm;
          const float fit = std::min(MenuFitScale(MenuNeededWidth(em, row_em * em, footer_em * em), room),
                                     MenuHeightFit(em, height, counter, top_em));
          CHECK(fit > kMenuMinFit);
          em *= fit;
          const float top = counter + em * top_em;
          CHECK(top + MenuNeededHeight(em) + em * kMenuMarginEm <= height + 0.01f);
          CHECK(MenuNeededWidth(em, row_em * em, footer_em * em) <= room + 0.01f);
          CHECK(em * dpi >= 18.0f);
          if (height >= 720.0f) {
            CHECK(fit == 1.0f);
          }
        }
      }
    }
  }
}

void TestFrameCounterIsLargerAndSitsAboveTheMenu() {
  CHECK(kFrameCounterMinSize >= 18.0f);
  CHECK(FrameCounterFontSize(1080.0f) > 18.0f && FrameCounterFontSize(1080.0f) < 19.0f);
  CHECK(FrameCounterFontSize(2160.0f) > FrameCounterFontSize(1440.0f));
  CHECK(FrameCounterFontSize(360.0f) == kFrameCounterMinSize);
  const float size = FrameCounterFontSize(1080.0f);
  CHECK(FrameCounterBottom(size) == size * (kFrameCounterInset + 1.0f + 2.0f * kFrameCounterPadY));
  CHECK(FrameCounterBottom(size) > size * 2.0f);
  GuestFrameStats stats{};
  CHECK(!FrameCounterVisible(true, stats));
  stats.frame_count = 10;
  CHECK(FrameCounterVisible(true, stats) && !FrameCounterVisible(false, stats));
  stats.fps = 59.6;
  stats.frame_time_ms = 16.78;
  CHECK(FrameCounterText(stats) == "60 FPS  16.8 ms");
}

void TestVehicleSpeedMovesTheRevLimiterWithTheFactor() {
  const float limit = 6500.0f;
  for (const int factor : {2, 4, 6}) {
    CHECK(std::fabs(VirtualEngineRpm(limit * float(factor), factor) - limit) < 1e-3f);
    CHECK(VirtualEngineRpm(limit, factor) < limit);
  }
  CHECK(VirtualEngineRpm(limit, 1) == limit);
  CHECK(VirtualEngineRpm(limit, 0) == limit);
  ResetSession();
  SetSavedValue(Cheat::VehicleSpeed, 4);
  CHECK(Factor(Cheat::VehicleSpeed) == 4);
  Cycle(Cheat::VehicleSpeed);
  Cycle(Cheat::VehicleSpeed);
  CHECK(Value(Cheat::VehicleSpeed) == 0 && Factor(Cheat::VehicleSpeed) == 1);
  CHECK(VirtualEngineRpm(limit, Factor(Cheat::VehicleSpeed)) == limit);
  ResetSession();
}

void TestGrenadesAreAnIndependentWeaponToggle() {
  const CheatInfo& grenades = InfoOf(Cheat::InfiniteGrenades);
  CHECK(grenades.section == Section::Weapons && grenades.kind == Kind::Toggle);
  CHECK(std::strcmp(grenades.label, "Infinite Grenades") == 0);
  CHECK(std::strcmp(grenades.key, "cheat_infinite_grenades") == 0);
  ResetSession();
  SetSavedValue(Cheat::InfiniteGrenades, 1);
  SetSavedValue(Cheat::InfiniteAmmo, 0);
  CHECK(Enabled(Cheat::InfiniteGrenades) && !Enabled(Cheat::InfiniteAmmo));
  Cycle(Cheat::InfiniteGrenades);
  CHECK(!Enabled(Cheat::InfiniteGrenades));
  ResetSession();
}

void TestSelectionStopsAtTheEnds() {
  CHECK(MoveSelection(0, -1) == 0);
  CHECK(MoveSelection(0, 1) == 1);
  CHECK(MoveSelection(int(kCheatCount) - 1, 1) == int(kCheatCount) - 1);
  CHECK(MoveSelection(3, int(kCheatCount)) == int(kCheatCount) - 1);
}

void TestMenuScaleFollowsTheDisplayAndFitsTheScreen() {
  CHECK(std::fabs(MenuScale(1.0f, 1920.0f, 18.0f) - kMenuMinScale) < 1e-4f);
  CHECK(MenuScale(3.0f, 1920.0f, 18.0f) > kMenuMinScale);
  const float narrow = MenuScale(3.0f, 400.0f, 18.0f);
  CHECK(narrow * kMenuWidthEm * 18.0f <= 400.0f * kMenuMaxWidthShare + 1e-3f || narrow == 1.0f);
}

void TestCloseGateWaitsForReleaseAndTimesOut() {
  CloseGate gate;
  CHECK(!gate.Step(false, 1.0));
  gate.Request();
  CHECK(!gate.Step(true, 10.0));
  CHECK(gate.Step(false, 10.1));

  CloseGate stuck;
  stuck.Request();
  CHECK(!stuck.Step(true, 5.0));
  CHECK(!stuck.Step(true, 5.5));
  CHECK(stuck.Step(true, 5.0 + kReleaseTimeoutSeconds));
}

void TestPadGateHidesInputOnlyWhileOpen() {
  CheatPadGate gate;
  CHECK(!gate.Poll(0, kXinputButtonA, 0, 0, 0.0).hide_input);
  gate.SetOpen(true);
  CHECK(gate.Poll(0, 0, 0, 0, 0.1).hide_input);
  gate.SetOpen(false);
  CHECK(!gate.Poll(0, 0, 0, 0, 0.2).hide_input);
}

void TestPadGateEventsForButtons() {
  CheatPadGate gate;
  gate.SetOpen(true);
  gate.Poll(0, 0, 0, 0, 0.0);
  auto verdict = gate.Poll(0, kXinputButtonA, 0, 0, 0.1);
  CHECK(verdict.events == kNavActivate);
  CHECK(gate.Poll(0, kXinputButtonA, 0, 0, 0.2).events == 0);
  gate.Poll(0, 0, 0, 0, 0.3);
  CHECK(gate.Poll(0, kXinputButtonB, 0, 0, 0.4).events == kNavClose);
  CHECK(gate.Poll(0, kXinputButtonB, 0, 0, 0.5).events == 0);
}

void TestPadGateIgnoresButtonsHeldWhenTheMenuOpens() {
  CheatPadGate gate;
  gate.Poll(0, kXinputButtonA, 0, 0, 0.0);
  gate.SetOpen(true);
  CHECK(gate.Poll(0, kXinputButtonA, 0, 0, 0.1).events == 0);
  gate.Poll(0, 0, 0, 0, 0.2);
  CHECK(gate.Poll(0, kXinputButtonA, 0, 0, 0.3).events == kNavActivate);
}

void TestPadGateNavigatesWithDpadAndLeftStick() {
  CheatPadGate gate;
  gate.SetOpen(true);
  CHECK(gate.Poll(0, kXinputDpadDown, 0, 0, 0.0).events == kNavDown);
  CHECK(gate.Poll(0, kXinputDpadDown, 0, 0, 0.1).events == 0);
  CHECK(gate.Poll(0, 0, 0, 0, 0.2).events == 0);
  CHECK(gate.Poll(0, kXinputDpadUp, 0, 0, 0.3).events == kNavUp);
  CHECK(gate.Poll(0, 0, 0, 0, 0.4).events == 0);
  CHECK(gate.Poll(0, 0, 0, 20000, 0.5).events == kNavUp);
  CHECK(gate.Poll(0, 0, 0, 0, 0.6).events == 0);
  CHECK(gate.Poll(0, 0, 0, -20000, 0.7).events == kNavDown);
  CHECK(gate.Poll(0, 0, 0, kXinputThumbDeadzone - 1, 0.8).events == 0);
}

void TestPadGateRepeatsAHeldDirection() {
  CheatPadGate gate;
  gate.SetOpen(true);
  CHECK(gate.Poll(0, kXinputDpadDown, 0, 0, 0.0).events == kNavDown);
  CHECK(gate.Poll(0, kXinputDpadDown, 0, 0, kNavRepeatDelaySeconds - 0.01).events == 0);
  CHECK(gate.Poll(0, kXinputDpadDown, 0, 0, kNavRepeatDelaySeconds + 0.01).events == kNavDown);
  CHECK(gate.Poll(0, kXinputDpadDown, 0, 0, kNavRepeatDelaySeconds + 0.02).events == 0);
  CHECK(gate.Poll(0, kXinputDpadDown, 0, 0, kNavRepeatDelaySeconds + 0.01 + kNavRepeatIntervalSeconds + 0.001).events ==
        kNavDown);
}

void TestPadGateReportsAnythingHeld() {
  CheatPadGate gate;
  CHECK(!gate.AnyHeld());
  gate.Poll(1, kXinputButtonB, 0, 0, 0.0);
  CHECK(gate.AnyHeld());
  gate.Poll(1, 0, 0, 0, 0.1);
  CHECK(!gate.AnyHeld());
  gate.Poll(2, 0, 0, 30000, 0.2);
  CHECK(gate.AnyHeld());
  gate.Poll(2, 0, 100, 0, 0.3);
  CHECK(!gate.AnyHeld());
}

void TestPadGateIgnoresUnknownUsers() {
  CheatPadGate gate;
  gate.SetOpen(true);
  const auto verdict = gate.Poll(9, kXinputButtonA, 0, 0, 0.0);
  CHECK(verdict.hide_input && verdict.events == 0 && !gate.AnyHeld());
}

}  // namespace

int main() {
  TestMenuEntriesFollowTheSpecifiedLayout();
  TestCheatRowsKeepTheOrderOfTheCheatTable();
  TestMovementAndJumpCycleOffTo10xAndBack();
  TestVehicleSpeedStopsAt6x();
  TestToggleCyclesBetweenOffAndOn();
  TestMapDisplayCyclesOffMinimapWorldAndBack();
  TestSavedOnBecomesTheStartingValue();
  TestSessionChangeDoesNotChangeTheSavedValue();
  TestResetSessionRestoresTheSavedValue();
  TestOnlineLockReadsOffAndDropsSessionChanges();
  TestLockedSavedValuesStayOffAfterUnlock();
  TestOnlinePlayWritesEverySavedCheatOff();
  TestF10OpensTheMenuOrShowsTheOnlineNotice();
  TestTurningOnRequestsARefillOnce();
  TestMenuWidthFollowsTheMeasuredText();
  TestMeasuredRowsFitTheDefaultPanelInEnglishAndPortuguese();
  TestPanelHeightCountsEveryLineIncludingBothFooterLines();
  TestPanelFitsEveryViewportAndDpiInEnglishAndPortuguese();
  TestFrameCounterIsLargerAndSitsAboveTheMenu();
  TestSelectionStopsAtTheEnds();
  TestMenuScaleFollowsTheDisplayAndFitsTheScreen();
  TestJumpCyclesPast10xTo30xAndBack();
  TestPanelWidthSeparatesLabelFromValue();
  TestVehicleSpeedMovesTheRevLimiterWithTheFactor();
  TestSmallViewportsShrinkThePanelToFit();
  TestGrenadesAreAnIndependentWeaponToggle();
  TestCloseGateWaitsForReleaseAndTimesOut();
  TestPadGateHidesInputOnlyWhileOpen();
  TestPadGateEventsForButtons();
  TestPadGateIgnoresButtonsHeldWhenTheMenuOpens();
  TestPadGateNavigatesWithDpadAndLeftStick();
  TestPadGateRepeatsAHeldDirection();
  TestPadGateReportsAnythingHeld();
  TestPadGateIgnoresUnknownUsers();
  return check::Finish("cheat_menu_tests");
}

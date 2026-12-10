#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>

#include "achievements_overlay_rules.h"
#include "cheats.h"

namespace crackdown::cheats {

inline constexpr char kMenuTitle[] = "CHEATS";
inline constexpr char kMenuCloseHint[] = "F10 Close";
inline constexpr char kMenuNote[] = "Not saved to the launcher";
inline constexpr char kMenuUnavailable[] = "Unavailable";

// What F10 does. With Online Play on the menu never opens: the key only shows the lockout notice.
enum class MenuKeyAction { Open, Close, OnlineHint };

constexpr MenuKeyAction MenuKeyPress(bool menu_open, bool online_locked) {
  if (menu_open) {
    return MenuKeyAction::Close;
  }
  return online_locked ? MenuKeyAction::OnlineHint : MenuKeyAction::Open;
}

// A heading names a section; every other entry is a cheat row the selection can reach.
struct MenuEntry {
  bool heading;
  Cheat cheat;
  const char* label;
};

// One heading per run of cheats in the same section.
constexpr size_t CountSections() {
  size_t sections = 0;
  for (size_t i = 0; i < kCheatCount; ++i) {
    if (i == 0 || kCheats[i].section != kCheats[i - 1].section) {
      ++sections;
    }
  }
  return sections;
}

inline constexpr size_t kMenuEntryCount = kCheatCount + CountSections();

constexpr std::array<MenuEntry, kMenuEntryCount> MakeMenuEntries() {
  std::array<MenuEntry, kMenuEntryCount> entries{};
  size_t next = 0;
  bool have_section = false;
  Section current{};
  for (const CheatInfo& info : kCheats) {
    if (!have_section || info.section != current) {
      entries[next++] = {true, Cheat{}, SectionLabel(info.section)};
      current = info.section;
      have_section = true;
    }
    entries[next++] = {false, info.cheat, info.label};
  }
  return entries;
}

inline constexpr std::array<MenuEntry, kMenuEntryCount> kMenuEntries = MakeMenuEntries();

// Selection moves between cheat rows and stops at the first and last.
inline constexpr int MoveSelection(int selected, int step) {
  return std::clamp(selected + step, 0, static_cast<int>(kCheatCount) - 1);
}

// The panel's reference width, kMenuWidthEm, only limits how much of the screen it may take. Its real width is what
// the longest row and the footer measure. It grows with the display's content scale, a step below it (kMenuScaleStep)
// and never under kMenuMinScale, and never takes more than kMenuMaxWidthShare of the screen.
inline constexpr float kMenuWidthEm = 19.4f;
inline constexpr float kMenuMaxScale = 3.0f;
inline constexpr float kMenuScaleStep = 0.75f;
inline constexpr float kMenuMinScale = 1.43f;
inline constexpr float kMenuMaxWidthShare = 0.45f;

// The gap that keeps a row's label and value apart, the panel and row padding around them, the row height, and the
// footer's text size as a share of the menu's.
inline constexpr float kMenuColumnGapEm = 0.7f;
inline constexpr float kMenuWindowPadXEm = 0.45f;
inline constexpr float kMenuRowPadXEm = 0.3f;
inline constexpr float kMenuChromeEm = 2.0f * (kMenuWindowPadXEm + kMenuRowPadXEm);
inline constexpr float kMenuRowHeightEm = 1.45f;
inline constexpr float kMenuFooterShare = 0.85f;

// The panel's width in pixels: the widest row (its label beside its longest value) with the gap between them, or the
// footer line when that is wider, plus the padding; never wider than the room the screen leaves.
constexpr float MenuNeededWidth(float em, float longest_row, float footer_line) {
  const float rows = longest_row + em * kMenuColumnGapEm;
  return (rows > footer_line ? rows : footer_line) + em * kMenuChromeEm;
}

constexpr float MenuPanelWidth(float em, float longest_row, float footer_line, float room) {
  const float needed = MenuNeededWidth(em, longest_row, footer_line);
  return needed < room ? needed : room;
}

// The vertical layout DrawPanel uses, in em: padding, item spacing, heading text and the gaps above headings, the gap
// above the footer, its two lines, and the screen margin. kMenuFixedPixels is the two separators and the border.
inline constexpr float kMenuPadYEm = 0.45f;
inline constexpr float kMenuItemSpacingEm = 0.12f;
inline constexpr float kMenuHeadingEm = 0.85f;
inline constexpr float kMenuFirstHeadingGapEm = 0.2f;
inline constexpr float kMenuHeadingGapEm = 0.45f;
inline constexpr float kMenuFooterGapEm = 0.15f;
inline constexpr float kMenuMarginEm = 0.8f;
inline constexpr float kMenuFixedPixels = 4.0f;

// The title, each heading's gap and text, each row, the footer gap, the two footer lines, the spacing between all of
// those items, and the padding above and below.
constexpr float MenuHeightEm() {
  const size_t headings = CountSections();
  const size_t items = 2 + 2 * headings + kCheatCount + 2 + 2;
  return 2.0f * kMenuPadYEm + 1.0f + kMenuFirstHeadingGapEm + kMenuHeadingGapEm * float(headings - 1) +
         kMenuHeadingEm * float(headings) + kMenuRowHeightEm * float(kCheatCount) + kMenuFooterGapEm +
         2.0f * kMenuFooterShare + kMenuItemSpacingEm * float(items - 1);
}

constexpr float MenuNeededHeight(float em) { return em * MenuHeightEm() + kMenuFixedPixels; }

// On a viewport too narrow or too short for the panel the whole panel shrinks, never below kMenuMinFit of its size.
inline constexpr float kMenuMinFit = 0.45f;

// The share of `em` at which the panel, the space above it (`top_pixels` plus `top_em` em) and the bottom margin fit in
// `display_height`.
constexpr float MenuHeightFit(float em, float display_height, float top_pixels, float top_em) {
  const float per_em = MenuHeightEm() + top_em + kMenuMarginEm;
  const float largest = (display_height - top_pixels - kMenuFixedPixels) / per_em;
  if (!(em > 0.0f) || !(largest < em)) {
    return 1.0f;
  }
  const float fit = largest / em;
  return fit > kMenuMinFit ? fit : kMenuMinFit;
}

constexpr float MenuFitScale(float needed, float room) {
  if (!(needed > room) || !(room > 0.0f)) {
    return 1.0f;
  }
  const float fit = room / needed;
  return fit > kMenuMinFit ? fit : kMenuMinFit;
}

constexpr float MenuScale(float display_scale, float screen_width, float em_pixels) {
  const float display = display_scale < 1.0f ? 1.0f : (display_scale > kMenuMaxScale ? kMenuMaxScale : display_scale);
  const float stepped = display * kMenuScaleStep;
  const float wanted = stepped < kMenuMinScale ? kMenuMinScale : stepped;
  const float fits = kMenuMaxWidthShare * screen_width / (kMenuWidthEm * em_pixels);
  return wanted < fits ? wanted : (fits > 1.0f ? fits : 1.0f);
}

// A button that is never reported released (a controller unplugged as the menu closes) cannot block the game forever.
inline constexpr double kReleaseTimeoutSeconds = 1.0;

inline bool InputReleased(bool anything_held, double waited_seconds, double timeout_seconds) {
  return !anything_held || waited_seconds >= timeout_seconds;
}

// Closing the menu (B, Escape, F10) starts a wait, and the game gets its input back only after what was pressed in
// the menu is released, so the closing press never also reaches the game.
class CloseGate {
 public:
  void Request() { requested_ = true; }
  bool requested() const { return requested_; }

  // Once per frame. True when the menu may go and the game may read its input again.
  bool Step(bool anything_held, double now) {
    if (!requested_) {
      return false;
    }
    if (since_ < 0.0) {
      since_ = now;
    }
    return InputReleased(anything_held, now - since_, kReleaseTimeoutSeconds);
  }

 private:
  bool requested_ = false;
  double since_ = -1.0;
};

inline constexpr uint16_t kXinputButtonA = 0x1000;

enum NavEvent : uint8_t {
  kNavUp = 1,
  kNavDown = 2,
  kNavActivate = 4,
  kNavClose = 8,
};

inline constexpr double kNavRepeatDelaySeconds = 0.4;
inline constexpr double kNavRepeatIntervalSeconds = 0.12;

// What the menu does with each controller read while it is up. D-pad or left stick up and down move, A activates
// and B closes. Every read of every pad is one Poll; the whole pad reads neutral to the game while the menu is up.
class CheatPadGate {
 public:
  static constexpr uint32_t kUsers = 4;

  struct Verdict {
    bool hide_input = false;
    uint8_t events = 0;
  };

  void SetOpen(bool open) {
    open_ = open;
    direction_ = {};
  }

  bool open() const { return open_; }

  bool AnyHeld() const {
    return std::any_of(held_.begin(), held_.end(), [](bool held) { return held; });
  }

  Verdict Poll(uint32_t user, uint16_t buttons, int thumb_x, int thumb_y, double now) {
    Verdict verdict;
    verdict.hide_input = open_;
    if (user >= kUsers) {
      return verdict;
    }
    held_[user] = buttons != 0 || std::abs(thumb_x) > kXinputThumbDeadzone || std::abs(thumb_y) > kXinputThumbDeadzone;
    const uint16_t pressed = static_cast<uint16_t>(buttons & ~previous_[user]);
    previous_[user] = buttons;
    if (!open_) {
      direction_[user] = 0;
      return verdict;
    }
    if (pressed & kXinputButtonA) {
      verdict.events |= kNavActivate;
    }
    if (pressed & kXinputButtonB) {
      verdict.events |= kNavClose;
    }
    verdict.events |= Repeat(user, DirectionOf(buttons, thumb_y), now);
    return verdict;
  }

 private:
  static int DirectionOf(uint16_t buttons, int thumb_y) {
    if (buttons & kXinputDpadUp) return -1;
    if (buttons & kXinputDpadDown) return 1;
    if (thumb_y > kXinputThumbDeadzone) return -1;
    if (thumb_y < -kXinputThumbDeadzone) return 1;
    return 0;
  }

  uint8_t Repeat(uint32_t user, int direction, double now) {
    if (direction == 0) {
      direction_[user] = 0;
      return 0;
    }
    const uint8_t event = direction < 0 ? kNavUp : kNavDown;
    if (direction != direction_[user]) {
      direction_[user] = direction;
      next_repeat_[user] = now + kNavRepeatDelaySeconds;
      return event;
    }
    if (now >= next_repeat_[user]) {
      next_repeat_[user] = now + kNavRepeatIntervalSeconds;
      return event;
    }
    return 0;
  }

  bool open_ = false;
  std::array<bool, kUsers> held_{};
  std::array<uint16_t, kUsers> previous_{};
  std::array<int, kUsers> direction_{};
  std::array<double, kUsers> next_repeat_{};
};

}  // namespace crackdown::cheats

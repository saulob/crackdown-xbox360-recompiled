#pragma once

#include <chrono>
#include <string>

namespace rex::ui {
class IUISystem;
}  // namespace rex::ui

namespace crackdown {

inline constexpr std::chrono::milliseconds kNoticeDuration{5000};

// A notice is drawn until its deadline passes.
constexpr bool NoticeVisible(std::chrono::steady_clock::time_point now, std::chrono::steady_clock::time_point until) {
  return now < until;
}

// Adds the temporary notice: one line in the frame counter's panel style, top centre, in the vector font at the
// counter's size. Call from the UI thread.
void CreateNoticeOverlay(rex::ui::IUISystem& ui);
void DestroyNoticeOverlay();

// Shows the text (already translated) for kNoticeDuration, replacing any notice on screen.
void ShowNotice(const std::string& text);

}  // namespace crackdown

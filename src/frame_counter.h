#pragma once

#include <charconv>
#include <string>

#include "frame_rate.h"

namespace rex::ui {
class IUISystem;
}  // namespace rex::ui

namespace crackdown {

// Adds the in-game counter and its F2 toggle.
void CreateFrameCounter(rex::ui::IUISystem& ui);
void DestroyFrameCounter();

// "60 FPS  16.7 ms": the rate as a whole number and the average frame time to a tenth of a millisecond.
inline std::string FrameCounterText(const GuestFrameStats& stats) {
  char fps[32];
  char frame_time[32];
  const auto fps_end = std::to_chars(fps, fps + sizeof(fps), stats.fps, std::chars_format::fixed, 0).ptr;
  const auto frame_time_end =
      std::to_chars(frame_time, frame_time + sizeof(frame_time), stats.frame_time_ms, std::chars_format::fixed, 1).ptr;
  return std::string(fps, fps_end) + " FPS  " + std::string(frame_time, frame_time_end) + " ms";
}

// The counter's text height in logical pixels: a fixed share of the display height so it reads the same at 720p and
// 4K, never under kFrameCounterMinSize. Its panel sits kFrameCounterInset ems from the top right corner.
inline constexpr float kFrameCounterMinSize = 18.0f;
inline constexpr float kFrameCounterHeightShare = 1.0f / 58.0f;
inline constexpr float kFrameCounterInset = 1.0f;
inline constexpr float kFrameCounterPadX = 0.6f;
inline constexpr float kFrameCounterPadY = 0.3f;

constexpr float FrameCounterFontSize(float display_height) {
  const float wanted = display_height * kFrameCounterHeightShare;
  return wanted > kFrameCounterMinSize ? wanted : kFrameCounterMinSize;
}

// Where the panel's bottom edge is, so a panel under it starts below.
constexpr float FrameCounterBottom(float font_size) {
  return font_size * (kFrameCounterInset + 1.0f + 2.0f * kFrameCounterPadY);
}

// The counter is drawn when it is on and the game has a measured rate.
inline bool FrameCounterVisible(bool enabled, const GuestFrameStats& stats) {
  return enabled && stats.frame_count > 0;
}

}  // namespace crackdown

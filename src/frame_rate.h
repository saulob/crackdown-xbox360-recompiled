#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <utility>

namespace crackdown {

// The latest one-second sample of the game's swaps; all zero until the first one is measured.
struct GuestFrameStats {
  double fps = 0;
  double frame_time_ms = 0;
  uint64_t frame_count = 0;
};

// What the window title needs from the host: set_title runs on the UI thread, post_to_ui and video_size may be called from
// any thread, including before a title runtime exists.
struct FrameRateWindow {
  std::function<std::pair<uint32_t, uint32_t>()> video_size;
  std::function<void(const std::string&)> set_title;
  std::function<void(std::function<void()>)> post_to_ui;
};

// Keeps the window title in step with the render resolution and the sampled rate, each while its setting is on. Call
// once the window exists.
void AttachFrameRate(FrameRateWindow window);
void DetachFrameRate();

// Called from the swap hook for each frame the game presents.
void CountGuestFrame();

GuestFrameStats GetGuestFrameStats();

}  // namespace crackdown

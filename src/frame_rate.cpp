#include "frame_rate.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <mutex>
#include <optional>
#include <string>

#include "platform.h"
#include "settings.h"
#include "window_title.h"

namespace crackdown {
namespace {

constexpr double kSampleSeconds = 1.0;

using Clock = std::chrono::steady_clock;

std::atomic<bool> g_active{false};
FrameRateWindow g_window;

std::mutex g_sample_mutex;
std::optional<Clock::time_point> g_sample_start;
uint64_t g_sample_frames = 0;
uint64_t g_total_frames = 0;
GuestFrameStats g_stats;

// UI thread only.
std::optional<double> g_shown_frame_rate;
std::string g_shown_title;

// The guest video mode is the picture the game draws; Render resolution multiplies it.
WindowSize RenderResolution() {
  const auto [width, height] = g_window.video_size();
  const int scale = std::max(1, int(crackdown::Settings().resolution_scale.Get()));
  return {int(width) * scale, int(height) * scale};
}

// Rebuilds the whole title, so each update keeps the parts it does not change.
void UpdateTitle() {
  if (!g_active.load(std::memory_order_relaxed)) {
    return;
  }
  std::optional<WindowSize> render_resolution;
  if (crackdown::Settings().show_render_resolution.Get()) {
    render_resolution = RenderResolution();
  }
  std::optional<double> frame_rate;
  if (crackdown::Settings().show_fps.Get()) {
    frame_rate = g_shown_frame_rate;
  }
  const std::string title = ComposeWindowTitle(kWindowTitle, render_resolution, frame_rate);
  if (title != g_shown_title) {
    g_shown_title = title;
    g_window.set_title(title);
  }
}

void ShowFps(double fps) {
  g_shown_frame_rate = fps;
  UpdateTitle();
}

}  // namespace

void CountGuestFrame() {
  if (!g_active.load(std::memory_order_relaxed)) {
    return;
  }
  std::lock_guard lock(g_sample_mutex);
  const auto now = Clock::now();
  if (!g_sample_start) {
    g_sample_start = now;
    return;
  }
  ++g_sample_frames;
  ++g_total_frames;
  const double elapsed = std::chrono::duration<double>(now - *g_sample_start).count();
  if (elapsed < kSampleSeconds) {
    return;
  }
  const double fps = g_sample_frames / elapsed;
  g_stats = {fps, elapsed * 1000.0 / g_sample_frames, g_total_frames};
  g_sample_start = now;
  g_sample_frames = 0;
  g_window.post_to_ui([fps] { ShowFps(fps); });
}

void AttachFrameRate(FrameRateWindow window) {
  g_window = std::move(window);
  g_active.store(true, std::memory_order_relaxed);
  g_window.post_to_ui(UpdateTitle);
}

void DetachFrameRate() {
  g_active.store(false, std::memory_order_relaxed);
}

GuestFrameStats GetGuestFrameStats() {
  std::lock_guard lock(g_sample_mutex);
  return g_stats;
}

}  // namespace crackdown

#pragma once

#include <cstdint>
#include <optional>

namespace crackdown {

// Turns the co-op frame number, sampled once per frame, into the few moments worth a log line.
class LockstepMonitor {
 public:
  static constexpr int64_t kStallMs = 2000;
  static constexpr int64_t kEarlyProgressMs = 10'000;
  static constexpr int64_t kProgressMs = 60'000;
  static constexpr uint32_t kEarlyProgressLines = 6;

  enum class Event { kStarted, kStalled, kResumed, kProgress, kEnded };

  struct Report {
    Event event;
    uint32_t frame;
    // How long the frame number had not moved.
    int64_t still_ms;
  };

  std::optional<Report> Observe(bool active, uint32_t frame, int64_t now_ms) {
    if (!active) {
      if (!active_) return std::nullopt;
      active_ = false;
      return Report{Event::kEnded, frame_, now_ms - moved_ms_};
    }
    if (!active_) {
      active_ = true;
      stalled_ = false;
      frame_ = frame;
      moved_ms_ = progress_ms_ = now_ms;
      progress_lines_ = 0;
      return Report{Event::kStarted, frame, 0};
    }
    const int64_t still = now_ms - moved_ms_;
    if (frame == frame_) {
      if (stalled_ || still < kStallMs) return std::nullopt;
      stalled_ = true;
      return Report{Event::kStalled, frame, still};
    }
    frame_ = frame;
    moved_ms_ = now_ms;
    if (stalled_) {
      stalled_ = false;
      return Report{Event::kResumed, frame, still};
    }
    if (now_ms - progress_ms_ < (progress_lines_ < kEarlyProgressLines ? kEarlyProgressMs : kProgressMs)) {
      return std::nullopt;
    }
    progress_ms_ = now_ms;
    ++progress_lines_;
    return Report{Event::kProgress, frame, 0};
  }

 private:
  bool active_ = false;
  bool stalled_ = false;
  uint32_t frame_ = 0;
  uint32_t progress_lines_ = 0;
  int64_t moved_ms_ = 0;
  int64_t progress_ms_ = 0;
};

}  // namespace crackdown

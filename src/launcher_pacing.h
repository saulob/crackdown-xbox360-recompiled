#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>

namespace crackdown {

inline constexpr int kLauncherTargetHz = 60;
inline constexpr int64_t kLauncherNsPerSecond = 1'000'000'000;
inline constexpr int64_t kLauncherNsPerMs = 1'000'000;
inline constexpr int64_t kLauncherFrameNs = kLauncherNsPerSecond / kLauncherTargetHz;
inline constexpr int64_t kLauncherMinimizedIntervalNs = 100 * kLauncherNsPerMs;
inline constexpr int64_t kLauncherOccludedIntervalNs = 50 * kLauncherNsPerMs;

// Monotonic wall-clock timestamp in nanoseconds.
int64_t NowMonotonicNs() noexcept;

// Current thread active CPU time (user + kernel) in nanoseconds, or -1 if unavailable.
int64_t QueryCurrentThreadCpuTimeNs() noexcept;

struct LauncherFrameWait {
  bool draw = false;
  int64_t wait_ns = 0;
};

// Monotonic deadline-based 60 Hz launcher pacer. Independent of gameplay FPS.
// Avoids cumulative drift, frame debt accumulation, and catch-up bursts after stalls.
class LauncherFramePacer {
 public:
  explicit LauncherFramePacer(int64_t interval_ns = kLauncherFrameNs) : interval_(interval_ns) {}

  LauncherFrameWait Next(int64_t now_ns) {
    if (shutdown_ || interval_ <= 0) {
      return {true, 0};
    }
    if (wake_requested_) {
      wake_requested_ = false;
      scheduled_ = true;
      last_now_ = now_ns;
      deadline_ = now_ns + interval_;
      return {true, 0};
    }
    if (!scheduled_ || now_ns < last_now_) {
      scheduled_ = true;
      last_now_ = now_ns;
      deadline_ = now_ns + interval_;
      return {true, 0};
    }
    last_now_ = now_ns;
    if (deadline_ - now_ns > interval_) {
      deadline_ = now_ns + interval_;
    }
    if (now_ns < deadline_) {
      return {false, deadline_ - now_ns};
    }
    deadline_ += interval_;
    if (deadline_ <= now_ns) {
      deadline_ = now_ns + interval_;
    }
    return {true, 0};
  }

  void WakeUp() { wake_requested_ = true; }
  void RequestShutdown() { shutdown_ = true; }
  void Reset() {
    scheduled_ = false;
    wake_requested_ = false;
    shutdown_ = false;
    deadline_ = 0;
    last_now_ = 0;
  }

  int64_t interval_ns() const { return interval_; }
  int64_t deadline_ns() const { return deadline_; }
  bool shutdown_requested() const { return shutdown_; }

 private:
  int64_t interval_;
  int64_t deadline_ = 0;
  int64_t last_now_ = 0;
  bool scheduled_ = false;
  bool wake_requested_ = false;
  bool shutdown_ = false;
};

struct LauncherIdleState {
  bool visible = true;
  bool minimized = false;
  bool occluded = false;
  bool focused = true;
  bool background_busy = false;
  bool shutting_down = false;
};

struct LauncherIdleDecision {
  bool build_ui = true;
  bool present = true;
  bool poll_controllers = true;
  bool poll_background = true;
  int64_t frame_interval_ns = kLauncherFrameNs;
};

inline LauncherIdleDecision EvaluateLauncherIdle(const LauncherIdleState& state) {
  LauncherIdleDecision d;
  d.poll_background = true;
  if (state.shutting_down) {
    d.build_ui = false;
    d.present = false;
    d.poll_controllers = false;
    d.frame_interval_ns = 0;
    return d;
  }
  if (!state.visible || state.minimized) {
    d.build_ui = false;
    d.present = false;
    d.poll_controllers = false;
    d.frame_interval_ns = kLauncherMinimizedIntervalNs;
    return d;
  }
  if (state.occluded) {
    d.build_ui = false;
    d.present = false;
    d.poll_controllers = false;
    d.frame_interval_ns = kLauncherOccludedIntervalNs;
    return d;
  }
  d.build_ui = true;
  d.present = true;
  d.poll_controllers = state.focused;
  d.frame_interval_ns = kLauncherFrameNs;
  return d;
}

struct LauncherFrameTimes {
  int64_t build_ns = 0;
  int64_t submit_ns = 0;
  int64_t present_ns = 0;
};

struct LauncherLoopSample {
  int64_t frames = 0;
  int64_t elapsed_ns = 0;
  double hz = 0.0;
  LauncherFrameTimes total{};
  int64_t wait_ns = 0;
  int64_t max_present_ns = 0;
  int64_t slow_presents = 0;
  int ui_thread_cpu_pct = -1;
  bool first = false;
  bool excessive_rate = false;
  bool present_stall = false;
};

class LauncherLoopMonitor {
 public:
  static constexpr int64_t kWarmupNs = 3 * kLauncherNsPerSecond;
  static constexpr int64_t kWindowNs = 5 * kLauncherNsPerSecond;
  static constexpr double kExcessiveHz = kLauncherTargetHz * 1.5;
  static constexpr int64_t kSlowPresentNs = 50 * kLauncherNsPerMs;
  static constexpr int64_t kStallMinFrames = 3;

  void RecordWait(int64_t wait_ns) {
    if (windowed_ && wait_ns > 0) {
      wait_ += wait_ns;
    }
  }

  std::optional<LauncherLoopSample> RecordFrame(int64_t now_ns, const LauncherFrameTimes& times,
                                                int64_t thread_cpu_ns = -1) {
    if (!visible_) {
      visible_ = true;
      visible_since_ = now_ns;
    }
    if (now_ns < visible_since_) {
      Reset();
      visible_ = true;
      visible_since_ = now_ns;
      return std::nullopt;
    }
    if (!windowed_) {
      if (now_ns - visible_since_ >= kWarmupNs) {
        StartWindow(now_ns, thread_cpu_ns);
      }
      return std::nullopt;
    }
    if (now_ns < window_start_) {
      StartWindow(now_ns, thread_cpu_ns);
      return std::nullopt;
    }
    ++frames_;
    total_.build_ns += std::max<int64_t>(0, times.build_ns);
    total_.submit_ns += std::max<int64_t>(0, times.submit_ns);
    total_.present_ns += std::max<int64_t>(0, times.present_ns);
    max_present_ = std::max(max_present_, times.present_ns);
    if (times.present_ns > kSlowPresentNs) {
      ++slow_presents_;
    }
    const int64_t elapsed = now_ns - window_start_;
    if (elapsed < kWindowNs) {
      return std::nullopt;
    }
    LauncherLoopSample sample;
    sample.frames = frames_;
    sample.elapsed_ns = elapsed;
    sample.hz = double(frames_) * double(kLauncherNsPerSecond) / double(elapsed);
    sample.total = total_;
    sample.wait_ns = wait_;
    sample.max_present_ns = max_present_;
    sample.slow_presents = slow_presents_;
    if (thread_cpu_ns >= 0 && window_cpu_ >= 0 && thread_cpu_ns >= window_cpu_) {
      sample.ui_thread_cpu_pct =
          int(std::clamp<int64_t>((thread_cpu_ns - window_cpu_) * 100 / elapsed, 0, 100));
    }
    sample.first = !sampled_;
    sample.excessive_rate = sample.hz > kExcessiveHz && !rate_reported_;
    sample.present_stall = frames_ >= kStallMinFrames && slow_presents_ * 2 >= frames_ && !stall_reported_;
    sampled_ = true;
    rate_reported_ = rate_reported_ || sample.excessive_rate;
    stall_reported_ = stall_reported_ || sample.present_stall;
    StartWindow(now_ns, thread_cpu_ns);
    return sample;
  }

  void Reset() {
    visible_ = false;
    windowed_ = false;
  }

 private:
  void StartWindow(int64_t now_ns, int64_t thread_cpu_ns) {
    windowed_ = true;
    window_start_ = now_ns;
    window_cpu_ = thread_cpu_ns;
    frames_ = 0;
    total_ = {};
    wait_ = 0;
    max_present_ = 0;
    slow_presents_ = 0;
  }

  bool visible_ = false;
  bool windowed_ = false;
  bool sampled_ = false;
  bool rate_reported_ = false;
  bool stall_reported_ = false;
  int64_t visible_since_ = 0;
  int64_t window_start_ = 0;
  int64_t window_cpu_ = -1;
  int64_t frames_ = 0;
  LauncherFrameTimes total_{};
  int64_t wait_ = 0;
  int64_t max_present_ = 0;
  int64_t slow_presents_ = 0;
};

struct PresentStallContext {
  std::string_view startup_stage;
  std::string_view launcher_page;
  std::string_view graphics_backend;
  std::string_view window_state;
  int64_t duration_ns = 0;
  bool resize_active = false;
  bool device_lost = false;
};

struct PresentStallReport {
  bool should_log = false;
  int64_t suppressed_since_last = 0;
  std::string line;
};

// Bounded, rate-limited present stall reporter to prevent per-frame log spam.
class PresentStallTracker {
 public:
  static constexpr int64_t kStallThresholdNs = 80 * kLauncherNsPerMs;
  static constexpr int64_t kResizeThresholdNs = 250 * kLauncherNsPerMs;
  static constexpr int64_t kMinReportIntervalNs = 10 * kLauncherNsPerSecond;
  static constexpr int kMaxReportsPerSession = 20;

  PresentStallReport Observe(int64_t now_ns, const PresentStallContext& ctx) {
    const int64_t threshold = ctx.resize_active ? kResizeThresholdNs : kStallThresholdNs;
    if (!ctx.device_lost && ctx.duration_ns < threshold) {
      return {};
    }
    if (reports_emitted_ >= kMaxReportsPerSession && !ctx.device_lost) {
      ++suppressed_;
      return {};
    }
    if (has_last_report_ && !ctx.device_lost && now_ns >= last_report_ns_ &&
        now_ns - last_report_ns_ < kMinReportIntervalNs) {
      ++suppressed_;
      return {};
    }
    PresentStallReport out;
    out.should_log = true;
    out.suppressed_since_last = suppressed_;
    suppressed_ = 0;
    last_report_ns_ = now_ns;
    has_last_report_ = true;
    ++reports_emitted_;

    char buf[384];
    std::snprintf(buf, sizeof(buf),
                  "Launcher present stall: duration_ms=%.1f stage=%.*s page=%.*s backend=%.*s "
                  "window=%.*s resize=%d device_lost=%d suppressed=%lld",
                  double(ctx.duration_ns) / double(kLauncherNsPerMs),
                  int(ctx.startup_stage.size()), ctx.startup_stage.data(),
                  int(ctx.launcher_page.size()), ctx.launcher_page.data(),
                  int(ctx.graphics_backend.size()), ctx.graphics_backend.data(),
                  int(ctx.window_state.size()), ctx.window_state.data(),
                  ctx.resize_active ? 1 : 0, ctx.device_lost ? 1 : 0,
                  static_cast<long long>(out.suppressed_since_last));
    out.line = buf;
    return out;
  }

  void Reset() {
    has_last_report_ = false;
    last_report_ns_ = 0;
    suppressed_ = 0;
    reports_emitted_ = 0;
  }

  int reports_emitted() const { return reports_emitted_; }
  int64_t suppressed_count() const { return suppressed_; }

 private:
  bool has_last_report_ = false;
  int64_t last_report_ns_ = 0;
  int64_t suppressed_ = 0;
  int reports_emitted_ = 0;
};

inline std::string FormatLauncherLoopSample(std::string_view backend, const LauncherLoopSample& s) {
  auto avg_ms = [frames = s.frames](int64_t total_ns) {
    return frames > 0 ? double(total_ns) / double(frames) / double(kLauncherNsPerMs) : 0.0;
  };
  char buf[320];
  std::snprintf(buf, sizeof(buf),
                "Launcher perf: backend=%.*s frames=%lld elapsed_ms=%lld hz=%.1f "
                "avg_build_ms=%.2f avg_submit_ms=%.2f avg_present_ms=%.2f avg_wait_ms=%.2f "
                "max_present_ms=%.1f slow_presents=%lld",
                int(backend.size()), backend.data(),
                static_cast<long long>(s.frames), static_cast<long long>(s.elapsed_ns / kLauncherNsPerMs),
                s.hz, avg_ms(s.total.build_ns), avg_ms(s.total.submit_ns),
                avg_ms(s.total.present_ns), avg_ms(s.wait_ns),
                double(s.max_present_ns) / double(kLauncherNsPerMs),
                static_cast<long long>(s.slow_presents));
  std::string line = buf;
  if (s.ui_thread_cpu_pct >= 0) {
    line += " ui_cpu_pct=" + std::to_string(s.ui_thread_cpu_pct);
  }
  return line;
}

}  // namespace crackdown

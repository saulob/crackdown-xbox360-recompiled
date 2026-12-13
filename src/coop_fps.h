#pragma once

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <optional>
#include <string>

#include "frame_timing.h"

namespace crackdown::coop {

inline constexpr int kCompatibilityRate = 30;
inline constexpr int kSharedRate = 60;

// Co-op only offers the shipped 30 Hz step and the title's 60 Hz variable-step mode. Every other single-player choice
// (including Unlimited) becomes 60 for the session.
constexpr int RateForSetting(int setting) {
  return NormalizeFrameRate(setting) == kOriginalFrameRate ? kCompatibilityRate : kSharedRate;
}

constexpr bool ValidRate(int rate) { return rate == kCompatibilityRate || rate == kSharedRate; }

// The host's choice is the ceiling; a guest that only offers 30 lowers the whole session to 30.
constexpr int Agree(int host_setting, int guest_setting) {
  return std::min(RateForSetting(host_setting), RateForSetting(guest_setting));
}

// Both peers compute the same value from the two caps, so no extra round trip can disagree.
constexpr int AgreeCaps(int local_cap, int peer_cap) {
  return ValidRate(local_cap) && ValidRate(peer_cap) ? std::min(local_cap, peer_cap) : 0;
}

// The title's integer 60 Hz frame time, keyed to the shared logical tick instead of each PC's frame clock: 16, 17, 17
// repeats, averaging 1/60 s. Co-op code that reads the measured frame time then sees the same value on both peers.
constexpr uint32_t FrameMsForTick(uint32_t tick) { return tick % 3 == 0 ? 16 : 17; }

// One window of the co-op pacing report. Lockstep runs one tick per frame at the slower player's pace, so a session
// below 60 FPS runs below real time; the window carries real time, simulation time, the logical ticks and the updates.
struct PacingSample {
  int rate = 0;
  double seconds = 0.0;
  double frame_seconds = 0.0;
  double step_seconds = 0.0;
  uint32_t frames = 0;
  uint32_t ticks = 0;
  uint32_t updates = 0;
  uint32_t held = 0;

  double RenderRate() const { return seconds > 0.0 ? double(frames) / seconds : 0.0; }
  double TickRate() const { return seconds > 0.0 ? double(ticks) / seconds : 0.0; }
  double UpdateRate() const { return seconds > 0.0 ? double(updates) / seconds : 0.0; }
  double GameSeconds() const { return double(updates) * step_seconds; }
  double Speed() const { return seconds > 0.0 ? GameSeconds() / seconds : 0.0; }
};

inline constexpr double kPacingReportSeconds = 10.0;

// Counts one report window from the frame loop's own clock; every whole window is returned once, already reset.
class PacingWindow {
 public:
  void Frame(double frame_seconds) {
    ++sample_.frames;
    frame_seconds_sum_ += frame_seconds > 0.0 ? frame_seconds : 0.0;
  }

  void Update() { ++sample_.updates; }

  void Tick() { ++sample_.ticks; }
  void Held() { ++sample_.held; }

  std::optional<PacingSample> Take(int rate, double step_seconds, double now_seconds) {
    if (!started_) {
      started_ = true;
      start_seconds_ = now_seconds;
      sample_ = PacingSample{};
      sample_.rate = rate;
      sample_.step_seconds = step_seconds;
      frame_seconds_sum_ = 0.0;
      return std::nullopt;
    }
    const double seconds = now_seconds - start_seconds_;
    if (seconds < kPacingReportSeconds) {
      return std::nullopt;
    }
    PacingSample sample = sample_;
    sample.rate = rate;
    sample.seconds = seconds;
    sample.step_seconds = step_seconds;
    sample.frame_seconds = sample.frames ? frame_seconds_sum_ / double(sample.frames) : 0.0;
    sample_ = PacingSample{};
    frame_seconds_sum_ = 0.0;
    start_seconds_ = now_seconds;
    return sample;
  }

  void Stop() { started_ = false; }

 private:
  bool started_ = false;
  double start_seconds_ = 0.0;
  double frame_seconds_sum_ = 0.0;
  PacingSample sample_;
};

// "60 FPS negotiated, 57.4 frames/s, 60.0 ticks/s": the negotiated rate, what was drawn, what the world stepped. The
// simulation and the game time tell a slow session from a healthy one at the same rendered rate.
inline std::string PacingText(const PacingSample& sample) {
  auto fixed = [](double value, int decimals) {
    char buffer[32];
    const auto end = std::to_chars(buffer, buffer + sizeof(buffer), value, std::chars_format::fixed, decimals).ptr;
    return std::string(buffer, end);
  };
  const auto rate = [&fixed](double value) { return fixed(value, 1); };
  return fixed(double(sample.rate), 0) + " FPS negotiated, " + rate(sample.RenderRate()) + " frames/s, " +
         rate(sample.TickRate()) + " ticks/s, " + rate(sample.UpdateRate()) + " updates/s, real " +
         fixed(sample.seconds, 2) + " s, game " + fixed(sample.GameSeconds(), 2) + " s, speed " +
         fixed(sample.Speed(), 3) + "x, step " + fixed(sample.step_seconds * 1000.0, 1) + " ms, frame " +
         fixed(sample.frame_seconds * 1000.0, 1) + " ms, held frames " + std::to_string(sample.held);
}

// The negotiated rate, fixed for one game session. The world does not step until the peer's cap has arrived; afterwards
// neither a local setting change nor a later peer value moves it.
class Agreement {
 public:
  int Update(uint32_t session, int local_setting, int peer_cap) {
    if (!session) {
      Reset();
      return 0;
    }
    if (session != session_) {
      Reset();
      session_ = session;
    }
    if (rate_) return rate_;
    rate_ = AgreeCaps(RateForSetting(local_setting), peer_cap);
    return rate_;
  }

  bool agreed() const { return rate_ != 0; }
  int rate() const { return rate_; }

  void Reset() {
    session_ = 0;
    rate_ = 0;
  }

 private:
  uint32_t session_ = 0;
  int rate_ = 0;
};

}  // namespace crackdown::coop

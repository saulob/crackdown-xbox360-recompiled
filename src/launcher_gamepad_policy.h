#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

namespace crackdown {

// XInput slot scanner adapted from TMNT (641c8a2a) and SSF2T (4aead2a3).
// Empty XInput slots are rescanned once per second to avoid per-frame driver stalls.
class PadSlotScan {
 public:
  static constexpr int kSlots = 4;
  static constexpr double kRescanSeconds = 1.0;

  template <typename ReadFn>
  void Poll(double now, ReadFn&& read) {
    const bool rescan = !initialized_ || now < next_rescan_ - kRescanSeconds || now >= next_rescan_;
    if (rescan) {
      initialized_ = true;
      next_rescan_ = now + kRescanSeconds;
    }
    for (int slot = 0; slot < kSlots; ++slot) {
      if (connected_[static_cast<size_t>(slot)] || rescan) {
        connected_[static_cast<size_t>(slot)] = read(slot);
      }
    }
  }

  bool connected(int slot) const {
    return slot >= 0 && slot < kSlots && connected_[static_cast<size_t>(slot)];
  }

  int connected_count() const {
    int count = 0;
    for (bool c : connected_) {
      count += c ? 1 : 0;
    }
    return count;
  }

  void Reset() {
    connected_ = {};
    next_rescan_ = 0.0;
    initialized_ = false;
  }

 private:
  std::array<bool, kSlots> connected_{};
  double next_rescan_ = 0.0;
  bool initialized_ = false;
};

enum class LauncherGamepadBackend : uint32_t {
  kNone = 0,
  kXInput,
  kSdl,
  kHybridXInputAndSdl,
};

inline constexpr const char* LauncherGamepadBackendName(LauncherGamepadBackend backend) noexcept {
  switch (backend) {
    case LauncherGamepadBackend::kNone:
      return "none";
    case LauncherGamepadBackend::kXInput:
      return "xinput";
    case LauncherGamepadBackend::kSdl:
      return "sdl3";
    case LauncherGamepadBackend::kHybridXInputAndSdl:
      return "xinput+sdl3";
  }
  return "none";
}

// Determines whether an SDL gamepad should be read when Windows XInput is also active.
// Skips Xbox/XInput-class SDL pads when XInput is actively polling to prevent duplicate inputs,
// while preserving PlayStation, Nintendo, and generic SDL controllers.
inline bool ShouldReadSdlPadWithXInput(bool xinput_active, bool sdl_pad_is_xinput_class) {
  return !(xinput_active && sdl_pad_is_xinput_class);
}

inline LauncherGamepadBackend SelectLauncherGamepadBackend(bool windows, bool xinput_available, bool sdl_available) {
  if (windows) {
    if (xinput_available && sdl_available) {
      return LauncherGamepadBackend::kHybridXInputAndSdl;
    }
    if (xinput_available) {
      return LauncherGamepadBackend::kXInput;
    }
  }
  return sdl_available ? LauncherGamepadBackend::kSdl : LauncherGamepadBackend::kNone;
}

// Bounded slow-poll diagnostic gate (rate-limited, never logs per-event spam).
class GamepadPollDiagnostics {
 public:
  static constexpr int64_t kSlowPollThresholdNs = 15'000'000;  // 15 ms
  static constexpr int64_t kMinWarnIntervalNs = 10'000'000'000;  // 10 s

  bool ShouldWarnSlowPoll(int64_t now_ns, int64_t duration_ns) {
    if (duration_ns < kSlowPollThresholdNs) {
      return false;
    }
    if (has_warned_ && now_ns >= last_warn_ns_ && now_ns - last_warn_ns_ < kMinWarnIntervalNs) {
      ++suppressed_;
      return false;
    }
    has_warned_ = true;
    last_warn_ns_ = now_ns;
    return true;
  }

  int64_t TakeSuppressed() {
    const int64_t n = suppressed_;
    suppressed_ = 0;
    return n;
  }

  void Reset() {
    has_warned_ = false;
    last_warn_ns_ = 0;
    suppressed_ = 0;
  }

 private:
  bool has_warned_ = false;
  int64_t last_warn_ns_ = 0;
  int64_t suppressed_ = 0;
};

}  // namespace crackdown

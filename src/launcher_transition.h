#pragma once

#include <charconv>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace crackdown {

inline constexpr char kLauncherHandoffKey[] = "crackdown_launcher_handoff";
inline constexpr wchar_t kLauncherHandoffWideArg[] = L"--crackdown_launcher_handoff=true";
inline constexpr char kLauncherHandoffArg[] = "--crackdown_launcher_handoff=true";
inline constexpr char kRelaunchAttemptPrefix[] = "--crackdown_relaunch_attempt=";
inline constexpr int kHandoffShowCommand = 1;  // SW_SHOWNORMAL
inline constexpr int kMaxRelaunchAttempts = 2;

// SW_SHOWMINIMIZED (2), SW_MINIMIZE (6), SW_SHOWMINNOACTIVE (7), SW_FORCEMINIMIZE (11).
inline bool ShowCommandMinimizes(int show_command) {
  return show_command == 2 || show_command == 6 || show_command == 7 || show_command == 11;
}

enum class PlayTransitionState : uint32_t {
  kIdle = 0,
  kSaving,
  kLeavingFullscreen,
  kLaunching,
  kRelaunching,
  kCompleted,
};

// Guarantees a single Play transition and prevents duplicate runtime initialization or relaunches.
class PlayTransitionGuard {
 public:
  bool BeginPlay() {
    if (state_ != PlayTransitionState::kIdle) {
      return false;
    }
    state_ = PlayTransitionState::kSaving;
    return true;
  }

  bool BeginLeavingFullscreen() {
    if (state_ != PlayTransitionState::kSaving) {
      return false;
    }
    state_ = PlayTransitionState::kLeavingFullscreen;
    return true;
  }

  bool BeginLaunch() {
    if (state_ != PlayTransitionState::kSaving && state_ != PlayTransitionState::kLeavingFullscreen) {
      return false;
    }
    state_ = PlayTransitionState::kLaunching;
    return true;
  }

  bool BeginRelaunch() {
    if (state_ != PlayTransitionState::kSaving && state_ != PlayTransitionState::kLeavingFullscreen) {
      return false;
    }
    state_ = PlayTransitionState::kRelaunching;
    return true;
  }

  void Complete() { state_ = PlayTransitionState::kCompleted; }

  // Only reversible failures (save failure, relaunch CreateProcess failure) may reset to idle.
  void AbortToIdle() {
    if (state_ != PlayTransitionState::kCompleted) {
      state_ = PlayTransitionState::kIdle;
    }
  }

  PlayTransitionState state() const { return state_; }
  bool active() const { return state_ != PlayTransitionState::kIdle; }

 private:
  PlayTransitionState state_ = PlayTransitionState::kIdle;
};

// Bounded relaunch attempt tracker to prevent infinite relaunch loops.
class RelaunchLoopGuard {
 public:
  explicit RelaunchLoopGuard(int current_attempt = 0) : attempt_(current_attempt < 0 ? 0 : current_attempt) {}

  bool CanRelaunch() const { return !in_flight_ && attempt_ < kMaxRelaunchAttempts; }

  bool TryReserveRelaunch() {
    if (!CanRelaunch()) {
      return false;
    }
    in_flight_ = true;
    ++attempt_;
    return true;
  }

  void CancelFailedRelaunch() {
    in_flight_ = false;
  }

  void MarkSessionSucceeded() {
    in_flight_ = false;
    attempt_ = 0;
  }

  int attempt() const { return attempt_; }
  bool in_flight() const { return in_flight_; }

  static int ParseAttemptFromArgs(const std::vector<std::string>& args) {
    int attempt = 0;
    const std::string_view prefix(kRelaunchAttemptPrefix);
    for (const std::string& arg : args) {
      if (arg.size() > prefix.size() && std::string_view(arg).substr(0, prefix.size()) == prefix) {
        int parsed = 0;
        const char* start = arg.data() + prefix.size();
        const char* end = arg.data() + arg.size();
        const auto [stop, ec] = std::from_chars(start, end, parsed);
        if (ec == std::errc() && stop == end && parsed >= 0) {
          attempt = parsed;
        }
      }
    }
    return attempt;
  }

  static std::string FormatAttemptArg(int attempt) {
    return std::string(kRelaunchAttemptPrefix) + std::to_string(attempt < 0 ? 0 : attempt);
  }

 private:
  int attempt_ = 0;
  bool in_flight_ = false;
};

// Independent launcher F11 fullscreen toggle guard.
inline bool CanToggleLauncherFullscreen(bool starting, bool key_pressed, bool key_repeat, bool focused,
                                        bool modal_or_popup_open, bool binding_capture_active, bool gate_pending) {
  return !starting && key_pressed && !key_repeat && focused && !modal_or_popup_open && !binding_capture_active &&
         !gate_pending;
}

}  // namespace crackdown

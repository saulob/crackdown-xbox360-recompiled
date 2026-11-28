#include "lifecycle.h"

#include <cstring>

namespace crackdown {
namespace {

int ClassificationSeverity(ExitClassification c) noexcept {
  switch (c) {
    case ExitClassification::kUnhandledNativeException:
      return 4;
    case ExitClassification::kTerminalGpuFailure:
    case ExitClassification::kTerminalRuntimeFailure:
      return 3;
    case ExitClassification::kHandledStartupFailure:
    case ExitClassification::kUnexpectedTermination:
      return 2;
    case ExitClassification::kLauncherQuit:
    case ExitClassification::kInGameQuit:
    case ExitClassification::kWindowClose:
    case ExitClassification::kNormalGuestExit:
    case ExitClassification::kSettingsRelaunch:
    case ExitClassification::kGuestBuildSwitch:
    case ExitClassification::kUpdaterRestart:
      return 1;
    case ExitClassification::kUnknown:
      return 0;
  }
  return 0;
}

}  // namespace

const char* StartupPhaseName(StartupPhase phase) noexcept {
  switch (phase) {
    case StartupPhase::kProcessInit:
      return "process_init";
    case StartupPhase::kPathConfig:
      return "path_config";
    case StartupPhase::kLoggingInit:
      return "logging_init";
    case StartupPhase::kSettingsLoad:
      return "settings_load";
    case StartupPhase::kGameDataValidation:
      return "game_data_validation";
    case StartupPhase::kGuestSelection:
      return "guest_selection";
    case StartupPhase::kRuntimeFingerprintCheck:
      return "runtime_fingerprint_check";
    case StartupPhase::kGraphicsInit:
      return "graphics_init";
    case StartupPhase::kAudioInit:
      return "audio_init";
    case StartupPhase::kLauncherUi:
      return "launcher_ui";
    case StartupPhase::kRuntimeSetup:
      return "runtime_setup";
    case StartupPhase::kGuestExecution:
      return "guest_execution";
    case StartupPhase::kRunning:
      return "running";
    case StartupPhase::kShutdown:
      return "shutdown";
  }
  return "unknown";
}

const char* ExitClassificationName(ExitClassification classification) noexcept {
  switch (classification) {
    case ExitClassification::kUnknown:
      return "unknown";
    case ExitClassification::kLauncherQuit:
      return "launcher_quit";
    case ExitClassification::kInGameQuit:
      return "in_game_quit";
    case ExitClassification::kWindowClose:
      return "window_close";
    case ExitClassification::kNormalGuestExit:
      return "normal_guest_exit";
    case ExitClassification::kSettingsRelaunch:
      return "settings_relaunch";
    case ExitClassification::kGuestBuildSwitch:
      return "guest_build_switch";
    case ExitClassification::kUpdaterRestart:
      return "updater_restart";
    case ExitClassification::kHandledStartupFailure:
      return "handled_startup_failure";
    case ExitClassification::kTerminalRuntimeFailure:
      return "terminal_runtime_failure";
    case ExitClassification::kTerminalGpuFailure:
      return "terminal_gpu_failure";
    case ExitClassification::kUnhandledNativeException:
      return "unhandled_native_exception";
    case ExitClassification::kUnexpectedTermination:
      return "unexpected_termination";
  }
  return "unknown";
}

bool IsNormalExit(ExitClassification classification) noexcept {
  switch (classification) {
    case ExitClassification::kLauncherQuit:
    case ExitClassification::kInGameQuit:
    case ExitClassification::kWindowClose:
    case ExitClassification::kNormalGuestExit:
    case ExitClassification::kSettingsRelaunch:
    case ExitClassification::kGuestBuildSwitch:
    case ExitClassification::kUpdaterRestart:
      return true;
    default:
      return false;
  }
}

bool IsFailureExit(ExitClassification classification) noexcept {
  switch (classification) {
    case ExitClassification::kHandledStartupFailure:
    case ExitClassification::kTerminalRuntimeFailure:
    case ExitClassification::kTerminalGpuFailure:
    case ExitClassification::kUnhandledNativeException:
    case ExitClassification::kUnexpectedTermination:
      return true;
    default:
      return false;
  }
}

bool ShouldPreserveSessionLog(ExitClassification classification, bool detailed_logging,
                              bool has_crash_report, bool handed_off) noexcept {
  if (handed_off || detailed_logging || has_crash_report) {
    return true;
  }
  if (IsFailureExit(classification) || classification == ExitClassification::kUnknown) {
    return true;
  }
  return false;
}

bool ShouldWriteMinidump(ExitClassification classification) noexcept {
  return classification == ExitClassification::kUnhandledNativeException;
}

void LifecycleTracker::CopyFixed(char* dst, size_t dst_size, std::string_view src) noexcept {
  if (!dst || dst_size == 0) {
    return;
  }
  size_t i = 0;
  for (; i + 1 < dst_size && i < src.size(); ++i) {
    const char c = src[i];
    dst[i] = (c == '\r' || c == '\n') ? ' ' : c;
  }
  dst[i] = '\0';
}

void LifecycleTracker::Reset() noexcept {
  phase_.store(StartupPhase::kProcessInit, std::memory_order_release);
  exit_.store(ExitClassification::kUnknown, std::memory_order_release);
  failure_summary_set_.store(false, std::memory_order_release);
  last_transition_[0] = '\0';
  failure_summary_[0] = '\0';
}

void LifecycleTracker::SetStartupPhase(StartupPhase phase) noexcept {
  phase_.store(phase, std::memory_order_release);
}

StartupPhase LifecycleTracker::startup_phase() const noexcept {
  return phase_.load(std::memory_order_acquire);
}

void LifecycleTracker::RecordSubsystemTransition(const char* transition) noexcept {
  if (!transition) {
    return;
  }
  CopyFixed(last_transition_, sizeof(last_transition_), transition);
}

const char* LifecycleTracker::last_transition() const noexcept {
  return last_transition_;
}

bool LifecycleTracker::RecordExit(ExitClassification classification) noexcept {
  if (classification == ExitClassification::kUnknown) {
    return false;
  }
  ExitClassification current = exit_.load(std::memory_order_acquire);
  for (;;) {
    // First failure wins over later normal exits or equal-severity secondary failures.
    if (IsFailureExit(current)) {
      if (!IsFailureExit(classification)) {
        return false;
      }
      if (ClassificationSeverity(classification) <= ClassificationSeverity(current)) {
        return false;
      }
    } else if (current != ExitClassification::kUnknown && !IsFailureExit(classification)) {
      // Preserve the first normal exit reason (e.g. launcher_quit before OnShutdown).
      return false;
    }
    if (exit_.compare_exchange_weak(current, classification, std::memory_order_acq_rel,
                                    std::memory_order_acquire)) {
      return true;
    }
  }
}

ExitClassification LifecycleTracker::exit_classification() const noexcept {
  return exit_.load(std::memory_order_acquire);
}

void LifecycleTracker::RecordStartupFailure(StartupPhase phase, std::string_view reason) noexcept {
  SetStartupPhase(phase);
  RecordExit(ExitClassification::kHandledStartupFailure);
  if (!failure_summary_set_.exchange(true, std::memory_order_acq_rel)) {
    CopyFixed(failure_summary_, sizeof(failure_summary_), reason);
  }
}

const char* LifecycleTracker::failure_summary() const noexcept {
  return failure_summary_;
}

LifecycleTracker& GlobalLifecycle() noexcept {
  static LifecycleTracker instance;
  return instance;
}

}  // namespace crackdown

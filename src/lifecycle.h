#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace crackdown {

enum class StartupPhase : uint32_t {
  kProcessInit = 0,
  kPathConfig,
  kLoggingInit,
  kSettingsLoad,
  kGameDataValidation,
  kGuestSelection,
  kRuntimeFingerprintCheck,
  kGraphicsInit,
  kAudioInit,
  kLauncherUi,
  kRuntimeSetup,
  kGuestExecution,
  kRunning,
  kShutdown,
};

enum class ExitClassification : uint32_t {
  kUnknown = 0,
  kLauncherQuit,
  kInGameQuit,
  kWindowClose,
  kNormalGuestExit,
  kSettingsRelaunch,
  kGuestBuildSwitch,
  kUpdaterRestart,
  kHandledStartupFailure,
  kTerminalRuntimeFailure,
  kTerminalGpuFailure,
  kUnhandledNativeException,
  kUnexpectedTermination,
};

const char* StartupPhaseName(StartupPhase phase) noexcept;
const char* ExitClassificationName(ExitClassification classification) noexcept;

bool IsNormalExit(ExitClassification classification) noexcept;
bool IsFailureExit(ExitClassification classification) noexcept;

// Policy: preserves logs for Detailed logging ON, handed-off relaunches, crash reports,
// failures, and unknown exit states; allows cleanup only on explicit normal exits with Detailed OFF.
bool ShouldPreserveSessionLog(ExitClassification classification, bool detailed_logging,
                              bool has_crash_report, bool handed_off) noexcept;

// Only unhandled native exceptions with real exception context produce a minidump.
bool ShouldWriteMinidump(ExitClassification classification) noexcept;

class LifecycleTracker {
 public:
  void Reset() noexcept;

  void SetStartupPhase(StartupPhase phase) noexcept;
  StartupPhase startup_phase() const noexcept;

  void RecordSubsystemTransition(const char* transition) noexcept;
  const char* last_transition() const noexcept;

  // Records an exit classification while preserving first-terminal-failure priority.
  // Returns true if this call updated the classification.
  bool RecordExit(ExitClassification classification) noexcept;
  ExitClassification exit_classification() const noexcept;

  // Records a handled startup failure with phase and actionable reason.
  void RecordStartupFailure(StartupPhase phase, std::string_view reason) noexcept;
  const char* failure_summary() const noexcept;

 private:
  static void CopyFixed(char* dst, size_t dst_size, std::string_view src) noexcept;

  std::atomic<StartupPhase> phase_{StartupPhase::kProcessInit};
  std::atomic<ExitClassification> exit_{ExitClassification::kUnknown};
  std::atomic<bool> failure_summary_set_{false};
  char last_transition_[96]{};
  char failure_summary_[256]{};
};

LifecycleTracker& GlobalLifecycle() noexcept;

}  // namespace crackdown

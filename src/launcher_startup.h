#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "graphics_adapters.h"

namespace crackdown {

enum class StartupStage : uint32_t {
  kProcessStart = 0,
  kSettingsReady,
  kWindowCreated,
  kHardwareDiscoveryStarted,
  kHardwareDiscoveryCompleted,
  kRendererInitStarted,
  kRendererInitCompleted,
  kLauncherInitialized,
  kAssetsReady,
  kFirstFrameSubmitted,
  kFirstFramePresented,
  kWindowRevealed,
  kLauncherInteractive,
  kContentVerificationCompleted,
  kStartupFailure,
  kCount
};

inline constexpr const char* StartupStageName(StartupStage stage) noexcept {
  switch (stage) {
    case StartupStage::kProcessStart:
      return "process_start";
    case StartupStage::kSettingsReady:
      return "settings_ready";
    case StartupStage::kWindowCreated:
      return "window_created";
    case StartupStage::kHardwareDiscoveryStarted:
      return "hardware_discovery_started";
    case StartupStage::kHardwareDiscoveryCompleted:
      return "hardware_discovery_completed";
    case StartupStage::kRendererInitStarted:
      return "renderer_init_started";
    case StartupStage::kRendererInitCompleted:
      return "renderer_init_completed";
    case StartupStage::kLauncherInitialized:
      return "launcher_initialized";
    case StartupStage::kAssetsReady:
      return "assets_ready";
    case StartupStage::kFirstFrameSubmitted:
      return "first_frame_submitted";
    case StartupStage::kFirstFramePresented:
      return "first_frame_presented";
    case StartupStage::kWindowRevealed:
      return "window_revealed";
    case StartupStage::kLauncherInteractive:
      return "launcher_interactive";
    case StartupStage::kContentVerificationCompleted:
      return "content_verification_completed";
    case StartupStage::kStartupFailure:
      return "startup_failure";
    case StartupStage::kCount:
      break;
  }
  return "unknown";
}

struct StartupStageRecord {
  bool reached = false;
  int64_t elapsed_ms = 0;
};

class StartupStageTracker {
 public:
  void Start(int64_t now_ns) {
    start_ns_ = now_ns;
    records_ = {};
    last_ok_ = StartupStage::kProcessStart;
    failed_stage_.reset();
    failure_reason_.clear();
    Mark(StartupStage::kProcessStart, now_ns);
  }

  void Mark(StartupStage stage, int64_t now_ns) {
    const size_t idx = static_cast<size_t>(stage);
    if (idx >= records_.size()) {
      return;
    }
    const int64_t elapsed_ms = now_ns >= start_ns_ ? (now_ns - start_ns_) / 1'000'000 : 0;
    records_[idx] = {true, elapsed_ms};
    if (stage != StartupStage::kStartupFailure) {
      last_ok_ = stage;
    }
  }

  void Fail(StartupStage stage, int64_t now_ns, std::string_view reason) {
    failed_stage_ = stage;
    failure_reason_ = std::string(reason);
    Mark(StartupStage::kStartupFailure, now_ns);
  }

  StartupStage last_successful_stage() const { return last_ok_; }
  std::optional<StartupStage> failed_stage() const { return failed_stage_; }
  const std::string& failure_reason() const { return failure_reason_; }
  StartupStageRecord Record(StartupStage stage) const {
    const size_t idx = static_cast<size_t>(stage);
    return idx < records_.size() ? records_[idx] : StartupStageRecord{};
  }

 private:
  int64_t start_ns_ = 0;
  std::array<StartupStageRecord, static_cast<size_t>(StartupStage::kCount)> records_{};
  StartupStage last_ok_ = StartupStage::kProcessStart;
  std::optional<StartupStage> failed_stage_;
  std::string failure_reason_;
};

enum class WindowRevealState : uint32_t {
  kHidden = 0,
  kFirstFrameSubmitted,
  kFirstFramePresented,
  kRevealed,
  kFailed,
  kCancelled,
};

// Keeps the launcher window hidden/cloaked until the first valid frame completes presentation,
// with a bounded safety timeout so the process never stays invisibly stuck.
class WindowRevealController {
 public:
  static constexpr int64_t kRevealSafetyTimeoutNs = 3'000'000'000;  // 3 s

  void Begin(int64_t now_ns) {
    state_ = WindowRevealState::kHidden;
    started_ns_ = now_ns;
    timed_out_ = false;
  }

  void OnFrameSubmitted() {
    if (state_ == WindowRevealState::kHidden) {
      state_ = WindowRevealState::kFirstFrameSubmitted;
    }
  }

  // Returns true on the transition that should reveal the window.
  bool OnFramePresented() {
    if (state_ == WindowRevealState::kHidden || state_ == WindowRevealState::kFirstFrameSubmitted) {
      state_ = WindowRevealState::kFirstFramePresented;
      state_ = WindowRevealState::kRevealed;
      return true;
    }
    return false;
  }

  // Safety fallback: if presentation never completes within timeout, reveal or fail safely.
  bool CheckTimeout(int64_t now_ns) {
    if (state_ == WindowRevealState::kRevealed || state_ == WindowRevealState::kFailed ||
        state_ == WindowRevealState::kCancelled) {
      return false;
    }
    if (now_ns >= started_ns_ && now_ns - started_ns_ >= kRevealSafetyTimeoutNs) {
      timed_out_ = true;
      state_ = WindowRevealState::kRevealed;
      return true;
    }
    return false;
  }

  void OnFailure() { state_ = WindowRevealState::kFailed; }
  void OnCancel() { state_ = WindowRevealState::kCancelled; }

  WindowRevealState state() const { return state_; }
  bool revealed() const { return state_ == WindowRevealState::kRevealed; }
  bool timed_out() const { return timed_out_; }

 private:
  WindowRevealState state_ = WindowRevealState::kHidden;
  int64_t started_ns_ = 0;
  bool timed_out_ = false;
};

enum class HardwareCacheState : uint32_t {
  kNoDataYet = 0,
  kLoading,
  kValidCached,
  kFresh,
  kRefreshFailed,
  kConfirmedUnavailable,
};

struct HardwareCacheSnapshot {
  HardwareCacheState state = HardwareCacheState::kNoDataYet;
  uint64_t generation = 0;
  std::string backend;
  std::vector<GraphicsAdapter> adapters;
  bool loading = false;
  bool has_valid_data = false;
  std::string error;
};

// Preserves the last known valid GPU adapter list across refreshes, failures, cancellations,
// stale generations, and backend switches.
class HardwareDiscoveryCache {
 public:
  explicit HardwareDiscoveryCache(std::string backend = "d3d12") : backend_(std::move(backend)) {}

  uint64_t BeginRefresh(std::string_view backend = {}) {
    std::lock_guard lock(mutex_);
    if (!backend.empty() && backend != backend_) {
      backend_ = std::string(backend);
      adapters_.clear();
      has_valid_data_ = false;
      state_ = HardwareCacheState::kNoDataYet;
    }
    ++generation_;
    loading_ = true;
    if (!has_valid_data_) {
      state_ = HardwareCacheState::kLoading;
    } else {
      state_ = HardwareCacheState::kValidCached;
    }
    error_.clear();
    return generation_;
  }

  bool PublishResult(uint64_t generation, std::string_view backend, std::vector<GraphicsAdapter> adapters,
                     bool ok, bool cancelled, bool confirmed_unavailable = false, std::string error = {}) {
    std::lock_guard lock(mutex_);
    if (cancelled || generation != generation_ || backend != backend_) {
      return false;
    }
    loading_ = false;
    if (ok && !adapters.empty()) {
      adapters_ = std::move(adapters);
      has_valid_data_ = true;
      state_ = HardwareCacheState::kFresh;
      error_.clear();
      return true;
    }
    if (confirmed_unavailable) {
      adapters_.clear();
      has_valid_data_ = false;
      state_ = HardwareCacheState::kConfirmedUnavailable;
      error_ = std::move(error);
      return true;
    }
    // Preserve last known valid cache on failed or empty enumeration.
    error_ = std::move(error);
    state_ = has_valid_data_ ? HardwareCacheState::kValidCached : HardwareCacheState::kRefreshFailed;
    return false;
  }

  void CancelActive() {
    std::lock_guard lock(mutex_);
    ++generation_;
    loading_ = false;
    if (!has_valid_data_ && state_ == HardwareCacheState::kLoading) {
      state_ = HardwareCacheState::kNoDataYet;
    }
  }

  HardwareCacheSnapshot Snapshot() const {
    std::lock_guard lock(mutex_);
    return {state_, generation_, backend_, adapters_, loading_, has_valid_data_, error_};
  }

 private:
  mutable std::mutex mutex_;
  std::string backend_;
  uint64_t generation_ = 0;
  HardwareCacheState state_ = HardwareCacheState::kNoDataYet;
  std::vector<GraphicsAdapter> adapters_;
  bool loading_ = false;
  bool has_valid_data_ = false;
  std::string error_;
};

struct EffectiveGpuSelection {
  std::string configured;
  std::optional<int> effective_index;
  std::string effective_name;
  bool fallback_active = false;
  bool any_compatible = false;
};

// Distinguishes configured GPU preference from effective fallback GPU without overwriting the saved setting.
inline EffectiveGpuSelection ResolveEffectiveGpu(std::string_view configured,
                                                 const std::vector<GraphicsAdapter>& adapters) {
  EffectiveGpuSelection out;
  out.configured = std::string(configured);
  if (adapters.empty()) {
    return out;
  }
  out.any_compatible = true;
  const std::optional<int> parsed = ParseGraphicsAdapter(configured);
  const std::optional<int> resolved = ResolveGraphicsAdapter(configured, adapters);
  out.effective_index = resolved;
  if (resolved) {
    for (const GraphicsAdapter& a : adapters) {
      if (a.index == *resolved) {
        out.effective_name = a.name;
        break;
      }
    }
    out.fallback_active = parsed.has_value() && *parsed != *resolved;
  }
  return out;
}

enum class StartupOutcome : uint32_t {
  kLauncherReady = 0,
  kLauncherReadyRecoverableGraphics,
  kLauncherFallbackAvailable,
  kIndependentErrorUiRequired,
  kHeadlessErrorReportingRequired,
  kStartupCancelled,
  kFatalStartupFailure,
};

struct StartupRecoveryInput {
  bool cancelled = false;
  bool graphical_session = true;
  bool gpu_plugin_present = true;
  bool renderer_initialized = false;
  bool launcher_fallback_supported = false;
  bool configured_gpu_missing = false;
  bool compatible_gpu_available = false;
  int retries_attempted = 0;
};

class StartupRecoveryStateMachine {
 public:
  static constexpr int kMaxGraphicsInitRetries = 1;

  static StartupOutcome Evaluate(const StartupRecoveryInput& in) {
    if (in.cancelled) {
      return StartupOutcome::kStartupCancelled;
    }
    if (!in.graphical_session) {
      return StartupOutcome::kHeadlessErrorReportingRequired;
    }
    if (in.renderer_initialized) {
      return in.configured_gpu_missing ? StartupOutcome::kLauncherReadyRecoverableGraphics
                                       : StartupOutcome::kLauncherReady;
    }
    if (!in.gpu_plugin_present) {
      return StartupOutcome::kIndependentErrorUiRequired;
    }
    if (in.launcher_fallback_supported) {
      return StartupOutcome::kLauncherFallbackAvailable;
    }
    if (in.retries_attempted >= kMaxGraphicsInitRetries) {
      return StartupOutcome::kIndependentErrorUiRequired;
    }
    return in.compatible_gpu_available ? StartupOutcome::kIndependentErrorUiRequired
                                       : StartupOutcome::kFatalStartupFailure;
  }

  static bool CanRetryGraphicsInit(int retries_attempted, bool gpu_plugin_present, bool compatible_gpu_available) {
    return gpu_plugin_present && compatible_gpu_available && retries_attempted < kMaxGraphicsInitRetries;
  }
};

// Empty when a GPU plugin is configured. Otherwise explains why crackdown.toml did not select one.
inline std::string CheckGpuPluginConfig(std::string_view plugin, const std::filesystem::path& config) {
  if (!plugin.empty()) {
    return {};
  }
  const std::string name = config.empty() ? "crackdown.toml" : config.filename().string();
  std::error_code ec;
  if (config.empty() || !std::filesystem::is_regular_file(config, ec)) {
    return "The configuration file " + name +
           " was not found next to the program, so no graphics plugin was selected. Extract the full port folder again.";
  }
  std::ifstream in(config, std::ios::binary);
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if (text.find("gpu_plugin") == std::string::npos) {
    return name + " does not specify a gpu_plugin entry. Extract the full port folder again.";
  }
  return name + " could not be applied (unreadable or invalid value), so no graphics plugin was selected.";
}

struct StartupErrorContext {
  std::string what_failed;
  std::string backend;
  std::string configured_gpu;
  bool compatible_gpu_found = false;
  bool gpu_plugin_missing = false;
  std::string gpu_plugin_detail;
  std::string redacted_logs_hint;
};

// Formats an actionable startup error report without advising user_data deletion or exposing raw personal paths.
inline std::string FormatStartupErrorReport(const StartupErrorContext& ctx) {
  std::string msg = ctx.what_failed.empty() ? "Crackdown could not initialize graphics." : ctx.what_failed;
  msg += "\n\n";
  if (ctx.gpu_plugin_missing && !ctx.gpu_plugin_detail.empty()) {
    msg += "Cause: " + ctx.gpu_plugin_detail + "\n";
  } else {
    if (!ctx.backend.empty()) {
      msg += "Graphics backend: " + ctx.backend + "\n";
    }
    if (!ctx.configured_gpu.empty()) {
      msg += "Configured GPU: " + ctx.configured_gpu + "\n";
    }
    msg += std::string("Compatible GPU detected: ") + (ctx.compatible_gpu_found ? "Yes" : "No") + "\n";
    if (!ctx.compatible_gpu_found) {
      msg += "Recovery: Ensure a GPU and driver supporting " +
             (ctx.backend.empty() ? std::string("the required graphics API") : ctx.backend) +
             " are installed and enabled.\n";
    } else {
      msg += "Recovery: Check your GPU driver or edit crackdown_graphics_adapter in settings.toml.\n";
    }
  }
  if (!ctx.redacted_logs_hint.empty()) {
    msg += "\nDiagnostic log folder: " + ctx.redacted_logs_hint;
  }
  return msg;
}

}  // namespace crackdown

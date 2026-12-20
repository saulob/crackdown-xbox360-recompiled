#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace crackdown {

enum class DiagnosticCategory : uint32_t {
  kLifecycle = 0,
  kStartup,
  kGpu,
  kAudio,
  kRuntime,
  kCrash,
  kOnline,
};

const char* DiagnosticCategoryName(DiagnosticCategory category) noexcept;

struct DiagnosticEvent {
  uint64_t sequence = 0;
  uint64_t uptime_ms = 0;
  uint32_t thread_id = 0;
  DiagnosticCategory category = DiagnosticCategory::kRuntime;
  char message[160]{};
};

// Fixed-capacity lock-free ring buffer of meaningful runtime/GPU events.
// Allocation-free and safe to read during crash reporting or after GPU device loss.
class DiagnosticHistory {
 public:
  static constexpr size_t kCapacity = 64;

  void Record(DiagnosticCategory category, const char* message) noexcept;
  size_t Snapshot(DiagnosticEvent* out, size_t max_count) const noexcept;
  uint64_t TotalRecorded() const noexcept;
  void Clear() noexcept;

 private:
  struct Slot {
    std::atomic<uint64_t> sequence{0};
    uint64_t uptime_ms = 0;
    uint32_t thread_id = 0;
    DiagnosticCategory category = DiagnosticCategory::kRuntime;
    char message[160]{};
  };

  std::array<Slot, kCapacity> slots_{};
  std::atomic<uint64_t> next_sequence_{1};
};

DiagnosticHistory& GlobalDiagnosticHistory() noexcept;
void RecordDiagnosticEvent(DiagnosticCategory category, const char* message) noexcept;
// Sets the last subsystem transition and adds the event, both whatever the log level is.
void RecordStartupStep(const char* transition, const char* message) noexcept;
void RecordGpuTimelineEvent(const char* message) noexcept;

struct GpuFailureSummary {
  bool recorded = false;
  char backend[16]{};
  char operation[48]{};
  char site[96]{};
  int32_t error_code = 0;
  int32_t device_removed_reason = 0;
  char details[256]{};
};

// Claims first-fault ownership for GPU device loss diagnostics and marks lifecycle state.
// Returns true only for the first terminal GPU failure recorded in this process.
bool RecordGpuDeviceLossDiagnostic(const char* backend, const char* operation, const char* site,
                                   int32_t error_code, int32_t device_removed_reason,
                                   const char* details = nullptr) noexcept;
GpuFailureSummary LastGpuFailureSummary() noexcept;
void ResetGpuFailureSummaryForTest() noexcept;

// A runtime fatal logs its reason just before it aborts; the crash report repeats that line.
// Call from the thread that logged it, one at a time.
void RecordCriticalLogLine(std::string_view text) noexcept;
// "[thread name] message" of the last recorded line, or empty.
const char* LastCriticalLogLine() noexcept;

struct SessionHardwareSummary {
  std::string session_id;
  std::string parent_session_id;
  std::string port_version;
  std::string code_revision;
  std::string build_config;
  std::string architecture;
  std::string guest_variant;
  std::string sdk_version;
  std::string runtime_fingerprint;
  std::string requested_renderer;
  std::string effective_renderer;
  std::string requested_adapter;
  std::string gpu_model;
  std::string gpu_driver_version;
  uint32_t gpu_vendor_id = 0;
  uint32_t gpu_device_id = 0;
  uint64_t gpu_dedicated_vram_bytes = 0;
  uint64_t gpu_available_vram_bytes = 0;
  std::string cpu_model;
  int logical_cpus = 0;
  std::string os_version;
  uint64_t physical_mem_available_bytes = 0;
  uint64_t physical_mem_total_bytes = 0;
  std::string graphics_config;
  std::string audio_config;
  bool detailed_logging = true;
};

// Formats once-per-session identification and hardware lines with sensitive paths redacted.
std::vector<std::string> FormatSessionHeader(const SessionHardwareSummary& summary);

}  // namespace crackdown

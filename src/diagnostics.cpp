#include "diagnostics.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <pthread.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

#include "lifecycle.h"
#include "privacy.h"
#include "system_info.h"

namespace crackdown {
namespace {

uint32_t CurrentHostThreadId() noexcept {
#if defined(_WIN32)
  return static_cast<uint32_t>(GetCurrentThreadId());
#else
  return static_cast<uint32_t>(syscall(SYS_gettid));
#endif
}

void CopySanitized(char* dst, size_t dst_size, const char* src) noexcept {
  if (!dst || dst_size == 0) {
    return;
  }
  size_t i = 0;
  if (src) {
    for (; i + 1 < dst_size && src[i] != '\0'; ++i) {
      const char c = src[i];
      dst[i] = (c == '\r' || c == '\n') ? ' ' : c;
    }
  }
  dst[i] = '\0';
}

std::string FormatMiB(uint64_t bytes) {
  const unsigned long long mib = bytes / (1024ull * 1024ull);
  return std::to_string(mib) + " MiB";
}

std::string Hex4(uint32_t value) {
  char buf[16];
  std::snprintf(buf, sizeof(buf), "0x%04X", value);
  return buf;
}

// Two slots, so a crash on another thread never reads the one being written.
char g_critical_lines[2][384]{};
std::atomic<int> g_critical_published{-1};

void CurrentThreadName(char* out, size_t size) noexcept {
  out[0] = '\0';
#if defined(_WIN32)
  wchar_t* wide = nullptr;
  if (SUCCEEDED(GetThreadDescription(GetCurrentThread(), &wide)) && wide != nullptr) {
    if (WideCharToMultiByte(CP_UTF8, 0, wide, -1, out, static_cast<int>(size), nullptr, nullptr) == 0) {
      out[0] = '\0';
    }
    LocalFree(wide);
  }
#else
  if (pthread_getname_np(pthread_self(), out, size) != 0) {
    out[0] = '\0';
  }
#endif
}

std::atomic<bool> g_gpu_failure_claimed{false};
std::atomic<bool> g_gpu_failure_ready{false};
GpuFailureSummary g_gpu_failure{};

}  // namespace

const char* DiagnosticCategoryName(DiagnosticCategory category) noexcept {
  switch (category) {
    case DiagnosticCategory::kLifecycle:
      return "lifecycle";
    case DiagnosticCategory::kStartup:
      return "startup";
    case DiagnosticCategory::kGpu:
      return "gpu";
    case DiagnosticCategory::kAudio:
      return "audio";
    case DiagnosticCategory::kRuntime:
      return "runtime";
    case DiagnosticCategory::kCrash:
      return "crash";
    case DiagnosticCategory::kOnline:
      return "online";
  }
  return "runtime";
}

void DiagnosticHistory::Record(DiagnosticCategory category, const char* message) noexcept {
  if (!message || *message == '\0') {
    return;
  }
  const uint64_t seq = next_sequence_.fetch_add(1, std::memory_order_relaxed);
  Slot& slot = slots_[(seq - 1) % kCapacity];
  // Publish odd/zero sentinel while writing so concurrent readers skip torn entries.
  slot.sequence.store(0, std::memory_order_release);
  slot.uptime_ms = ProcessUptimeMs();
  slot.thread_id = CurrentHostThreadId();
  slot.category = category;
  CopySanitized(slot.message, sizeof(slot.message), message);
  slot.sequence.store(seq, std::memory_order_release);
}

size_t DiagnosticHistory::Snapshot(DiagnosticEvent* out, size_t max_count) const noexcept {
  if (!out || max_count == 0) {
    return 0;
  }
  DiagnosticEvent temp[kCapacity]{};
  size_t count = 0;
  for (size_t i = 0; i < kCapacity; ++i) {
    const Slot& slot = slots_[i];
    const uint64_t seq1 = slot.sequence.load(std::memory_order_acquire);
    if (seq1 == 0) {
      continue;
    }
    DiagnosticEvent ev{};
    ev.sequence = seq1;
    ev.uptime_ms = slot.uptime_ms;
    ev.thread_id = slot.thread_id;
    ev.category = slot.category;
    CopySanitized(ev.message, sizeof(ev.message), slot.message);
    const uint64_t seq2 = slot.sequence.load(std::memory_order_acquire);
    if (seq1 == seq2) {
      temp[count++] = ev;
    }
  }
  std::sort(temp, temp + count,
            [](const DiagnosticEvent& a, const DiagnosticEvent& b) { return a.sequence < b.sequence; });
  const size_t start = count > max_count ? count - max_count : 0;
  const size_t copied = count - start;
  for (size_t i = 0; i < copied; ++i) {
    out[i] = temp[start + i];
  }
  return copied;
}

uint64_t DiagnosticHistory::TotalRecorded() const noexcept {
  const uint64_t next = next_sequence_.load(std::memory_order_acquire);
  return next > 0 ? next - 1 : 0;
}

void DiagnosticHistory::Clear() noexcept {
  for (Slot& slot : slots_) {
    slot.sequence.store(0, std::memory_order_release);
  }
  next_sequence_.store(1, std::memory_order_release);
}

DiagnosticHistory& GlobalDiagnosticHistory() noexcept {
  static DiagnosticHistory instance;
  return instance;
}

void RecordDiagnosticEvent(DiagnosticCategory category, const char* message) noexcept {
  GlobalDiagnosticHistory().Record(category, message);
}

void RecordStartupStep(const char* transition, const char* message) noexcept {
  GlobalLifecycle().RecordSubsystemTransition(transition);
  GlobalDiagnosticHistory().Record(DiagnosticCategory::kStartup, message);
}

void RecordGpuTimelineEvent(const char* message) noexcept {
  GlobalDiagnosticHistory().Record(DiagnosticCategory::kGpu, message);
}

bool RecordGpuDeviceLossDiagnostic(const char* backend, const char* operation, const char* site,
                                   int32_t error_code, int32_t device_removed_reason,
                                   const char* details) noexcept {
  if (g_gpu_failure_claimed.exchange(true, std::memory_order_acq_rel)) {
    return false;
  }
  g_gpu_failure.recorded = true;
  CopySanitized(g_gpu_failure.backend, sizeof(g_gpu_failure.backend), backend ? backend : "unknown");
  CopySanitized(g_gpu_failure.operation, sizeof(g_gpu_failure.operation),
                operation ? operation : "unknown");
  CopySanitized(g_gpu_failure.site, sizeof(g_gpu_failure.site), site ? site : "unknown");
  g_gpu_failure.error_code = error_code;
  g_gpu_failure.device_removed_reason = device_removed_reason;
  CopySanitized(g_gpu_failure.details, sizeof(g_gpu_failure.details), details ? details : "");
  g_gpu_failure_ready.store(true, std::memory_order_release);

  GlobalLifecycle().RecordExit(ExitClassification::kTerminalGpuFailure);
  GlobalLifecycle().RecordSubsystemTransition("gpu_device_lost");

  char line[160];
  std::snprintf(line, sizeof(line), "Device lost: %s %s (%s) code=0x%08X reason=0x%08X",
                g_gpu_failure.backend, g_gpu_failure.operation, g_gpu_failure.site,
                static_cast<unsigned>(error_code), static_cast<unsigned>(device_removed_reason));
  RecordGpuTimelineEvent(line);
  return true;
}

GpuFailureSummary LastGpuFailureSummary() noexcept {
  if (!g_gpu_failure_ready.load(std::memory_order_acquire)) {
    return {};
  }
  return g_gpu_failure;
}

void ResetGpuFailureSummaryForTest() noexcept {
  g_gpu_failure_ready.store(false, std::memory_order_release);
  g_gpu_failure = {};
  g_gpu_failure_claimed.store(false, std::memory_order_release);
}

void RecordCriticalLogLine(std::string_view text) noexcept {
  const int slot = g_critical_published.load(std::memory_order_relaxed) == 0 ? 1 : 0;
  char thread[64];
  CurrentThreadName(thread, sizeof(thread));
  char line[sizeof(g_critical_lines[0])];
  std::snprintf(line, sizeof(line), "[%s] %.*s", thread[0] != '\0' ? thread : "unnamed thread",
                static_cast<int>(std::min(text.size(), sizeof(line))), text.data());
  CopySanitized(g_critical_lines[slot], sizeof(g_critical_lines[slot]), line);
  g_critical_published.store(slot, std::memory_order_release);
}

const char* LastCriticalLogLine() noexcept {
  const int slot = g_critical_published.load(std::memory_order_acquire);
  return slot < 0 ? "" : g_critical_lines[slot];
}

std::vector<std::string> FormatSessionHeader(const SessionHardwareSummary& s) {
  std::vector<std::string> lines;

  std::string session = "Session: id=" + (s.session_id.empty() ? std::string("unknown") : s.session_id);
  if (!s.parent_session_id.empty()) {
    session += " | parent=" + s.parent_session_id;
  }
  session += std::string(" | detailed_logging=") + (s.detailed_logging ? "ON" : "OFF");
  lines.push_back(std::move(session));

  std::string build = "Build: Crackdown " + s.port_version + " (" + s.build_config + ", " +
                      s.architecture + ") | code=" + (s.code_revision.empty() ? std::string("unknown") : s.code_revision) +
                      " | guest=" + s.guest_variant +
                      " | ReXGlue SDK " + s.sdk_version +
                      " | runtime_fingerprint=" + s.runtime_fingerprint;
  lines.push_back(std::move(build));

  std::string renderer = "Renderer: " + (s.effective_renderer.empty() ? std::string("unknown") : s.effective_renderer);
  if (!s.requested_renderer.empty() && s.requested_renderer != s.effective_renderer) {
    renderer += " (requested: " + s.requested_renderer + ")";
  }
  if (!s.requested_adapter.empty()) {
    renderer += " | requested_adapter=" + s.requested_adapter;
  }
  lines.push_back(std::move(renderer));

  std::string gpu = "Hardware GPU: " + (s.gpu_model.empty() ? std::string("unknown") : s.gpu_model);
  if (s.gpu_vendor_id != 0 || s.gpu_device_id != 0) {
    gpu += " (vendor " + Hex4(s.gpu_vendor_id) + ", device " + Hex4(s.gpu_device_id) + ")";
  }
  if (!s.gpu_driver_version.empty()) {
    gpu += " | driver=" + s.gpu_driver_version;
  }
  if (s.gpu_dedicated_vram_bytes > 0) {
    gpu += " | vram=" + FormatMiB(s.gpu_dedicated_vram_bytes);
    if (s.gpu_available_vram_bytes > 0) {
      gpu += " (available " + FormatMiB(s.gpu_available_vram_bytes) + ")";
    }
  }
  lines.push_back(std::move(gpu));

  std::string cpu = "Hardware CPU: " + (s.cpu_model.empty() ? std::string("unknown") : s.cpu_model) +
                    " | logical_cpus=" + std::to_string(s.logical_cpus);
  lines.push_back(std::move(cpu));

  std::string os = "Hardware OS: " + (s.os_version.empty() ? std::string("unknown") : s.os_version);
  if (s.physical_mem_total_bytes > 0) {
    os += " | RAM=" + FormatMiB(s.physical_mem_available_bytes) + " available / " +
          FormatMiB(s.physical_mem_total_bytes) + " total";
  }
  lines.push_back(std::move(os));

  if (!s.graphics_config.empty()) {
    lines.push_back("Graphics config: " + RedactSensitiveText(s.graphics_config));
  }
  if (!s.audio_config.empty()) {
    lines.push_back("Audio config: " + RedactSensitiveText(s.audio_config));
  }
  return lines;
}

}  // namespace crackdown

#include "log_filter.h"

#include <algorithm>
#include <cstdint>

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>

#include <rex/logging/logger.h>

#include "diagnostics.h"
#include "settings.h"

namespace crackdown {
namespace {

// Informational lines kept in Minimal mode: the first-line facts a failure report needs.
constexpr std::string_view kEssentialInfo[] = {
    "Crackdown port ",
    "Session:",
    "Build:",
    "Renderer:",
    "Hardware ",
    "Graphics config:",
    "Audio config:",
    "Audio endpoint",
    "Guest build:",
    "Save generation",
    "Save compatibility:",
    "Content: ",
    "Getting Busy:",
    "Free Aim:",
    "Title memory cap:",
    "Startup phase:",
    "Lifecycle:",
    "Minidump:",
    "User data:",
    "Player settings:",
    "Graphics card:",
    "Internal render resolution:",
    "Aspect ratio:",
    "Language:",
    "Frame rate:",
    "Window: ",
    "Window mode: ",
    "DXGI adapter:",
    "Vulkan device:",
    "[ONLINE] ",
    "[XSESSION] ",
    "[XNET] ",
    "[NETPLAY] ",
    "[SIGNIN] ",
    "[XSTORAGE] ",
    "[XFRIENDS] ",
    "[STARTUP] ",
    "Vulkan instance API version",
    "SDL video driver:",
    "Windows crash reporting enabled for current log.",
    "Execution complete",
    "Gameplay: guest main thread starting",
    "Window closing",
    "Title terminated",
    "GRENADE_CHEAT ",
    "UI_DIAG ",
    "NATIVE_UI_HD ",
};

// The runtime's crash reporter writes "system" lines after the fatal one that explains the abort.
void KeepForCrashReport(const rex::log::Message& message) {
  if (message.category == "system") {
    return;
  }
  if (message.level == rex::log::Level::kCritical) {
    RecordCriticalLogLine(message.text);
  } else if (message.level == rex::log::Level::kError && message.category == "gpu") {
    RecordDiagnosticEvent(DiagnosticCategory::kGpu, std::string(message.text).c_str());
  }
}

// The logger calls Write under its sink mutex, so the file sink needs no lock of its own.
class SessionLogSink final : public rex::log::ILogSink {
 public:
  SessionLogSink(std::unique_ptr<rex::log::LogFileSink> file, uint64_t max_bytes)
      : file_(std::move(file)), max_bytes_(max_bytes) {}

  void SetMinimal(bool minimal) { minimal_.store(minimal, std::memory_order_release); }
  bool minimal() const { return minimal_.load(std::memory_order_acquire); }
  const std::filesystem::path& path() const { return file_->GetPath(); }

  void Write(const rex::log::Message& message) override {
    KeepForCrashReport(message);
    if (minimal() && !ShouldLogInMinimalMode(message.level, message.category, message.text)) {
      return;
    }
    if (max_bytes_ != 0) {
      if (written_ >= 2 * max_bytes_ || (written_ >= max_bytes_ && message.level < rex::log::Level::kWarn)) {
        return;
      }
      written_ += message.text.size() + kLineOverhead;
    }
    file_->Write(message);
  }

  void Flush() override { file_->Flush(); }

 private:
  static constexpr uint64_t kLineOverhead = 48;

  std::unique_ptr<rex::log::LogFileSink> file_;
  const uint64_t max_bytes_;
  uint64_t written_ = 0;
  std::atomic<bool> minimal_{false};
};

std::mutex g_mutex;
std::unique_ptr<SessionLogSink> g_sink;
rex::ScopeGuard g_guard;
std::atomic<bool> g_minimal{false};

}  // namespace

bool ShouldLogInMinimalMode(rex::log::Level level, std::string_view category, std::string_view message) {
  if (level >= rex::log::Level::kWarn) {
    return true;
  }
  if (level < rex::log::Level::kInfo) {
    return false;
  }
  if (category == "gpu" && message.starts_with("DXGI adapter:")) {
    return true;
  }
  for (const std::string_view prefix : kEssentialInfo) {
    if (message.starts_with(prefix)) {
      return true;
    }
  }
  return false;
}

bool DetailedLoggingEnabled() {
  return Settings().detailed_logging.Get();
}

bool AttachSessionLog(const std::filesystem::path& file) {
  std::lock_guard<std::mutex> lock(g_mutex);
  if (g_sink) {
    return false;
  }
  rex::log::LineFormat format;
  format.timestamp = rex::log::TimestampStyle::kDateTime;
  format.category = true;
  format.thread = false;
  format.color = false;
  auto opened = rex::log::LogFileSink::Open(file, format);
  if (!opened) {
    return false;
  }
  g_sink = std::make_unique<SessionLogSink>(std::move(*opened),
                                           uint64_t(std::max(0, Settings().log_max_file_size_mb.Get())) * 1024 * 1024);
  g_sink->SetMinimal(g_minimal.load(std::memory_order_acquire));
  g_guard = REX_LOGGER().AddSink(*g_sink);
  return true;
}

void ApplyLogMode(bool detailed) {
  g_minimal.store(!detailed, std::memory_order_release);
  std::lock_guard<std::mutex> lock(g_mutex);
  if (g_sink) {
    g_sink->SetMinimal(!detailed);
  }
}

void ApplyDetailedLogging() {
  ApplyLogMode(DetailedLoggingEnabled());
}

bool MinimalLogFilterInstalled() {
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_sink != nullptr && g_sink->minimal();
}

void DetachSessionLog() {
  std::unique_ptr<SessionLogSink> sink;
  rex::ScopeGuard guard;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    sink = std::move(g_sink);
    guard = std::move(g_guard);
  }
  if (!sink) {
    return;
  }
  sink->Flush();
  guard.Reset();
  sink.reset();
}

std::filesystem::path SessionLogFile() {
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_sink ? g_sink->path() : std::filesystem::path{};
}

}  // namespace crackdown

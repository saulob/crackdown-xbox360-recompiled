// A freeze leaves nothing in the log: Windows only reports "stopped responding" with no stack. This watchdog appends
// the call stack of every thread to the session log when the window stops answering messages or the title stops producing frames, so
// the thread that holds things up and what it waits on can be read afterwards.

#include "hang_watchdog.h"

#include <atomic>
#include <cstdint>

#if defined(_WIN32)
#include <chrono>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
// clang-format off
#include <dbghelp.h>
#include <tlhelp32.h>
// clang-format on

#include <format>
#include <rex/logging/logger.h>

#include "active_log.h"
#include "crash_dump.h"
#include "hang_report.h"
#include "platform.h"
#include "session_log.h"
#include "system_info.h"
#else
#include <chrono>
#include <condition_variable>
#include <ctime>
#include <filesystem>
#include <format>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <rex/logging/logger.h>

#include "active_log.h"
#include "hang_report.h"
#include "session_log.h"
#include "system_info.h"
#include "window_host.h"
#endif

namespace crackdown {
namespace {

std::atomic<uint64_t> g_guest_frames{0};

#if defined(_WIN32)
constexpr DWORD kWindowTimeoutMs = 5000;
constexpr auto kFrameStall = std::chrono::seconds(10);
constexpr auto kPoll = std::chrono::seconds(1);
constexpr int kMaxReports = 3;
constexpr size_t kMaxFrames = 48;

struct ThreadStack {
  DWORD id = 0;
  std::wstring name;
  size_t count = 0;
  DWORD64 frames[kMaxFrames] = {};
};

bool Readable(DWORD64 address) {
  MEMORY_BASIC_INFORMATION info;
  if (VirtualQuery(reinterpret_cast<const void*>(address), &info, sizeof(info)) != sizeof(info)) {
    return false;
  }
  constexpr DWORD kReadable = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ |
                              PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
  return info.State == MEM_COMMIT && (info.Protect & kReadable) && !(info.Protect & PAGE_GUARD) &&
         address + 64 <= reinterpret_cast<DWORD64>(info.BaseAddress) + info.RegionSize;
}

// Unwinds a suspended thread's context into return addresses. Allocation-free: the thread may hold the heap lock.
size_t Unwind(CONTEXT context, DWORD64* frames) {
  size_t count = 0;
  while (count < kMaxFrames && context.Rip != 0) {
    frames[count++] = context.Rip;
    if (!Readable(context.Rsp)) {
      break;
    }
    const DWORD64 rsp = context.Rsp;
    DWORD64 image_base = 0;
    if (PRUNTIME_FUNCTION entry = RtlLookupFunctionEntry(context.Rip, &image_base, nullptr)) {
      void* handler_data = nullptr;
      DWORD64 frame = 0;
      RtlVirtualUnwind(UNW_FLAG_NHANDLER, image_base, context.Rip, entry, &context, &handler_data, &frame, nullptr);
    } else {
      // A leaf function: the return address is on top of the stack.
      context.Rip = *reinterpret_cast<const DWORD64*>(context.Rsp);
      context.Rsp += 8;
    }
    if (context.Rsp <= rsp) {
      break;
    }
  }
  return count;
}

std::vector<ThreadStack> CaptureThreads() {
  std::vector<ThreadStack> stacks;
  HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
  if (snapshot == INVALID_HANDLE_VALUE) {
    return stacks;
  }
  const DWORD process = GetCurrentProcessId();
  const DWORD self = GetCurrentThreadId();
  std::vector<DWORD> ids;
  THREADENTRY32 entry{};
  entry.dwSize = sizeof(entry);
  for (BOOL more = Thread32First(snapshot, &entry); more; more = Thread32Next(snapshot, &entry)) {
    if (entry.th32OwnerProcessID == process && entry.th32ThreadID != self) {
      ids.push_back(entry.th32ThreadID);
    }
  }
  CloseHandle(snapshot);
  stacks.reserve(ids.size());
  for (DWORD id : ids) {
    HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_LIMITED_INFORMATION, FALSE, id);
    if (!thread) {
      continue;
    }
    ThreadStack& stack = stacks.emplace_back();
    stack.id = id;
    PWSTR description = nullptr;
    if (SUCCEEDED(GetThreadDescription(thread, &description)) && description) {
      stack.name = description;
      LocalFree(description);
    }
    if (SuspendThread(thread) != DWORD(-1)) {
      CONTEXT context{};
      context.ContextFlags = CONTEXT_FULL;
      if (GetThreadContext(thread, &context)) {
        stack.count = Unwind(context, stack.frames);
      }
      ResumeThread(thread);
    }
    CloseHandle(thread);
  }
  return stacks;
}

std::string Describe(HANDLE process, DWORD64 address) {
  alignas(SYMBOL_INFOW) uint8_t buffer[sizeof(SYMBOL_INFOW) + 256 * sizeof(wchar_t)] = {};
  auto* symbol = reinterpret_cast<SYMBOL_INFOW*>(buffer);
  symbol->SizeOfStruct = sizeof(SYMBOL_INFOW);
  symbol->MaxNameLen = 255;
  std::string text = std::format("{:016X}", address);
  IMAGEHLP_MODULEW64 module{};
  module.SizeOfStruct = sizeof(module);
  if (SymGetModuleInfoW64(process, address, &module)) {
    text += " " + Utf8(module.ModuleName);
  }
  DWORD64 displacement = 0;
  if (SymFromAddrW(process, address, &displacement, symbol)) {
    text += "!" + Utf8(std::wstring(symbol->Name, symbol->NameLen)) +
            std::format("+0x{:X}", displacement);
  }
  IMAGEHLP_LINEW64 line{};
  line.SizeOfStruct = sizeof(line);
  DWORD column = 0;
  if (SymGetLineFromAddrW64(process, address, &column, &line)) {
    text += std::format(" ({}:{})", Utf8(std::filesystem::path(line.FileName).filename()), line.LineNumber);
  }
  return text;
}

std::atomic<bool> g_reporting{false};

void WriteReport(const std::filesystem::path& log_file, const char* reason, std::vector<std::string> state) {
  if (g_reporting.exchange(true)) {
    return;
  }
  const auto started = std::chrono::steady_clock::now();
  const std::vector<ThreadStack> stacks = CaptureThreads();
  AcquireDbgHelpLock();
  HANDLE process = GetCurrentProcess();
  SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES);
  static const bool symbols = SymInitializeW(process, nullptr, TRUE) != FALSE;
  if (symbols) {
    SymRefreshModuleList(process);
  }

  HangReport report;
  report.timestamp = std::format("{:%Y-%m-%d %H:%M:%S}", std::chrono::floor<std::chrono::seconds>(
                                                              std::chrono::system_clock::now()));
  report.reason = reason;
  report.guest_frames = g_guest_frames.load();
  report.uptime_ms = GetTickCount64();
  report.session_id = CurrentSessionId();
  report.runtime_fingerprint = RuntimePatchFingerprint();
  report.state = std::move(state);
  for (const ThreadStack& stack : stacks) {
    HangThreadReport& thread = report.threads.emplace_back();
    thread.id = stack.id;
    thread.name = Utf8(stack.name);
    thread.truncated = stack.count >= kMaxFrames;
    for (size_t i = 0; i < stack.count; ++i) {
      thread.frames.push_back(symbols ? Describe(process, stack.frames[i]) : std::format("{:016X}", stack.frames[i]));
    }
  }
  ReleaseDbgHelpLock();
  report.outcome = "no recovery attempted; the process was left running";
  const bool written = AppendToLogFile(log_file, FormatHangReport(report));
  g_reporting.store(false);
  // The logger can be the thing that is blocked; its line is only a pointer to the block already on disk.
  REXLOG_ERROR("[HANG] {}: report {} ({} ms)", reason, written ? "appended to the session log" : "NOT written",
               std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count());
}

void Watch(HWND window, std::filesystem::path log_file) {
  int window_reports = 0;
  int stall_reports = 0;
  uint64_t last_frames = g_guest_frames.load();
  auto frames_changed = std::chrono::steady_clock::now();
  bool window_hung = false;
  bool frames_stalled = false;
  while (window_reports < kMaxReports || stall_reports < kMaxReports) {
    std::this_thread::sleep_for(kPoll);
    if (!IsWindow(window)) {
      return;
    }
    DWORD_PTR result = 0;
    const bool answered =
        SendMessageTimeoutW(window, WM_NULL, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, kWindowTimeoutMs, &result) != 0;
    if (!answered && !window_hung && window_reports < kMaxReports) {
      WriteReport(log_file, "the window stopped answering messages for 5 s",
                  {std::format("window_answers=false foreground={} iconic={}", GetForegroundWindow() == window,
                               IsIconic(window) != FALSE)});
      ++window_reports;
    }
    window_hung = !answered;

    const auto now = std::chrono::steady_clock::now();
    const uint64_t frames = g_guest_frames.load();
    // A minimized or background window may legitimately stop the title.
    if (frames != last_frames || IsIconic(window) || GetForegroundWindow() != window) {
      last_frames = frames;
      frames_changed = now;
      frames_stalled = false;
    } else if (frames > 0 && !frames_stalled && stall_reports < kMaxReports && now - frames_changed >= kFrameStall) {
      frames_stalled = true;
      WriteReport(log_file, "the title produced no frame for 10 s",
                  {std::format("window_answers={} frames_unchanged_ms={}", answered,
                               std::chrono::duration_cast<std::chrono::milliseconds>(now - frames_changed).count())});
      ++stall_reports;
    }
  }
}
#else
constexpr uint64_t kFrameStallMs = 10000;
constexpr auto kPoll = std::chrono::seconds(1);
constexpr int kMaxReports = 3;

struct Watcher {
  std::mutex mutex;
  std::condition_variable stop_signal;
  bool stop = false;
  std::thread thread;
};

// Never destroyed: an exit() that skips OnShutdown must not destroy a joinable thread or a waited-on condition.
Watcher& GetWatcher() {
  static Watcher* watcher = new Watcher;
  return *watcher;
}

uint64_t MonotonicMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

void WriteStallReport(const std::filesystem::path& log_file, uint64_t unchanged_ms) {
  HangReport report;
  const std::time_t now = std::time(nullptr);
  std::tm utc{};
  gmtime_r(&now, &utc);
  char timestamp[32] = {};
  std::strftime(timestamp, sizeof(timestamp), "%Y-%m-%d %H:%M:%S", &utc);
  report.timestamp = timestamp;
  report.reason = "the title produced no frame for 10 s";
  report.guest_frames = g_guest_frames.load();
  report.uptime_ms = MonotonicMs();
  report.session_id = CurrentSessionId();
  report.runtime_fingerprint = RuntimePatchFingerprint();
  report.state = {std::format("frames_unchanged_ms={}", unchanged_ms), "thread stacks are not captured on this platform"};
  report.outcome = "no recovery attempted; the process was left running";
  const bool written = AppendToLogFile(log_file, FormatHangReport(report));
  REXLOG_ERROR("[HANG] {}: report {}", report.reason, written ? "appended to the session log" : "NOT written");
}

void Watch(std::filesystem::path log_file) {
  FrameStallDetector detector(kFrameStallMs, kMaxReports);
  while (!detector.exhausted()) {
    {
      Watcher& watcher = GetWatcher();
      std::unique_lock lock(watcher.mutex);
      if (watcher.stop_signal.wait_for(lock, kPoll, [&watcher] { return watcher.stop; })) {
        return;
      }
    }
    const uint64_t now = MonotonicMs();
    if (detector.Poll(g_guest_frames.load(), LocalInputAccepted() && !WindowMinimized(), now)) {
      WriteStallReport(log_file, detector.unchanged_ms(now));
    }
  }
}
#endif

}  // namespace

void NoteGuestFrame() {
  g_guest_frames.fetch_add(1, std::memory_order_relaxed);
}

void StartHangWatchdog(void* native_window) {
#if defined(_WIN32)
  if (!native_window) {
    return;
  }
  std::thread(Watch, static_cast<HWND>(native_window), ActiveLogFile()).detach();
#else
  (void)native_window;
  Watcher& watcher = GetWatcher();
  if (watcher.thread.joinable()) {
    return;
  }
  watcher.stop = false;
  watcher.thread = std::thread(Watch, ActiveLogFile());
#endif
}

void StopHangWatchdog() {
#if !defined(_WIN32)
  Watcher& watcher = GetWatcher();
  if (!watcher.thread.joinable()) {
    return;
  }
  {
    std::lock_guard lock(watcher.mutex);
    watcher.stop = true;
  }
  watcher.stop_signal.notify_all();
  watcher.thread.join();
#endif
}

}  // namespace crackdown

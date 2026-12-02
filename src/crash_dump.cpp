#include "crash_dump.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <fstream>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// clang-format off
#include <dbghelp.h>
// clang-format on
#endif

namespace crackdown {
namespace {

std::atomic<bool> g_dbghelp_lock{false};

#if defined(_WIN32)
const char* BaseName(const char* path) {
  if (!path) {
    return "";
  }
  const char* name = path;
  for (const char* p = path; *p != '\0'; ++p) {
    if (*p == '\\' || *p == '/') {
      name = p + 1;
    }
  }
  return name;
}
#endif

#if defined(_WIN32)

constexpr int kMaxDumpAttempts = 16;
constexpr size_t kDumpPathChars = 1024;

using MiniDumpWriteDumpFn = BOOL(WINAPI*)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE,
                                          PMINIDUMP_EXCEPTION_INFORMATION,
                                          PMINIDUMP_USER_STREAM_INFORMATION,
                                          PMINIDUMP_CALLBACK_INFORMATION);

MiniDumpWriteDumpFn g_write_minidump = nullptr;
HANDLE g_dump_thread = nullptr;
HANDLE g_request_event = nullptr;
HANDLE g_done_event = nullptr;
HANDLE g_shutdown_event = nullptr;

std::atomic<bool> g_installed{false};
std::atomic<bool> g_dump_claimed{false};
std::atomic<crash_dump_detail::CustomMinidumpWriter> g_test_writer{nullptr};

// Static buffers owned by the crash dump worker (zero heap allocations during crash handling).
char g_req_log_path[kDumpPathChars]{};
char g_req_session_id[96]{};
void* volatile g_req_exception_pointers = nullptr;
volatile DWORD g_req_thread_id = 0;

char g_dump_path[kDumpPathChars]{};
char g_dump_comment[512]{};
char g_status_buffer[512]{};
volatile LONG g_dump_written = 0;

void CopyText(char* dst, size_t size, const char* src) {
  if (!dst || size == 0) {
    return;
  }
  size_t i = 0;
  if (src) {
    for (; i + 1 < size && src[i] != '\0'; ++i) {
      dst[i] = src[i];
    }
  }
  dst[i] = '\0';
}

bool Utf8ToWide(const char* utf8, wchar_t* wide, size_t wide_chars) {
  if (!utf8 || !*utf8 || !wide || wide_chars == 0) {
    return false;
  }
  int len = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, -1, wide, static_cast<int>(wide_chars));
  if (len <= 0) {
    len = MultiByteToWideChar(CP_ACP, 0, utf8, -1, wide, static_cast<int>(wide_chars));
  }
  return len > 0;
}

HANDLE CreateUniqueDumpFile(const char* log_path, wchar_t* wide_out, size_t wide_chars) {
  for (int attempt = 1; attempt <= kMaxDumpAttempts; ++attempt) {
    if (!CrashDumpPath(log_path, attempt, g_dump_path, sizeof(g_dump_path))) {
      return INVALID_HANDLE_VALUE;
    }
    if (!Utf8ToWide(g_dump_path, wide_out, wide_chars)) {
      return INVALID_HANDLE_VALUE;
    }
    HANDLE file = CreateFileW(wide_out, GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
      return file;
    }
    if (GetLastError() != ERROR_FILE_EXISTS) {
      return INVALID_HANDLE_VALUE;
    }
  }
  return INVALID_HANDLE_VALUE;
}

bool ExecuteMinidumpWrite() {
  if (g_req_log_path[0] == '\0') {
    CopyText(g_status_buffer, sizeof(g_status_buffer), "not written (no session log path)");
    return false;
  }

  auto* custom_writer = g_test_writer.load(std::memory_order_acquire);
  if (custom_writer != nullptr) {
    if (!CrashDumpPath(g_req_log_path, 1, g_dump_path, sizeof(g_dump_path))) {
      CopyText(g_status_buffer, sizeof(g_status_buffer), "not written (invalid dump path)");
      return false;
    }
    uint32_t err = 0;
    if (custom_writer(g_dump_path, static_cast<uint32_t>(g_req_thread_id), g_req_exception_pointers, &err)) {
      std::snprintf(g_status_buffer, sizeof(g_status_buffer), "%s (next to session log)", BaseName(g_dump_path));
      return true;
    }
    std::snprintf(g_status_buffer, sizeof(g_status_buffer), "%s failed (error 0x%08X)", BaseName(g_dump_path),
                  static_cast<unsigned>(err));
    return false;
  }

  if (!g_write_minidump) {
    CopyText(g_status_buffer, sizeof(g_status_buffer), "not written (dbghelp unavailable)");
    return false;
  }

  wchar_t wide_dump_path[kDumpPathChars]{};
  HANDLE file = CreateUniqueDumpFile(g_req_log_path, wide_dump_path, kDumpPathChars);
  if (file == INVALID_HANDLE_VALUE) {
    CopyText(g_status_buffer, sizeof(g_status_buffer), "not written (could not create dump file)");
    return false;
  }

  auto* exc_ptrs = static_cast<EXCEPTION_POINTERS*>(g_req_exception_pointers);
  const DWORD exc_code = (exc_ptrs && exc_ptrs->ExceptionRecord) ? exc_ptrs->ExceptionRecord->ExceptionCode : 0u;
  std::snprintf(g_dump_comment, sizeof(g_dump_comment),
                "Crackdown Recompiled crash dump | session=%s | pid=%lu | thread=%lu | exception=0x%08lX | log=%s",
                g_req_session_id[0] ? g_req_session_id : "unknown",
                static_cast<unsigned long>(GetCurrentProcessId()),
                static_cast<unsigned long>(g_req_thread_id),
                static_cast<unsigned long>(exc_code),
                BaseName(g_req_log_path));

  MINIDUMP_USER_STREAM stream{};
  stream.Type = CommentStreamA;
  stream.BufferSize = static_cast<ULONG>(std::strlen(g_dump_comment) + 1);
  stream.Buffer = g_dump_comment;
  MINIDUMP_USER_STREAM_INFORMATION streams{1, &stream};

  MINIDUMP_EXCEPTION_INFORMATION exc_info{};
  exc_info.ThreadId = g_req_thread_id;
  exc_info.ExceptionPointers = exc_ptrs;
  exc_info.ClientPointers = FALSE;

  // Conservative minidump: threads, stacks, unloaded modules, TEB/PEB thread data, and small
  // indirectly referenced memory without capturing full process RAM or game assets.
  const MINIDUMP_TYPE dump_type = static_cast<MINIDUMP_TYPE>(
      MiniDumpNormal | MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules |
      MiniDumpWithProcessThreadData | MiniDumpWithIndirectlyReferencedMemory);

  const bool locked = TryAcquireDbgHelpLock(2000);
  const BOOL ok = g_write_minidump(GetCurrentProcess(), GetCurrentProcessId(), file, dump_type,
                                   exc_ptrs ? &exc_info : nullptr, &streams, nullptr);
  const DWORD error = ok ? 0u : GetLastError();
  if (locked) {
    ReleaseDbgHelpLock();
  }
  CloseHandle(file);

  if (ok) {
    std::snprintf(g_status_buffer, sizeof(g_status_buffer), "%s (next to session log)", BaseName(g_dump_path));
    return true;
  }

  DeleteFileW(wide_dump_path);
  std::snprintf(g_status_buffer, sizeof(g_status_buffer), "%s failed (error 0x%08lX)", BaseName(g_dump_path),
                static_cast<unsigned long>(error));
  return false;
}

DWORD WINAPI CrashDumpThreadMain(LPVOID) {
  HANDLE handles[2] = {g_shutdown_event, g_request_event};
  for (;;) {
    const DWORD wait = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
    if (wait == WAIT_OBJECT_0) {
      return 0;
    }
    if (wait == WAIT_OBJECT_0 + 1) {
      const bool ok = ExecuteMinidumpWrite();
      InterlockedExchange(&g_dump_written, ok ? 1 : 0);
      SetEvent(g_done_event);
    } else {
      return 0;
    }
  }
}

#endif

}  // namespace

bool CrashDumpPath(const char* log_path, int attempt, char* out, size_t size) {
  if (!log_path || !*log_path || !out || size == 0 || attempt < 1) {
    return false;
  }
  const char* dot = std::strrchr(log_path, '.');
  const char* bslash = std::strrchr(log_path, '\\');
  const char* fslash = std::strrchr(log_path, '/');
  const char* slash = (fslash && (!bslash || fslash > bslash)) ? fslash : bslash;
  if (!dot || (slash && dot < slash)) {
    return false;
  }
  const size_t stem_len = static_cast<size_t>(dot - log_path);
  if (stem_len == 0) {
    return false;
  }
  const int written = attempt >= 2
                          ? std::snprintf(out, size, "%.*s_%d.dmp", static_cast<int>(stem_len), log_path, attempt)
                          : std::snprintf(out, size, "%.*s.dmp", static_cast<int>(stem_len), log_path);
  return written > 0 && static_cast<size_t>(written) < size;
}

bool ValidateMinidumpHeader(const std::filesystem::path& path) {
  std::error_code ec;
  if (!std::filesystem::is_regular_file(path, ec) || ec) {
    return false;
  }
  const auto sz = std::filesystem::file_size(path, ec);
  if (ec || sz < 32) {
    return false;
  }
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    return false;
  }
  char magic[4]{};
  in.read(magic, 4);
  return in.gcount() == 4 && magic[0] == 'M' && magic[1] == 'D' && magic[2] == 'M' && magic[3] == 'P';
}

void AcquireDbgHelpLock() noexcept {
  while (g_dbghelp_lock.exchange(true, std::memory_order_acquire)) {
#if defined(_WIN32)
    Sleep(1);
#endif
  }
}

bool TryAcquireDbgHelpLock(uint32_t max_wait_ms) noexcept {
  uint32_t waited = 0;
  while (g_dbghelp_lock.exchange(true, std::memory_order_acquire)) {
    if (waited >= max_wait_ms) {
      return false;
    }
#if defined(_WIN32)
    Sleep(5);
#endif
    waited += 5;
  }
  return true;
}

void ReleaseDbgHelpLock() noexcept {
  g_dbghelp_lock.store(false, std::memory_order_release);
}

bool InstallCrashDumpSupport() {
#if defined(_WIN32)
  if (g_installed.load(std::memory_order_acquire)) {
    return g_dump_thread != nullptr;
  }
  if (!g_write_minidump) {
    const HMODULE dbghelp = LoadLibraryExW(L"dbghelp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    g_write_minidump =
        dbghelp ? reinterpret_cast<MiniDumpWriteDumpFn>(reinterpret_cast<void*>(
                      GetProcAddress(dbghelp, "MiniDumpWriteDump")))
                : nullptr;
  }
  if (!g_write_minidump) {
    return false;
  }
  g_request_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  g_done_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  g_shutdown_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  if (!g_request_event || !g_done_event || !g_shutdown_event) {
    ShutdownCrashDumpSupport();
    return false;
  }
  g_dump_thread = CreateThread(nullptr, 256 * 1024, CrashDumpThreadMain, nullptr,
                               STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
  if (!g_dump_thread) {
    ShutdownCrashDumpSupport();
    return false;
  }
  g_installed.store(true, std::memory_order_release);
  return true;
#else
  return false;
#endif
}

bool CrashDumpSupportInstalled() {
#if defined(_WIN32)
  return g_installed.load(std::memory_order_acquire) && g_dump_thread != nullptr;
#else
  return false;
#endif
}

void ShutdownCrashDumpSupport() {
#if defined(_WIN32)
  g_installed.store(false, std::memory_order_release);
  if (g_shutdown_event) {
    SetEvent(g_shutdown_event);
  }
  if (g_dump_thread) {
    WaitForSingleObject(g_dump_thread, 2000);
    CloseHandle(g_dump_thread);
    g_dump_thread = nullptr;
  }
  if (g_request_event) {
    CloseHandle(g_request_event);
    g_request_event = nullptr;
  }
  if (g_done_event) {
    CloseHandle(g_done_event);
    g_done_event = nullptr;
  }
  if (g_shutdown_event) {
    CloseHandle(g_shutdown_event);
    g_shutdown_event = nullptr;
  }
#endif
}

bool WriteCrashMinidump(const char* utf8_log_path, const char* session_id, void* exception_pointers,
                        uint32_t faulting_thread_id, char* status_out, size_t status_size,
                        uint32_t timeout_ms) {
#if defined(_WIN32)
  if (!exception_pointers) {
    if (status_out && status_size > 0) {
      CopyText(status_out, status_size, "not written (no native exception context)");
    }
    return false;
  }
  if (!g_dump_thread || !g_request_event || !g_done_event) {
    if (status_out && status_size > 0) {
      CopyText(status_out, status_size, "not written (crash dump thread not initialized)");
    }
    return false;
  }
  if (g_dump_claimed.exchange(true, std::memory_order_acq_rel)) {
    if (status_out && status_size > 0) {
      CopyText(status_out, status_size, "skipped (duplicate crash dump prevented)");
    }
    return false;
  }

  CopyText(g_req_log_path, sizeof(g_req_log_path), utf8_log_path);
  CopyText(g_req_session_id, sizeof(g_req_session_id), session_id);
  g_req_exception_pointers = exception_pointers;
  g_req_thread_id = static_cast<DWORD>(faulting_thread_id);
  g_status_buffer[0] = '\0';
  InterlockedExchange(&g_dump_written, 0);
  ResetEvent(g_done_event);
  SetEvent(g_request_event);

  const DWORD wait = WaitForSingleObject(g_done_event, static_cast<DWORD>(timeout_ms));
  if (wait != WAIT_OBJECT_0) {
    if (status_out && status_size > 0) {
      std::snprintf(status_out, status_size, "timed out after %u ms", static_cast<unsigned>(timeout_ms));
    }
    return false;
  }
  if (status_out && status_size > 0) {
    CopyText(status_out, status_size, g_status_buffer);
  }
  return g_dump_written != 0;
#else
  (void)utf8_log_path;
  (void)session_id;
  (void)exception_pointers;
  (void)faulting_thread_id;
  (void)timeout_ms;
  if (status_out && status_size > 0) {
    std::snprintf(status_out, status_size, "not supported on this platform");
  }
  return false;
#endif
}

namespace crash_dump_detail {

void SetMinidumpWriterForTest(CustomMinidumpWriter writer) {
#if defined(_WIN32)
  g_test_writer.store(writer, std::memory_order_release);
#else
  (void)writer;
#endif
}

void ResetCrashDumpStateForTest() {
#if defined(_WIN32)
  g_dump_claimed.store(false, std::memory_order_release);
  g_test_writer.store(nullptr, std::memory_order_release);
#endif
}

}  // namespace crash_dump_detail

}  // namespace crackdown

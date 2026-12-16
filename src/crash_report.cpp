#include "crash_report.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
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
#include <io.h>

#include <csignal>
#else
#include <fcntl.h>
#include <signal.h>
#include <sys/syscall.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>
#endif

#include "build_revision.h"
#include "crash_dump.h"
#include "lifecycle.h"
#include "system_info.h"

#if defined(CRACKDOWN_PORT_VERSION)
#define CRACKDOWN_CRASH_GAME_VERSION CRACKDOWN_PORT_VERSION
#else
#define CRACKDOWN_CRASH_GAME_VERSION "unknown"
#endif

namespace crackdown {
namespace {

constexpr int kSeparatorWidth = 60;
constexpr char kHexDigits[] = "0123456789ABCDEF";

char g_session_id[96]{};
char g_build_config[32]{};
char g_renderer[64]{};
std::atomic<CrashGuestContextProvider> g_guest_provider{nullptr};
std::atomic<CrashGuestFunctionResolver> g_function_resolver{nullptr};

void CopyFixedText(char* dst, size_t size, const char* src) {
  if (!dst || size == 0) {
    return;
  }
  size_t i = 0;
  if (src) {
    for (; i + 1 < size && src[i] != '\0'; ++i) {
      const char c = src[i];
      dst[i] = (c == '\r' || c == '\n') ? ' ' : c;
    }
  }
  dst[i] = '\0';
}

constexpr size_t kReportBufferBytes = 24576;
constexpr size_t kLogPathChars = 1024;
constexpr const char* kGameVersion = CRACKDOWN_CRASH_GAME_VERSION;

#if defined(_WIN32)
constexpr const char* kArchitecture =
#if defined(_M_ARM64)
    "arm64";
#elif defined(_M_X64)
    "x86-64";
#elif defined(_M_IX86)
    "x86";
#else
    "unknown";
#endif

wchar_t g_log_path[kLogPathChars]{};
char g_utf8_log_path[kLogPathChars]{};
char g_report_buffer[kReportBufferBytes]{};
char g_minidump_status[512]{};
char g_minidump_line[640]{};
CrashReport g_report;
volatile LONG g_filter_installed = 0;
volatile LONG g_abort_installed = 0;
_crt_signal_t g_previous_abort = SIG_DFL;
#else
constexpr const char* kArchitecture =
#if defined(__aarch64__)
    "arm64";
#elif defined(__x86_64__)
    "x86-64";
#else
    "unknown";
#endif
constexpr int kFatalSignals[] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT};

char g_log_path[kLogPathChars]{};
char g_report_buffer[kReportBufferBytes]{};
CrashReport g_report;
volatile int g_filter_installed = 0;
uint64_t g_process_start_ms = 0;
alignas(16) char g_signal_stack[1 << 16];
#endif

#if defined(_WIN32)
using CrashGuard = volatile LONG;
#else
using CrashGuard = volatile int;
#endif

CrashGuard g_crash_write = 0;

class CrashWriter {
 public:
  CrashWriter(char* buffer, size_t size) : buffer_(buffer), size_(size) {}

  void Char(char value) {
    if (used_ + 1 < size_) {
      buffer_[used_] = value;
      ++used_;
    }
  }

  void Text(const char* text) {
    if (!text) {
      return;
    }
    while (*text != '\0') {
      Char(*text++);
    }
  }

  void Hex(uint64_t value, int digits) {
    Char('0');
    Char('x');
    for (int digit = digits - 1; digit >= 0; --digit) {
      Char(kHexDigits[(value >> (digit * 4)) & 0xF]);
    }
  }

  void Dec(uint64_t value) {
    char digits[20];
    int count = 0;
    do {
      digits[count++] = char('0' + value % 10);
      value /= 10;
    } while (value != 0);
    while (count > 0) {
      Char(digits[--count]);
    }
  }

  void DecPadded(uint64_t value, int width) {
    char digits[20];
    int count = 0;
    do {
      digits[count++] = char('0' + value % 10);
      value /= 10;
    } while (value != 0);
    for (int pad = count; pad < width; ++pad) {
      Char('0');
    }
    while (count > 0) {
      Char(digits[--count]);
    }
  }

  size_t Finish() {
    if (size_ > 0) {
      buffer_[used_] = '\0';
    }
    return used_;
  }

 private:
  char* buffer_;
  size_t size_;
  size_t used_ = 0;
};

void Prefix(CrashWriter& writer, const CrashReport& report) {
  writer.Char('[');
  writer.DecPadded(report.time.year, 4);
  writer.Char('-');
  writer.DecPadded(report.time.month, 2);
  writer.Char('-');
  writer.DecPadded(report.time.day, 2);
  writer.Char(' ');
  writer.DecPadded(report.time.hour, 2);
  writer.Char(':');
  writer.DecPadded(report.time.minute, 2);
  writer.Char(':');
  writer.DecPadded(report.time.second, 2);
  writer.Char('.');
  writer.DecPadded(report.time.millis, 3);
  writer.Text("] [error] [core] [t");
  writer.Dec(report.thread_id);
  writer.Text("] ");
}

void Separator(CrashWriter& writer, const CrashReport& report) {
  Prefix(writer, report);
  for (int i = 0; i < kSeparatorWidth; ++i) {
    writer.Char('=');
  }
  writer.Char('\n');
}

uint64_t ModuleOffset(uint64_t address, uint64_t base) {
  return address >= base ? address - base : 0;
}

uint32_t BoundedParameters(const CrashReport& report) {
  return report.parameter_count < kCrashReportMaxParameters
             ? report.parameter_count
             : static_cast<uint32_t>(kCrashReportMaxParameters);
}

const char* AccessKind(const CrashReport& report) {
  if (report.code != 0xC0000005u || report.parameter_count < 1) {
    return nullptr;
  }
  switch (report.parameters[0]) {
    case 0:
      return "read";
    case 1:
      return "write";
    case 8:
      return "execute";
    default:
      return nullptr;
  }
}

#if defined(_WIN32)
void NarrowModuleName(char* out, size_t size, const wchar_t* name) {
  if (WideCharToMultiByte(CP_UTF8, 0, name, -1, out, static_cast<int>(size), nullptr, nullptr) > 0) {
    return;
  }
  size_t i = 0;
  while (name[i] != L'\0' && i + 1 < size) {
    out[i] = name[i] < 0x80 ? char(name[i]) : '?';
    ++i;
  }
  out[i] = '\0';
}

void FillModule(CrashModuleRef& module, const void* address) {
  HMODULE handle = nullptr;
  if (address == nullptr ||
      !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          static_cast<LPCWSTR>(address), &handle) ||
      handle == nullptr) {
    return;
  }
  wchar_t path[MAX_PATH] = L"";
  const DWORD length = GetModuleFileNameW(handle, path, MAX_PATH);
  const wchar_t* name = path;
  for (DWORD i = 0; i < length; ++i) {
    if (path[i] == L'\\' || path[i] == L'/') {
      name = path + i + 1;
    }
  }
  module.known = true;
  module.base = reinterpret_cast<uint64_t>(handle);
  NarrowModuleName(module.name, sizeof(module.name), name);
}

void FillContext(CrashReport& report, const CONTEXT* context) {
  if (context == nullptr) {
    return;
  }
#if defined(_M_X64)
  report.has_context = true;
  report.instruction_pointer = context->Rip;
  report.stack_pointer = context->Rsp;
  report.frame_pointer = context->Rbp;
#elif defined(_M_IX86)
  report.has_context = true;
  report.instruction_pointer = context->Eip;
  report.stack_pointer = context->Esp;
  report.frame_pointer = context->Ebp;
#elif defined(_M_ARM64)
  report.has_context = true;
  report.instruction_pointer = context->Pc;
  report.stack_pointer = context->Sp;
  report.frame_pointer = context->Fp;
#endif
}

void FillFrames(CrashReport& report) {
  void* addresses[kCrashReportMaxFrames] = {};
  const USHORT count = RtlCaptureStackBackTrace(0, kCrashReportMaxFrames, addresses, nullptr);
  report.frame_count = count < kCrashReportMaxFrames ? count : static_cast<uint32_t>(kCrashReportMaxFrames);
  const CrashGuestFunctionResolver resolver = g_function_resolver.load(std::memory_order_acquire);
  for (uint32_t i = 0; i < report.frame_count; ++i) {
    report.frames[i].address = reinterpret_cast<uint64_t>(addresses[i]);
    FillModule(report.frames[i].module, addresses[i]);
    if (resolver) {
      report.frames[i].guest_function = resolver(report.frames[i].address);
    }
  }
}

// Names the exact executable without a PDB: its link timestamp and image size match the shipped file.
void FillExecutableIdentity(CrashReport& report) {
  const auto* image = reinterpret_cast<const uint8_t*>(GetModuleHandleW(nullptr));
  if (!image) {
    return;
  }
  const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(image);
  if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
    return;
  }
  const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(image + dos->e_lfanew);
  if (nt->Signature != IMAGE_NT_SIGNATURE) {
    return;
  }
  report.executable_timestamp = nt->FileHeader.TimeDateStamp;
  report.executable_image_size = nt->OptionalHeader.SizeOfImage;
}

void FillBuildFields(CrashReport& report) {
  report.architecture = kArchitecture;
  report.game_version = kGameVersion;
  report.code_revision = CRACKDOWN_BUILD_REVISION;
  report.runtime_fingerprint = RuntimePatchFingerprint();
  report.critical_line = LastCriticalLogLine();
  if (g_build_config[0] != '\0') {
    report.build_config = g_build_config;
  }
  if (g_session_id[0] != '\0') {
    report.session_id = g_session_id;
  }
  if (g_renderer[0] != '\0') {
    report.renderer = g_renderer;
  }
  report.startup_phase = StartupPhaseName(GlobalLifecycle().startup_phase());
  const char* transition = GlobalLifecycle().last_transition();
  if (transition && transition[0] != '\0') {
    report.last_transition = transition;
  }
  report.uptime_ms = ProcessUptimeMs();
  FillExecutableIdentity(report);
}

void AppendRawToLog(const char* data, size_t length) {
  if (g_log_path[0] == L'\0' || !data || length == 0) {
    return;
  }
  const HANDLE file = CreateFileW(g_log_path, FILE_APPEND_DATA,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    return;
  }
  size_t offset = 0;
  while (offset < length) {
    const size_t remaining = length - offset;
    const DWORD chunk = static_cast<DWORD>(remaining < (1u << 20) ? remaining : (1u << 20));
    DWORD written = 0;
    if (!WriteFile(file, data + offset, chunk, &written, nullptr) || written == 0) {
      break;
    }
    offset += written;
  }
  FlushFileBuffers(file);
  CloseHandle(file);
}

void FillReport(CrashReport& report, const EXCEPTION_POINTERS* info) {
  const EXCEPTION_RECORD& record = *info->ExceptionRecord;
  SYSTEMTIME now{};
  GetLocalTime(&now);
  report.time = {now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond, now.wMilliseconds};
  report.code = record.ExceptionCode;
  report.flags = record.ExceptionFlags;
  report.address = reinterpret_cast<uint64_t>(record.ExceptionAddress);
  report.parameter_count = record.NumberParameters < kCrashReportMaxParameters
                               ? record.NumberParameters
                               : static_cast<uint32_t>(kCrashReportMaxParameters);
  for (uint32_t i = 0; i < report.parameter_count; ++i) {
    report.parameters[i] = record.ExceptionInformation[i];
  }
  report.thread_id = GetCurrentThreadId();
  report.process_id = GetCurrentProcessId();
  FillBuildFields(report);
  FillModule(report.faulting_module, record.ExceptionAddress);
  FillContext(report, info->ContextRecord);
  FillFrames(report);

  if (auto* provider = g_guest_provider.load(std::memory_order_acquire)) {
    const uint64_t fault_addr = (record.ExceptionCode == 0xC0000005u && record.NumberParameters >= 2)
                                    ? static_cast<uint64_t>(record.ExceptionInformation[1])
                                    : 0ull;
    provider(report.instruction_pointer, fault_addr, &report.guest);
  }

  report.event_count = static_cast<uint32_t>(
      GlobalDiagnosticHistory().Snapshot(report.events, kCrashReportMaxEvents));
}

void WriteReportAndDump(EXCEPTION_POINTERS* info) {
  g_report = CrashReport{};
  FillReport(g_report, info);
  const size_t length = FormatCrashReport(g_report, g_report_buffer, sizeof(g_report_buffer));
  AppendRawToLog(g_report_buffer, length);

  g_minidump_status[0] = '\0';
  WriteCrashMinidump(g_utf8_log_path, g_session_id, info, g_report.thread_id, g_minidump_status,
                     sizeof(g_minidump_status));
  if (g_minidump_status[0] != '\0') {
    CrashWriter writer(g_minidump_line, sizeof(g_minidump_line));
    Prefix(writer, g_report);
    writer.Text("Minidump: ");
    writer.Text(g_minidump_status);
    writer.Char('\n');
    const size_t line_len = writer.Finish();
    AppendRawToLog(g_minidump_line, line_len);
  }
}

LONG WINAPI HandleUnhandledException(EXCEPTION_POINTERS* info) {
  if (!crash_detail::EnterCrashWrite()) {
    return EXCEPTION_CONTINUE_SEARCH;
  }
  GlobalLifecycle().RecordExit(ExitClassification::kUnhandledNativeException);
  if (g_log_path[0] != L'\0' && info != nullptr && info->ExceptionRecord != nullptr) {
    WriteReportAndDump(info);
  }
  const DWORD code =
      (info != nullptr && info->ExceptionRecord != nullptr) ? info->ExceptionRecord->ExceptionCode : 1u;
  TerminateProcess(GetCurrentProcess(), code);
  return EXCEPTION_EXECUTE_HANDLER;
}

constexpr uint32_t kStatusFatalAppExit = 0x40000015u;

void FillAbortReport(CrashReport& report) {
  SYSTEMTIME now{};
  GetLocalTime(&now);
  report.time = {now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond, now.wMilliseconds};
  report.runtime_abort = true;
  report.code = kStatusFatalAppExit;
  report.thread_id = GetCurrentThreadId();
  report.process_id = GetCurrentProcessId();
  FillBuildFields(report);
  FillFrames(report);
  if (auto* provider = g_guest_provider.load(std::memory_order_acquire)) {
    provider(0, 0, &report.guest);
  }
  report.event_count = static_cast<uint32_t>(
      GlobalDiagnosticHistory().Snapshot(report.events, kCrashReportMaxEvents));
}

void WriteAbortReportAndDump() {
  g_report = CrashReport{};
  FillAbortReport(g_report);
  AppendRawToLog(g_report_buffer, FormatCrashReport(g_report, g_report_buffer, sizeof(g_report_buffer)));
  g_minidump_status[0] = '\0';
  WriteCrashMinidump(g_utf8_log_path, g_session_id, nullptr, g_report.thread_id, g_minidump_status,
                     sizeof(g_minidump_status));
  if (g_minidump_status[0] != '\0') {
    CrashWriter writer(g_minidump_line, sizeof(g_minidump_line));
    Prefix(writer, g_report);
    writer.Text("Minidump: ");
    writer.Text(g_minidump_status);
    writer.Char('\n');
    AppendRawToLog(g_minidump_line, writer.Finish());
  }
}

// A launcher shows the end of the console output, so the reason goes after the runtime's own backtrace. Written to the
// handle: the CRT stream lock may be held by a thread that never releases it.
void EchoCriticalLine() {
  const char* line = LastCriticalLogLine();
  const int descriptor = _fileno(stderr);
  if (line[0] == '\0' || descriptor < 0) {
    return;
  }
  const HANDLE handle = reinterpret_cast<HANDLE>(_get_osfhandle(descriptor));
  if (handle == INVALID_HANDLE_VALUE) {
    return;
  }
  DWORD written = 0;
  constexpr char kLabel[] = "Last critical message: ";
  WriteFile(handle, kLabel, sizeof(kLabel) - 1, &written, nullptr);
  WriteFile(handle, line, static_cast<DWORD>(std::strlen(line)), &written, nullptr);
  WriteFile(handle, "\n", 1, &written, nullptr);
}

void HandleRuntimeAbort(int signal) {
  if (crash_detail::EnterCrashWrite()) {
    GlobalLifecycle().RecordExit(ExitClassification::kTerminalRuntimeFailure);
    if (g_log_path[0] != L'\0') {
      WriteAbortReportAndDump();
    }
  }
  const _crt_signal_t previous = g_previous_abort;
  if (previous != SIG_DFL && previous != SIG_IGN && previous != SIG_ERR) {
    previous(signal);
  }
  EchoCriticalLine();
}

void CacheLogFile(const char* utf8_log_file) {
  g_log_path[0] = L'\0';
  g_utf8_log_path[0] = '\0';
  if (utf8_log_file == nullptr || *utf8_log_file == '\0') {
    return;
  }
  CopyFixedText(g_utf8_log_path, sizeof(g_utf8_log_path), utf8_log_file);
  wchar_t path[kLogPathChars];
  int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8_log_file, -1, path,
                                   static_cast<int>(kLogPathChars));
  if (length <= 0) {
    length = MultiByteToWideChar(CP_ACP, 0, utf8_log_file, -1, path, static_cast<int>(kLogPathChars));
  }
  if (length <= 0) {
    return;
  }
  for (int i = 0; i < length; ++i) {
    g_log_path[i] = path[i];
  }
}
#endif

}  // namespace

void SetCrashSessionContext(const char* session_id, const char* build_config, const char* renderer) {
  CopyFixedText(g_session_id, sizeof(g_session_id), session_id);
  CopyFixedText(g_build_config, sizeof(g_build_config), build_config);
  CopyFixedText(g_renderer, sizeof(g_renderer), renderer);
}

void SetCrashGuestContextProvider(CrashGuestContextProvider provider) {
  g_guest_provider.store(provider, std::memory_order_release);
}

void SetCrashGuestFunctionResolver(CrashGuestFunctionResolver resolver) {
  g_function_resolver.store(resolver, std::memory_order_release);
}

void InstallRuntimeAbortReport() {
#if defined(_WIN32)
  if (InterlockedCompareExchange(&g_abort_installed, 1, 0) != 0) {
    return;
  }
  const _crt_signal_t previous = std::signal(SIGABRT, &HandleRuntimeAbort);
  g_previous_abort = previous == SIG_ERR ? SIG_DFL : previous;
#endif
}

const char* ExceptionCodeName(uint32_t code) {
  switch (code) {
    case 0xC0000005u:
      return "ACCESS_VIOLATION";
    case 0xC0000006u:
      return "IN_PAGE_ERROR";
    case 0xC0000017u:
      return "STATUS_NO_MEMORY";
    case 0xC000001Du:
      return "ILLEGAL_INSTRUCTION";
    case 0xC0000025u:
      return "STATUS_NONCONTINUABLE_EXCEPTION";
    case 0xC0000094u:
      return "INTEGER_DIVIDE_BY_ZERO";
    case 0xC0000095u:
      return "INTEGER_OVERFLOW";
    case 0xC0000096u:
      return "PRIVILEGED_INSTRUCTION";
    case 0xC00000FDu:
      return "STATUS_STACK_OVERFLOW";
    case 0xC000013Au:
      return "STATUS_CONTROL_C_EXIT";
    case 0xC0000374u:
      return "STATUS_HEAP_CORRUPTION";
    case 0xC0000409u:
      return "STATUS_STACK_BUFFER_OVERRUN";
    case 0xE06D7363u:
      return "C++ EXCEPTION";
    default:
      return nullptr;
  }
}

size_t FormatCrashReport(const CrashReport& report, char* buffer, size_t size) {
  CrashWriter writer(buffer, size);
  const uint32_t parameters = BoundedParameters(report);

  Separator(writer, report);
  Prefix(writer, report);
  writer.Text("CRASH REPORT\n");
  Separator(writer, report);

  Prefix(writer, report);
  writer.Text(report.runtime_abort ? "Runtime abort (SIGABRT)\n" : "Windows unhandled exception\n");

  if (report.session_id != nullptr && report.session_id[0] != '\0') {
    Prefix(writer, report);
    writer.Text("Session ID: ");
    writer.Text(report.session_id);
    writer.Char('\n');
  }

  Prefix(writer, report);
  writer.Text("Fault domain: ");
  writer.Text(report.guest.is_guest_fault ? "guest" : "host");
  writer.Char('\n');

  if (report.critical_line != nullptr && report.critical_line[0] != '\0') {
    Prefix(writer, report);
    writer.Text("Last critical message: ");
    writer.Text(report.critical_line);
    writer.Char('\n');
  }

  Prefix(writer, report);
  writer.Text("Exception code: ");
  writer.Hex(report.code, 8);
  if (const char* name = ExceptionCodeName(report.code); name != nullptr) {
    writer.Text(" (");
    writer.Text(name);
    writer.Char(')');
  }
  writer.Char('\n');

  Prefix(writer, report);
  writer.Text("Exception address: ");
  writer.Hex(report.address, 16);
  writer.Char('\n');

  Prefix(writer, report);
  writer.Text("Exception flags: ");
  writer.Hex(report.flags, 8);
  writer.Char('\n');

  Prefix(writer, report);
  writer.Text("Exception parameters: ");
  writer.Dec(parameters);
  writer.Char('\n');
  for (uint32_t i = 0; i < parameters; ++i) {
    Prefix(writer, report);
    writer.Text("  parameter[");
    writer.Dec(i);
    writer.Text("]: ");
    writer.Hex(report.parameters[i], 16);
    writer.Char('\n');
  }

  if (const char* access = AccessKind(report); access != nullptr) {
    Prefix(writer, report);
    writer.Text("Memory access: ");
    writer.Text(access);
    writer.Char('\n');
    if (parameters >= 2) {
      Prefix(writer, report);
      writer.Text("Referenced address: ");
      writer.Hex(report.parameters[1], 16);
      writer.Char('\n');
    }
  }

  Prefix(writer, report);
  writer.Text("Faulting module: ");
  if (report.faulting_module.known && report.faulting_module.name[0] != '\0') {
    writer.Text(report.faulting_module.name);
    writer.Text(" (base ");
    writer.Hex(report.faulting_module.base, 16);
    writer.Text(", offset ");
    writer.Hex(ModuleOffset(report.address, report.faulting_module.base), 16);
    writer.Char(')');
  } else {
    writer.Text("unknown");
  }
  writer.Char('\n');

  Prefix(writer, report);
  writer.Text("Thread ID: ");
  writer.Dec(report.thread_id);
  writer.Char('\n');

  Prefix(writer, report);
  writer.Text("Process ID: ");
  writer.Dec(report.process_id);
  writer.Char('\n');

  if (report.architecture != nullptr) {
    Prefix(writer, report);
    writer.Text("Architecture: ");
    writer.Text(report.architecture);
    writer.Char('\n');
  }
  if (report.game_version != nullptr) {
    Prefix(writer, report);
    writer.Text("Game version: ");
    writer.Text(report.game_version);
    writer.Char('\n');
  }
  if (report.code_revision != nullptr && report.code_revision[0] != '\0') {
    Prefix(writer, report);
    writer.Text("Code revision: ");
    writer.Text(report.code_revision);
    writer.Char('\n');
  }
  if (report.runtime_fingerprint != nullptr && report.runtime_fingerprint[0] != '\0') {
    Prefix(writer, report);
    writer.Text("Runtime fingerprint: ");
    writer.Text(report.runtime_fingerprint);
    writer.Char('\n');
  }
  if (report.executable_timestamp != 0) {
    Prefix(writer, report);
    writer.Text("Executable: timestamp=");
    writer.Hex(report.executable_timestamp, 8);
    writer.Text(" image_size=");
    writer.Hex(report.executable_image_size, 8);
    writer.Char('\n');
  }
  if (report.build_config != nullptr && report.build_config[0] != '\0') {
    Prefix(writer, report);
    writer.Text("Build config: ");
    writer.Text(report.build_config);
    writer.Char('\n');
  }
  if (report.renderer != nullptr && report.renderer[0] != '\0') {
    Prefix(writer, report);
    writer.Text("Active renderer: ");
    writer.Text(report.renderer);
    writer.Char('\n');
  }
  if (report.startup_phase != nullptr && report.startup_phase[0] != '\0') {
    Prefix(writer, report);
    writer.Text("Startup phase: ");
    writer.Text(report.startup_phase);
    writer.Char('\n');
  }
  if (report.last_transition != nullptr && report.last_transition[0] != '\0') {
    Prefix(writer, report);
    writer.Text("Last subsystem transition: ");
    writer.Text(report.last_transition);
    writer.Char('\n');
  }
  if (report.uptime_ms > 0) {
    Prefix(writer, report);
    writer.Text("Process uptime: ");
    writer.Dec(report.uptime_ms);
    writer.Text(" ms\n");
  }

  if (report.has_context) {
    Prefix(writer, report);
    writer.Text("Instruction pointer: ");
    writer.Hex(report.instruction_pointer, 16);
    writer.Char('\n');
    Prefix(writer, report);
    writer.Text("Stack pointer: ");
    writer.Hex(report.stack_pointer, 16);
    writer.Char('\n');
    if (report.frame_pointer != 0) {
      Prefix(writer, report);
      writer.Text("Frame pointer: ");
      writer.Hex(report.frame_pointer, 16);
      writer.Char('\n');
    }
  }

  if (report.guest.valid) {
    Prefix(writer, report);
    writer.Text("Guest PowerPC context: thread=");
    writer.Hex(report.guest.guest_thread_id, 8);
    if (report.guest.guest_function_address != 0) {
      writer.Text(" function=");
      writer.Hex(report.guest.guest_function_address, 8);
    }
    if (report.guest.is_guest_fault) {
      writer.Text(" fault_addr=");
      writer.Hex(report.guest.guest_fault_address, 8);
      if (report.guest.guest_fault_region[0] != '\0') {
        writer.Text(" region=");
        writer.Text(report.guest.guest_fault_region);
      }
    }
    if (report.guest.last_indirect_target != 0) {
      writer.Text(" last_indirect=");
      writer.Hex(report.guest.last_indirect_target, 8);
      // Recompiled code keeps no guest PC; a failed bctrl leaves the target in ctr and its return address in lr.
      if (static_cast<uint32_t>(report.guest.ctr) == report.guest.last_indirect_target && report.guest.lr >= 4) {
        writer.Text(" call_site=");
        writer.Hex(static_cast<uint32_t>(report.guest.lr) - 4, 8);
      }
    }
    writer.Char('\n');

    Prefix(writer, report);
    writer.Text("Guest regs: r1=");
    writer.Hex(report.guest.r1, 8);
    writer.Text(" lr=");
    writer.Hex(report.guest.lr, 8);
    writer.Text(" ctr=");
    writer.Hex(report.guest.ctr, 8);
    writer.Text(" cr=");
    writer.Hex(report.guest.cr, 8);
    writer.Text(" xer=");
    writer.Hex(report.guest.xer, 8);
    writer.Char('\n');

    Prefix(writer, report);
    writer.Text("Guest GPR: r3=");
    writer.Hex(report.guest.r3, 8);
    writer.Text(" r4=");
    writer.Hex(report.guest.r4, 8);
    writer.Text(" r5=");
    writer.Hex(report.guest.r5, 8);
    writer.Text(" r6=");
    writer.Hex(report.guest.r6, 8);
    writer.Text(" r7=");
    writer.Hex(report.guest.r7, 8);
    writer.Text(" r8=");
    writer.Hex(report.guest.r8, 8);
    writer.Text(" r9=");
    writer.Hex(report.guest.r9, 8);
    writer.Text(" r10=");
    writer.Hex(report.guest.r10, 8);
    writer.Text(" r11=");
    writer.Hex(report.guest.r11, 8);
    writer.Text(" r12=");
    writer.Hex(report.guest.r12, 8);
    writer.Char('\n');

    Prefix(writer, report);
    writer.Text("Guest GPR:");
    for (size_t i = 0; i < kCrashGuestNonvolatileGprs; ++i) {
      writer.Text(" r");
      writer.Dec(13 + i);
      writer.Char('=');
      writer.Hex(report.guest.nonvolatile[i], 8);
    }
    writer.Char('\n');
  }

  if (report.frame_count == 0) {
    Prefix(writer, report);
    writer.Text("Stack trace: unavailable\n");
  } else {
    Prefix(writer, report);
    writer.Text("Stack trace: ");
    writer.Dec(report.frame_count);
    writer.Text(" frames\n");
    for (uint32_t i = 0; i < report.frame_count && i < kCrashReportMaxFrames; ++i) {
      const CrashFrame& frame = report.frames[i];
      Prefix(writer, report);
      writer.Text("  #");
      if (i < 10) {
        writer.Char('0');
      }
      writer.Dec(i);
      writer.Char(' ');
      writer.Hex(frame.address, 16);
      if (frame.module.known && frame.module.name[0] != '\0') {
        writer.Char(' ');
        writer.Text(frame.module.name);
        writer.Text(" + ");
        writer.Hex(ModuleOffset(frame.address, frame.module.base), 16);
      } else {
        writer.Text(" [unknown module]");
      }
      if (frame.guest_function != 0) {
        writer.Text(" guest=");
        writer.Hex(frame.guest_function, 8);
      }
      writer.Char('\n');
    }
  }

  if (report.event_count > 0) {
    Prefix(writer, report);
    writer.Text("Recent runtime events: ");
    writer.Dec(report.event_count);
    writer.Char('\n');
    for (uint32_t i = 0; i < report.event_count && i < kCrashReportMaxEvents; ++i) {
      const DiagnosticEvent& ev = report.events[i];
      Prefix(writer, report);
      writer.Text("  [+");
      writer.Dec(ev.uptime_ms);
      writer.Text("ms ");
      writer.Text(DiagnosticCategoryName(ev.category));
      writer.Text(" t");
      writer.Dec(ev.thread_id);
      writer.Text("] ");
      writer.Text(ev.message);
      writer.Char('\n');
    }
  }

  if (report.minidump_status != nullptr && report.minidump_status[0] != '\0') {
    Prefix(writer, report);
    writer.Text("Minidump: ");
    writer.Text(report.minidump_status);
    writer.Char('\n');
  }

  Separator(writer, report);
  return writer.Finish();
}

#if !defined(_WIN32)
uint64_t MonotonicMs() {
  timespec now{};
  clock_gettime(CLOCK_MONOTONIC, &now);
  return uint64_t(now.tv_sec) * 1000 + uint64_t(now.tv_nsec) / 1000000;
}

// Pure-arithmetic UTC breakdown (Howard Hinnant civil-from-days); avoids libc tz mutex in signal handlers.
CrashLogTime UtcTimeFromUnixSeconds(int64_t sec, int millis) {
  int64_t days = sec / 86400;
  int64_t rem = sec % 86400;
  if (rem < 0) {
    rem += 86400;
    --days;
  }
  const int64_t z = days + 719468;
  const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const uint64_t doe = static_cast<uint64_t>(z - era * 146097);
  const uint64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  int64_t y = static_cast<int64_t>(yoe) + era * 400;
  const uint64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const uint64_t mp = (5 * doy + 2) / 153;
  const uint64_t d = doy - (153 * mp + 2) / 5 + 1;
  const uint64_t m = mp < 10 ? mp + 3 : mp - 9;
  y += (m <= 2);
  return {int(y), int(m), int(d), int(rem / 3600), int((rem % 3600) / 60), int(rem % 60), millis};
}

uint32_t CodeForSignal(int signal, int si_code) {
  switch (signal) {
    case SIGSEGV:
      return 0xC0000005u;
    case SIGBUS:
      return 0xC0000006u;
    case SIGILL:
      return 0xC000001Du;
    case SIGFPE:
      return si_code == FPE_INTOVF ? 0xC0000095u : 0xC0000094u;
    default:
      return 0x40000015u;
  }
}

void FillPosixReport(CrashReport& report, int signal, const siginfo_t* info, const void* context) {
  timespec wall{};
  clock_gettime(CLOCK_REALTIME, &wall);
  report.time = UtcTimeFromUnixSeconds(int64_t(wall.tv_sec), int(wall.tv_nsec / 1000000));
  report.runtime_abort = signal == SIGABRT;
  report.code = CodeForSignal(signal, info ? info->si_code : 0);
  report.address = info ? reinterpret_cast<uint64_t>(info->si_addr) : 0;
  report.thread_id = static_cast<uint32_t>(syscall(SYS_gettid));
  report.process_id = static_cast<uint32_t>(getpid());
  report.architecture = kArchitecture;
  report.game_version = kGameVersion;
  report.code_revision = CRACKDOWN_BUILD_REVISION;
  report.runtime_fingerprint = RuntimePatchFingerprint();
  report.critical_line = LastCriticalLogLine();
  report.build_config = g_build_config[0] ? g_build_config : BuildConfigurationName();
  report.session_id = g_session_id[0] ? g_session_id : nullptr;
  report.renderer = g_renderer[0] ? g_renderer : "Vulkan";
  report.startup_phase = StartupPhaseName(GlobalLifecycle().startup_phase());
  const char* transition = GlobalLifecycle().last_transition();
  if (transition && transition[0] != '\0') {
    report.last_transition = transition;
  }
  report.uptime_ms = g_process_start_ms != 0 ? MonotonicMs() - g_process_start_ms : 0;
#if defined(__x86_64__)
  if (const auto* user = static_cast<const ucontext_t*>(context); user != nullptr) {
    const auto& registers = user->uc_mcontext.gregs;
    report.has_context = true;
    report.instruction_pointer = uint64_t(registers[REG_RIP]);
    report.stack_pointer = uint64_t(registers[REG_RSP]);
    report.frame_pointer = uint64_t(registers[REG_RBP]);
    if (signal == SIGSEGV && info != nullptr) {
      const uint64_t error = uint64_t(registers[REG_ERR]);
      report.parameter_count = 2;
      report.parameters[0] = (error & 0x10) != 0 ? 8 : ((error & 0x2) != 0 ? 1 : 0);
      report.parameters[1] = reinterpret_cast<uint64_t>(info->si_addr);
    }
    report.address = report.instruction_pointer;
  }
#else
  (void)context;
#endif
  if (const CrashGuestContextProvider provider = g_guest_provider.load(std::memory_order_acquire);
      provider != nullptr) {
    const uint64_t fault_addr = (report.parameter_count >= 2) ? report.parameters[1] : report.address;
    provider(report.instruction_pointer, fault_addr, &report.guest);
  }
  report.event_count = static_cast<uint32_t>(
      GlobalDiagnosticHistory().Snapshot(report.events, kCrashReportMaxEvents));
}

void WritePosixReport(int signal, const siginfo_t* info, const void* context) {
  g_report = CrashReport{};
  FillPosixReport(g_report, signal, info, context);
  const size_t length = FormatCrashReport(g_report, g_report_buffer, sizeof(g_report_buffer));
  const int file = open(g_log_path, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0644);
  if (length == 0 || file < 0) {
    return;
  }
  size_t offset = 0;
  while (offset < length) {
    const ssize_t written = write(file, g_report_buffer + offset, length - offset);
    if (written <= 0) {
      break;
    }
    offset += size_t(written);
  }
  fsync(file);
  close(file);
}

void HandleFatalSignal(int signal, siginfo_t* info, void* context) {
  if (crash_detail::EnterCrashWrite() && g_log_path[0] != '\0') {
    WritePosixReport(signal, info, context);
  }
  if (const char* line = LastCriticalLogLine(); signal == SIGABRT && line[0] != '\0') {
    constexpr char kLabel[] = "Last critical message: ";
    (void)!write(STDERR_FILENO, kLabel, sizeof(kLabel) - 1);
    (void)!write(STDERR_FILENO, line, strlen(line));
    (void)!write(STDERR_FILENO, "\n", 1);
  }
  sigset_t unblock;
  sigemptyset(&unblock);
  sigaddset(&unblock, signal);
  sigprocmask(SIG_UNBLOCK, &unblock, nullptr);
  raise(signal);
  _exit(128 + (signal & 0x7F));
}
#endif

void InstallCrashReporting(const char* utf8_log_file) {
#if defined(_WIN32)
  CacheLogFile(utf8_log_file);
  if (g_log_path[0] == L'\0') {
    return;
  }
  InstallCrashDumpSupport();
  if (InterlockedCompareExchange(&g_filter_installed, 1, 0) == 0) {
    SetUnhandledExceptionFilter(&HandleUnhandledException);
  }
#else
  CopyFixedText(g_log_path, sizeof(g_log_path), utf8_log_file);
  if (g_log_path[0] == '\0') {
    return;
  }
  if (g_process_start_ms == 0) {
    g_process_start_ms = MonotonicMs();
  }
  if (__atomic_exchange_n(&g_filter_installed, 1, __ATOMIC_ACQ_REL) != 0) {
    return;
  }
  stack_t stack{};
  stack.ss_sp = g_signal_stack;
  stack.ss_size = sizeof(g_signal_stack);
  sigaltstack(&stack, nullptr);
  struct sigaction action {};
  action.sa_sigaction = &HandleFatalSignal;
  action.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESETHAND;
  sigemptyset(&action.sa_mask);
  for (const int signal : kFatalSignals) {
    sigaction(signal, &action, nullptr);
  }
#endif
}

bool CrashReportingInstalled() {
  return g_filter_installed != 0;
}

namespace crash_detail {

bool EnterCrashWrite() {
#if defined(_WIN32)
  return InterlockedExchange(&g_crash_write, 1) == 0;
#else
  return __atomic_exchange_n(&g_crash_write, 1, __ATOMIC_ACQ_REL) == 0;
#endif
}

bool CrashWriteActive() {
  return g_crash_write != 0;
}

void ResetCrashWrite() {
  g_crash_write = 0;
}

}  // namespace crash_detail

}  // namespace crackdown

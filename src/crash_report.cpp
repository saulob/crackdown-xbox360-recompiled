#include "crash_report.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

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

#if defined(_WIN32)
constexpr size_t kReportBufferBytes = 24576;
constexpr size_t kLogPathChars = 1024;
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
constexpr const char* kGameVersion = CRACKDOWN_CRASH_GAME_VERSION;

wchar_t g_log_path[kLogPathChars]{};
char g_utf8_log_path[kLogPathChars]{};
char g_report_buffer[kReportBufferBytes]{};
char g_minidump_status[512]{};
char g_minidump_line[640]{};
CrashReport g_report;
volatile LONG g_filter_installed = 0;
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
  for (uint32_t i = 0; i < report.frame_count; ++i) {
    report.frames[i].address = reinterpret_cast<uint64_t>(addresses[i]);
    FillModule(report.frames[i].module, addresses[i]);
  }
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
  report.architecture = kArchitecture;
  report.game_version = kGameVersion;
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
  writer.Text("Windows unhandled exception\n");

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
  (void)utf8_log_file;
#endif
}

bool CrashReportingInstalled() {
#if defined(_WIN32)
  return g_filter_installed != 0;
#else
  return false;
#endif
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

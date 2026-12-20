// Single-log crash reporting: the CRASH REPORT block layout, the recursion guard, and a child
// process that raises real Windows exceptions to prove the block lands in the current run's log
// while no crash-*.txt or *.dmp appears. Run: crackdown_crash_report_tests

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <thread>

#include "crash_dump.h"
#include "crash_report.h"
#include "diagnostics.h"
#include "lifecycle.h"
#include "test_isolation.h"

#if defined(_WIN32)
#include <windows.h>
#include <shellapi.h>
#else
#include <csignal>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__linux__)
#include <dlfcn.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#endif
#endif

namespace {

int g_failures = 0;
int g_checks = 0;

#define CHECK(cond)                                                 \
  do {                                                              \
    ++g_checks;                                                     \
    if (!(cond)) {                                                  \
      ++g_failures;                                                 \
      std::printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
    }                                                               \
  } while (0)

bool Has(const std::string& text, const char* needle) {
  return text.find(needle) != std::string::npos;
}

constexpr const char* kDeviceLost =
    "D3D12 device lost in FenceWait (CheckSubmissionFence/wait): code=0x887A0005 reason=0x887A0006";

#if defined(_WIN32)
int CountOf(const std::string& text, const char* needle) {
  int count = 0;
  for (size_t at = text.find(needle); at != std::string::npos; at = text.find(needle, at + 1)) {
    ++count;
  }
  return count;
}
#endif

std::string Format(const crackdown::CrashReport& report) {
  char buffer[8192];
  const size_t length = crackdown::FormatCrashReport(report, buffer, sizeof(buffer));
  return std::string(buffer, length);
}

crackdown::CrashReport BaseReport() {
  crackdown::CrashReport report;
  report.time = {2026, 10, 18, 23, 31, 2, 123};
  report.code = 0xC0000374u;
  report.address = 0x00007FF6A1B2C3D4ull;
  report.thread_id = 12345;
  report.process_id = 4321;
  report.architecture = "x86-64";
  report.game_version = "0.4.0";
  report.faulting_module = {"ntdll.dll", 0x00007FF6A1B00000ull, true};
  report.has_context = true;
  report.instruction_pointer = 0x00007FF6A1B2C3D4ull;
  report.stack_pointer = 0x000000A1B2C3D4E0ull;
  report.frame_pointer = 0x000000A1B2C3D500ull;
  return report;
}

void TestCriticalLine() {
  std::printf("the critical line is named, flattened, bounded and printed only when there is one\n");
  CHECK(!Has(Format(BaseReport()), "Last critical message:"));

  crackdown::RecordCriticalLogLine("first line\r\nsecond line");
  const std::string flattened = crackdown::LastCriticalLogLine();
  CHECK(!flattened.empty() && flattened.front() == '[');
  CHECK(Has(flattened, "] first line  second line"));

  crackdown::RecordCriticalLogLine(std::string(4000, 'x'));
  CHECK(std::strlen(crackdown::LastCriticalLogLine()) < 400);

  crackdown::RecordCriticalLogLine("held by a crash writer");
  const char* held = crackdown::LastCriticalLogLine();
  crackdown::RecordCriticalLogLine("logged meanwhile");
  CHECK(Has(held, "held by a crash writer"));
  CHECK(Has(crackdown::LastCriticalLogLine(), "logged meanwhile"));

  crackdown::RecordCriticalLogLine(kDeviceLost);
  crackdown::CrashReport report = BaseReport();
  report.critical_line = crackdown::LastCriticalLogLine();
  const std::string text = Format(report);
  CHECK(Has(text, "Last critical message: ["));
  CHECK(Has(text, kDeviceLost));
}

std::string AccessViolationText(uint64_t kind) {
  crackdown::CrashReport report = BaseReport();
  report.code = 0xC0000005u;
  report.parameter_count = 2;
  report.parameters[0] = kind;
  report.parameters[1] = 0x1234;
  return Format(report);
}

void TestHeapCorruptionBlock() {
  std::printf("crash block formatting for STATUS_HEAP_CORRUPTION\n");
  const std::string text = Format(BaseReport());
  CHECK(Has(text, "============================================================\n"));
  CHECK(Has(text, "CRASH REPORT\n"));
  CHECK(Has(text, "[2026-10-18 23:31:02.123] [error] [core] [t12345] "));
  CHECK(Has(text, "Exception code: 0xC0000374 (STATUS_HEAP_CORRUPTION)"));
  CHECK(Has(text, "Exception address: 0x00007FF6A1B2C3D4"));
  CHECK(Has(text, "Exception flags: 0x00000000"));
  CHECK(Has(text, "Exception parameters: 0"));
  CHECK(Has(text, "Faulting module: ntdll.dll (base 0x00007FF6A1B00000, offset 0x000000000002C3D4)"));
  CHECK(Has(text, "Thread ID: 12345"));
  CHECK(Has(text, "Process ID: 4321"));
  CHECK(Has(text, "Architecture: x86-64"));
  CHECK(Has(text, "Game version: 0.4.0"));
  CHECK(Has(text, "Instruction pointer: 0x00007FF6A1B2C3D4"));
  CHECK(Has(text, "Stack pointer: 0x000000A1B2C3D4E0"));
  CHECK(Has(text, "Frame pointer: 0x000000A1B2C3D500"));
  CHECK(Has(text, "Stack trace: unavailable"));
  CHECK(!Has(text, "parameter["));
}

void TestExceptionCodeNames() {
  std::printf("short exception-code symbol table\n");
  CHECK(std::strcmp(crackdown::ExceptionCodeName(0xC0000374u), "STATUS_HEAP_CORRUPTION") == 0);
  CHECK(std::strcmp(crackdown::ExceptionCodeName(0xC0000005u), "ACCESS_VIOLATION") == 0);
  CHECK(std::strcmp(crackdown::ExceptionCodeName(0xC0000409u), "STATUS_STACK_BUFFER_OVERRUN") == 0);
  CHECK(crackdown::ExceptionCodeName(0xDEADBEEFu) == nullptr);
}

void TestAccessViolations() {
  std::printf("access violation read/write/execute formatting\n");
  CHECK(Has(AccessViolationText(0), "Exception code: 0xC0000005 (ACCESS_VIOLATION)"));
  CHECK(Has(AccessViolationText(0), "Memory access: read"));
  CHECK(Has(AccessViolationText(0), "Referenced address: 0x0000000000001234"));
  CHECK(Has(AccessViolationText(1), "Memory access: write"));
  CHECK(Has(AccessViolationText(8), "Memory access: execute"));
}

void TestModuleOffset() {
  std::printf("module-relative offset calculation\n");
  crackdown::CrashReport report = BaseReport();
  report.address = 0x00007FF6A1B00000ull + 0x1234u;
  CHECK(Has(Format(report), "offset 0x0000000000001234"));
}

void TestUnknownModuleFallback() {
  std::printf("unknown module fallback\n");
  crackdown::CrashReport report = BaseReport();
  report.faulting_module = {};
  report.frames[0] = {0x00007FF6A1B2C3D4ull, {}};
  report.frame_count = 1;
  const std::string text = Format(report);
  CHECK(Has(text, "Faulting module: unknown"));
  CHECK(Has(text, "#00 0x00007FF6A1B2C3D4 [unknown module]"));
}

void TestStackFrames() {
  std::printf("native frames with module-relative offsets\n");
  crackdown::CrashReport report = BaseReport();
  report.frames[0] = {0x00007FF6A1B01234ull, {"crackdown.exe", 0x00007FF6A1B00000ull, true}};
  report.frames[1] = {0x00007FFB12345678ull, {"ntdll.dll", 0x00007FFB12340000ull, true}};
  report.frame_count = 2;
  const std::string text = Format(report);
  CHECK(Has(text, "Stack trace: 2 frames"));
  CHECK(Has(text, "#00 0x00007FF6A1B01234 crackdown.exe + 0x0000000000001234"));
  CHECK(Has(text, "#01 0x00007FFB12345678 ntdll.dll + 0x0000000000005678"));
}

void TestParametersBounded() {
  std::printf("exception parameters are bounded\n");
  crackdown::CrashReport report = BaseReport();
  report.parameter_count = 99;
  for (size_t i = 0; i < crackdown::kCrashReportMaxParameters; ++i) {
    report.parameters[i] = i + 1;
  }
  const std::string text = Format(report);
  CHECK(Has(text, "Exception parameters: 15"));
  CHECK(Has(text, "parameter[14]: 0x000000000000000F"));
  CHECK(!Has(text, "parameter[15]"));
}

void TestGuestAndHostContextFormatting() {
  std::printf("guest PowerPC context is formatted only when valid\n");
  crackdown::CrashReport host_only = BaseReport();
  host_only.guest.valid = false;
  host_only.guest.is_guest_fault = false;
  const std::string host_text = Format(host_only);
  CHECK(Has(host_text, "Fault domain: host"));
  CHECK(!Has(host_text, "Guest PowerPC context:"));
  CHECK(!Has(host_text, "Guest regs:"));

  crackdown::CrashReport guest = BaseReport();
  guest.session_id = "20261127-201500-p4321-abcd";
  guest.renderer = "Direct3D 12";
  guest.startup_phase = "running";
  guest.last_transition = "guest_launch";
  guest.guest.valid = true;
  guest.guest.is_guest_fault = true;
  guest.guest.guest_thread_id = 0x80000004u;
  guest.guest.guest_function_address = 0x82104500u;
  guest.guest.guest_fault_address = 0x70001000u;
  std::snprintf(guest.guest.guest_fault_region, sizeof(guest.guest.guest_fault_region), "guest_stack_range");
  guest.guest.r1 = 0x700F0000u;
  guest.guest.lr = 0x821044F0u;
  guest.guest.ctr = 0x82104500u;
  guest.guest.cr = 0x24000022u;
  guest.guest.xer = 0x20000000u;
  guest.guest.r3 = 0x11111111u;
  const std::string guest_text = Format(guest);
  CHECK(Has(guest_text, "Session ID: 20261127-201500-p4321-abcd"));
  CHECK(Has(guest_text, "Fault domain: guest"));
  CHECK(Has(guest_text, "Active renderer: Direct3D 12"));
  CHECK(Has(guest_text, "Startup phase: running"));
  CHECK(Has(guest_text, "Last subsystem transition: guest_launch"));
  CHECK(Has(guest_text, "Guest PowerPC context: thread=0x80000004 function=0x82104500 fault_addr=0x70001000 region=guest_stack_range"));
  CHECK(Has(guest_text, "Guest regs: r1=0x700F0000 lr=0x821044F0 ctr=0x82104500 cr=0x24000022 xer=0x20000000"));
  CHECK(Has(guest_text, "Guest GPR: r3=0x11111111"));
}

// The runtime's invalid-call fatal names only the target; the call site and each frame's guest function come from here.
void TestRuntimeAbortNamesGuestCallSite() {
  std::printf("a runtime abort names the guest call site, the indirect target and each frame's guest function\n");
  crackdown::CrashReport report = BaseReport();
  report.runtime_abort = true;
  report.code = 0x40000015u;
  report.code_revision = "3371892a6c1d";
  report.runtime_fingerprint = "C910B35B18E6";
  report.executable_timestamp = 0x6B1D485Eu;
  report.executable_image_size = 0x066E5000u;
  report.guest.valid = true;
  report.guest.guest_thread_id = 5;
  report.guest.lr = 0x822ED720u;
  report.guest.ctr = 0x3ECCCCCDu;
  report.guest.last_indirect_target = 0x3ECCCCCDu;
  report.guest.nonvolatile[28 - 13] = 0x4A001230u;
  report.guest.nonvolatile[31 - 13] = 0x7000FF10u;
  report.frames[0] = {0x0000000144237A4Bull, {"crackdown.exe", 0x0000000140000000ull, true}, 0x822ED1D0u};
  report.frames[1] = {0x0000000143459FEEull, {"crackdown.exe", 0x0000000140000000ull, true}, 0x822ED748u};
  report.frames[2] = {0x00007FFB12345678ull, {"rexppc.dll", 0x00007FFB12340000ull, true}};
  report.frame_count = 3;
  const std::string text = Format(report);
  CHECK(Has(text, "Runtime abort (SIGABRT)"));
  CHECK(!Has(text, "Windows unhandled exception"));
  CHECK(Has(text, "Exception code: 0x40000015"));
  CHECK(Has(text, "Code revision: 3371892a6c1d"));
  CHECK(Has(text, "Runtime fingerprint: C910B35B18E6"));
  CHECK(Has(text, "Executable: timestamp=0x6B1D485E image_size=0x066E5000"));
  CHECK(Has(text, "Guest PowerPC context: thread=0x00000005 last_indirect=0x3ECCCCCD call_site=0x822ED71C\n"));
  CHECK(Has(text, "lr=0x822ED720 ctr=0x3ECCCCCD"));
  CHECK(Has(text, " r28=0x4A001230 r29=0x00000000 r30=0x00000000 r31=0x7000FF10"));
  CHECK(Has(text, "#00 0x0000000144237A4B crackdown.exe + 0x0000000004237A4B guest=0x822ED1D0"));
  CHECK(Has(text, "#01 0x0000000143459FEE crackdown.exe + 0x0000000003459FEE guest=0x822ED748"));
  CHECK(Has(text, "#02 0x00007FFB12345678 rexppc.dll + 0x0000000000005678\n"));

  report.guest.ctr = 0x82100000u;
  CHECK(!Has(Format(report), "call_site="));

  crackdown::CrashReport plain = BaseReport();
  const std::string plain_text = Format(plain);
  CHECK(Has(plain_text, "Windows unhandled exception"));
  CHECK(!Has(plain_text, "Executable:"));
  CHECK(!Has(plain_text, "guest="));

  crackdown::CrashReport posix = BaseReport();
  posix.signal_name = "SIGSEGV";
  posix.code = 0xC0000005u;
  const std::string posix_text = Format(posix);
  CHECK(Has(posix_text, "Fatal signal SIGSEGV\n"));
  CHECK(!Has(posix_text, "Windows unhandled exception"));
  CHECK(Has(posix_text, "ACCESS_VIOLATION"));
}

void TestPlatformAndNativeFields() {
  std::printf("platform, signal, memory region, build identity and modules are named when known\n");
  const std::string bare = Format(BaseReport());
  for (const char* absent : {"Platform:", "Signal:", "Memory at that address:", "SDK:", "Guest build:", "Modules:"}) {
    CHECK(!Has(bare, absent));
  }

  crackdown::CrashReport report = BaseReport();
  report.platform = "Linux";
  report.signal_name = "SIGSEGV";
  report.signal_number = 11;
  report.signal_code = 2;
  report.signal_reason = "SEGV_ACCERR, mapping does not allow the access";
  report.sdk_version = "0.15.0";
  report.guest_build = "TU6";
  std::snprintf(report.thread_name, sizeof(report.thread_name), "GPU Commands");
  report.fault_region_checked = true;
  report.fault_region = {true, 0x1000, 0x3000, "r--p", "libstdc++.so.6"};
  report.frames[0] = {0x1560, {"libstdc++.so.6", 0x1000, true}};
  report.frame_count = 1;
  report.frames_scanned = true;
  report.modules[0] = {{"libstdc++.so.6", 0x1000, true}, "00ff"};
  report.modules[1] = {{"librexkernel.so", 0x9000, true}, ""};
  report.module_count = 2;
  const std::string text = Format(report);
  CHECK(Has(text, "Platform: Linux\n"));
  CHECK(Has(text, "Signal: 11 (SIGSEGV), code 2 (SEGV_ACCERR, mapping does not allow the access)\n"));
  CHECK(Has(text, "SDK: ReXGlue 0.15.0\n"));
  CHECK(Has(text, "Guest build: TU6\n"));
  CHECK(Has(text, " (GPU Commands)\n"));
  CHECK(Has(text, "Memory at that address: r--p 0x0000000000001000-0x0000000000003000 libstdc++.so.6\n"));
  CHECK(Has(text, "Stack trace: 1 frames (return addresses found on the stack"));
  CHECK(Has(text, "  libstdc++.so.6 base 0x0000000000001000 build ID 00ff\n"));
  CHECK(Has(text, "  librexkernel.so base 0x0000000000009000 build ID unavailable\n"));

  report.signal_code = -6;
  report.signal_reason = nullptr;
  report.fault_region = {};
  const std::string sent = Format(report);
  CHECK(Has(sent, "Signal: 11 (SIGSEGV), code -6\n"));
  CHECK(Has(sent, "Memory at that address: not mapped\n"));
}

void TestRecursionGuard() {
  std::printf("crash writer recursion guard\n");
  crackdown::crash_detail::ResetCrashWrite();
  CHECK(crackdown::crash_detail::EnterCrashWrite());
  CHECK(crackdown::crash_detail::CrashWriteActive());
  CHECK(!crackdown::crash_detail::EnterCrashWrite());
  crackdown::crash_detail::ResetCrashWrite();
  CHECK(!crackdown::crash_detail::CrashWriteActive());
  CHECK(crackdown::crash_detail::EnterCrashWrite());
  crackdown::crash_detail::ResetCrashWrite();
}

#if defined(_WIN32)

std::wstring SelfPath() {
  wchar_t path[MAX_PATH] = L"";
  GetModuleFileNameW(nullptr, path, MAX_PATH);
  return path;
}

std::string Utf8(const std::wstring& wide) {
  if (wide.empty()) {
    return {};
  }
  const int length = WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), -1, nullptr, 0, nullptr, nullptr);
  std::string utf8(size_t(length), '\0');
  WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), -1, utf8.data(), length, nullptr, nullptr);
  utf8.resize(size_t(length) - 1);
  return utf8;
}

crackdown::test_isolation::IsolatedTempDir TempDir() {
  return crackdown::test_isolation::IsolatedTempDir::Create("crackdown_crash_report_tests");
}

void WriteText(const std::filesystem::path& file, const std::string& text) {
  std::ofstream out(file, std::ios::binary | std::ios::trunc);
  out.write(text.data(), std::streamsize(text.size()));
}

std::string ReadText(const std::filesystem::path& file) {
  std::ifstream in(file, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

bool AnyFile(const std::filesystem::path& dir, const char* prefix, const char* extension) {
  std::error_code ec;
  for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(dir, ec)) {
    if (!entry.is_regular_file()) {
      continue;
    }
    if (entry.path().filename().string().starts_with(prefix) && entry.path().extension() == extension) {
      return true;
    }
  }
  return false;
}

DWORD RunChild(const std::wstring& arguments, const std::filesystem::path& working_dir) {
  crackdown::test_isolation::ClearSessionLogEnvironment();
  std::wstring command = L"\"" + SelfPath() + L"\" " + arguments;
  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION process{};
  const wchar_t* cwd = working_dir.empty() ? nullptr : working_dir.c_str();
  if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, cwd, &startup,
                      &process)) {
    std::printf("  FAIL could not start child (%lu)\n", GetLastError());
    return 0xFFFFFFFFu;
  }
  DWORD exit_code = 0xFFFFFFFFu;
  if (WaitForSingleObject(process.hProcess, 30000) == WAIT_TIMEOUT) {
    TerminateProcess(process.hProcess, exit_code);
    std::printf("  FAIL the child did not exit\n");
  } else {
    GetExitCodeProcess(process.hProcess, &exit_code);
  }
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  return exit_code;
}

std::string g_child_log;

// Stands in for the runtime's own SIGABRT reporter, which must still run after the block.
void EarlierAbortHandler(int) {
  std::ofstream out(g_child_log, std::ios::binary | std::ios::app);
  out << "earlier abort handler ran\n";
}

int RunChildMode(const std::wstring& mode, const std::string& log) {
  SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
  crackdown::InstallCrashReporting(log.c_str());
  crackdown::InstallCrashReporting(log.c_str());
  if (mode == L"abort") {
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    g_child_log = log;
    std::signal(SIGABRT, &EarlierAbortHandler);
    crackdown::InstallRuntimeAbortReport();
    crackdown::InstallRuntimeAbortReport();
    std::abort();
  } else if (mode == L"gpu-thread-abort") {
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    g_child_log = log;
    FILE* redirected = nullptr;
    if (freopen_s(&redirected, (log + ".stderr").c_str(), "wb", stderr) != 0) {
      return 1;
    }
    std::signal(SIGABRT, &EarlierAbortHandler);
    crackdown::InstallRuntimeAbortReport();
    std::thread([] {
      SetThreadDescription(GetCurrentThread(), L"GPU Commands");
      crackdown::RecordCriticalLogLine(kDeviceLost);
      std::abort();
    }).join();
  } else if (mode == L"corruption") {
    RaiseException(0xC0000374u, 0, 0, nullptr);
  } else if (mode == L"access-violation") {
    ULONG_PTR parameters[2] = {1, 0x1234};
    RaiseException(0xC0000005u, 0, 2, parameters);
  } else if (mode == L"exit") {
    std::_Exit(0);
  }
  return 0;
}

void TestInstallOnce() {
  std::printf("crash reporter installs once and repeated install is harmless\n");
  CHECK(!crackdown::CrashReportingInstalled());
  crackdown::InstallCrashReporting("C:\\crackdown_crash_report_tests\\install.log");
  CHECK(crackdown::CrashReportingInstalled());
  crackdown::InstallCrashReporting("C:\\crackdown_crash_report_tests\\install.log");
  CHECK(crackdown::CrashReportingInstalled());
}

void TestRealCrashAppendsToActiveLog() {
  std::printf("a real unhandled exception appends one block to the active log\n");
  auto iso = TempDir();
  CHECK(iso.ok());
  if (!iso.ok()) return;
  const std::filesystem::path dir = iso.path();
  const std::filesystem::path active = iso.ChildPath("crackdown_023.log");
  const std::filesystem::path older = iso.ChildPath("crackdown_022.log");
  WriteText(active, "run started\n");
  WriteText(older, "previous run\n");

  CHECK(RunChild(L"--child corruption \"" + active.wstring() + L"\"", dir) == 0xC0000374u);

  const std::string text = ReadText(active);
  CHECK(Has(text, "run started"));
  CHECK(CountOf(text, "CRASH REPORT") == 1);
  CHECK(Has(text, "Exception code: 0xC0000374 (STATUS_HEAP_CORRUPTION)"));
  CHECK(Has(text, "Exception address: 0x"));
  CHECK(Has(text, "Faulting module:"));
  CHECK(Has(text, "Thread ID:"));
  CHECK(Has(text, "Process ID:"));
  CHECK(Has(text, "Architecture:"));
  CHECK(Has(text, "Instruction pointer: 0x"));
  CHECK(!Has(text, "parameter["));
  CHECK(ReadText(older) == "previous run\n");
  CHECK(!AnyFile(dir, "crash-", ".txt"));
  const std::filesystem::path expected_dmp = iso.ChildPath("crackdown_023.dmp");
  CHECK(crackdown::ValidateMinidumpHeader(expected_dmp));
  CHECK(Has(text, "Minidump: crackdown_023.dmp"));
  CHECK(iso.SafeCleanup());
}

void TestRealAccessViolationBlock() {
  std::printf("a real access violation prints its classification and address\n");
  auto iso = TempDir();
  CHECK(iso.ok());
  if (!iso.ok()) return;
  const std::filesystem::path dir = iso.path();
  const std::filesystem::path log = iso.ChildPath("run_av.log");

  CHECK(RunChild(L"--child access-violation \"" + log.wstring() + L"\"", dir) == 0xC0000005u);

  const std::string text = ReadText(log);
  CHECK(CountOf(text, "CRASH REPORT") == 1);
  CHECK(Has(text, "Exception code: 0xC0000005 (ACCESS_VIOLATION)"));
  CHECK(Has(text, "Exception parameters: 2"));
  CHECK(Has(text, "Memory access: write"));
  CHECK(Has(text, "Referenced address: 0x0000000000001234"));
  CHECK(!AnyFile(dir, "crash-", ".txt"));
  CHECK(crackdown::ValidateMinidumpHeader(iso.ChildPath("run_av.dmp")));
  CHECK(Has(text, "Minidump: run_av.dmp"));
  CHECK(iso.SafeCleanup());
}

void TestRuntimeAbortAppendsBlockThenChains() {
  std::printf("a runtime abort appends one block and a minidump, then runs the earlier SIGABRT handler\n");
  auto iso = TempDir();
  CHECK(iso.ok());
  if (!iso.ok()) return;
  const std::filesystem::path log = iso.ChildPath("crackdown_002.log");
  WriteText(log, "run started\n");

  CHECK(RunChild(L"--child abort \"" + log.wstring() + L"\"", iso.path()) == 3u);

  const std::string text = ReadText(log);
  CHECK(CountOf(text, "CRASH REPORT") == 1);
  CHECK(Has(text, "Runtime abort (SIGABRT)"));
  CHECK(Has(text, "Exception code: 0x40000015"));
  CHECK(Has(text, "Executable: timestamp=0x"));
  CHECK(Has(text, "Code revision: "));
  CHECK(Has(text, "Stack trace: "));
  CHECK(!Has(text, "Guest PowerPC context:"));
  CHECK(crackdown::ValidateMinidumpHeader(iso.ChildPath("crackdown_002.dmp")));
  CHECK(Has(text, "Minidump: crackdown_002.dmp"));
  const size_t block = text.find("CRASH REPORT");
  const size_t earlier = text.find("earlier abort handler ran");
  CHECK(earlier != std::string::npos && block != std::string::npos && earlier > block);
  CHECK(iso.SafeCleanup());
}

void TestGpuThreadAbortNamesTheFailure() {
  std::printf("an abort on the GPU thread reports the fatal line, and repeats it last on stderr\n");
  auto iso = TempDir();
  CHECK(iso.ok());
  if (!iso.ok()) return;
  const std::filesystem::path log = iso.ChildPath("crackdown_003.log");
  WriteText(log, "run started\n");

  CHECK(RunChild(L"--child gpu-thread-abort \"" + log.wstring() + L"\"", iso.path()) == 3u);

  const std::string text = ReadText(log);
  CHECK(CountOf(text, "CRASH REPORT") == 1);
  CHECK(Has(text, "Last critical message: [GPU Commands] D3D12 device lost in FenceWait (CheckSubmissionFence/wait)"));
  CHECK(Has(text, "reason=0x887A0006"));
  CHECK(crackdown::ValidateMinidumpHeader(iso.ChildPath("crackdown_003.dmp")));
  CHECK(Has(ReadText(iso.ChildPath("crackdown_003.log.stderr")), "Last critical message: [GPU Commands] D3D12 device lost"));
  CHECK(iso.SafeCleanup());
}

void TestIntentionalExitHasNoBlock() {
  std::printf("intentional hard exit and normal return leave no crash block\n");
  auto iso = TempDir();
  CHECK(iso.ok());
  if (!iso.ok()) return;
  const std::filesystem::path dir = iso.path();
  const std::filesystem::path hard_exit = iso.ChildPath("hard_exit.log");
  const std::filesystem::path normal = iso.ChildPath("normal_exit.log");
  WriteText(hard_exit, "Window closing, hard-exiting process.\n");

  CHECK(RunChild(L"--child exit \"" + hard_exit.wstring() + L"\"", dir) == 0);
  CHECK(!Has(ReadText(hard_exit), "CRASH REPORT"));
  CHECK(Has(ReadText(hard_exit), "hard-exiting process"));

  CHECK(RunChild(L"--child normal \"" + normal.wstring() + L"\"", dir) == 0);
  CHECK(!Has(ReadText(normal), "CRASH REPORT"));

  CHECK(!AnyFile(dir, "crash-", ".txt"));
  CHECK(!AnyFile(dir, "", ".dmp"));
  CHECK(iso.SafeCleanup());
}

#else

// The children below die on a signal by design; a core dump would land outside the isolated folder.
void DisableCoreDump() {
#if defined(__linux__)
  prctl(PR_SET_DUMPABLE, 0);
  const rlimit none{0, 0};
  setrlimit(RLIMIT_CORE, &none);
#endif
}

#if defined(__linux__) && defined(__x86_64__)
struct ChildResult {
  int status = 0;
  std::string text;
};

// Runs `crash` in a child whose report goes to an isolated log, and requires that nothing else is left there.
ChildResult RunCrashingChild(const char* name, void (*crash)()) {
  ChildResult result;
  auto iso = crackdown::test_isolation::IsolatedTempDir::Create(name, crackdown::test_isolation::RepoRootFromSrcDir());
  CHECK(iso.ok());
  if (!iso.ok()) return result;
  const std::filesystem::path log = iso.ChildPath("session.log");
  const pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    DisableCoreDump();
    if (chdir(log.parent_path().c_str()) != 0) _exit(1);
    crackdown::SetCrashBuildIdentity("0.15.0", "Base");
    crackdown::InstallCrashReporting(log.c_str());
    crash();
    _exit(0);
  }
  if (pid > 0) {
    pid_t done = 0;
    for (int ms = 0; ms < 10000 && done == 0; ms += 10) {
      done = waitpid(pid, &result.status, WNOHANG);
      if (done == 0) usleep(10000);
    }
    if (done == 0) {
      kill(pid, SIGKILL);
      waitpid(pid, &result.status, 0);
    }
    CHECK(done == pid);
    CHECK(!WIFSIGNALED(result.status) || !WCOREDUMP(result.status));
    std::ifstream in(log, std::ios::binary);
    result.text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    int files = 0;
    for ([[maybe_unused]] const auto& entry : std::filesystem::directory_iterator(log.parent_path())) ++files;
    CHECK(files == 1);
  }
  CHECK(iso.SafeCleanup());
  return result;
}

std::string LineWith(const std::string& text, const std::string& part) {
  const size_t at = text.find(part);
  return at == std::string::npos ? std::string() : text.substr(at, text.find('\n', at) - at);
}

// Where the missing std::format vtable slot of issue #39 led: __si_class_type_info's vtable, data inside libstdc++.
void JumpIntoLibstdcxxData() {
  void* library = dlopen("libstdc++.so.6", RTLD_NOW | RTLD_NOLOAD);
  void* table = library ? dlsym(library, "_ZTVN10__cxxabiv120__si_class_type_infoE") : nullptr;
  if (table == nullptr) _exit(1);
  crackdown::GlobalLifecycle().SetStartupPhase(crackdown::StartupPhase::kGuestExecution);
  crackdown::RecordStartupStep("guest_launch", "Launching guest module");
  std::thread([table] {
    prctl(PR_SET_NAME, "Host worker");
    crackdown::RecordDiagnosticEvent(crackdown::DiagnosticCategory::kRuntime, "worker started");
    auto* volatile target = reinterpret_cast<void (*)()>(static_cast<char*>(table) + 16);
    target();
    _exit(1);
  }).join();
}

void JumpToUnmappedAddress() {
  auto* volatile target = reinterpret_cast<void (*)()>(uintptr_t(0x10));
  target();
  _exit(1);
}

void FaultWithoutUsableStack() {
  asm volatile("mov $0x10, %rsp\n\tud2");
}

void TestIssue39Signature() {
  std::printf("a jump into libstdc++ data on a host thread names the module, the caller and the last steps\n");
  const ChildResult child = RunCrashingChild("crackdown_posix_jump_data", &JumpIntoLibstdcxxData);
  const std::string& text = child.text;
  CHECK(WIFSIGNALED(child.status) && WTERMSIG(child.status) == SIGSEGV);
  CHECK(Has(text, "Fatal signal SIGSEGV\n"));
  CHECK(!Has(text, "Windows"));
  CHECK(Has(text, "Platform: Linux\n"));
  CHECK(Has(text, "Signal: 11 (SIGSEGV), code 2 (SEGV_ACCERR"));
  CHECK(Has(text, "Fault domain: host\n"));
  CHECK(Has(text, "Memory access: execute\n"));
  const std::string region = LineWith(text, "Memory at that address: ");
  CHECK(Has(region, ": r") && Has(region, "libstdc++.so") && !Has(region, "xp "));
  CHECK(Has(LineWith(text, "Faulting module: "), "libstdc++.so"));
  CHECK(Has(text, "Startup phase: guest_execution\n"));
  CHECK(Has(text, "Last subsystem transition: guest_launch\n"));
  CHECK(Has(text, "SDK: ReXGlue 0.15.0\n") && Has(text, "Guest build: Base\n"));
  CHECK(Has(LineWith(text, "  #00 "), "libstdc++.so"));
  CHECK(Has(LineWith(text, "  #01 "), "crash_report_tests + 0x"));
  const std::string runtime = LineWith(text, "  libstdc++.so");
  CHECK(Has(runtime, " build ID ") && !Has(runtime, "unavailable"));
  CHECK(Has(text, "] Launching guest module\n"));
  const std::string thread = LineWith(text, "Thread ID: ");
  CHECK(Has(thread, " (Host worker)"));
  const std::string id = thread.substr(11, thread.find(' ', 11) - 11);
  CHECK(text.contains(" t" + id + "] worker started\n"));
  if (g_failures > 0) std::printf("%s\n", text.c_str());
}

void TestReportWithoutModuleOrStack() {
  std::printf("a jump to an unmapped address and an unusable stack still give a complete report\n");
  const ChildResult jump = RunCrashingChild("crackdown_posix_jump_null", &JumpToUnmappedAddress);
  CHECK(WIFSIGNALED(jump.status) && WTERMSIG(jump.status) == SIGSEGV);
  CHECK(Has(jump.text, "code 1 (SEGV_MAPERR"));
  CHECK(Has(jump.text, "Memory access: execute\n"));
  CHECK(Has(jump.text, "Memory at that address: not mapped\n"));
  CHECK(Has(jump.text, "Faulting module: unknown\n"));
  CHECK(Has(LineWith(jump.text, "  #01 "), "crash_report_tests + 0x"));

  const ChildResult stack = RunCrashingChild("crackdown_posix_bad_stack", &FaultWithoutUsableStack);
  CHECK(WIFSIGNALED(stack.status) && WTERMSIG(stack.status) == SIGILL);
  CHECK(Has(stack.text, "Fatal signal SIGILL\n"));
  CHECK(Has(stack.text, "ILLEGAL_INSTRUCTION"));
  CHECK(Has(stack.text, "Stack trace: unavailable\n"));
  CHECK(Has(LineWith(stack.text, "Faulting module: "), "crash_report_tests"));
  CHECK(Has(stack.text, "Modules: "));
  CHECK(stack.text.ends_with("=\n"));
}
#endif

void TestPosixFatalSignalSubprocess() {
  std::printf("POSIX fatal signal writes async-signal-safe crash block and terminates without hanging\n");
  auto iso = crackdown::test_isolation::IsolatedTempDir::Create(
      "crackdown_posix_crash", crackdown::test_isolation::RepoRootFromSrcDir());
  CHECK(iso.ok());
  if (!iso.ok()) return;
  const std::filesystem::path log = iso.ChildPath("posix_segv.log");
  {
    std::ofstream out(log, std::ios::binary);
    out << "Launcher: starting session\n";
  }

  const pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    DisableCoreDump();
    crackdown::SetCrashSessionContext("posix-test-session", "Test", "Vulkan");
    crackdown::InstallCrashReporting(log.string().c_str());
    volatile int* bad = reinterpret_cast<volatile int*>(static_cast<uintptr_t>(0x1234));
    *bad = 42;
    _exit(0);
  }
  if (pid > 0) {
    int status = 0;
    pid_t done = 0;
    for (int ms = 0; ms < 3000; ms += 10) {
      done = waitpid(pid, &status, WNOHANG);
      if (done != 0) break;
      usleep(10000);
    }
    if (done == 0) {
      kill(pid, SIGKILL);
      waitpid(pid, &status, 0);
    }
    CHECK(done == pid);
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGSEGV);
    std::ifstream in(log, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(Has(text, "CRASH REPORT"));
    CHECK(Has(text, "Fatal signal SIGSEGV\n"));
    CHECK(!Has(text, "Windows unhandled exception"));
    CHECK(Has(text, "ACCESS_VIOLATION"));
    CHECK(Has(text, "Instruction pointer: "));
    CHECK(Has(text, "Stack pointer: "));
    CHECK(Has(text, "posix-test-session"));
    CHECK(!Has(text, "Minidump:"));
  }
  CHECK(iso.SafeCleanup());
}

void TestPosixGpuThreadAbort() {
  std::printf("an abort on the GPU thread reports the fatal line and repeats it on stderr\n");
  auto iso = crackdown::test_isolation::IsolatedTempDir::Create(
      "crackdown_posix_gpu_abort", crackdown::test_isolation::RepoRootFromSrcDir());
  CHECK(iso.ok());
  if (!iso.ok()) return;
  const std::filesystem::path log = iso.ChildPath("posix_abort.log");
  const std::filesystem::path errors = iso.ChildPath("posix_abort.stderr");

  const pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    DisableCoreDump();
    if (!std::freopen(errors.string().c_str(), "wb", stderr)) _exit(1);
    crackdown::InstallCrashReporting(log.string().c_str());
    std::thread([] {
      crackdown::RecordCriticalLogLine(kDeviceLost);
      std::abort();
    }).join();
    _exit(0);
  }
  if (pid > 0) {
    int status = 0;
    CHECK(waitpid(pid, &status, 0) == pid);
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT);
    std::ifstream report(log, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(report)), std::istreambuf_iterator<char>());
    CHECK(Has(text, "Last critical message: ["));
    CHECK(Has(text, kDeviceLost));
    std::ifstream echo(errors, std::ios::binary);
    const std::string echoed((std::istreambuf_iterator<char>(echo)), std::istreambuf_iterator<char>());
    CHECK(Has(echoed, "Last critical message: ["));
  }
  CHECK(iso.SafeCleanup());
}

#endif

}  // namespace

int main() {
#if defined(_WIN32)
  int wide_argc = 0;
  LPWSTR* wide_argv = CommandLineToArgvW(GetCommandLineW(), &wide_argc);
  if (wide_argv != nullptr && wide_argc >= 4 && std::wstring_view(wide_argv[1]) == L"--child") {
    const std::wstring mode = wide_argv[2];
    const std::string log = Utf8(wide_argv[3]);
    LocalFree(wide_argv);
    return RunChildMode(mode, log);
  }
  if (wide_argv != nullptr) {
    LocalFree(wide_argv);
  }
#endif

  TestHeapCorruptionBlock();
  TestExceptionCodeNames();
  TestAccessViolations();
  TestModuleOffset();
  TestUnknownModuleFallback();
  TestStackFrames();
  TestParametersBounded();
  TestGuestAndHostContextFormatting();
  TestRuntimeAbortNamesGuestCallSite();
  TestPlatformAndNativeFields();
  TestRecursionGuard();
  TestCriticalLine();
#if defined(_WIN32)
  TestInstallOnce();
  TestRealCrashAppendsToActiveLog();
  TestRealAccessViolationBlock();
  TestRuntimeAbortAppendsBlockThenChains();
  TestGpuThreadAbortNamesTheFailure();
  TestIntentionalExitHasNoBlock();
  crackdown::ShutdownCrashDumpSupport();
#else
  TestPosixFatalSignalSubprocess();
  TestPosixGpuThreadAbort();
#if defined(__linux__) && defined(__x86_64__)
  TestIssue39Signature();
  TestReportWithoutModuleOrStack();
#endif
#endif
  std::printf("%d checks, %d failures\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}

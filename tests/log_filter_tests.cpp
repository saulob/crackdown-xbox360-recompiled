// Detailed logging: the setting value and fallback, the Minimal filter's classification and its
// effect on the rotating log file, and the session-log lifecycle that keeps a crash log but discards
// a normal-session log when Detailed logging is off. Run: crackdown_log_filter_tests

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>

#include <rex/logging/logger.h>

#include "active_log.h"
#include "crash_report.h"
#include "diagnostics.h"
#include "log_filter.h"
#include "log_path.h"
#include "session_log.h"
#include "settings.h"
#include "test_isolation.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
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

std::string ReadSource(const char* name) {
  std::ifstream in(std::string(CRACKDOWN_SRC_DIR) + "/" + name, std::ios::binary);
  std::ostringstream text;
  text << in.rdbuf();
  std::string source = text.str();
  for (size_t at = 0; (at = source.find("\r\n", at)) != std::string::npos;) {
    source.erase(at, 1);
  }
  return source;
}

bool Has(const std::string& text, const char* needle) {
  return text.find(needle) != std::string::npos;
}

std::string FunctionBody(const std::string& source, const char* declaration) {
  const size_t start = source.find(declaration);
  if (start == std::string::npos) {
    return {};
  }
  const size_t end = source.find("\n  }\n", start);
  return source.substr(start, end == std::string::npos ? std::string::npos : end - start);
}

std::string ReadText(const std::filesystem::path& file) {
  std::ifstream in(file, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

void WriteText(const std::filesystem::path& file, const std::string& text) {
  std::ofstream out(file, std::ios::binary | std::ios::trunc);
  out << text;
}

void SetDetailedLogging(bool enabled) {
  const bool stored = crackdown::Settings().detailed_logging.Set(enabled).has_value();
  CHECK(stored);
  crackdown::ApplyDetailedLogging();
}

void StartSessionLog(const std::filesystem::path& dir, const char* name) {
  const std::filesystem::path file = crackdown::CreateSessionLogFile(dir, name);
  CHECK(!file.empty());
  CHECK(crackdown::AttachSessionLog(file));
}

void TestClassification() {
  std::printf("Minimal mode keeps failures and first-line diagnostics\n");
  using rex::log::Level;
  constexpr Level debug = Level::kDebug;
  constexpr Level dev = Level::kDev;
  constexpr Level err = Level::kError;
  constexpr Level info = Level::kInfo;
  constexpr Level trace = Level::kTrace;
  constexpr Level warn = Level::kWarn;

  CHECK(!crackdown::ShouldLogInMinimalMode(info, "core", "Launcher shown"));
  CHECK(!crackdown::ShouldLogInMinimalMode(info, "core", "Scheduling: high priority"));
  CHECK(!crackdown::ShouldLogInMinimalMode(info, "core", "Initializing shader storage for title 4D5307DC..."));
  CHECK(!crackdown::ShouldLogInMinimalMode(info, "gpu", "GPU wait for idle = 00000000"));
  CHECK(!crackdown::ShouldLogInMinimalMode(info, "krnl", "Function table initialized for module: code=..."));
  CHECK(!crackdown::ShouldLogInMinimalMode(debug, "core", "RexApp starting"));
  CHECK(!crackdown::ShouldLogInMinimalMode(trace, "core", "per-instruction detail"));
  CHECK(!crackdown::ShouldLogInMinimalMode(dev, "core", "port detail"));

  CHECK(crackdown::ShouldLogInMinimalMode(warn, "core", "Window opened on another display"));
  CHECK(crackdown::ShouldLogInMinimalMode(err, "gpu", "Failed to create a Direct3D 12 device"));
  CHECK(crackdown::ShouldLogInMinimalMode(Level::kCritical, "core", "fatal"));

  CHECK(crackdown::ShouldLogInMinimalMode(
      info, "core", "Crackdown port 0.4.0 (x86-64, Direct3D 12, ReXGlue SDK 0.12.0)"));
  CHECK(crackdown::ShouldLogInMinimalMode(info, "core", "User data: C:\\game\\user_data"));
  CHECK(crackdown::ShouldLogInMinimalMode(info, "core", "Player settings: C:\\game\\user_data\\settings.toml"));
  CHECK(crackdown::ShouldLogInMinimalMode(info, "core", "Graphics card: Test GPU (adapter 0)"));
  CHECK(crackdown::ShouldLogInMinimalMode(info, "core", "Internal render resolution: 75% 960x540 -> 1280x720"));
  CHECK(crackdown::ShouldLogInMinimalMode(info, "core", "Aspect ratio: 16:9 (1280x720)"));
  CHECK(crackdown::ShouldLogInMinimalMode(info, "core", "Frame rate: 60 FPS, 1 vblank(s) per frame"));
  CHECK(crackdown::ShouldLogInMinimalMode(info, "core", "Window: 1280x720 at 96 DPI, windowed"));
  CHECK(crackdown::ShouldLogInMinimalMode(info, "core", "Window mode: borderless fullscreen"));
  CHECK(crackdown::ShouldLogInMinimalMode(info, "gpu", "DXGI adapter: Test GPU (vendor 0x1002, device 0x1234)"));
  CHECK(crackdown::ShouldLogInMinimalMode(info, "core", "Vulkan device: Test GPU (type DiscreteGpu)"));
  CHECK(crackdown::ShouldLogInMinimalMode(info, "core", "SDL video driver: windows"));
  CHECK(crackdown::ShouldLogInMinimalMode(info, "core", "Windows crash reporting enabled for current log."));
  CHECK(crackdown::ShouldLogInMinimalMode(info, "core", "Execution complete"));
  CHECK(crackdown::ShouldLogInMinimalMode(info, "core", "[ONLINE] runtime begin guest=base content=1"));
  CHECK(crackdown::ShouldLogInMinimalMode(info, "core", "[XSESSION] open role=host"));
  CHECK(crackdown::ShouldLogInMinimalMode(info, "core", "[XNET] peer lost slot=2"));
  CHECK(crackdown::ShouldLogInMinimalMode(info, "core", "[NETPLAY] transport end generation=3"));
  CHECK(crackdown::ShouldLogInMinimalMode(info, "core", "[SIGNIN] title profile state=2"));
  CHECK(crackdown::ShouldLogInMinimalMode(info, "core", "[XFRIENDS] enumerator created friends=1"));
  CHECK(crackdown::ShouldLogInMinimalMode(info, "core", "[STARTUP] save step=2"));
  CHECK(crackdown::ShouldLogInMinimalMode(info, "core", "[XSTORAGE] upload unsupported result=1627 overlapped=true"));
  CHECK(!crackdown::ShouldLogInMinimalMode(info, "core", "[ONLINEX] not an online line"));
  CHECK(crackdown::ShouldLogInMinimalMode(info, "core", "Window closing, shutting down..."));
}

void TestLogSizeCap(const std::filesystem::path& dir) {
  std::printf("log_max_file_size_mb: past the cap only warnings and errors, past twice the cap nothing\n");
  crackdown::DetachSessionLog();
  CHECK(crackdown::Settings().log_max_file_size_mb.Set(1).has_value());
  SetDetailedLogging(true);
  StartSessionLog(dir, "crackdown_cap_test");
  const std::filesystem::path file = crackdown::SessionLogFile();
  CHECK(!file.empty());

  const std::string filler(900, 'x');
  const auto write_until = [&](rex::log::Level level, uintmax_t bytes) {
    REX_LOGGER().Flush();
    for (int i = 0; i < 4000 && std::filesystem::file_size(file) < bytes; ++i) {
      if (level == rex::log::Level::kWarn) {
        REXLOG_WARN("cap filler {}", filler);
      } else {
        REXLOG_INFO("cap filler {}", filler);
      }
      if (i % 64 == 0) {
        REX_LOGGER().Flush();
      }
    }
    REX_LOGGER().Flush();
  };

  REXLOG_INFO("under cap info marker");
  write_until(rex::log::Level::kInfo, 1024 * 1024 + 4096);
  REXLOG_INFO("past cap info marker");
  REXLOG_WARN("past cap warn marker");
  REXLOG_ERROR("past cap error marker");
  REX_LOGGER().Flush();
  std::string log = ReadText(file);
  CHECK(Has(log, "under cap info marker"));
  CHECK(!Has(log, "past cap info marker"));
  CHECK(Has(log, "past cap warn marker"));
  CHECK(Has(log, "past cap error marker"));

  write_until(rex::log::Level::kWarn, 2 * 1024 * 1024 + 4096);
  REXLOG_WARN("past double cap warn marker");
  REXLOG_ERROR("past double cap error marker");
  REX_LOGGER().Flush();
  log = ReadText(file);
  CHECK(!Has(log, "past double cap warn marker"));
  CHECK(!Has(log, "past double cap error marker"));
  CHECK(std::filesystem::file_size(file) < 2 * 1024 * 1024 + 64 * 1024);

  crackdown::DetachSessionLog();
  CHECK(crackdown::Settings().log_max_file_size_mb.Set(0).has_value());
  StartSessionLog(dir, "crackdown_uncapped_test");
  const std::filesystem::path uncapped = crackdown::SessionLogFile();
  write_until(rex::log::Level::kInfo, 1024 * 1024 + 4096);
  REXLOG_INFO("uncapped info marker");
  REX_LOGGER().Flush();
  CHECK(Has(ReadText(uncapped), "uncapped info marker"));
  crackdown::DetachSessionLog();
  CHECK(crackdown::Settings().log_max_file_size_mb.Set(30).has_value());
}

void TestSettingValue() {
  std::printf("setting default, runtime change and malformed fallback\n");
  rex::SettingBase& setting = crackdown::Settings().detailed_logging;

  CHECK(setting.GetDefaultText() == "true");
  CHECK(setting.Reset().has_value());
  CHECK(crackdown::DetailedLoggingEnabled());

  CHECK(crackdown::Settings().detailed_logging.Set(false).has_value());
  CHECK(!crackdown::DetailedLoggingEnabled());

  CHECK(crackdown::Settings().detailed_logging.Set(true).has_value());
  CHECK(crackdown::DetailedLoggingEnabled());

  CHECK(!setting.SetText(rex::SettingLayer::kFile, "garbage").has_value());
  CHECK(crackdown::DetailedLoggingEnabled());


  CHECK(setting.Reset().has_value());
  CHECK(crackdown::DetailedLoggingEnabled());
}

void TestCrashReportIndependent() {
  std::printf("CRASH REPORT formatting does not depend on the setting\n");
  crackdown::CrashReport report;
  report.time = {2026, 10, 19, 12, 0, 0, 0};
  report.code = 0xC0000005u;
  report.address = 0x00007FF6A1B2C3D4ull;
  report.thread_id = 7;
  report.process_id = 9;
  report.architecture = "x86-64";
  report.game_version = "0.4.0";

  char detailed[8192];
  const size_t detailed_length = crackdown::FormatCrashReport(report, detailed, sizeof(detailed));

  SetDetailedLogging(false);
  char minimal[8192];
  const size_t minimal_length = crackdown::FormatCrashReport(report, minimal, sizeof(minimal));
  CHECK(detailed_length == minimal_length);
  CHECK(std::string(detailed, detailed_length) == std::string(minimal, minimal_length));
  CHECK(Has(std::string(detailed, detailed_length), "CRASH REPORT\n"));
  CHECK(Has(std::string(detailed, detailed_length), "Exception code: 0xC0000005 (ACCESS_VIOLATION)"));
  CHECK(Has(std::string(detailed, detailed_length), "Thread ID: 7"));
}

// One logging session: content filtering, then the session-log outcome when Detailed logging is
// on (retained) and off (the exact active log is discarded, a decoy is left alone).
void TestSessionLifecycle(const std::filesystem::path& dir) {
  std::printf("Detailed retains the session log, Minimal discards only the active log\n");
  StartSessionLog(dir, "crackdown_session_test");
  REXLOG_INFO("Crackdown port 0.4.0 (x86-64, Direct3D 12, ReXGlue SDK 0.12.0)");
  REX_LOGGER().Flush();

  const std::filesystem::path active = crackdown::ActiveLogFile();
  CHECK(!active.empty());
  CHECK(std::filesystem::exists(active));

  SetDetailedLogging(true);
  CHECK(!crackdown::MinimalLogFilterInstalled());
  REXLOG_INFO("launcher detailed segment");
  REXLOG_INFO("ordinary detailed chatter one");
  REX_LOGGER().Flush();
  CHECK(crackdown::ActiveLogFile() == active);

  SetDetailedLogging(false);
  CHECK(crackdown::MinimalLogFilterInstalled());
  REXLOG_INFO("launcher minimal segment");
  REXLOG_INFO("ordinary detailed chatter two");
  REXLOG_INFO("Windows crash reporting enabled for current log.");
  REXLOG_WARN("a warning survives");
  REXLOG_ERROR("an error survives");
  REXLOG_INFO("Graphics card: Test GPU (adapter 0)");
  REXLOG_INFO("Internal render resolution: 75% 960x540 -> 1280x720");
  REXLOG_INFO("Window: 1280x720 at 96 DPI, windowed");

  // Play starts the game without replacing the session's log or its file sink.
  CHECK(crackdown::ActiveLogFile() == active);
  CHECK(!crackdown::AttachSessionLog(dir / "replacement.log"));
  REXLOG_INFO("game minimal segment");

  SetDetailedLogging(true);
  CHECK(!crackdown::MinimalLogFilterInstalled());
  REXLOG_INFO("game detailed segment");
  REX_LOGGER().Flush();

  CHECK(crackdown::ActiveLogFile() == active);
  const std::string log = ReadText(active);
  CHECK(Has(log, "launcher detailed segment"));
  CHECK(!Has(log, "launcher minimal segment"));
  CHECK(Has(log, "game detailed segment"));
  CHECK(!Has(log, "game minimal segment"));
  CHECK(Has(log, "ordinary detailed chatter one"));
  CHECK(!Has(log, "ordinary detailed chatter two"));
  CHECK(Has(log, "a warning survives"));
  CHECK(Has(log, "an error survives"));
  CHECK(Has(log, "Windows crash reporting enabled for current log."));
  CHECK(Has(log, "Graphics card: Test GPU"));
  CHECK(Has(log, "Internal render resolution:"));
  CHECK(Has(log, "Window: 1280x720"));

  // Detailed on: a clean finalization keeps the log.
  SetDetailedLogging(true);
  crackdown::FinalizeSessionLog();
  CHECK(std::filesystem::exists(active));

  // Detailed off: a clean finalization removes exactly the active log, never the decoy.
  const std::filesystem::path decoy = dir / "crackdown_900.log";
  WriteText(decoy, "decoy\n");
  SetDetailedLogging(false);
  crackdown::FinalizeSessionLog();
  CHECK(!std::filesystem::exists(active));
  CHECK(std::filesystem::exists(decoy));
  CHECK(!crackdown::MinimalLogFilterInstalled());
  CHECK(crackdown::ActiveLogFile().empty());
}

void TestMissingAndRepeatedFinalization() {
  std::printf("a missing active log and a repeated finalization are harmless\n");
  SetDetailedLogging(false);
  CHECK(crackdown::ActiveLogFile().empty());
  crackdown::FinalizeSessionLog();
  crackdown::FinalizeSessionLog();
  CHECK(crackdown::ActiveLogFile().empty());
}

#if defined(_WIN32)

std::wstring SelfPath() {
  wchar_t path[MAX_PATH] = L"";
  GetModuleFileNameW(nullptr, path, MAX_PATH);
  return path;
}

std::string Utf8(const std::filesystem::path& path) {
  const std::u8string text = path.u8string();
  return std::string(text.begin(), text.end());
}

DWORD RunChild(const std::wstring& arguments) {
  std::wstring command = L"\"" + SelfPath() + L"\" " + arguments;
  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION process{};
  if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup,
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

bool StartChild(const std::wstring& arguments) {
  std::wstring command = L"\"" + SelfPath() + L"\" " + arguments;
  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION process{};
  if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup,
                      &process)) {
    return false;
  }
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  return true;
}

bool AnyFile(const std::filesystem::path& dir, const char* prefix, const char* extension) {
  std::error_code ec;
  for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(dir, ec)) {
    if (!entry.is_regular_file()) {
      continue;
    }
    const std::string name = entry.path().filename().string();
    if (name.starts_with(prefix) && entry.path().extension() == extension) {
      return true;
    }
  }
  return false;
}

std::filesystem::path OnlyLog(const std::filesystem::path& dir) {
  std::error_code ec;
  for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(dir, ec)) {
    if (entry.is_regular_file() && entry.path().extension() == ".log") {
      return entry.path();
    }
  }
  return {};
}

int CountOfLogFiles(const std::filesystem::path& dir) {
  std::error_code ec;
  int count = 0;
  for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(dir, ec)) {
    if (entry.is_regular_file() && entry.path().extension() == ".log") {
      ++count;
    }
  }
  return count;
}

bool WaitForLogText(const std::filesystem::path& dir, const char* needle) {
  for (int attempt = 0; attempt < 500; ++attempt) {
    const std::filesystem::path log = OnlyLog(dir);
    if (!log.empty() && Has(ReadText(log), needle)) {
      return true;
    }
    Sleep(20);
  }
  return false;
}

int RunChildMode(const std::wstring& mode, const std::filesystem::path& dir) {
  if (mode == L"handoff-child" || mode == L"handoff-crash-child") {
    const auto inherited = crackdown::TakeInheritedSessionLog();
    if (!inherited) {
      return 3;
    }
    if (!crackdown::AttachSessionLog(*inherited)) {
      return 4;
    }
    crackdown::InstallSessionLogCleanup();
    if (mode == L"handoff-crash-child") {
      SetDetailedLogging(false);
      REXLOG_INFO("game minimal segment");
      REXLOG_WARN("game warning before crash");
      std::error_code ec;
      const std::filesystem::path active = crackdown::ActiveLogFile();
      const std::filesystem::path absolute = std::filesystem::absolute(active, ec);
      crackdown::InstallCrashReporting(Utf8(ec ? active : absolute).c_str());
      REX_LOGGER().Flush();
      RaiseException(0xC0000374u, 0, 0, nullptr);
    }
    SetDetailedLogging(true);
    REXLOG_INFO("game detailed segment");
    return 0;
  }

  StartSessionLog(dir, "crackdown_session_child");
  SetDetailedLogging(false);
  REXLOG_INFO("Crackdown port 0.4.0 (x86-64, Direct3D 12, ReXGlue SDK 0.12.0)");
  REXLOG_WARN("pre-crash warning");
  REXLOG_INFO("Graphics card: Test GPU (adapter 0)");
  crackdown::InstallSessionLogCleanup();

  if (mode == L"clean") {
    return 0;
  }
  if (mode == L"handoff-parent") {
    REXLOG_INFO("launcher minimal segment");
    crackdown::BeginSessionLogHandoff();
    if (!StartChild(L"--child handoff-child \"" + dir.wstring() + L"\"")) {
      crackdown::CancelSessionLogHandoff();
      return 2;
    }
    return 0;
  }
  if (mode == L"handoff-crash-parent") {
    REXLOG_INFO("launcher minimal segment");
    crackdown::BeginSessionLogHandoff();
    if (!StartChild(L"--child handoff-crash-child \"" + dir.wstring() + L"\"")) {
      crackdown::CancelSessionLogHandoff();
      return 2;
    }
    return 0;
  }
  if (mode == L"hard-exit") {
    crackdown::FinalizeSessionLog();
    crackdown::FinalizeSessionLog();
    REXLOG_INFO("after finalization");
    REX_LOGGER().Flush();
    std::_Exit(0);
  }
  if (mode == L"stop-title") {
    REXLOG_INFO("Window closing, shutting down...");
    crackdown::FinalizeSessionLog();
    crackdown::FinalizeSessionLog();
    REXLOG_INFO("Title terminated; hard-exiting process.");
    REXLOG_ERROR("XThread::StopTitleThreads: guest threads are still running; exiting");
    REX_LOGGER().Flush();
    std::_Exit(EXIT_FAILURE);
  }
  if (mode == L"hard-exit-detailed") {
    SetDetailedLogging(true);
    REXLOG_INFO("hard exit with detailed logging");
    crackdown::FinalizeSessionLog();
    REXLOG_INFO("after finalization");
    REX_LOGGER().Flush();
    std::_Exit(0);
  }
  if (mode == L"delete-fail") {
    const std::filesystem::path active = crackdown::ActiveLogFile();
    const HANDLE held = CreateFileW(active.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                    OPEN_EXISTING, 0, nullptr);
    crackdown::FinalizeSessionLog();
    if (held != INVALID_HANDLE_VALUE) {
      CloseHandle(held);
    }
    return 0;
  }
  if (mode == L"transition-on-off") {
    SetDetailedLogging(true);
    REXLOG_INFO("launcher detailed segment");
    SetDetailedLogging(false);
    REXLOG_INFO("game minimal segment");
    REXLOG_INFO("Windows crash reporting enabled for current log.");
    REXLOG_WARN("game warning kept");
    return 0;
  }
  if (mode == L"transition-off-on") {
    SetDetailedLogging(false);
    REXLOG_INFO("launcher minimal segment");
    REXLOG_INFO("Crackdown port 0.4.0 (x86-64, Direct3D 12, ReXGlue SDK 0.12.0)");
    SetDetailedLogging(true);
    REXLOG_INFO("game detailed segment");
    return 0;
  }
  if (mode == L"transition-on-off-on") {
    SetDetailedLogging(true);
    REXLOG_INFO("launcher detailed segment");
    SetDetailedLogging(false);
    REXLOG_INFO("game minimal segment");
    SetDetailedLogging(true);
    REXLOG_INFO("game detailed segment");
    return 0;
  }
  if (mode == L"transition-off-on-off") {
    SetDetailedLogging(false);
    REXLOG_INFO("Crackdown port 0.4.0 (x86-64, Direct3D 12, ReXGlue SDK 0.12.0)");
    SetDetailedLogging(true);
    REXLOG_INFO("game detailed segment");
    SetDetailedLogging(false);
    REXLOG_INFO("game minimal segment");
    return 0;
  }
  if (mode == L"gpu-fatal") {
    SetDetailedLogging(true);
    std::error_code ec;
    const std::filesystem::path active = crackdown::ActiveLogFile();
    const std::filesystem::path absolute = std::filesystem::absolute(active, ec);
    crackdown::InstallCrashReporting(Utf8(ec ? active : absolute).c_str());
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    crackdown::InstallRuntimeAbortReport();
    std::thread([] {
      SetThreadDescription(GetCurrentThread(), L"GPU Commands");
      REXGPU_ERROR("D3D12 device removed: HRESULT 0x887A0006, DEVICE_HUNG");
      REX_FATAL("D3D12 device lost in FenceWait (CheckSubmissionFence/wait): code=0x887A0005 reason=0x887A0006");
    }).join();
  }
  if (mode == L"crash" || mode == L"crash-transition" || mode == L"crash-detailed") {
    if (mode == L"crash-detailed") {
      SetDetailedLogging(true);
      REXLOG_INFO("detailed pre-crash context");
    }
    if (mode == L"crash-transition") {
      SetDetailedLogging(true);
      REXLOG_INFO("launcher detailed segment");
      SetDetailedLogging(false);
      REXLOG_INFO("game minimal segment");
      REXLOG_INFO("Windows crash reporting enabled for current log.");
    }
    std::error_code ec;
    const std::filesystem::path active = crackdown::ActiveLogFile();
    const std::filesystem::path absolute = std::filesystem::absolute(active, ec);
    crackdown::InstallCrashReporting(Utf8(ec ? active : absolute).c_str());
    REX_LOGGER().Flush();
    RaiseException(0xC0000374u, 0, 0, nullptr);
  }
  return 0;
}

void TestChildProcesses(const std::filesystem::path& root) {
  std::printf("clean, hard-exit, StopTitleThreads, detailed and crash children\n");

  const std::filesystem::path clean = root / "child_clean";
  std::filesystem::create_directories(clean);
  CHECK(RunChild(L"--child clean \"" + clean.wstring() + L"\"") == 0);
  CHECK(!AnyFile(clean, "", ".log"));

  const std::filesystem::path hard_exit = root / "child_hard_exit";
  std::filesystem::create_directories(hard_exit);
  CHECK(RunChild(L"--child hard-exit \"" + hard_exit.wstring() + L"\"") == 0);
  CHECK(!AnyFile(hard_exit, "", ".log"));

  const std::filesystem::path stop_title = root / "child_stop_title";
  std::filesystem::create_directories(stop_title);
  CHECK(RunChild(L"--child stop-title \"" + stop_title.wstring() + L"\"") == 1);
  CHECK(!AnyFile(stop_title, "", ".log"));

  const std::filesystem::path detailed = root / "child_hard_exit_detailed";
  std::filesystem::create_directories(detailed);
  CHECK(RunChild(L"--child hard-exit-detailed \"" + detailed.wstring() + L"\"") == 0);
  const std::filesystem::path detailed_log = OnlyLog(detailed);
  CHECK(!detailed_log.empty());
  const std::string detailed_text = detailed_log.empty() ? std::string() : ReadText(detailed_log);
  CHECK(Has(detailed_text, "hard exit with detailed logging"));
  CHECK(Has(detailed_text, "after finalization"));

  const std::filesystem::path delete_fail = root / "child_delete_fail";
  std::filesystem::create_directories(delete_fail);
  CHECK(RunChild(L"--child delete-fail \"" + delete_fail.wstring() + L"\"") == 0);
  CHECK(AnyFile(delete_fail, "", ".log"));

  const std::filesystem::path crash = root / "child_crash";
  std::filesystem::create_directories(crash);
  CHECK(RunChild(L"--child crash \"" + crash.wstring() + L"\"") == 0xC0000374u);
  const std::filesystem::path log = OnlyLog(crash);
  CHECK(!log.empty());
  const std::string text = log.empty() ? std::string() : ReadText(log);
  CHECK(Has(text, "Crackdown port 0.4.0"));
  CHECK(Has(text, "Graphics card: Test GPU"));
  CHECK(Has(text, "pre-crash warning"));
  CHECK(Has(text, "CRASH REPORT"));
  CHECK(Has(text, "Exception code: 0xC0000374 (STATUS_HEAP_CORRUPTION)"));
  CHECK(!AnyFile(crash, "crash-", ".txt"));
  CHECK(AnyFile(crash, "", ".dmp"));

  const std::filesystem::path crash_detailed = root / "child_crash_detailed";
  std::filesystem::create_directories(crash_detailed);
  CHECK(RunChild(L"--child crash-detailed \"" + crash_detailed.wstring() + L"\"") == 0xC0000374u);
  const std::filesystem::path crash_detailed_log = OnlyLog(crash_detailed);
  CHECK(!crash_detailed_log.empty());
  const std::string crash_detailed_text =
      crash_detailed_log.empty() ? std::string() : ReadText(crash_detailed_log);
  CHECK(Has(crash_detailed_text, "detailed pre-crash context"));
  CHECK(Has(crash_detailed_text, "CRASH REPORT"));
  CHECK(!AnyFile(crash_detailed, "crash-", ".txt"));
  CHECK(AnyFile(crash_detailed, "", ".dmp"));

  const std::filesystem::path on_off = root / "child_on_off";
  std::filesystem::create_directories(on_off);
  CHECK(RunChild(L"--child transition-on-off \"" + on_off.wstring() + L"\"") == 0);
  CHECK(!AnyFile(on_off, "", ".log"));

  const std::filesystem::path off_on = root / "child_off_on";
  std::filesystem::create_directories(off_on);
  CHECK(RunChild(L"--child transition-off-on \"" + off_on.wstring() + L"\"") == 0);
  const std::filesystem::path off_on_log = OnlyLog(off_on);
  CHECK(!off_on_log.empty());
  const std::string off_on_text = off_on_log.empty() ? std::string() : ReadText(off_on_log);
  CHECK(Has(off_on_text, "Crackdown port 0.4.0"));
  CHECK(Has(off_on_text, "game detailed segment"));
  CHECK(!Has(off_on_text, "launcher minimal segment"));

  const std::filesystem::path on_off_on = root / "child_on_off_on";
  std::filesystem::create_directories(on_off_on);
  CHECK(RunChild(L"--child transition-on-off-on \"" + on_off_on.wstring() + L"\"") == 0);
  const std::filesystem::path on_off_on_log = OnlyLog(on_off_on);
  CHECK(!on_off_on_log.empty());
  const std::string on_off_on_text = on_off_on_log.empty() ? std::string() : ReadText(on_off_on_log);
  CHECK(Has(on_off_on_text, "launcher detailed segment"));
  CHECK(Has(on_off_on_text, "game detailed segment"));
  CHECK(!Has(on_off_on_text, "game minimal segment"));

  const std::filesystem::path off_on_off = root / "child_off_on_off";
  std::filesystem::create_directories(off_on_off);
  CHECK(RunChild(L"--child transition-off-on-off \"" + off_on_off.wstring() + L"\"") == 0);
  CHECK(!AnyFile(off_on_off, "", ".log"));

  const std::filesystem::path crash_transition = root / "child_crash_transition";
  std::filesystem::create_directories(crash_transition);
  CHECK(RunChild(L"--child crash-transition \"" + crash_transition.wstring() + L"\"") == 0xC0000374u);
  const std::filesystem::path crash_transition_log = OnlyLog(crash_transition);
  CHECK(!crash_transition_log.empty());
  const std::string crash_transition_text =
      crash_transition_log.empty() ? std::string() : ReadText(crash_transition_log);
  CHECK(Has(crash_transition_text, "launcher detailed segment"));
  CHECK(Has(crash_transition_text, "Windows crash reporting enabled for current log."));
  CHECK(Has(crash_transition_text, "CRASH REPORT"));
  CHECK(!Has(crash_transition_text, "game minimal segment"));
  CHECK(!AnyFile(crash_transition, "crash-", ".txt"));
  CHECK(AnyFile(crash_transition, "", ".dmp"));

  // The launcher hands its Detailed-off session to the replacement process: the parent must not
  // delete the shared log, and the child appends to the same file instead of allocating another.
  const std::filesystem::path handoff = root / "child_handoff";
  std::filesystem::create_directories(handoff);
  CHECK(RunChild(L"--child handoff-parent \"" + handoff.wstring() + L"\"") == 0);
  CHECK(WaitForLogText(handoff, "game detailed segment"));
  const std::filesystem::path handoff_log = OnlyLog(handoff);
  CHECK(!handoff_log.empty());
  const std::string handoff_text = handoff_log.empty() ? std::string() : ReadText(handoff_log);
  CHECK(Has(handoff_text, "Crackdown port 0.4.0"));
  CHECK(Has(handoff_text, "game detailed segment"));
  CHECK(!Has(handoff_text, "launcher minimal segment"));
  CHECK(CountOfLogFiles(handoff) == 1);

  // A crash in the replacement process appends its report to the same inherited log.
  const std::filesystem::path handoff_crash = root / "child_handoff_crash";
  std::filesystem::create_directories(handoff_crash);
  CHECK(RunChild(L"--child handoff-crash-parent \"" + handoff_crash.wstring() + L"\"") == 0);
  CHECK(WaitForLogText(handoff_crash, "Minidump:"));
  const std::filesystem::path handoff_crash_log = OnlyLog(handoff_crash);
  CHECK(!handoff_crash_log.empty());
  const std::string handoff_crash_text = handoff_crash_log.empty() ? std::string() : ReadText(handoff_crash_log);
  CHECK(Has(handoff_crash_text, "Crackdown port 0.4.0"));
  CHECK(Has(handoff_crash_text, "game warning before crash"));
  CHECK(Has(handoff_crash_text, "Exception code: 0xC0000374 (STATUS_HEAP_CORRUPTION)"));
  CHECK(CountOfLogFiles(handoff_crash) == 1);
  CHECK(!AnyFile(handoff_crash, "crash-", ".txt"));
  CHECK(AnyFile(handoff_crash, "", ".dmp"));

  const std::filesystem::path gpu_fatal = root / "child_gpu_fatal";
  std::filesystem::create_directories(gpu_fatal);
  CHECK(RunChild(L"--child gpu-fatal \"" + gpu_fatal.wstring() + L"\"") == 3u);
  const std::filesystem::path gpu_fatal_log = OnlyLog(gpu_fatal);
  CHECK(!gpu_fatal_log.empty());
  const std::string gpu_fatal_text = gpu_fatal_log.empty() ? std::string() : ReadText(gpu_fatal_log);
  CHECK(Has(gpu_fatal_text, "Last critical message: [GPU Commands] D3D12 device lost in FenceWait"));
  CHECK(Has(gpu_fatal_text, "gpu t"));
  CHECK(Has(gpu_fatal_text, "] D3D12 device removed: HRESULT 0x887A0006"));
  CHECK(AnyFile(gpu_fatal, "", ".dmp"));

  std::error_code ec;
  std::filesystem::remove_all(root / "child_gpu_fatal", ec);
  std::filesystem::remove_all(root / "child_clean", ec);
  std::filesystem::remove_all(root / "child_hard_exit", ec);
  std::filesystem::remove_all(root / "child_stop_title", ec);
  std::filesystem::remove_all(root / "child_hard_exit_detailed", ec);
  std::filesystem::remove_all(root / "child_delete_fail", ec);
  std::filesystem::remove_all(root / "child_crash", ec);
  std::filesystem::remove_all(root / "child_crash_detailed", ec);
  std::filesystem::remove_all(root / "child_on_off", ec);
  std::filesystem::remove_all(root / "child_off_on", ec);
  std::filesystem::remove_all(root / "child_on_off_on", ec);
  std::filesystem::remove_all(root / "child_off_on_off", ec);
  std::filesystem::remove_all(root / "child_crash_transition", ec);
  std::filesystem::remove_all(root / "child_handoff", ec);
  std::filesystem::remove_all(root / "child_handoff_crash", ec);
}

#endif

void TestWiring() {
  std::printf("setting, About page and lifecycle wiring\n");
  const std::string filter = ReadSource("log_filter.cpp");
  CHECK(Has(filter, "Settings().detailed_logging.Get()"));
  CHECK(Has(filter, "LogFileSink::Open"));
  CHECK(Has(filter, "REX_LOGGER().AddSink"));
  CHECK(Has(filter, "Windows crash reporting enabled for current log."));
  CHECK(Has(filter, "Crackdown port "));

  const std::string settings = ReadSource("settings.cpp");
  CHECK(Has(settings, "    \"crackdown_detailed_logging\",\n") ||
        Has(settings, "    \"crackdown_detailed_logging\",\r\n"));

  const std::string header = ReadSource("settings.h");
  CHECK(Has(header, "REX_SETTING(bool, detailed_logging, true"));

  const std::string launcher = ReadSource("launcher.cpp");
  CHECK(Has(launcher, "ui.Heading(\"Diagnostics\")"));
  CHECK(Has(launcher, "ui.Toggle(\"Detailed logging\""));
  CHECK(Has(launcher, "Keeps logs for normal sessions. Crash diagnostics are always preserved."));
  CHECK(Has(launcher, "crackdown_detailed_logging"));
  CHECK(Has(launcher, "ApplyDetailedLogging();"));
  CHECK(Has(launcher, "Open logs folder"));

  const std::string session = ReadSource("session_log.cpp");
  CHECK(Has(session, "crackdown::ActiveLogFile()") || Has(session, "ActiveLogFile()"));
  CHECK(Has(session, "DetailedLoggingEnabled()"));
  CHECK(Has(session, "CRASH REPORT"));
  CHECK(Has(session, "DetachSessionLog()"));
  CHECK(!Has(session, "rex::DetachFileSink"));
  CHECK(Has(session, "CRACKDOWN_SESSION_LOG"));
  CHECK(Has(session, "CRACKDOWN_SESSION_PARENT"));
  CHECK(Has(session, "BeginSessionLogHandoff"));
  CHECK(Has(session, "TakeInheritedSessionLog"));
  CHECK(!Has(session, "HCU_"));
  CHECK(!Has(session, "ShutdownLogging()"));
  CHECK(!Has(session, "remove_all"));
  CHECK(!Has(session, "directory_iterator"));

  const std::string app = ReadSource("crackdown_app.h");
  CHECK(Has(app, "crackdown::ApplyDetailedLogging();"));
  CHECK(Has(app, "crackdown::InstallSessionLogCleanup();"));
  CHECK(Has(app, "crackdown::FinalizeSessionLog();"));
  CHECK(Has(app, "crackdown::TakeInheritedSessionLog()"));
  CHECK(Has(app, "crackdown::AttachSessionLog("));
  CHECK(Has(app, "crackdown::LoadPlayerSettings("));
  CHECK(!Has(app, "crash-"));
  CHECK(!Has(app, ".dmp"));
  CHECK(!Has(app, "MiniDump"));

  const std::string platform = ReadSource("platform.cpp");
  CHECK(Has(platform, "BeginSessionLogHandoff();"));
  CHECK(Has(platform, "CancelSessionLogHandoff();"));

  const size_t closing_at = app.find("case Type::kClosing:");
  CHECK(closing_at != std::string::npos);
  const std::string closing = app.substr(closing_at, app.find("break;", closing_at) - closing_at);
  CHECK(Has(closing, "BeginShutdown();"));
  CHECK(!Has(closing, "TerminateTitle"));
  CHECK(!Has(closing, "StopTitleThreads"));

  const std::string begin_shutdown = FunctionBody(app, "void BeginShutdown(");
  CHECK(Has(begin_shutdown, "rex::app::RequestShutdown(0);"));
  CHECK(Has(begin_shutdown, "crackdown::FinalizeSessionLog();"));
  CHECK(Has(begin_shutdown, "REX_LOGGER().Flush();"));
  CHECK(Has(begin_shutdown, "std::_Exit(1);"));
  CHECK(!Has(begin_shutdown, "TerminateTitle"));
  CHECK(!Has(begin_shutdown, "StopTitleThreads"));

  const std::string release = FunctionBody(app, "void OnRelease(");
  CHECK(Has(release, "crackdown::FinalizeSessionLog();"));
}

}  // namespace

int main() {
#if defined(_WIN32)
  int wide_argc = 0;
  LPWSTR* wide_argv = CommandLineToArgvW(GetCommandLineW(), &wide_argc);
  if (wide_argv != nullptr && wide_argc >= 4 && std::wstring_view(wide_argv[1]) == L"--child") {
    const std::wstring mode = wide_argv[2];
    const std::filesystem::path dir = wide_argv[3];
    LocalFree(wide_argv);
    return RunChildMode(mode, dir);
  }
  if (wide_argv != nullptr) {
    LocalFree(wide_argv);
  }
#endif

  auto iso = crackdown::test_isolation::IsolatedTempDir::Create("crackdown_log_filter_tests");
  if (!iso.ok()) {
    std::printf("FAIL: could not create isolated temp directory: %s\n", iso.error().c_str());
    return 1;
  }
  const std::filesystem::path dir = iso.path();

  TestClassification();
  TestSettingValue();
  TestCrashReportIndependent();
  TestSessionLifecycle(dir);
  TestMissingAndRepeatedFinalization();
  TestLogSizeCap(dir);
#if defined(_WIN32)
  TestChildProcesses(dir);
#endif
  TestWiring();

  iso.SafeCleanup();
  std::printf("%d checks, %d failures\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}

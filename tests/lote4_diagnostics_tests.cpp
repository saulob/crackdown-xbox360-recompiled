// Lote 4 comprehensive headless tests: unified session logging, hardware summary, bounded
// diagnostic history, GPU device-loss diagnostics, lifecycle classification, safe log retention
// and rotation, privacy redaction, and Windows minidump generation/validation.

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "check.h"
#include "crash_dump.h"
#include "crash_report.h"
#include "diagnostics.h"
#include "guest_fault_format.h"
#include "lifecycle.h"
#include "log_path.h"
#include "log_retention.h"
#include "privacy.h"
#include "system_info.h"
#include "test_isolation.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbghelp.h>
#include <shellapi.h>
#endif

namespace {

bool Has(const std::string& text, std::string_view needle) {
  return text.find(needle) != std::string::npos;
}

#if defined(_WIN32)
std::string ReadFile(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}
#endif

void WriteFile(const std::filesystem::path& path, const std::string& content) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

crackdown::test_isolation::IsolatedTempDir MakeIsolatedTempDir(const std::string& tag) {
  return crackdown::test_isolation::IsolatedTempDir::Create("crackdown_lote4_" + tag);
}

void TestPowerPcRegisterSerialization() {
  std::printf("PowerPC CRRegister/XER serialization and bounded region string copy\n");
  ::PPCContext ctx{};
  CHECK(crackdown::PackGuestCr(ctx) == 0x00000000u);
  CHECK(crackdown::PackGuestXer(ctx) == 0x00000000u);

  // Verify individual LT, GT, EQ, SO bit positions in CR0 (MSB nibble) and CR7 (LSB nibble).
  ctx.cr0.lt = 1;
  CHECK(crackdown::PackGuestCr(ctx) == 0x80000000u);
  ctx.cr0 = {};
  ctx.cr0.gt = 1;
  CHECK(crackdown::PackGuestCr(ctx) == 0x40000000u);
  ctx.cr0 = {};
  ctx.cr0.eq = 1;
  CHECK(crackdown::PackGuestCr(ctx) == 0x20000000u);
  ctx.cr0 = {};
  ctx.cr0.so = 1;
  CHECK(crackdown::PackGuestCr(ctx) == 0x10000000u);
  ctx.cr0 = {};

  // Reconstruct known 32-bit pattern 0x8421F0A5 across CR0..CR7 via SDK set_raw().
  ctx.cr0.SetRaw(0x8u);
  ctx.cr1.SetRaw(0x4u);
  ctx.cr2.SetRaw(0x2u);
  ctx.cr3.SetRaw(0x1u);
  ctx.cr4.SetRaw(0xFu);
  ctx.cr5.SetRaw(0x0u);
  ctx.cr6.SetRaw(0xAu);
  ctx.cr7.SetRaw(0x5u);
  CHECK(ctx.cr0.GetRaw() == 0x8u);
  CHECK(ctx.cr7.GetRaw() == 0x5u);
  CHECK(crackdown::PackGuestCr(ctx) == 0x8421F0A5u);

  // Non-canonical truthy bytes normalize cleanly without leaking into adjacent bits.
  ctx.cr0 = {0xFF, 0, 0, {0}};
  CHECK(crackdown::PackCrField(ctx.cr0) == 0x8u);

  // All-ones pattern.
  ctx.cr0.SetRaw(0xFu);
  ctx.cr1.SetRaw(0xFu);
  ctx.cr2.SetRaw(0xFu);
  ctx.cr3.SetRaw(0xFu);
  ctx.cr4.SetRaw(0xFu);
  ctx.cr5.SetRaw(0xFu);
  ctx.cr6.SetRaw(0xFu);
  ctx.cr7.SetRaw(0xFu);
  CHECK(crackdown::PackGuestCr(ctx) == 0xFFFFFFFFu);

  // XER bits: SO=31, OV=30, CA=29.
  ctx.xer = {1, 0, 0};
  CHECK(crackdown::PackGuestXer(ctx) == 0x80000000u);
  ctx.xer = {0, 1, 0};
  CHECK(crackdown::PackGuestXer(ctx) == 0x40000000u);
  ctx.xer = {0, 0, 1};
  CHECK(crackdown::PackGuestXer(ctx) == 0x20000000u);
  ctx.xer = {1, 1, 1};
  CHECK(crackdown::PackGuestXer(ctx) == 0xE0000000u);

  // Bounded C-string copy guarantees NUL termination and handles edge cases.
  char small[6] = {'X', 'X', 'X', 'X', 'X', 'X'};
  CHECK(crackdown::CopyBoundedCString(small, sizeof(small), "guest_stack_range") == 5);
  CHECK(std::string(small) == "guest");
  CHECK(small[5] == '\0');
  CHECK(crackdown::CopyBoundedCString(small, sizeof(small), "ok") == 2);
  CHECK(std::string(small) == "ok");
  CHECK(crackdown::CopyBoundedCString(small, sizeof(small), nullptr) == 0);
  CHECK(small[0] == '\0');
  char tiny[1] = {'Z'};
  CHECK(crackdown::CopyBoundedCString(tiny, sizeof(tiny), "abc") == 0);
  CHECK(tiny[0] == '\0');
  CHECK(crackdown::CopyBoundedCString(nullptr, 10, "abc") == 0);
  CHECK(crackdown::CopyBoundedCString(tiny, 0, "abc") == 0);
}

void TestSessionIdentityAndConcurrentCreation() {
  std::printf("unique session identifiers and concurrent collision-safe log files\n");
  auto iso = MakeIsolatedTempDir("session");
  CHECK(iso.ok());
  if (!iso.ok()) return;
  const std::filesystem::path dir = iso.path();
  constexpr int kThreads = 6;
  constexpr int kPerThread = 4;
  std::vector<std::string> paths(kThreads * kPerThread);
  std::vector<std::string> ids(kThreads * kPerThread);
  std::vector<std::thread> workers;
  workers.reserve(kThreads);
  for (int t = 0; t < kThreads; ++t) {
    workers.emplace_back([&, t] {
      for (int i = 0; i < kPerThread; ++i) {
        std::string sid;
        const auto file = crackdown::CreateSessionLogFile(dir, "crackdown", &sid);
        paths[static_cast<size_t>(t * kPerThread + i)] = file.string();
        ids[static_cast<size_t>(t * kPerThread + i)] = sid;
      }
    });
  }
  for (auto& w : workers) {
    w.join();
  }
  std::set<std::string> unique_paths(paths.begin(), paths.end());
  std::set<std::string> unique_ids(ids.begin(), ids.end());
  CHECK(unique_paths.size() == kThreads * kPerThread);
  CHECK(unique_ids.size() == kThreads * kPerThread);
  for (const std::string& p : paths) {
    CHECK(!p.empty());
    CHECK(crackdown::test_isolation::IsSameOrChildPath(p, dir));
    CHECK(crackdown::IsOwnedSessionLogName(std::filesystem::path(p).filename().string()));
  }
  CHECK(iso.SafeCleanup());
}

void TestHardwareAndSessionHeader() {
  std::printf("session identification and hardware summary formatting\n");
  CHECK(!crackdown::OsDescription().empty());
  CHECK(!crackdown::CpuDescription().empty());
  CHECK(crackdown::LogicalProcessorCount() > 0);
  const auto mem = crackdown::QueryPhysicalMemory();
  CHECK(mem.total_bytes > 0);
  CHECK(std::string(crackdown::RuntimePatchFingerprint()) == CRACKDOWN_RUNTIME_FINGERPRINT);

  crackdown::SessionHardwareSummary s{};
  s.session_id = "20261127-200000-p1000-beef";
  s.parent_session_id = "20261127-195900-p999-cafe";
  s.port_version = "0.6.2";
  s.build_config = "Release";
  s.architecture = "x86-64";
  s.guest_variant = "TU6";
  s.sdk_version = "0.10.0";
  s.runtime_fingerprint = "640AC84F5186";
  s.requested_renderer = "vulkan";
  s.effective_renderer = "Direct3D 12";
  s.gpu_model = "Synthetic GPU 9000";
  s.gpu_vendor_id = 0x10DE;
  s.gpu_device_id = 0x2684;
  s.gpu_driver_version = "32.0.15.6603";
  s.gpu_dedicated_vram_bytes = 8ull * 1024 * 1024 * 1024;
  s.gpu_available_vram_bytes = 6ull * 1024 * 1024 * 1024;
  s.cpu_model = "Synthetic CPU";
  s.logical_cpus = 16;
  s.os_version = "Windows 11 64-bit (build 26100)";
  s.physical_mem_total_bytes = 32ull * 1024 * 1024 * 1024;
  s.physical_mem_available_bytes = 12ull * 1024 * 1024 * 1024;
  s.graphics_config = "path=C:\\Users\\Alice\\config | msaa=2x";
  s.audio_config = "backend=sdl | endpoint_period=10ms";
  s.detailed_logging = false;

  const auto lines = crackdown::FormatSessionHeader(s);
  std::string joined;
  for (const auto& l : lines) {
    joined += l + "\n";
  }
  CHECK(Has(joined, "Session: id=20261127-200000-p1000-beef | parent=20261127-195900-p999-cafe | detailed_logging=OFF"));
  CHECK(Has(joined, "guest=TU6 | ReXGlue SDK 0.10.0 | runtime_fingerprint=640AC84F5186"));
  CHECK(Has(joined, "Renderer: Direct3D 12 (requested: vulkan)"));
  CHECK(Has(joined, "Hardware GPU: Synthetic GPU 9000 (vendor 0x10DE, device 0x2684) | driver=32.0.15.6603 | vram=8192 MiB (available 6144 MiB)"));
  CHECK(Has(joined, "Hardware CPU: Synthetic CPU | logical_cpus=16"));
  CHECK(Has(joined, "Hardware OS: Windows 11 64-bit (build 26100) | RAM=12288 MiB available / 32768 MiB total"));
  CHECK(Has(joined, "C:\\Users\\<user>\\config"));
  CHECK(!Has(joined, "Alice"));
  CHECK(Has(joined, "Audio config: backend=sdl | endpoint_period=10ms"));
}

void TestBoundedDiagnosticHistoryAndGpuIntegration() {
  std::printf("bounded diagnostic history ring buffer and GPU first-fault ownership\n");
  auto& history = crackdown::GlobalDiagnosticHistory();
  history.Clear();
  for (int i = 0; i < 100; ++i) {
    char msg[64];
    std::snprintf(msg, sizeof(msg), "event_%d", i);
    history.Record(crackdown::DiagnosticCategory::kGpu, msg);
  }
  CHECK(history.TotalRecorded() == 100);
  crackdown::DiagnosticEvent snap[crackdown::DiagnosticHistory::kCapacity]{};
  const size_t n = history.Snapshot(snap, crackdown::DiagnosticHistory::kCapacity);
  CHECK(n == crackdown::DiagnosticHistory::kCapacity);
  CHECK(std::string(snap[0].message) == "event_36");
  CHECK(std::string(snap[n - 1].message) == "event_99");

  crackdown::ResetGpuFailureSummaryForTest();
  crackdown::GlobalLifecycle().Reset();
  const bool first = crackdown::RecordGpuDeviceLossDiagnostic(
      "D3D12", "QueueSubmit", "EndSubmission", static_cast<int32_t>(0x887A0006u),
      static_cast<int32_t>(0x887A0006u), "DRED breadcrumb: DrawIndexed");
  const bool second = crackdown::RecordGpuDeviceLossDiagnostic(
      "D3D12", "FenceWait", "SecondaryShutdown", static_cast<int32_t>(0x887A0005u),
      static_cast<int32_t>(0x887A0005u), "secondary");
  CHECK(first);
  CHECK(!second);
  const auto summary = crackdown::LastGpuFailureSummary();
  CHECK(summary.recorded);
  CHECK(std::string(summary.operation) == "QueueSubmit");
  CHECK(std::string(summary.details) == "DRED breadcrumb: DrawIndexed");
  CHECK(crackdown::GlobalLifecycle().exit_classification() == crackdown::ExitClassification::kTerminalGpuFailure);
  crackdown::ResetGpuFailureSummaryForTest();
  crackdown::GlobalLifecycle().Reset();
}

void TestStartupSteps() {
  std::printf("startup steps set the last transition and stay in the event history in order\n");
  auto& history = crackdown::GlobalDiagnosticHistory();
  history.Clear();
  crackdown::GlobalLifecycle().Reset();
  const char* const steps[] = {"guest_selected", "launcher_ui", "guest_launch",     "title_loaded",
                               "title_systems",  "guest_running", "first_guest_frame"};
  for (const char* step : steps) {
    crackdown::RecordStartupStep(step, step);
    CHECK(std::string(crackdown::GlobalLifecycle().last_transition()) == step);
  }
  crackdown::DiagnosticEvent events[std::size(steps)]{};
  CHECK(history.Snapshot(events, std::size(steps)) == std::size(steps));
  for (size_t i = 0; i < std::size(steps); ++i) {
    CHECK(events[i].category == crackdown::DiagnosticCategory::kStartup);
    CHECK(std::string(events[i].message) == steps[i]);
  }
  history.Clear();
  crackdown::GlobalLifecycle().Reset();
}

void TestLifecycleClassificationAndPriority() {
  std::printf("lifecycle classification, first-failure priority, and preservation policy\n");
  crackdown::LifecycleTracker lc;
  CHECK(lc.exit_classification() == crackdown::ExitClassification::kUnknown);
  CHECK(crackdown::ShouldPreserveSessionLog(crackdown::ExitClassification::kUnknown, false, false, false));

  // Normal exit with Detailed OFF can be cleaned up; with Detailed ON or crash report it is preserved.
  CHECK(!crackdown::ShouldPreserveSessionLog(crackdown::ExitClassification::kLauncherQuit, false, false, false));
  CHECK(!crackdown::ShouldPreserveSessionLog(crackdown::ExitClassification::kWindowClose, false, false, false));
  CHECK(!crackdown::ShouldPreserveSessionLog(crackdown::ExitClassification::kInGameQuit, false, false, false));
  CHECK(!crackdown::ShouldPreserveSessionLog(crackdown::ExitClassification::kNormalGuestExit, false, false, false));
  CHECK(!crackdown::ShouldPreserveSessionLog(crackdown::ExitClassification::kUpdaterRestart, false, false, false));
  CHECK(crackdown::ShouldPreserveSessionLog(crackdown::ExitClassification::kWindowClose, true, false, false));
  CHECK(crackdown::ShouldPreserveSessionLog(crackdown::ExitClassification::kWindowClose, false, true, false));
  CHECK(crackdown::ShouldPreserveSessionLog(crackdown::ExitClassification::kSettingsRelaunch, false, false, true));

  // Failures always preserve logs even with Detailed OFF.
  CHECK(crackdown::ShouldPreserveSessionLog(crackdown::ExitClassification::kHandledStartupFailure, false, false, false));
  CHECK(crackdown::ShouldPreserveSessionLog(crackdown::ExitClassification::kTerminalGpuFailure, false, false, false));
  CHECK(crackdown::ShouldPreserveSessionLog(crackdown::ExitClassification::kUnhandledNativeException, false, false, false));

  // Minidump policy: ONLY unhandled native exceptions.
  CHECK(crackdown::ShouldWriteMinidump(crackdown::ExitClassification::kUnhandledNativeException));
  CHECK(!crackdown::ShouldWriteMinidump(crackdown::ExitClassification::kHandledStartupFailure));
  CHECK(!crackdown::ShouldWriteMinidump(crackdown::ExitClassification::kWindowClose));
  CHECK(!crackdown::ShouldWriteMinidump(crackdown::ExitClassification::kSettingsRelaunch));
  CHECK(!crackdown::ShouldWriteMinidump(crackdown::ExitClassification::kUpdaterRestart));

  // First normal exit is kept on repeated shutdown; fatal failure during shutdown overrides normal exit.
  CHECK(lc.RecordExit(crackdown::ExitClassification::kLauncherQuit));
  CHECK(!lc.RecordExit(crackdown::ExitClassification::kNormalGuestExit));
  CHECK(lc.exit_classification() == crackdown::ExitClassification::kLauncherQuit);
  CHECK(lc.RecordExit(crackdown::ExitClassification::kUnhandledNativeException));
  CHECK(lc.exit_classification() == crackdown::ExitClassification::kUnhandledNativeException);
  // Once fatal, normal exit or lower-severity failure cannot overwrite it.
  CHECK(!lc.RecordExit(crackdown::ExitClassification::kWindowClose));
  CHECK(!lc.RecordExit(crackdown::ExitClassification::kTerminalGpuFailure));
  CHECK(lc.exit_classification() == crackdown::ExitClassification::kUnhandledNativeException);

  // Handled startup failure preserves phase and reason.
  lc.Reset();
  lc.RecordStartupFailure(crackdown::StartupPhase::kGameDataValidation, "Missing default.xex");
  CHECK(lc.startup_phase() == crackdown::StartupPhase::kGameDataValidation);
  CHECK(lc.exit_classification() == crackdown::ExitClassification::kHandledStartupFailure);
  CHECK(std::string(lc.failure_summary()) == "Missing default.xex");
  CHECK(!lc.RecordExit(crackdown::ExitClassification::kNormalGuestExit));
}

void TestUnsafePathRefusalAndIsolation() {
  std::printf("unsafe-path refusal and strict test directory isolation regressions\n");
  using namespace crackdown::test_isolation;
  const std::filesystem::path repo_root = RepoRootFromSrcDir();
  CHECK(!repo_root.empty());

  auto iso = MakeIsolatedTempDir("isolation");
  CHECK(iso.ok());
  if (!iso.ok()) return;
  const std::filesystem::path dir = iso.path();

  // 1. ValidateIsolatedTestRoot rejects all unsafe roots without touching the filesystem.
  CHECK(!ValidateIsolatedTestRoot({}, repo_root, false).ok);
  CHECK(!ValidateIsolatedTestRoot("logs", repo_root, false).ok);
  CHECK(!ValidateIsolatedTestRoot(".", repo_root, false).ok);
  CHECK(!ValidateIsolatedTestRoot("..", repo_root, false).ok);
  CHECK(!ValidateIsolatedTestRoot(dir.root_path(), repo_root, false).ok);
  CHECK(!ValidateIsolatedTestRoot(repo_root, repo_root, false).ok);
  CHECK(!ValidateIsolatedTestRoot(repo_root / "logs", repo_root, false).ok);
  CHECK(!ValidateIsolatedTestRoot(repo_root / "user_data", repo_root, false).ok);
  CHECK(!ValidateIsolatedTestRoot(repo_root.parent_path(), repo_root, false).ok);
  CHECK(!ValidateIsolatedTestRoot(dir / ".git", repo_root, false).ok);
  CHECK(!ValidateIsolatedTestRoot(dir / ".claude", repo_root, false).ok);
  CHECK(!ValidateIsolatedTestRoot(dir / "nonexistent", repo_root, /*require_canonical=*/true).ok);
  CHECK(ValidateIsolatedTestRoot(dir / "nonexistent", repo_root, /*require_canonical=*/true).canonical_failed);

  // 2. Failed fixture creation (unsafe base or non-directory base) fails closed; ChildPath & SafeCleanup refuse.
  auto rejected_repo = IsolatedTempDir::Create("bad", repo_root, repo_root);
  CHECK(!rejected_repo.ok());
  CHECK(rejected_repo.ChildPath("logs").empty());
  CHECK(!rejected_repo.SafeCleanup(repo_root));

  const auto rejected_repo_logs = IsolatedTempDir::Create("bad", repo_root, repo_root / "logs");
  CHECK(!rejected_repo_logs.ok());
  CHECK(rejected_repo_logs.ChildPath("crackdown_001.log").empty());

  const std::filesystem::path file_not_dir = iso.ChildPath("regular_file.txt");
  CHECK(!file_not_dir.empty());
  WriteFile(file_not_dir, "not a dir");
  const auto rejected_file_base = IsolatedTempDir::Create("bad", repo_root, file_not_dir);
  CHECK(!rejected_file_base.ok());
  CHECK(rejected_file_base.ChildPath("x.log").empty());

  // 3. ChildPath blocks traversal and absolute escape attempts.
  CHECK(iso.ChildPath("../escape.log").empty());
  CHECK(iso.ChildPath(repo_root / "logs" / "escape.log").empty());
  CHECK(iso.ChildPath(".git/config").empty());

  // 4. LogsFolder with isolated test roots never falls back to repository logs/.
  const std::filesystem::path iso_port = iso.ChildPath("port");
  const std::filesystem::path iso_user = iso.ChildPath("user");
  const std::filesystem::path resolved_logs = crackdown::LogsFolder(iso_port, iso_user, {}, false);
  CHECK(IsSameOrChildPath(resolved_logs, dir));
  CHECK(!IsSameOrChildPath(resolved_logs, repo_root));

  // 5. Production ValidateRetentionDirectory & EnforceLogRetention refuse unsafe paths with 0 removals.
  CHECK(!crackdown::ValidateRetentionDirectory({}));
  CHECK(!crackdown::ValidateRetentionDirectory(std::filesystem::path(".")));
  CHECK(!crackdown::ValidateRetentionDirectory(std::filesystem::path("..")));
  CHECK(!crackdown::ValidateRetentionDirectory(std::filesystem::path("logs")));
  CHECK(!crackdown::ValidateRetentionDirectory(dir / "nonexistent"));
  CHECK(!crackdown::ValidateRetentionDirectory(dir.root_path()));
  CHECK(!crackdown::ValidateRetentionDirectory(repo_root));
  const auto repo_res = crackdown::EnforceLogRetention(repo_root, {});
  CHECK(repo_res.rejected_unsafe_dir && repo_res.removed_files == 0);

  const std::filesystem::path fake_repo = iso.ChildPath("repo_root");
  CHECK(!fake_repo.empty());
  std::error_code mk_ec;
  std::filesystem::create_directories(fake_repo / ".git", mk_ec);
  CHECK(!mk_ec);
  CHECK(!crackdown::ValidateRetentionDirectory(fake_repo));
  const auto fake_repo_res = crackdown::EnforceLogRetention(fake_repo, {});
  CHECK(fake_repo_res.rejected_unsafe_dir && fake_repo_res.removed_files == 0);

  // Validate .claude rejection purely on the path without creating any .claude directory.
  const std::filesystem::path claude_dir = dir / "sub" / ".claude" / "logs";
  CHECK(!crackdown::ValidateRetentionDirectory(claude_dir));
  const auto claude_res = crackdown::EnforceLogRetention(claude_dir, {});
  CHECK(claude_res.rejected_unsafe_dir && claude_res.removed_files == 0);

  std::filesystem::remove_all(fake_repo / ".git", mk_ec);
  CHECK(!mk_ec);
  CHECK(iso.SafeCleanup(repo_root));
}

void TestPrivacyRedaction() {
  std::printf("privacy redaction for user paths and credentials\n");
  CHECK(crackdown::RedactSensitivePath("C:\\Users\\SauloB\\AppData\\Local\\Crackdown") ==
        "C:\\Users\\<user>\\AppData\\Local\\Crackdown");
  CHECK(crackdown::RedactSensitivePath("c:/users/Alice/Documents/save.bin") ==
        "c:/users/<user>/Documents/save.bin");
  CHECK(crackdown::RedactSensitivePath("C:\\Users\\Public\\Documents\\file.txt") ==
        "C:\\Users\\Public\\Documents\\file.txt");
  CHECK(crackdown::RedactSensitivePath("/home/bob/.local/share/crackdown") ==
        "/home/<user>/.local/share/crackdown");
  CHECK(crackdown::RedactSensitivePath("/Users/charlie/Library/Logs") ==
        "/Users/<user>/Library/Logs");

  const std::string redacted = crackdown::RedactSensitiveText(
      "auth Bearer secret_jwt.123 token=mySecret123 api_key=XYZ999 ghp_1234567890abcdef");
  CHECK(!Has(redacted, "secret_jwt.123"));
  CHECK(!Has(redacted, "mySecret123"));
  CHECK(!Has(redacted, "XYZ999"));
  CHECK(!Has(redacted, "ghp_1234567890abcdef"));
  CHECK(Has(redacted, "Bearer <redacted>"));
  CHECK(Has(redacted, "token=<redacted>"));
  CHECK(Has(redacted, "api_key=<redacted>"));
}

#if defined(_WIN32)

bool FailingWriter(const char*, uint32_t, void*, uint32_t* out_error) {
  if (out_error) *out_error = 0x80070005u;
  return false;
}

bool SlowWriter(const char*, uint32_t, void*, uint32_t*) {
  Sleep(250);
  return true;
}

std::wstring SelfExePath() {
  wchar_t path[MAX_PATH]{};
  GetModuleFileNameW(nullptr, path, MAX_PATH);
  return path;
}

std::string WideToUtf8(const std::wstring& w) {
  if (w.empty()) return {};
  const int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
  std::string s(static_cast<size_t>(len), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), len, nullptr, nullptr);
  s.resize(static_cast<size_t>(len) - 1);
  return s;
}

DWORD SpawnChild(const std::wstring& args, const std::filesystem::path& working_dir) {
  crackdown::test_isolation::ClearSessionLogEnvironment();
  std::wstring cmd = L"\"" + SelfExePath() + L"\" " + args;
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  const wchar_t* cwd = working_dir.empty() ? nullptr : working_dir.c_str();
  if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, cwd, &si, &pi)) {
    return 0xFFFFFFFFu;
  }
  DWORD code = 0xFFFFFFFFu;
  if (WaitForSingleObject(pi.hProcess, 25000) == WAIT_TIMEOUT) {
    TerminateProcess(pi.hProcess, code);
  } else {
    GetExitCodeProcess(pi.hProcess, &code);
  }
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return code;
}

struct WorkerCrashArgs {
  DWORD worker_tid = 0;
};

DWORD WINAPI CrashingWorkerThread(LPVOID param) {
  auto* args = static_cast<WorkerCrashArgs*>(param);
  args->worker_tid = GetCurrentThreadId();
  ULONG_PTR info[2] = {0, 0xCAFEBABEull};
  RaiseException(0xC0000005u, 0, 2, info);
  return 0;
}

int RunMinidumpChild(const std::wstring& mode, const std::string& log_path) {
  SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
  crackdown::SetCrashSessionContext("20261127-202020-p7777-face", "Release", "Direct3D 12");
  crackdown::InstallCrashReporting(log_path.c_str());
  if (mode == L"worker-crash") {
    WorkerCrashArgs args{};
    HANDLE t = CreateThread(nullptr, 0, CrashingWorkerThread, &args, 0, nullptr);
    if (t) {
      WaitForSingleObject(t, INFINITE);
      CloseHandle(t);
    }
    return 0;
  }
  if (mode == L"startup-failure") {
    crackdown::GlobalLifecycle().RecordStartupFailure(crackdown::StartupPhase::kGameDataValidation,
                                                      "Missing game data");
    WriteFile(log_path, "STARTUP FAILURE (game_data_validation): Missing game data\n");
    crackdown::ShutdownCrashDumpSupport();
    return 1;
  }
  return 0;
}

bool MinidumpContainsExceptionThread(const std::filesystem::path& dmp_path, uint32_t expected_tid) {
  HANDLE file = CreateFileW(dmp_path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return false;
  HANDLE mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
  if (!mapping) {
    CloseHandle(file);
    return false;
  }
  void* view = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0);
  bool matched = false;
  if (view) {
    PMINIDUMP_DIRECTORY dir = nullptr;
    PVOID stream = nullptr;
    ULONG stream_size = 0;
    if (MiniDumpReadDumpStream(view, ExceptionStream, &dir, &stream, &stream_size) && stream &&
        stream_size >= sizeof(MINIDUMP_EXCEPTION_STREAM)) {
      const auto* exc = static_cast<const MINIDUMP_EXCEPTION_STREAM*>(stream);
      matched = (exc->ThreadId == expected_tid && exc->ExceptionRecord.ExceptionCode == 0xC0000005u);
    }
    UnmapViewOfFile(view);
  }
  CloseHandle(mapping);
  CloseHandle(file);
  return matched;
}

void TestWindowsMinidumpSuite() {
  std::printf("Windows minidump path, duplicate guard, failure, timeout, and isolated child dump\n");
  char buf[256]{};
  CHECK(crackdown::CrashDumpPath("C:\\logs\\crackdown_abc.log", 1, buf, sizeof(buf)));
  CHECK(std::string(buf) == "C:\\logs\\crackdown_abc.dmp");
  CHECK(crackdown::CrashDumpPath("C:\\logs\\crackdown_abc.log", 2, buf, sizeof(buf)));
  CHECK(std::string(buf) == "C:\\logs\\crackdown_abc_2.dmp");
  CHECK(!crackdown::CrashDumpPath("no_extension", 1, buf, sizeof(buf)));

  CHECK(crackdown::InstallCrashDumpSupport());
  CHECK(crackdown::CrashDumpSupportInstalled());

  // Writer failure + duplicate dump prevention.
  crackdown::crash_dump_detail::ResetCrashDumpStateForTest();
  crackdown::crash_dump_detail::SetMinidumpWriterForTest(&FailingWriter);
  EXCEPTION_RECORD rec{};
  CONTEXT ctx{};
  EXCEPTION_POINTERS fake_ptrs{&rec, &ctx};
  char status[256]{};
  CHECK(!crackdown::WriteCrashMinidump("C:\\tmp\\crackdown_test.log", "sid1", &fake_ptrs,
                                       GetCurrentThreadId(), status, sizeof(status), 5000));
  CHECK(Has(status, "failed (error 0x80070005)"));
  // Second call for same failure is suppressed.
  CHECK(!crackdown::WriteCrashMinidump("C:\\tmp\\crackdown_test.log", "sid1", &fake_ptrs,
                                       GetCurrentThreadId(), status, sizeof(status), 5000));
  CHECK(Has(status, "duplicate"));

  // Bounded wait timeout.
  crackdown::crash_dump_detail::ResetCrashDumpStateForTest();
  crackdown::crash_dump_detail::SetMinidumpWriterForTest(&SlowWriter);
  CHECK(!crackdown::WriteCrashMinidump("C:\\tmp\\crackdown_test.log", "sid2", &fake_ptrs,
                                       GetCurrentThreadId(), status, sizeof(status), 30));
  CHECK(Has(status, "timed out"));
  Sleep(300);  // let SlowWriter finish before shutdown
  crackdown::crash_dump_detail::ResetCrashDumpStateForTest();
  crackdown::ShutdownCrashDumpSupport();
  CHECK(!crackdown::CrashDumpSupportInstalled());

  // Isolated child process: worker-thread crash creates valid MDMP with exact worker thread ID.
  auto iso = MakeIsolatedTempDir("minidump_child");
  CHECK(iso.ok());
  if (!iso.ok()) return;
  const std::filesystem::path dir = iso.path();
  const std::filesystem::path log = iso.ChildPath("crackdown_20261127-202020-p7777-face.log");
  const std::filesystem::path dmp = iso.ChildPath("crackdown_20261127-202020-p7777-face.dmp");
  CHECK(!log.empty() && !dmp.empty());
  CHECK(SpawnChild(L"--child worker-crash \"" + log.wstring() + L"\"", dir) == 0xC0000005u);
  CHECK(crackdown::ValidateMinidumpHeader(dmp));
  const std::string log_text = ReadFile(log);
  CHECK(Has(log_text, "CRASH REPORT"));
  CHECK(Has(log_text, "Session ID: 20261127-202020-p7777-face"));
  CHECK(Has(log_text, "Minidump: crackdown_20261127-202020-p7777-face.dmp"));

  // Extract faulting Thread ID from log and confirm it matches the minidump ExceptionStream ThreadId!
  const size_t tid_pos = log_text.find("Thread ID: ");
  CHECK(tid_pos != std::string::npos);
  if (tid_pos != std::string::npos) {
    const uint32_t logged_tid = static_cast<uint32_t>(std::strtoul(log_text.c_str() + tid_pos + 11, nullptr, 10));
    CHECK(logged_tid != 0);
    CHECK(MinidumpContainsExceptionThread(dmp, logged_tid));
  }

  // Handled startup failure must preserve log and NOT generate a minidump.
  const std::filesystem::path startup_log = iso.ChildPath("crackdown_20261127-202021-p7778-0001.log");
  const std::filesystem::path startup_dmp = iso.ChildPath("crackdown_20261127-202021-p7778-0001.dmp");
  CHECK(SpawnChild(L"--child startup-failure \"" + startup_log.wstring() + L"\"", dir) == 1);
  CHECK(std::filesystem::exists(startup_log));
  CHECK(!std::filesystem::exists(startup_dmp));

  CHECK(iso.SafeCleanup());
}

#endif

}  // namespace

int main() {
#if defined(_WIN32)
  int argc = 0;
  LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  if (argv && argc >= 4 && std::wstring_view(argv[1]) == L"--child") {
    const std::wstring mode = argv[2];
    const std::string log = WideToUtf8(argv[3]);
    LocalFree(argv);
    return RunMinidumpChild(mode, log);
  }
  if (argv) {
    LocalFree(argv);
  }
#endif

  TestPowerPcRegisterSerialization();
  TestSessionIdentityAndConcurrentCreation();
  TestHardwareAndSessionHeader();
  TestBoundedDiagnosticHistoryAndGpuIntegration();
  TestStartupSteps();
  TestLifecycleClassificationAndPriority();
  TestUnsafePathRefusalAndIsolation();
  TestPrivacyRedaction();
#if defined(_WIN32)
  TestWindowsMinidumpSuite();
#endif
  return check::Finish("lote4_diagnostics_tests");
}

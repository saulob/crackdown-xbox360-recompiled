// Exit Game with guest threads still alive, on the real kernel and runtime: the main guest thread terminates the
// title while a worker sleeps in its 500 ms KeDelayExecutionThread loop (the game's polling worker), one waits on a
// periodic timer that termination cancels and one runs guest code; then the title runtime is unloaded and the app shut
// down as TitleApp does after the title exits. No guest code may run once the main thread has finished, and
// TerminateTitle must have stopped every other guest thread by then. A last case adds a thread that never reaches a
// kernel wait: v0.12 waits runtime.terminate_timeout_ms for it, then forces it out of recompiled code and the title
// still ends, with no guest code after it.
// Each case runs in a child process, as it can crash.
// Run: crackdown_title_thread_shutdown_tests [runs]

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>

#include <rex/app/app.h>
#include <rex/cli.h>
#include <rex/kernel/object/kernel_thread.h>
#include <rex/kernel/object/object_table.h>
#include <rex/kernel/object/timer_object.h>
#include <rex/kernel/recompiled_module.h>
#include <rex/kernel/runtime_settings.h>
#include <rex/kernel/thread_registry.h>
#include <rex/kernel/title_runtime.h>
#include <rex/ppc/image.h>
#include <rex/ppc/recompiled_code.h>

#include "setting_access.h"
#include "title_runtime_support.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace {

using Clock = std::chrono::steady_clock;
using rex::kernel::KernelThread;
using rex::kernel::TimerObject;
using rex::kernel::TitleRuntime;
using rex::kernel::X_HANDLE;

constexpr uint32_t kCodeBase = 0x82000000;
constexpr uint32_t kPollerEntry = kCodeBase + 0x100;
constexpr uint32_t kTimerEntry = kCodeBase + 0x200;
constexpr uint32_t kBusyEntry = kCodeBase + 0x300;
constexpr uint32_t kMainEntry = kCodeBase + 0x400;
constexpr uint32_t kRunawayEntry = kCodeBase + 0x500;
constexpr uint32_t kNormalExitEntry = kCodeBase + 0x600;

// Relative kernel intervals, in 100 ns units.
constexpr int64_t kPollerSleep = -500 * 10000;
constexpr int64_t kShortSleep = -1 * 10000;
constexpr auto kBusyRound = std::chrono::milliseconds(30);
// Longer than the poller's sleep: a poller left running wakes up and runs again within it.
constexpr auto kAfterTeardown = std::chrono::milliseconds(1200);
constexpr auto kChildLimit = std::chrono::seconds(20);
// runtime.terminate_timeout_ms for the runaway case, and how far past it the forced stop may take.
constexpr auto kRunawayTimeout = std::chrono::milliseconds(300);
constexpr auto kForceStopSlack = std::chrono::milliseconds(5000);

enum ChildExit {
  kOk = 0,
  kSetupFailed = 2,
  kLateGuestCode = 3,
  kStillRunning = 4,
  kForcedBeforeTimeout = 5,
  kForcedTooLate = 6
};

struct Title {
  TitleRuntime* runtime = nullptr;
  X_HANDLE timer = 0;
  uint32_t scratch = 0;
  std::atomic<bool> poller_asleep{false};
  std::atomic<bool> normal_exited{false};
  std::atomic<bool> finished{false};
  std::atomic<bool> teardown{false};
  std::atomic<int> late_rounds{0};
  std::atomic<int64_t> terminate_begin{0};
};
Title title;

void Delay(int64_t interval) {
  KernelThread::GetCallingThread()->Delay(0, 0, uint64_t(interval));
}

// One round of guest work: guest memory is touched as the game's workers do.
REX_RECOMPILED_CODE_SECTION void GuestRound(uint8_t* base, uint32_t slot) {
  if (title.finished.load() && title.late_rounds.fetch_add(1) == 0) {
    std::printf("    guest code ran after the title finished%s\n",
                title.teardown.load() ? ", during or after the runtime teardown" : "");
    std::fflush(stdout);
  }
  auto* word = reinterpret_cast<volatile uint32_t*>(base + title.scratch + slot * 4);
  *word = *word + 1;
}

REX_RECOMPILED_CODE_SECTION REX_FUNC(Poller) {
  for (;;) {
    GuestRound(base, 0);
    title.poller_asleep.store(true);
    Delay(kPollerSleep);
  }
}

// The game's 10 ms timer thread: a periodic timer without a routine, which termination cancels.
REX_FUNC(TimerWaiter) {
  auto timer = title.runtime->GetObjectTable().Get<TimerObject>(title.timer);
  timer->Set(*title.runtime, -10 * 10000, 10, 0, 0, false);
  for (;;) {
    GuestRound(base, 1);
    title.runtime->GetThreadRegistry().GetObjectWaiter().WaitGuestObject(title.timer, 0, 0, 0, nullptr);
  }
}

REX_FUNC(Busy) {
  for (;;) {
    GuestRound(base, 2);
    const auto until = Clock::now() + kBusyRound;
    while (Clock::now() < until) {
      auto* word = reinterpret_cast<volatile uint32_t*>(base + title.scratch + 12);
      *word = *word + 1;
    }
    Delay(kShortSleep);
  }
}

REX_RECOMPILED_CODE_SECTION REX_FUNC(Runaway) {
  for (;;) {
    GuestRound(base, 3);
  }
}

REX_FUNC(NormalExit) {
  GuestRound(base, 4);
  title.normal_exited.store(true);
}

// Exit Game: XamLoaderLaunchTitle terminates the title on the main thread. The poller has just fallen asleep, so
// its sleep outlasts the termination.
REX_FUNC(Main) {
  static_cast<void>(base);
  while (!title.poller_asleep.load() || !title.normal_exited.load()) {
    Delay(kShortSleep);
  }
  Delay(-20 * 10000);
  title.terminate_begin.store(Clock::now().time_since_epoch().count());
  title.runtime->GetTitleExit().TerminateTitle();
}

const PPCFuncMapping kMappings[] = {{kPollerEntry, Poller},
                                   {kTimerEntry, TimerWaiter},
                                   {kBusyEntry, Busy},
                                   {kMainEntry, Main},
                                   {kRunawayEntry, Runaway},
                                   {kNormalExitEntry, NormalExit},
                                   {0, nullptr}};

X_HANDLE Start(TitleRuntime& runtime, uint32_t entry, bool main) {
  auto thread = std::make_unique<KernelThread>(runtime, 64 * 1024, 0, entry, 0, 0, true, main);
  auto launched = runtime.GetThreadRegistry().Launch(std::move(thread));
  return launched ? *launched : 0;
}

bool IsRunning(TitleRuntime& runtime, X_HANDLE handle) {
  const auto thread = runtime.GetThreadRegistry().FindByHandle(handle);
  return thread && thread->IsRunning();
}

class HostApp final : public rex::app::App {
 public:
  HostApp() : App("crackdown_title_thread_shutdown_tests") {}
};

int RunChild(bool runaway) {
  const auto user_data = std::filesystem::temp_directory_path() / "crackdown_title_thread_shutdown_tests";
  std::filesystem::create_directories(user_data);
  HostApp app;
  const std::string root_argument = "--app.root=" + user_data.string();
  if (!app.Init(rex::CLIArgList::Parse(std::vector<std::string>{root_argument}))) {
    return kSetupFailed;
  }
  if (!crackdown::SetSettingText("title.entry", "")) {
    return kSetupFailed;
  }
  if (!rex::ppc::AddRecompiledCode(REX_RECOMPILED_CODE())) {
    return kSetupFailed;
  }
  rex::ppc::PPCImage image{};
  image.code_base = kCodeBase;
  image.code_size = 0x1000;
  image.image_base = kCodeBase;
  image.image_size = 0x10000;
  image.func_mappings = kMappings;
  rex::kernel::RecompiledModule code("crackdown_test_code", image);
  auto runtime = crackdown::test::MakeTitleRuntime(code);
  if (!runtime) {
    return kSetupFailed;
  }
  title.runtime = runtime.get();
  if (runaway && !runtime->GetRuntimeSettings().terminate_timeout_ms.Set(uint32_t(kRunawayTimeout.count()))) {
    return kSetupFailed;
  }
  if (!runtime->Load()) {
    return kSetupFailed;
  }
  title.scratch = runtime->GetGuestHeap().SystemHeapAlloc(64);
  auto timer = runtime->GetObjectTable().Emplace<TimerObject>({}, 1u);
  if (!timer) {
    return kSetupFailed;
  }
  title.timer = *timer;

  const X_HANDLE poller = Start(*runtime, kPollerEntry, false);
  const X_HANDLE timer_waiter = Start(*runtime, kTimerEntry, false);
  const X_HANDLE busy = Start(*runtime, kBusyEntry, false);
  const X_HANDLE normal_exit = Start(*runtime, kNormalExitEntry, false);
  const X_HANDLE runaway_thread = runaway ? Start(*runtime, kRunawayEntry, false) : 0;
  const X_HANDLE main_thread = Start(*runtime, kMainEntry, true);
  if (!poller || !timer_waiter || !busy || !normal_exit || (runaway && !runaway_thread) || !main_thread) {
    return kSetupFailed;
  }

  // The title monitor's wait, then TitleApp unloading the runtime and shutting the app down.
  runtime->GetThreadRegistry().GetObjectWaiter().WaitGuestObject(main_thread, 0, 0, 0, nullptr);
  title.finished.store(true);
  const auto terminate_elapsed =
      std::chrono::duration_cast<std::chrono::milliseconds>(
          Clock::now() - Clock::time_point(Clock::duration(title.terminate_begin.load())));
  const bool poller_alive = IsRunning(*runtime, poller);
  const bool runaway_alive = runaway && IsRunning(*runtime, runaway_thread);
  std::printf("    title finished after %lld ms; the polling worker is %s\n", static_cast<long long>(terminate_elapsed.count()),
              poller_alive ? "still running" : "gone");
  std::fflush(stdout);
  for (const X_HANDLE handle : {main_thread, poller, timer_waiter, busy, normal_exit, runaway_thread, title.timer}) {
    rex::kernel::CloseOwned(runtime->GetObjectTable(), handle);
  }

  title.teardown.store(true);
  const auto teardown_start = Clock::now();
  runtime.reset();
  app.Shutdown();
  std::printf("    runtime torn down in %.1f ms\n",
              std::chrono::duration<double, std::milli>(Clock::now() - teardown_start).count());
  std::fflush(stdout);
  std::this_thread::sleep_for(kAfterTeardown);

  const int late = title.late_rounds.load();
  std::printf("    guest rounds after the title finished: %d\n", late);
  std::fflush(stdout);
  if (late) {
    return kLateGuestCode;
  }
  if (poller_alive || runaway_alive) {
    return kStillRunning;
  }
  if (runaway && terminate_elapsed < kRunawayTimeout) {
    return kForcedBeforeTimeout;
  }
  if (runaway && terminate_elapsed > kRunawayTimeout + kForceStopSlack) {
    return kForcedTooLate;
  }
  return kOk;
}

enum class Outcome { kOk, kHang, kCrash, kLate, kStill, kFailed };

const char* Describe(Outcome outcome) {
  switch (outcome) {
    case Outcome::kOk:
      return "ok";
    case Outcome::kHang:
      return "HANG (killed)";
    case Outcome::kCrash:
      return "CRASH";
    case Outcome::kLate:
      return "LATE GUEST CODE";
    case Outcome::kStill:
      return "THREAD STILL RUNNING AFTER TERMINATE";
    default:
      return "FAILED";
  }
}

Outcome FromExitCode(unsigned code, unsigned expected) {
  return code == expected ? Outcome::kOk
         : code == kLateGuestCode ? Outcome::kLate
         : code == kStillRunning  ? Outcome::kStill
                                  : Outcome::kFailed;
}

#if defined(_WIN32)
Outcome Spawn(const char* self, const char* mode, unsigned expected) {
  std::string command = std::string("\"") + self + "\" " + mode;
  STARTUPINFOA startup{};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION process{};
  if (!CreateProcessA(nullptr, command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process)) {
    return Outcome::kFailed;
  }
  CloseHandle(process.hThread);
  const DWORD limit = DWORD(std::chrono::duration_cast<std::chrono::milliseconds>(kChildLimit).count());
  Outcome outcome;
  if (WaitForSingleObject(process.hProcess, limit) == WAIT_TIMEOUT) {
    TerminateProcess(process.hProcess, 1);
    WaitForSingleObject(process.hProcess, INFINITE);
    outcome = Outcome::kHang;
  } else {
    DWORD code = 1;
    GetExitCodeProcess(process.hProcess, &code);
    outcome = code >= 0xC0000000 ? Outcome::kCrash : FromExitCode(code, expected);
  }
  CloseHandle(process.hProcess);
  return outcome;
}
#else
Outcome Spawn(const char* self, const char* mode, unsigned expected) {
  char* argv[] = {const_cast<char*>(self), const_cast<char*>(mode), nullptr};
  pid_t pid = 0;
  if (posix_spawn(&pid, self, nullptr, nullptr, argv, environ) != 0) {
    return Outcome::kFailed;
  }
  const auto deadline = Clock::now() + kChildLimit;
  int status = 0;
  while (waitpid(pid, &status, WNOHANG) == 0) {
    if (Clock::now() >= deadline) {
      kill(pid, SIGKILL);
      waitpid(pid, &status, 0);
      return Outcome::kHang;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  if (WIFSIGNALED(status)) {
    return Outcome::kCrash;
  }
  return WIFEXITED(status) ? FromExitCode(unsigned(WEXITSTATUS(status)), expected) : Outcome::kFailed;
}
#endif

}  // namespace

int main(int argc, char** argv) {
  if (argc == 2 && (std::strcmp(argv[1], "child") == 0 || std::strcmp(argv[1], "runaway") == 0)) {
    return RunChild(std::strcmp(argv[1], "runaway") == 0);
  }
  const int runs = argc > 1 ? std::max(1, std::atoi(argv[1])) : 5;
  int failures = 0;
  for (int i = 0; i <= runs; ++i) {
    const bool runaway = i == runs;
    if (runaway) {
      std::printf("guest thread that never waits\n");
    } else {
      std::printf("run %d\n", i + 1);
    }
    std::fflush(stdout);
    const Outcome outcome = Spawn(argv[0], runaway ? "runaway" : "child", kOk);
    std::printf("  %s\n", Describe(outcome));
    failures += outcome != Outcome::kOk;
  }
  std::printf("%s: %d of %d shutdowns failed\n", failures ? "FAIL" : "PASS", failures, runs + 1);
  return failures ? 1 : 0;
}

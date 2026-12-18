// Headless runtime test: the game's mixer callback and its PCM firewall hook run on a guest thread while the runtime is
// shut down. The hook must keep using valid guest memory, including in a window where the process runtime is already
// cleared (crackdown_009: the firewall read guest 0x40251B80 as a host address and crashed). v0.15 stops the guest and
// audio threads before it clears the process runtime, so that window no longer opens; if an SDK opens it, the hook is
// checked there too. The mixer must not run once the runtime is torn down.
// Each run is a child process, as the failure is an access violation.
// Run: crackdown_guest_memory_shutdown_tests [runs]

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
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
#include <rex/kernel/recompiled_module.h>
#include <rex/kernel/thread_registry.h>
#include <rex/kernel/title_runtime.h>
#include <rex/ppc/image.h>
#include <rex/ppc/recompiled_code.h>

#include "audio_pcm_firewall.h"
#include "guest_memory.h"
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

void crackdown_audio_pcm_firewall(PPCRegister& samples);

namespace {

using Clock = std::chrono::steady_clock;
using rex::kernel::KernelThread;
using rex::kernel::TitleRuntime;
using rex::kernel::X_HANDLE;

constexpr uint32_t kCodeBase = 0x82000000;
constexpr uint32_t kMixerEntry = kCodeBase + 0x100;
constexpr uint32_t kFrameBytes = uint32_t(crackdown::kPcmFirewallSamples * sizeof(uint32_t));
constexpr int kWindowRounds = 16;
constexpr int kRunningRounds = 64;
constexpr auto kChildLimit = std::chrono::seconds(20);

constexpr auto kAfterTeardown = std::chrono::milliseconds(300);

enum ChildExit { kOk = 0, kSetupFailed = 2, kWrongBase = 3, kNotSanitized = 4, kStillMixing = 5, kHostBase = 6 };

struct Title {
  uint32_t frame = 0;
  std::atomic<int> running_rounds{0};
  std::atomic<int> window_rounds{0};
  std::atomic<int> rounds{0};
  std::atomic<int> wrong_base{0};
  std::atomic<int> not_sanitized{0};
};
Title title;

void PoisonFrame(uint8_t* base) {
  const uint32_t nan = std::byteswap(std::bit_cast<uint32_t>(std::nanf("")));
  for (uint32_t offset = 0; offset < kFrameBytes; offset += 4) {
    std::memcpy(base + title.frame + offset, &nan, sizeof(nan));
  }
}

bool FrameSilent(uint8_t* base) {
  for (uint32_t offset = 0; offset < kFrameBytes; offset += 4) {
    uint32_t word;
    std::memcpy(&word, base + title.frame + offset, sizeof(word));
    if (word != 0) {
      return false;
    }
  }
  return true;
}

// The mixer callback as the audio worker runs it: mix a frame, then the firewall hook before the submit. It spins
// without a kernel wait, so the stop reaches it only when the runtime forces it out. If shutdown clears the process
// runtime while it runs, it mixes in that window, then waits so the stop reaches it.
REX_RECOMPILED_CODE_SECTION REX_FUNC(Mixer) {
  for (;;) {
    const bool in_window = REX_RUNTIME() == nullptr;
    PoisonFrame(base);
    PPCRegister samples{};
    samples.u64 = title.frame;
    crackdown_audio_pcm_firewall(samples);
    title.wrong_base += crackdown::guest::Membase() != base;
    title.not_sanitized += !FrameSilent(base);
    title.rounds.fetch_add(1);
    if (!in_window) {
      ++title.running_rounds;
      continue;
    }
    if (title.window_rounds.fetch_add(1) + 1 >= kWindowRounds) {
      KernelThread::GetCallingThread()->Delay(0, 0, uint64_t(-1 * 10000));
    }
  }
}

const PPCFuncMapping kMappings[] = {{kMixerEntry, Mixer}, {0, nullptr}};

class HostApp final : public rex::app::App {
 public:
  HostApp() : App("crackdown_guest_memory_shutdown_tests") {}
};

int RunChild() {
  const auto user_data = std::filesystem::temp_directory_path() / "crackdown_guest_memory_shutdown_tests";
  std::filesystem::create_directories(user_data);
  HostApp app;
  const std::string root_argument = "--app.root=" + user_data.string();
  if (!app.Init(rex::CLIArgList::Parse(std::vector<std::string>{root_argument}))) {
    return kSetupFailed;
  }
  if (!crackdown::SetSettingText("title.entry", "") || !rex::ppc::AddRecompiledCode(REX_RECOMPILED_CODE())) {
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
  if (!runtime || !runtime->Load()) {
    return kSetupFailed;
  }
  if (crackdown::guest::Membase() != runtime->GetMembase().GetBase()) {
    return kHostBase;
  }
  title.frame = runtime->GetGuestHeap().SystemHeapAlloc(kFrameBytes);
  auto thread = std::make_unique<KernelThread>(*runtime, 64 * 1024, 0, kMixerEntry, 0, 0, true, false);
  auto mixer = runtime->GetThreadRegistry().Launch(std::move(thread));
  if (!title.frame || !mixer) {
    return kSetupFailed;
  }
  while (title.running_rounds.load() < kRunningRounds) {
    std::this_thread::yield();
  }
  rex::kernel::CloseOwned(runtime->GetObjectTable(), *mixer);
  std::printf("    mixer rounds before shutdown: %d\n", title.running_rounds.load());
  std::fflush(stdout);

  runtime.reset();
  const bool host_base_cleared = crackdown::guest::Membase() == nullptr;
  app.Shutdown();

  std::printf("    mixer rounds after the runtime was cleared: %d\n", title.window_rounds.load());
  std::fflush(stdout);
  const int rounds_at_teardown = title.rounds.load();
  std::this_thread::sleep_for(kAfterTeardown);
  if (title.rounds.load() != rounds_at_teardown) {
    return kStillMixing;
  }
  if (title.wrong_base.load() || !host_base_cleared) {
    return kWrongBase;
  }
  if (title.not_sanitized.load()) {
    return kNotSanitized;
  }
  return kOk;
}

const char* Describe(unsigned code, bool crashed, bool hung) {
  if (hung) return "HANG (killed)";
  if (crashed) return "CRASH (the hook read guest memory without a base)";
  switch (code) {
    case kOk:
      return "ok";
    case kWrongBase:
      return "FAIL: the hook did not use the thread's guest memory base";
    case kNotSanitized:
      return "FAIL: the firewall left samples unsanitized during shutdown";
    case kStillMixing:
      return "FAIL: the mixer kept running after the runtime was torn down";
    case kHostBase:
      return "FAIL: a host thread does not see the loaded runtime's base";
    default:
      return "FAIL: setup";
  }
}

#if defined(_WIN32)
bool Spawn(const char* self) {
  std::string command = std::string("\"") + self + "\" child";
  STARTUPINFOA startup{};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION process{};
  if (!CreateProcessA(nullptr, command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process)) {
    std::printf("  FAIL: cannot start the child\n");
    return false;
  }
  CloseHandle(process.hThread);
  const DWORD limit = DWORD(std::chrono::duration_cast<std::chrono::milliseconds>(kChildLimit).count());
  bool hung = false;
  DWORD code = 1;
  if (WaitForSingleObject(process.hProcess, limit) == WAIT_TIMEOUT) {
    TerminateProcess(process.hProcess, 1);
    WaitForSingleObject(process.hProcess, INFINITE);
    hung = true;
  } else {
    GetExitCodeProcess(process.hProcess, &code);
  }
  CloseHandle(process.hProcess);
  const bool crashed = !hung && code >= 0xC0000000;
  std::printf("  %s\n", Describe(code, crashed, hung));
  return !hung && !crashed && code == kOk;
}
#else
bool Spawn(const char* self) {
  char* argv[] = {const_cast<char*>(self), const_cast<char*>("child"), nullptr};
  pid_t pid = 0;
  if (posix_spawn(&pid, self, nullptr, nullptr, argv, environ) != 0) {
    std::printf("  FAIL: cannot start the child\n");
    return false;
  }
  const auto deadline = Clock::now() + kChildLimit;
  int status = 0;
  bool hung = false;
  while (waitpid(pid, &status, WNOHANG) == 0) {
    if (Clock::now() >= deadline) {
      kill(pid, SIGKILL);
      waitpid(pid, &status, 0);
      hung = true;
      break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  const bool crashed = !hung && WIFSIGNALED(status);
  const unsigned code = WIFEXITED(status) ? unsigned(WEXITSTATUS(status)) : 1u;
  std::printf("  %s\n", Describe(code, crashed, hung));
  return !hung && !crashed && code == kOk;
}
#endif

}  // namespace

int main(int argc, char** argv) {
  if (argc == 2 && std::strcmp(argv[1], "child") == 0) {
    return RunChild();
  }
  if (crackdown::guest::Membase() != nullptr) {
    std::printf("FAIL: a host thread sees a guest memory base without a runtime\n");
    return 1;
  }
  const int runs = argc > 1 ? std::max(1, std::atoi(argv[1])) : 3;
  int failures = 0;
  for (int i = 0; i < runs; ++i) {
    std::printf("run %d\n", i + 1);
    std::fflush(stdout);
    failures += !Spawn(argv[0]);
  }
  std::printf("%s: %d of %d shutdowns failed\n", failures ? "FAIL" : "PASS", failures, runs);
  return failures ? 1 : 0;
}

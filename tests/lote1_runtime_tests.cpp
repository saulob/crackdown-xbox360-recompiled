// Headless runtime regression tests for Lote 1 hardening patches.
// Exercises real SDK code paths: physical heap release/protect/watches, 0xE0000000 4 KiB
// physical offset, host FP exception masks, kernel object refs/sockets, and guest thread shutdown.

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#if defined(__x86_64__) || defined(_M_X64)
#include <immintrin.h>
#endif

#include <rex/app/app.h>
#include <rex/cli.h>
#include <rex/kernel/heap.h>
#include <rex/kernel/object/kernel_thread.h>
#include <rex/kernel/object/object_table.h>
#include <rex/kernel/recompiled_module.h>
#include <rex/kernel/thread_registry.h>
#include <rex/kernel/types/thread.h>
#include <rex/kernel/title_runtime.h>
#include <rex/ppc/context.h>
#include <rex/ppc/image.h>
#include <rex/ppc/recompiled_code.h>

#include "setting_access.h"
#include "object_app.h"
#include "title_runtime_support.h"
#include "xam/socket_object.h"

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

extern "C" {
REX_FUNC(__imp__KfAcquireSpinLock);
REX_FUNC(__imp__ObReferenceObject);
REX_FUNC(__imp__ObDereferenceObject);
}

namespace {

int g_failures = 0;

void Expect(bool cond, const char* expr, int line) {
  if (!cond) {
    std::printf("  FAIL line %d: %s\n", line, expr);
    std::fflush(stdout);
    ++g_failures;
  }
}

#define EXPECT(expr) Expect(static_cast<bool>(expr), #expr, __LINE__)

using rex::kernel::KernelThread;
using rex::kernel::TitleRuntime;
using rex::kernel::X_HANDLE;

constexpr auto kTitleExit = rex::kernel::TitleUnloadReason::kTitleExit;
constexpr uint32_t kReserveCommit = rex::kernel::kMemoryAllocationReserve | rex::kernel::kMemoryAllocationCommit;
constexpr uint32_t kReadWrite = rex::kernel::kMemoryProtectRead | rex::kernel::kMemoryProtectWrite;

std::atomic<int> g_watch_hits{0};

std::pair<uint32_t, uint32_t> CountWatchHit(void*, uint32_t, uint32_t, bool) {
  g_watch_hits.fetch_add(1, std::memory_order_relaxed);
  return {0, UINT32_MAX};
}

class HostApp final : public rex::test::ObjectApp<rex::app::App> {
 public:
  HostApp() : ObjectApp("crackdown_lote1_runtime_tests") {}
};

rex::ppc::PPCImage MakeImage(const PPCFuncMapping* mappings) {
  rex::ppc::PPCImage image{};
  image.code_base = 0x82000000;
  image.code_size = 0x1000;
  image.image_base = 0x82000000;
  image.image_size = 0x10000;
  image.func_mappings = mappings;
  return image;
}

bool StartApp(HostApp& app, const std::filesystem::path& user_data) {
  std::filesystem::create_directories(user_data);
  const std::string root_argument = "--app.root=" + user_data.string();
  if (!app.Init(rex::CLIArgList::Parse(std::vector<std::string>{root_argument}))) {
    return false;
  }
  return crackdown::SetSettingText("title.entry", "");
}

// Runs the body on a kernel host thread, which has a guest context for the exports, and waits for it.
bool RunOnKernelThread(TitleRuntime& runtime, std::function<void()> body) {
  auto thread = std::make_unique<KernelThread>(runtime, 64 * 1024, 0, [&body]() -> int {
    body();
    return 0;
  });
  auto launched = runtime.GetThreadRegistry().Launch(std::move(thread));
  if (!launched) {
    return false;
  }
  runtime.GetThreadRegistry().GetObjectWaiter().WaitGuestObject(*launched, 0, 0, 0, nullptr);
  rex::kernel::CloseOwned(runtime.GetObjectTable(), *launched);
  return true;
}

void TestPhysicalHeapReleaseAndProtect() {
  std::printf("[1] PhysicalHeap release failure paths, Protect watch preservation, 0xE0000000 offset\n");
  rex::kernel::GuestAddressSpace memory;
  EXPECT(memory.Initialize());

  auto* heap_a0 = memory.LookupHeap(0xA0000000);
  auto* heap_e0 = memory.LookupHeap(0xE0000000);
  EXPECT(heap_a0 != nullptr);
  EXPECT(heap_e0 != nullptr);
  if (!heap_a0 || !heap_e0) return;

  // Release failure paths: double release, non-start address, out-of-bounds.
  uint32_t addr = 0;
  EXPECT(heap_a0->Alloc(0x20000, 0x10000, kReserveCommit, kReadWrite, false, &addr));
  EXPECT(!heap_a0->Release(addr + 0x10000, nullptr));
  EXPECT(!heap_a0->Release(0x9FFF0000, nullptr));
  EXPECT(heap_a0->Release(addr, nullptr));
  EXPECT(!heap_a0->Release(addr, nullptr));

  // A Protect that only restricts access never notifies the watchers, rejected or not, so the watch survives it.
  uint32_t watched = 0;
  EXPECT(heap_a0->Alloc(0x10000, 0x10000, kReserveCommit, kReadWrite, false, &watched));
  void* cb = memory.RegisterPhysicalMemoryInvalidationCallback(CountWatchHit, nullptr);
  g_watch_hits.store(0);
  const uint32_t phys = memory.GetPhysicalAddress(watched);
  memory.EnablePhysicalMemoryAccessCallbacks(phys, 0x10000, true, false);

  constexpr uint32_t kReadOnly = rex::kernel::kMemoryProtectRead;
  EXPECT(!heap_a0->Protect(watched, 0x20000, kReadOnly));
  EXPECT(!heap_a0->Protect(watched, 0, kReadOnly));
  EXPECT(g_watch_hits.load() == 0);

  // A real write fault on the watched page still triggers the invalidation callback.
  auto* phys_heap_a0 = static_cast<rex::kernel::PhysicalHeap*>(heap_a0);
  EXPECT(phys_heap_a0->TriggerCallbacks(watched, 1, true, false));
  EXPECT(g_watch_hits.load() == 1);

  // A Protect that makes the range writable notifies the watchers before it validates the range, so a rejected one may
  // fire the callback once and drops the watch; the watcher arms it again, and the next write fault is reported.
  g_watch_hits.store(0);
  memory.EnablePhysicalMemoryAccessCallbacks(phys, 0x10000, true, false);
  EXPECT(!heap_a0->Protect(watched, 0x20000, kReadWrite));
  EXPECT(!heap_a0->Protect(watched, 0, kReadWrite));
  EXPECT(g_watch_hits.load() <= 1);
  g_watch_hits.store(0);
  memory.EnablePhysicalMemoryAccessCallbacks(phys, 0x10000, true, false);
  EXPECT(phys_heap_a0->TriggerCallbacks(watched, 1, true, false));
  EXPECT(g_watch_hits.load() == 1);

  memory.UnregisterPhysicalMemoryInvalidationCallback(cb);
  EXPECT(heap_a0->Release(watched, nullptr));

  // 0xE0000000 4 KiB physical view offset consistency across page boundaries.
  uint32_t e0_block = 0;
  EXPECT(heap_e0->Alloc(0x2000, 0x1000, kReserveCommit, kReadWrite, false, &e0_block));
  EXPECT(e0_block >= 0xE0000000u);
  uint8_t* vbase = memory.GetVirtualMembase();
  const uint32_t e0_phys = memory.GetPhysicalAddress(e0_block);
  for (uint32_t off : {0u, 0xFFFu, 0x1000u, 0x1FFFu}) {
    const uint32_t gaddr = e0_block + off;
    uint8_t* via_guest_ptr = rex::memory::GuestPtr<uint8_t*>(vbase, gaddr);
    uint8_t* via_translate = memory.TranslateVirtual<uint8_t*>(gaddr);
    uint8_t* via_physical = memory.TranslatePhysical<uint8_t*>(e0_phys + off);
    EXPECT(via_guest_ptr == via_translate);
    *via_guest_ptr = static_cast<uint8_t>(0xA5u ^ (off & 0xFFu));
    EXPECT(*via_physical == static_cast<uint8_t>(0xA5u ^ (off & 0xFFu)));
    *via_physical = static_cast<uint8_t>(0x5Au ^ (off & 0xFFu));
    EXPECT(*via_guest_ptr == static_cast<uint8_t>(0x5Au ^ (off & 0xFFu)));
  }
  EXPECT(heap_e0->Release(e0_block, nullptr));
}

void TestHostFpExceptionMasksAndKernelObjects() {
  std::printf("[2] Host FP exception masks, host threads, ObReferenceObject, sockets, partial init\n");
  const auto user_data = std::filesystem::temp_directory_path() / "crackdown_lote1_runtime_tests";

  HostApp app;
  EXPECT(StartApp(app, user_data));
  static const PPCFuncMapping kEmptyMappings[] = {{0, nullptr}};

  // An unloaded runtime must tolerate repeated Unload and destruction.
  {
    rex::kernel::RecompiledModule code("crackdown_test_code", MakeImage(kEmptyMappings));
    TitleRuntime unloaded;
    EXPECT(crackdown::test::UseImage(unloaded, code));
    unloaded.Unload(kTitleExit);
    unloaded.Unload(kTitleExit);
  }

  // A failed Load reports an error, leaves nothing loaded or mapped, and a later runtime loads cleanly.
  {
    EXPECT(crackdown::SetSettingText("title.entry", "missing_default.xex"));
    rex::kernel::RecompiledModule code("crackdown_test_code", MakeImage(kEmptyMappings));
    TitleRuntime failing;
    EXPECT(crackdown::test::UseImage(failing, code));
    const auto failed = failing.Load();
    EXPECT(!failed);
    EXPECT(!failing.IsLoaded());
    failing.Unload(kTitleExit);
    failing.Unload(kTitleExit);
    EXPECT(crackdown::SetSettingText("title.entry", ""));
  }

  rex::kernel::RecompiledModule code("crackdown_test_code", MakeImage(kEmptyMappings));
  auto runtime = crackdown::test::MakeTitleRuntime(code);
  EXPECT(runtime);
  if (!runtime) {
    return;
  }
  EXPECT(runtime->Load());
  if (!runtime->IsLoaded()) {
    return;
  }
  auto& table = runtime->GetObjectTable();

#if defined(__x86_64__) || defined(_M_X64)
  // The host thread callback must start with host FP exception masks set.
  std::atomic<uint32_t> host_thread_mxcsr{0};
  EXPECT(RunOnKernelThread(*runtime, [&host_thread_mxcsr] {
    host_thread_mxcsr.store(_mm_getcsr(), std::memory_order_release);
  }));
  constexpr uint32_t kAllExceptionMasks = 0x1F80u;
  EXPECT((host_thread_mxcsr.load() & kAllExceptionMasks) == kAllExceptionMasks);
#endif

  // ObReferenceObject retains a registered guest object across handle release, ignores invalid addresses.
  {
    auto added = table.AddEvent(true, false);
    EXPECT(added);
    if (!added) {
      return;
    }
    const X_HANDLE handle = *added;
    const uint32_t guest_ev = table.Get(handle).GetGuestAddress();
    EXPECT(guest_ev != 0);

    EXPECT(RunOnKernelThread(*runtime, [&] {
      PPCContext ctx{};
      uint8_t* base = runtime->GetMembase().GetBase();
      // Invalid / null / unregistered addresses must not crash or create objects.
      ctx.r3.u32 = 0;
      __imp__ObReferenceObject(ctx, base);
      __imp__ObDereferenceObject(ctx, base);
      ctx.r3.u32 = 0xDEADF00D;
      __imp__ObReferenceObject(ctx, base);
      const uint32_t bogus = runtime->GetGuestHeap().SystemHeapAlloc(32);
      std::memset(runtime->GetMembase().TranslateVirtual(bogus), 0, 32);
      ctx.r3.u32 = bogus;
      __imp__ObReferenceObject(ctx, base);
      runtime->GetGuestHeap().SystemHeapFree(bogus);

      // Valid registered object: ObReferenceObject adds a reference, surviving one handle close.
      ctx.r3.u32 = guest_ev;
      __imp__ObReferenceObject(ctx, base);
      EXPECT(table.Close(handle));
      EXPECT(static_cast<bool>(table.GetByAddress(guest_ev)));
      ctx.r3.u32 = guest_ev;
      __imp__ObDereferenceObject(ctx, base);
      EXPECT(!table.GetByAddress(guest_ev));
    }));
  }

  // Concurrent lookups by guest address resolve the object the handle names.
  {
    auto added = table.AddEvent(true, true);
    EXPECT(added);
    if (!added) {
      return;
    }
    const X_HANDLE handle = *added;
    auto expected = table.Get(handle);
    EXPECT(static_cast<bool>(expected));
    const uint32_t guest_ev = expected.GetGuestAddress();
    const rex::kernel::KernelObject* expected_object = &expected.GetKernelObject();

    std::atomic<int> lookup_failures{0};
    std::vector<std::thread> workers;
    for (int t = 0; t < 4; ++t) {
      workers.emplace_back([&] {
        for (int i = 0; i < 2000; ++i) {
          auto ref = table.GetByAddress(guest_ev);
          if (!ref || ref.GetGuestAddress() != guest_ev || &ref.GetKernelObject() != expected_object) {
            lookup_failures.fetch_add(1, std::memory_order_relaxed);
          }
          auto by_handle = table.Get(handle);
          if (!by_handle || &by_handle.GetKernelObject() != expected_object) {
            lookup_failures.fetch_add(1, std::memory_order_relaxed);
          }
        }
      });
    }
    for (auto& w : workers) w.join();
    EXPECT(lookup_failures.load() == 0);
    expected = {};
    EXPECT(table.Close(handle));
  }

  // Concurrent first-use resolution of a guest dispatch header creates one object for every thread.
  {
    const uint32_t header_addr = runtime->GetGuestHeap().SystemHeapAlloc(sizeof(rex::kernel::X_DISPATCH_HEADER));
    EXPECT(header_addr != 0);
    if (header_addr == 0) {
      return;
    }
    auto* header = runtime->GetMembase().TranslateVirtual<rex::kernel::X_DISPATCH_HEADER*>(header_addr);
    std::memset(header, 0, sizeof(*header));
    header->type = rex::kernel::kDispatcherManualResetEvent;
    header->signal_state = 1;

    std::atomic<const rex::kernel::KernelObject*> first{nullptr};
    std::atomic<int> resolve_failures{0};
    std::vector<std::thread> workers;
    for (int t = 0; t < 4; ++t) {
      workers.emplace_back([&] {
        for (int i = 0; i < 2000; ++i) {
          auto ref = table.ResolveObject(header_addr, -1);
          if (!ref) {
            resolve_failures.fetch_add(1, std::memory_order_relaxed);
            continue;
          }
          const rex::kernel::KernelObject* seen = &ref.GetKernelObject();
          const rex::kernel::KernelObject* none = nullptr;
          if (!first.compare_exchange_strong(none, seen) && none != seen) {
            resolve_failures.fetch_add(1, std::memory_order_relaxed);
          }
        }
      });
    }
    for (auto& w : workers) w.join();
    EXPECT(resolve_failures.load() == 0);
    EXPECT(first.load() != nullptr);
    table.ForgetAddress(header_addr);
    EXPECT(!table.GetByAddress(header_addr));
    runtime->GetGuestHeap().SystemHeapFree(header_addr);
  }

  // Socket double-close safety: the second cancel is refused and nothing throws or touches freed state.
  {
    rex::xam::SocketObject sock(rex::xam::SocketAddressFamily::kXAFInet, rex::xam::kXSockStream,
                                rex::xam::kXIPProtoTCP);
    EXPECT(!sock.closed.load());
    EXPECT(sock.Cancel());
    EXPECT(sock.closed.load());
    EXPECT(!sock.Cancel());
    EXPECT(!sock.Cancel());
    EXPECT(sock.closed.load());
  }

  // Repeated Unload must be idempotent.
  runtime->Unload(kTitleExit);
  runtime->Unload(kTitleExit);
  runtime.reset();
}

// Child process tests for guest thread shutdown (self-suspend, spinlock).
constexpr uint32_t kCodeBase = 0x82000000;
constexpr uint32_t kSelfSuspendEntry = kCodeBase + 0x100;
constexpr uint32_t kSpinlockEntry = kCodeBase + 0x200;
constexpr uint32_t kMainEntry = kCodeBase + 0x300;

struct ShutdownChildState {
  TitleRuntime* runtime = nullptr;
  uint32_t spinlock_addr = 0;
  std::atomic<bool> worker_ready{false};
  std::atomic<bool> worker_past_wait{false};
  bool test_spinlock = false;
};
ShutdownChildState g_child;

REX_FUNC(SelfSuspendWorker) {
  g_child.worker_ready.store(true, std::memory_order_release);
  KernelThread::GetCallingThread()->Suspend(nullptr);
  g_child.worker_past_wait.store(true, std::memory_order_release);
}

REX_FUNC(SpinlockWorker) {
  g_child.worker_ready.store(true, std::memory_order_release);
  ctx.r3.u32 = g_child.spinlock_addr;
  __imp__KfAcquireSpinLock(ctx, base);
  g_child.worker_past_wait.store(true, std::memory_order_release);
}

REX_FUNC(ShutdownMain) {
  while (!g_child.worker_ready.load(std::memory_order_acquire)) {
    KernelThread::GetCallingThread()->Delay(0, 0, uint64_t(-1 * 10000));
  }
  KernelThread::GetCallingThread()->Delay(0, 0, uint64_t(-30 * 10000));
  g_child.runtime->GetTitleExit().TerminateTitle();
}

const PPCFuncMapping kChildMappings[] = {
    {kSelfSuspendEntry, SelfSuspendWorker},
    {kSpinlockEntry, SpinlockWorker},
    {kMainEntry, ShutdownMain},
    {0, nullptr},
};

X_HANDLE StartThread(TitleRuntime& runtime, uint32_t entry, bool main) {
  auto thread = std::make_unique<KernelThread>(runtime, 64 * 1024, 0, entry, 0, 0, true, main);
  auto launched = runtime.GetThreadRegistry().Launch(std::move(thread));
  return launched ? *launched : 0;
}

int RunShutdownChild(bool test_spinlock) {
  g_child.test_spinlock = test_spinlock;
  const auto user_data = std::filesystem::temp_directory_path() / "crackdown_lote1_shutdown_child";

  HostApp app;
  if (!StartApp(app, user_data)) {
    return 2;
  }
  rex::kernel::RecompiledModule code("crackdown_test_code", MakeImage(kChildMappings));
  auto runtime = crackdown::test::MakeTitleRuntime(code);
  if (!runtime) {
    return 2;
  }
  g_child.runtime = runtime.get();
  if (!runtime->Load()) {
    return 2;
  }

  if (test_spinlock) {
    g_child.spinlock_addr = runtime->GetGuestHeap().SystemHeapAlloc(16);
    // Mark spinlock owned by a non-zero dummy PCR so SpinlockWorker spins until TerminateTitle.
    *runtime->GetMembase().TranslateVirtual<rex::be_u32*>(g_child.spinlock_addr) = 0xDEAD0001u;
  }

  const X_HANDLE worker = StartThread(*runtime, test_spinlock ? kSpinlockEntry : kSelfSuspendEntry, false);
  const X_HANDLE main_thread = StartThread(*runtime, kMainEntry, true);
  if (!worker || !main_thread) {
    return 2;
  }

  runtime->GetThreadRegistry().GetObjectWaiter().WaitGuestObject(main_thread, 0, 0, 0, nullptr);
  rex::kernel::CloseOwned(runtime->GetObjectTable(), main_thread);
  rex::kernel::CloseOwned(runtime->GetObjectTable(), worker);
  runtime.reset();
  app.Shutdown();
  return g_child.worker_past_wait.load() ? 3 : 0;
}

#if defined(_WIN32)
int SpawnChild(const char* self, const char* mode) {
  std::string cmd = std::string("\"") + self + "\" child " + mode;
  STARTUPINFOA si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  if (!CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
    return -1;
  }
  CloseHandle(pi.hThread);
  DWORD code = 99;
  if (WaitForSingleObject(pi.hProcess, 15000) == WAIT_TIMEOUT) {
    TerminateProcess(pi.hProcess, 98);
    WaitForSingleObject(pi.hProcess, INFINITE);
    code = 98;
  } else {
    GetExitCodeProcess(pi.hProcess, &code);
  }
  CloseHandle(pi.hProcess);
  return static_cast<int>(code);
}
#else
int SpawnChild(const char* self, const char* mode) {
  char* argv[] = {const_cast<char*>(self), const_cast<char*>("child"), const_cast<char*>(mode),
                  nullptr};
  pid_t pid = 0;
  if (posix_spawn(&pid, self, nullptr, nullptr, argv, environ) != 0) {
    return -1;
  }
  int status = 0;
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
  while (waitpid(pid, &status, WNOHANG) == 0) {
    if (std::chrono::steady_clock::now() >= deadline) {
      kill(pid, SIGKILL);
      waitpid(pid, &status, 0);
      return 98;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  return WIFEXITED(status) ? WEXITSTATUS(status) : 97;
}
#endif

}  // namespace

int main(int argc, char** argv) {
  if (argc == 3 && std::strcmp(argv[1], "child") == 0) {
    if (std::strcmp(argv[2], "self_suspend") == 0) return RunShutdownChild(false);
    if (std::strcmp(argv[2], "spinlock") == 0) return RunShutdownChild(true);
    return 2;
  }

  TestPhysicalHeapReleaseAndProtect();
  TestHostFpExceptionMasksAndKernelObjects();

  std::printf("[3] Self-suspended guest thread shutdown (child process)\n");
  EXPECT(SpawnChild(argv[0], "self_suspend") == 0);

  std::printf("[4] Guest spinlock title termination (child process)\n");
  EXPECT(SpawnChild(argv[0], "spinlock") == 0);

  std::printf("%s: %d failure(s)\n", g_failures ? "FAIL" : "PASS", g_failures);
  return g_failures ? 1 : 0;
}

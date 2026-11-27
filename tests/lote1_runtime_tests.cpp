// Headless runtime regression tests for Lote 1 hardening patches (0105-0112).
// Exercises real rexruntime code paths: physical heap release/protect/watches, 0xE0000000 4 KiB
// physical offset, host FP exception masks, kernel object refs/sockets, and guest thread shutdown.

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#if defined(__x86_64__) || defined(_M_X64)
#include <immintrin.h>
#endif

#include <rex/image_info.h>
#include <rex/kernel/init.h>
#include <rex/logging/api.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/runtime.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xevent.h>
#include <rex/system/xmemory.h>
#include <rex/system/xobject.h>
#include <rex/system/xsocket.h>
#include <rex/system/xthread.h>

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

extern "C" void __imp__KfAcquireSpinLock(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__ObReferenceObject(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__ObDereferenceObject(PPCContext& ctx, uint8_t* base);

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

using rex::X_STATUS;
using rex::system::object_ref;
using rex::system::XEvent;
using rex::system::XHostThread;
using rex::system::XObject;
using rex::system::XSocket;
using rex::system::XThread;

std::atomic<int> g_watch_hits{0};

std::pair<uint32_t, uint32_t> CountWatchHit(void*, uint32_t, uint32_t, bool) {
  g_watch_hits.fetch_add(1, std::memory_order_relaxed);
  return {0, UINT32_MAX};
}

void TestPhysicalHeapReleaseAndProtect() {
  std::printf("[1] PhysicalHeap release failure paths, Protect watch preservation, 0xE0000000 offset\n");
  rex::memory::Memory memory;
  EXPECT(memory.Initialize());

  auto* heap_a0 = memory.LookupHeap(0xA0000000);
  auto* heap_e0 = memory.LookupHeap(0xE0000000);
  EXPECT(heap_a0 != nullptr);
  EXPECT(heap_e0 != nullptr);
  if (!heap_a0 || !heap_e0) return;

  // Release failure paths: double release, non-start address, out-of-bounds.
  uint32_t addr = 0;
  EXPECT(heap_a0->Alloc(0x20000, 0x10000,
                        rex::memory::kMemoryAllocationReserve | rex::memory::kMemoryAllocationCommit,
                        rex::memory::kMemoryProtectRead | rex::memory::kMemoryProtectWrite, false,
                        &addr));
  EXPECT(!heap_a0->Release(addr + 0x10000, nullptr));
  EXPECT(!heap_a0->Release(0x9FFF0000, nullptr));
  EXPECT(heap_a0->Release(addr, nullptr));
  EXPECT(!heap_a0->Release(addr, nullptr));

  // PhysicalHeap::Protect with an invalid/uncommitted range must NOT clear active write watches.
  uint32_t watched = 0;
  EXPECT(heap_a0->Alloc(0x10000, 0x10000,
                        rex::memory::kMemoryAllocationReserve | rex::memory::kMemoryAllocationCommit,
                        rex::memory::kMemoryProtectRead | rex::memory::kMemoryProtectWrite, false,
                        &watched));
  void* cb = memory.RegisterPhysicalMemoryInvalidationCallback(CountWatchHit, nullptr);
  g_watch_hits.store(0);
  const uint32_t phys = memory.GetPhysicalAddress(watched);
  memory.EnablePhysicalMemoryAccessCallbacks(phys, 0x10000, true, false);

  // Spanning past the allocated region into uncommitted space must fail and preserve the watch.
  EXPECT(!heap_a0->Protect(watched, 0x20000,
                           rex::memory::kMemoryProtectRead | rex::memory::kMemoryProtectWrite));
  EXPECT(g_watch_hits.load() == 0);

  // Zero size must fail and preserve the watch.
  EXPECT(!heap_a0->Protect(watched, 0,
                           rex::memory::kMemoryProtectRead | rex::memory::kMemoryProtectWrite));
  EXPECT(g_watch_hits.load() == 0);

  // Real write fault on the watched page must still trigger the invalidation callback.
  auto* phys_heap_a0 = static_cast<rex::memory::PhysicalHeap*>(heap_a0);
  EXPECT(phys_heap_a0->TriggerCallbacks(rex::thread::global_critical_region::AcquireDirect(),
                                        watched, 1, true, false));
  EXPECT(g_watch_hits.load() == 1);

  memory.UnregisterPhysicalMemoryInvalidationCallback(cb);
  EXPECT(heap_a0->Release(watched, nullptr));

  // 0xE0000000 4 KiB physical view offset consistency across page boundaries.
  uint32_t e0_block = 0;
  EXPECT(heap_e0->Alloc(0x2000, 0x1000,
                        rex::memory::kMemoryAllocationReserve | rex::memory::kMemoryAllocationCommit,
                        rex::memory::kMemoryProtectRead | rex::memory::kMemoryProtectWrite, false,
                        &e0_block));
  EXPECT(e0_block >= 0xE0000000u);
  uint8_t* vbase = memory.virtual_membase();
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
  std::printf("[2] Host FP exception masks, XHostThread, ObReferenceObject, XSocket, partial init\n");
  const auto user_data = std::filesystem::temp_directory_path() / "crackdown_lote1_runtime_tests";
  std::filesystem::create_directories(user_data);

  // Partial initialization failure / unsetup Runtime destruction must not crash.
  {
    rex::Runtime unsetup(std::filesystem::path{}, user_data);
    unsetup.Shutdown();
    unsetup.Shutdown();
  }

  auto runtime = std::make_unique<rex::Runtime>(std::filesystem::path{}, user_data);
  rex::RuntimeConfig config;
  config.kernel_init = rex::kernel::InitializeKernel;
  rex::PPCImageInfo image{};
  image.code_base = 0x82000000;
  image.code_size = 0x1000;
  image.image_base = 0x82000000;
  image.image_size = 0x10000;
  static const PPCFuncMapping kEmptyMappings[] = {{0, nullptr}};
  image.func_mappings = kEmptyMappings;
  EXPECT(runtime->Setup(image, std::move(config)) == X_STATUS_SUCCESS);

  auto* kernel = runtime->kernel_state();
  auto* memory = runtime->memory();

#if defined(__x86_64__) || defined(_M_X64)
  // XHostThread callback must start with host FP exception masks set.
  std::atomic<uint32_t> host_thread_mxcsr{0};
  {
    auto host_thread = object_ref<XHostThread>(
        new XHostThread(kernel, 64 * 1024, 0, [&host_thread_mxcsr]() -> int {
          host_thread_mxcsr.store(_mm_getcsr(), std::memory_order_release);
          return 0;
        }));
    EXPECT(host_thread->Create() == X_STATUS_SUCCESS);
    host_thread->Wait(0, 0, 0, nullptr);
  }
  constexpr uint32_t kAllExceptionMasks = 0x1F80u;
  EXPECT((host_thread_mxcsr.load() & kAllExceptionMasks) == kAllExceptionMasks);
#endif

  // ObReferenceObject retains a registered guest object across handle release, ignores invalid addresses.
  {
    auto ev = object_ref<XEvent>(new XEvent(kernel));
    ev->Initialize(true, false);
    const uint32_t guest_ev = memory->SystemHeapAlloc(sizeof(rex::system::X_DISPATCH_HEADER));
    EXPECT(guest_ev != 0);
    auto* hdr = memory->TranslateVirtual<rex::system::X_DISPATCH_HEADER*>(guest_ev);
    std::memset(hdr, 0, sizeof(*hdr));
    hdr->wait_list_flink = rex::system::kXObjSignature;
    hdr->wait_list_blink = ev->handle();

    PPCContext ctx{};
    uint8_t* base = memory->virtual_membase();
    // Invalid / null / unregistered addresses must not crash or create objects.
    ctx.r3.u32 = 0;
    __imp__ObReferenceObject(ctx, base);
    __imp__ObDereferenceObject(ctx, base);
    ctx.r3.u32 = 0xDEADF00D;
    __imp__ObReferenceObject(ctx, base);
    const uint32_t bogus = memory->SystemHeapAlloc(sizeof(rex::system::X_DISPATCH_HEADER));
    std::memset(memory->TranslateVirtual(bogus), 0, sizeof(rex::system::X_DISPATCH_HEADER));
    ctx.r3.u32 = bogus;
    __imp__ObReferenceObject(ctx, base);
    memory->SystemHeapFree(bogus);

    // Valid registered object: ObReferenceObject adds a handle ref, surviving one ReleaseHandle.
    ctx.r3.u32 = guest_ev;
    __imp__ObReferenceObject(ctx, base);
    const rex::X_HANDLE handle = ev->handle();
    ev.reset();
    EXPECT(kernel->object_table()->ReleaseHandle(handle) == X_STATUS_SUCCESS);
    EXPECT(kernel->object_table()->LookupObject<XObject>(handle) != nullptr);
    ctx.r3.u32 = guest_ev;
    __imp__ObDereferenceObject(ctx, base);
    EXPECT(kernel->object_table()->LookupObject<XObject>(handle) == nullptr);
    memory->SystemHeapFree(guest_ev);
  }

  // Concurrent XObject::GetNativeObject lookups (already_locked path).
  {
    auto ev = object_ref<XEvent>(new XEvent(kernel));
    ev->Initialize(true, true);
    const uint32_t guest_ev = memory->SystemHeapAlloc(sizeof(rex::system::X_DISPATCH_HEADER));
    auto* hdr = memory->TranslateVirtual<rex::system::X_DISPATCH_HEADER*>(guest_ev);
    std::memset(hdr, 0, sizeof(*hdr));
    hdr->wait_list_flink = rex::system::kXObjSignature;
    hdr->wait_list_blink = ev->handle();

    std::atomic<int> lookup_failures{0};
    std::vector<std::thread> workers;
    for (int t = 0; t < 4; ++t) {
      workers.emplace_back([&] {
        for (int i = 0; i < 2000; ++i) {
          auto ref = XObject::GetNativeObject<XObject>(kernel, hdr);
          if (!ref || ref->handle() != ev->handle()) {
            lookup_failures.fetch_add(1, std::memory_order_relaxed);
          }
        }
      });
    }
    for (auto& w : workers) w.join();
    EXPECT(lookup_failures.load() == 0);
    kernel->object_table()->ReleaseHandle(ev->handle());
    memory->SystemHeapFree(guest_ev);
  }

  // XSocket::Close double-close safety.
  {
    auto sock = object_ref<XSocket>(new XSocket(kernel));
    EXPECT(sock->Close() == X_STATUS_SUCCESS);
    EXPECT(sock->Close() == X_STATUS_SUCCESS);
    sock->ReleaseHandle();
  }

  // Repeated Runtime::Shutdown() must be idempotent.
  runtime->Shutdown();
  runtime->Shutdown();
  runtime.reset();
}

// Child process tests for guest thread shutdown (0105 self-suspend, 0106 spinlock).
constexpr uint32_t kCodeBase = 0x82000000;
constexpr uint32_t kSelfSuspendEntry = kCodeBase + 0x100;
constexpr uint32_t kSpinlockEntry = kCodeBase + 0x200;
constexpr uint32_t kMainEntry = kCodeBase + 0x300;

struct ShutdownChildState {
  rex::Runtime* runtime = nullptr;
  uint32_t spinlock_addr = 0;
  std::atomic<bool> worker_ready{false};
  std::atomic<bool> worker_past_wait{false};
  bool test_spinlock = false;
};
ShutdownChildState g_child;

REX_FUNC(SelfSuspendWorker) {
  static_cast<void>(ctx);
  static_cast<void>(base);
  g_child.worker_ready.store(true, std::memory_order_release);
  XThread::GetCurrentThread()->Suspend(nullptr);
  g_child.worker_past_wait.store(true, std::memory_order_release);
}

REX_FUNC(SpinlockWorker) {
  g_child.worker_ready.store(true, std::memory_order_release);
  ctx.r3.u32 = g_child.spinlock_addr;
  __imp__KfAcquireSpinLock(ctx, base);
  g_child.worker_past_wait.store(true, std::memory_order_release);
}

REX_FUNC(ShutdownMain) {
  static_cast<void>(ctx);
  static_cast<void>(base);
  while (!g_child.worker_ready.load(std::memory_order_acquire)) {
    XThread::GetCurrentThread()->Delay(0, 0, uint64_t(-1 * 10000));
  }
  XThread::GetCurrentThread()->Delay(0, 0, uint64_t(-30 * 10000));
  g_child.runtime->kernel_state()->TerminateTitle();
}

const PPCFuncMapping kChildMappings[] = {
    {kSelfSuspendEntry, SelfSuspendWorker},
    {kSpinlockEntry, SpinlockWorker},
    {kMainEntry, ShutdownMain},
    {0, nullptr},
};

int RunShutdownChild(bool test_spinlock) {
  rex::InitLoggingEarly();
  g_child.test_spinlock = test_spinlock;
  const auto user_data = std::filesystem::temp_directory_path() / "crackdown_lote1_shutdown_child";
  std::filesystem::create_directories(user_data);

  auto runtime = std::make_unique<rex::Runtime>(std::filesystem::path{}, user_data);
  g_child.runtime = runtime.get();
  rex::RuntimeConfig config;
  config.kernel_init = rex::kernel::InitializeKernel;
  rex::PPCImageInfo image{};
  image.code_base = kCodeBase;
  image.code_size = 0x1000;
  image.image_base = kCodeBase;
  image.image_size = 0x10000;
  image.func_mappings = kChildMappings;
  if (runtime->Setup(image, std::move(config)) != X_STATUS_SUCCESS) {
    return 2;
  }

  auto* kernel = runtime->kernel_state();
  if (test_spinlock) {
    g_child.spinlock_addr = runtime->memory()->SystemHeapAlloc(16);
    // Mark spinlock owned by a non-zero dummy PCR so SpinlockWorker spins until TerminateTitle.
    *runtime->memory()->TranslateVirtual<rex::be<uint32_t>*>(g_child.spinlock_addr) = 0xDEAD0001u;
  }

  object_ref<XThread> worker(
      new XThread(kernel, 64 * 1024, 0, test_spinlock ? kSpinlockEntry : kSelfSuspendEntry, 0, 0,
                  true, false));
  object_ref<XThread> main_thread(
      new XThread(kernel, 64 * 1024, 0, kMainEntry, 0, 0, true, true));
  if (worker->Create() != X_STATUS_SUCCESS || main_thread->Create() != X_STATUS_SUCCESS) {
    return 2;
  }

  main_thread->Wait(0, 0, 0, nullptr);
  main_thread.reset();
  worker.reset();
  runtime.reset();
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

  rex::InitLoggingEarly();
  TestPhysicalHeapReleaseAndProtect();
  TestHostFpExceptionMasksAndKernelObjects();

  std::printf("[3] Self-suspended guest thread shutdown (child process)\n");
  EXPECT(SpawnChild(argv[0], "self_suspend") == 0);

  std::printf("[4] Guest spinlock title termination (child process)\n");
  EXPECT(SpawnChild(argv[0], "spinlock") == 0);

  std::printf("%s: %d failure(s)\n", g_failures ? "FAIL" : "PASS", g_failures);
  return g_failures ? 1 : 0;
}

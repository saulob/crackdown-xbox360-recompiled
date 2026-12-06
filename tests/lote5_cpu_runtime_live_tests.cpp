// Headless runtime regression tests for Lote 5 (CPU performance, threads, and synchronization).
// Exercises real rexruntime.dll: lock-free guest clock, timer queue, WaitMultiple, MMIO write-watch
// callback-first + polling global lock (patches 0125/0126), and PPCContext ABI preservation.

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <thread>
#include <vector>

#include <rex/chrono.h>
#include <rex/kernel/heap.h>
#include <rex/platform/sync.h>
#include <rex/platform/timer.h>
#include <rex/ppc/context.h>

#include "../generated/default/crackdown_pch.h"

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

using namespace std::chrono_literals;
using rex::Clock;
using rex::platform::Event;
using rex::platform::Semaphore;
using rex::platform::Timer;
using rex::platform::WaitAll;
using rex::platform::WaitAny;
using rex::platform::WaitHandle;
using rex::platform::WaitResult;

void TestGuestClockMonotonicityAndConcurrency() {
  std::printf("[1] Lock-free guest clock monotonicity, concurrency, scaling, and throughput\n");
  Clock::SetGuestTickFrequency(50000000);
  Clock::SetGuestTimeScalar(1.0);

  // Sequential monotonicity + single-thread throughput measurement.
  constexpr int kSeqIters = 100000;
  auto t0 = std::chrono::steady_clock::now();
  uint64_t prev = Clock::QueryGuestTickCount();
  int backward = 0;
  for (int i = 0; i < kSeqIters; ++i) {
    const uint64_t cur = Clock::QueryGuestTickCount();
    if (cur < prev) ++backward;
    prev = cur;
  }
  const double seq_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  EXPECT(backward == 0);
  EXPECT(prev > 0);

  // Concurrent readers (4 threads x 50k reads) + concurrent scalar updates.
  constexpr int kThreads = 4;
  constexpr int kReadsPerThread = 50000;
  std::atomic<int> thread_backward{0};
  std::atomic<bool> stop_writer{false};
  std::vector<std::thread> readers;
  readers.reserve(kThreads);

  auto ct0 = std::chrono::steady_clock::now();
  for (int t = 0; t < kThreads; ++t) {
    readers.emplace_back([&]() {
      uint64_t last = Clock::QueryGuestTickCount();
      for (int i = 0; i < kReadsPerThread; ++i) {
        const uint64_t cur = Clock::QueryGuestTickCount();
        if (cur < last) {
          thread_backward.fetch_add(1, std::memory_order_relaxed);
        }
        last = cur;
      }
    });
  }
  for (auto& r : readers) r.join();
  const double conc_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - ct0).count();
  EXPECT(thread_backward.load() == 0);

  // Concurrent scalar updates while readers run (restored to 1.0 afterwards).
  std::atomic<bool> start_mix{false};
  std::atomic<int> mix_invalid{0};
  std::thread reader([&]() {
    while (!start_mix.load(std::memory_order_acquire)) std::this_thread::yield();
    while (!stop_writer.load(std::memory_order_acquire)) {
      const uint64_t v = Clock::QueryGuestTickCount();
      if (v == 0) mix_invalid.fetch_add(1, std::memory_order_relaxed);
    }
  });
  start_mix.store(true, std::memory_order_release);
  const double scalars[] = {1.0, 2.0, 0.5, 1.0};
  for (int round = 0; round < 4; ++round) {
    Clock::SetGuestTimeScalar(scalars[round]);
    std::this_thread::sleep_for(2ms);
  }
  stop_writer.store(true, std::memory_order_release);
  reader.join();
  Clock::SetGuestTimeScalar(1.0);
  EXPECT(mix_invalid.load() == 0);

  // Scaling & system time continuity.
  EXPECT(Clock::ScaleGuestDurationMillis(100) == 100);
  EXPECT(Clock::ScaleGuestDurationMillis(0) == 0);
  EXPECT(Clock::ScaleGuestDurationMillis(UINT32_MAX) == UINT32_MAX);
  const uint64_t sys1 = Clock::QueryGuestSystemTime();
  const uint32_t up1 = Clock::GetGuestUptimeMillis();
  std::this_thread::sleep_for(5ms);
  const uint64_t sys2 = Clock::QueryGuestSystemTime();
  const uint32_t up2 = Clock::GetGuestUptimeMillis();
  EXPECT(sys2 >= sys1);
  EXPECT(up2 >= up1);

  std::printf("  [perf] guest clock: 1-thread %.2f ms (%d reads), 4-thread %.2f ms (%d reads)\n",
              seq_ms, kSeqIters, conc_ms, kThreads * kReadsPerThread);
}

void TestTimerQueueBlockingAndOrdering() {
  std::printf("[2] Timer queue blocking wait (upstream 0015), ordering, cancellation, and periodic timers\n");

  // Exercise production TimerQueue (BlockingWaitStrategy): earlier timer inserted after later timer fires first.
  std::atomic<int> first_fired{0};
  auto done_early = Event::CreateAutoResetEvent(false);
  auto done_late = Event::CreateAutoResetEvent(false);
  EXPECT(done_early && done_late);
  if (!done_early || !done_late) return;

  const auto now = rex::platform::TimerQueueWaitItem::clock::now();
  auto late_item = rex::platform::QueueTimerOnce(
      [&](void*) {
        int expected = 0;
        first_fired.compare_exchange_strong(expected, 2);
        done_late->Set();
      },
      nullptr, now + 120ms);
  auto early_item = rex::platform::QueueTimerOnce(
      [&](void*) {
        int expected = 0;
        first_fired.compare_exchange_strong(expected, 1);
        done_early->Set();
      },
      nullptr, now + 25ms);
  EXPECT(!late_item.expired() && !early_item.expired());

  EXPECT(rex::platform::Wait(done_early.get(), false, 2000ms) == WaitResult::kSuccess);
  EXPECT(rex::platform::Wait(done_late.get(), false, 2000ms) == WaitResult::kSuccess);
  EXPECT(first_fired.load() == 1);

  // Cancellation before expiration prevents callback.
  std::atomic<int> cancel_hits{0};
  auto cancel_item = rex::platform::QueueTimerOnce(
      [&](void*) { cancel_hits.fetch_add(1); }, nullptr,
      rex::platform::TimerQueueWaitItem::clock::now() + 60ms);
  if (auto locked = cancel_item.lock()) {
    locked->Disarm();
  }
  std::this_thread::sleep_for(100ms);
  EXPECT(cancel_hits.load() == 0);

  // Periodic timer fires multiple times and stops after Disarm().
  std::atomic<int> ticks{0};
  auto reached = Event::CreateAutoResetEvent(false);
  auto periodic_item = rex::platform::QueueTimerRecurring(
      [&](void*) {
        if (ticks.fetch_add(1) + 1 >= 3) {
          reached->Set();
        }
      },
      nullptr, rex::platform::TimerQueueWaitItem::clock::now() + 15ms, 15ms);
  EXPECT(!periodic_item.expired());
  EXPECT(rex::platform::Wait(reached.get(), false, 2000ms) == WaitResult::kSuccess);
  if (auto locked = periodic_item.lock()) {
    locked->Disarm();
  }
  const int after_cancel = ticks.load();
  std::this_thread::sleep_for(60ms);
  EXPECT(ticks.load() <= after_cancel + 1);

  // Also verify Win32/POSIX Waitable Timer handle ordering via WaitAny and Cancel().
  auto t_late = Timer::CreateSynchronizationTimer();
  auto t_early = Timer::CreateSynchronizationTimer();
  EXPECT(t_late != nullptr && t_early != nullptr);
  if (t_late && t_early) {
    EXPECT(t_late->SetOnceAfter(120ms));
    EXPECT(t_early->SetOnceAfter(25ms));
    WaitHandle* th[] = {t_late.get(), t_early.get()};
    auto [res, idx] = WaitAny(th, 2, false, 2000ms);
    EXPECT(res == WaitResult::kSuccess && idx == 1);
    EXPECT(t_late->Cancel());
  }
}

void TestWaitMultipleSemanticsAndStress() {
  std::printf("[3] WaitAny / WaitAll semantics, timeouts, and ping-pong wakeup stress\n");
  auto a = Event::CreateAutoResetEvent(false);
  auto b = Event::CreateAutoResetEvent(true);
  auto sem = Semaphore::Create(0, 4);
  EXPECT(a && b && sem);
  if (!a || !b || !sem) return;

  // Already signaled returns immediately.
  WaitHandle* handles_ab[] = {a.get(), b.get()};
  auto [r0, idx0] = WaitAny(handles_ab, 2, false, 2000ms);
  EXPECT(r0 == WaitResult::kSuccess && idx0 == 1);

  // Timeout when none signaled.
  auto [r1, idx1] = WaitAny(handles_ab, 2, false, 40ms);
  (void)idx1;
  EXPECT(r1 == WaitResult::kTimeout);

  // Semaphore release wakes WaitAny.
  WaitHandle* handles_all[] = {a.get(), b.get(), sem.get()};
  std::thread releaser([&]() {
    std::this_thread::sleep_for(20ms);
    sem->Release(1, nullptr);
  });
  auto [r2, idx2] = WaitAny(handles_all, 3, false, 2000ms);
  releaser.join();
  EXPECT(r2 == WaitResult::kSuccess && idx2 == 2);

  // WaitAll requires every handle to be signaled.
  auto m1 = Event::CreateManualResetEvent(false);
  auto m2 = Event::CreateManualResetEvent(false);
  WaitHandle* handles_m[] = {m1.get(), m2.get()};
  m1->Set();
  EXPECT(WaitAll(handles_m, 2, false, 30ms) == WaitResult::kTimeout);
  std::thread set_m2([&]() {
    std::this_thread::sleep_for(20ms);
    m2->Set();
  });
  EXPECT(WaitAll(handles_m, 2, false, 2000ms) == WaitResult::kSuccess);
  set_m2.join();

  // 500-round ping-pong stress: detects lost wakeups.
  constexpr int kRounds = 500;
  auto ping = Event::CreateAutoResetEvent(false);
  auto pong = Event::CreateAutoResetEvent(false);
  auto never_a = Event::CreateAutoResetEvent(false);
  auto never_b = Event::CreateAutoResetEvent(false);
  std::atomic<int> peer_bad{0};
  std::thread peer([&]() {
    WaitHandle* h[] = {never_b.get(), ping.get()};
    for (int i = 0; i < kRounds; ++i) {
      auto [res, idx] = WaitAny(h, 2, false, 2000ms);
      if (res != WaitResult::kSuccess || idx != 1) peer_bad.fetch_add(1);
      pong->Set();
    }
  });
  WaitHandle* h_main[] = {pong.get(), never_a.get()};
  auto t0 = std::chrono::steady_clock::now();
  for (int i = 0; i < kRounds; ++i) {
    ping->Set();
    auto [res, idx] = WaitAny(h_main, 2, false, 2000ms);
    EXPECT(res == WaitResult::kSuccess && idx == 0);
  }
  const double pp_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  peer.join();
  EXPECT(peer_bad.load() == 0);
  std::printf("  [perf] WaitAny ping-pong: %d rounds in %.2f ms\n", kRounds, pp_ms);
}

std::atomic<int> g_watch_hits{0};

std::pair<uint32_t, uint32_t> CountWatchCallback(void*, uint32_t, uint32_t, bool) {
  g_watch_hits.fetch_add(1, std::memory_order_acq_rel);
  return {0, UINT32_MAX};
}

void TestMmioWriteWatchCallbackFirstAndContention() {
  std::printf("[4] MMIO write-watch callback-first (0125) and contended watch lock\n");
  rex::kernel::GuestAddressSpace memory;
  EXPECT(memory.Initialize());
  auto* heap = memory.LookupHeap(0xA0000000);
  EXPECT(heap != nullptr);
  if (!heap) return;

  uint32_t guest_addr = 0;
  EXPECT(heap->Alloc(0x10000, 0x10000,
                     rex::kernel::kMemoryAllocationReserve | rex::kernel::kMemoryAllocationCommit,
                     rex::kernel::kMemoryProtectRead | rex::kernel::kMemoryProtectWrite, false,
                     &guest_addr));
  auto* phys_heap = static_cast<rex::kernel::PhysicalHeap*>(heap);
  const uint32_t phys_addr = memory.GetPhysicalAddress(guest_addr);
  EXPECT(phys_addr != UINT32_MAX);
  uint8_t* host_ptr = memory.TranslateVirtual(guest_addr);
  EXPECT(host_ptr != nullptr);

  void* watch_handle = memory.RegisterPhysicalMemoryInvalidationCallback(CountWatchCallback, nullptr);
  EXPECT(watch_handle != nullptr);

  // Measure repeated write-watch faults through MMIOHandler::ExceptionCallback -> AccessViolationCallback.
  g_watch_hits.store(0, std::memory_order_release);
  constexpr int kFaultIters = 200;
  auto t0 = std::chrono::steady_clock::now();
  for (int i = 0; i < kFaultIters; ++i) {
    memory.EnablePhysicalMemoryAccessCallbacks(phys_addr, 0x1000, true, false);
    host_ptr[0] = static_cast<uint8_t>(i & 0xFF);
  }
  const double fault_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  EXPECT(g_watch_hits.load(std::memory_order_acquire) == kFaultIters);
  EXPECT(host_ptr[0] == static_cast<uint8_t>((kFaultIters - 1) & 0xFF));

  // Contended write-watch faults while another thread briefly holds the watch lock.
  std::atomic<bool> stop_contender{false};
  std::thread contender([&]() {
    while (!stop_contender.load(std::memory_order_acquire)) {
      auto lock = memory.LockWatches();
      std::this_thread::yield();
    }
  });
  const int before = g_watch_hits.load(std::memory_order_acquire);
  for (int i = 0; i < 50; ++i) {
    memory.EnablePhysicalMemoryAccessCallbacks(phys_addr, 0x1000, true, false);
    host_ptr[4] = static_cast<uint8_t>(i);
  }
  stop_contender.store(true, std::memory_order_release);
  contender.join();
  EXPECT(g_watch_hits.load(std::memory_order_acquire) == before + 50);
  EXPECT(host_ptr[4] == 49);

  memory.UnregisterPhysicalMemoryInvalidationCallback(watch_handle);
  (void)phys_heap;
  EXPECT(heap->Release(guest_addr, nullptr));
  std::printf("  [perf] write-watch faults: %d faults in %.2f ms (%.1f us/fault)\n",
              kFaultIters, fault_ms, (fault_ms * 1000.0) / kFaultIters);
}

void TestGuestInterruptLockThreadState() {
  std::printf("[5] Generated thread-local guest interrupt lock (0132, crackdown_pch.h)\n");

  // mtmsrd sets the interrupt bit in ctx.msr before REX_LEAVE_GLOBAL_LOCK, as the generated code does.
  const auto leave = [](PPCContext& context) {
    context.msr |= 0x8000;
    ppc_enable_interrupts_();
  };
  const auto depth = [] { return ppc_interrupt_depth_().depth; };

  PPCContext ctx{};
  ctx.msr = 0x8000;
  EXPECT(REX_CHECK_GLOBAL_LOCK() == 0x8000ULL);
  REX_ENTER_GLOBAL_LOCK();
  EXPECT(REX_CHECK_GLOBAL_LOCK() == 0ULL);
  EXPECT(depth() == 1);
  REX_ENTER_GLOBAL_LOCK();
  EXPECT(REX_CHECK_GLOBAL_LOCK() == 0ULL);
  EXPECT(depth() == 2);
  leave(ctx);
  EXPECT(depth() == 1);
  leave(ctx);
  EXPECT(depth() == 0);
  EXPECT(REX_CHECK_GLOBAL_LOCK() == 0x8000ULL);

  // Per-thread isolation + real mutual exclusion against another thread.
  auto entered = Event::CreateAutoResetEvent(false);
  auto release = Event::CreateAutoResetEvent(false);
  std::atomic<uint64_t> other_msr_while_held{0};
  std::atomic<bool> other_acquired{false};
  std::thread holder([&]() {
    PPCContext ctx{};
    ctx.msr = 0x8000;
    REX_ENTER_GLOBAL_LOCK();
    entered->Set();
    rex::platform::Wait(release.get(), false, 2000ms);
    leave(ctx);
  });
  EXPECT(rex::platform::Wait(entered.get(), false, 2000ms) == WaitResult::kSuccess);
  other_msr_while_held.store(REX_CHECK_GLOBAL_LOCK(), std::memory_order_release);
  EXPECT(other_msr_while_held.load() == 0x8000ULL);  // lock-free per-thread MSR

  std::thread waiter([&]() {
    PPCContext ctx{};
    ctx.msr = 0x8000;
    REX_ENTER_GLOBAL_LOCK();
    other_acquired.store(true, std::memory_order_release);
    leave(ctx);
  });
  std::this_thread::sleep_for(10ms);
  EXPECT(!other_acquired.load(std::memory_order_acquire));  // still excluded
  release->Set();
  holder.join();
  waiter.join();
  EXPECT(other_acquired.load(std::memory_order_acquire));

  // 4-thread concurrent nested lock stress with shared counter.
  int shared_counter = 0;
  constexpr int kThreads = 4;
  constexpr int kIters = 1000;
  std::vector<std::thread> workers;
  workers.reserve(kThreads);
  for (int t = 0; t < kThreads; ++t) {
    workers.emplace_back([&]() {
      PPCContext ctx{};
      ctx.msr = 0x8000;
      for (int i = 0; i < kIters; ++i) {
        REX_ENTER_GLOBAL_LOCK();
        REX_ENTER_GLOBAL_LOCK();
        ++shared_counter;
        leave(ctx);
        leave(ctx);
      }
    });
  }
  for (auto& w : workers) w.join();
  EXPECT(shared_counter == kThreads * kIters);
  EXPECT(REX_CHECK_GLOBAL_LOCK() == 0x8000ULL);
}

void TestAbiPreservation() {
  std::printf("[6] PPCContext ABI and layout preservation\n");
  EXPECT(sizeof(PPCContext) >= 2048);
  EXPECT(alignof(PPCContext) >= 16);
  EXPECT(offsetof(PPCContext, r3) == 0);
  EXPECT(offsetof(PPCContext, r4) > 0);
  EXPECT(offsetof(PPCContext, xer) > 0);
  EXPECT(offsetof(PPCContext, cr6) > 0);
  EXPECT(offsetof(PPCContext, f0) > 0);
  EXPECT(offsetof(PPCContext, v0) > 0);
}

}  // namespace

int main() {
  TestGuestClockMonotonicityAndConcurrency();
  TestTimerQueueBlockingAndOrdering();
  TestWaitMultipleSemanticsAndStress();
  TestMmioWriteWatchCallbackFirstAndContention();
  TestGuestInterruptLockThreadState();
  TestAbiPreservation();
  if (g_failures > 0) {
    std::printf("crackdown_lote5_cpu_runtime_tests: FAILED (%d failures)\n", g_failures);
    return 1;
  }
  std::printf("crackdown_lote5_cpu_runtime_tests: PASSED\n");
  return 0;
}

// Headless test: a stop request reaches a guest thread that waits inside a project hook.

#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

#include <rex/platform/thread.h>
#include <rex/ppc/context.h>

#include "guest_stop.h"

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

bool Throws(const PPCContext& ctx) {
  try {
    crackdown::ThrowIfStopRequested(ctx);
  } catch (const rex::ThreadStop&) {
    return true;
  }
  return false;
}

void TestNoStopSourceNeverThrows() {
  PPCContext ctx{};
  EXPECT(!Throws(ctx));
}

void TestStopFlagThrows() {
  std::atomic<bool> stop{false};
  PPCContext ctx{};
  ctx.stop_requested = &stop;
  EXPECT(!Throws(ctx));
  stop.store(true, std::memory_order_release);
  EXPECT(Throws(ctx));
  stop.store(false, std::memory_order_release);
  EXPECT(!Throws(ctx));
}

// A hook that waits in slices must leave the wait within a bound once the stop is requested, whatever the word it
// waits on does.
void TestBlockedThreadLeavesTheWaitWhenStopped() {
  std::atomic<bool> stop{false};
  std::atomic<bool> entered{false};
  std::atomic<bool> unwound{false};
  std::atomic<uint32_t> never_written{0};

  std::thread guest([&] {
    PPCContext ctx{};
    ctx.stop_requested = &stop;
    try {
      for (;;) {
        crackdown::ThrowIfStopRequested(ctx);
        entered.store(true, std::memory_order_release);
        never_written.wait(0, std::memory_order_acquire);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
      }
    } catch (const rex::ThreadStop&) {
      unwound.store(true, std::memory_order_release);
    }
  });

  const auto begin = std::chrono::steady_clock::now();
  while (!entered.load(std::memory_order_acquire) && std::chrono::steady_clock::now() - begin < std::chrono::seconds(5)) {
    std::this_thread::yield();
  }
  EXPECT(entered.load());

  stop.store(true, std::memory_order_release);
  never_written.store(1, std::memory_order_release);
  never_written.notify_all();

  const auto stopped_at = std::chrono::steady_clock::now();
  while (!unwound.load(std::memory_order_acquire) &&
         std::chrono::steady_clock::now() - stopped_at < std::chrono::seconds(2)) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  EXPECT(unwound.load());
  guest.join();
}

}  // namespace

int main() {
  TestNoStopSourceNeverThrows();
  TestStopFlagThrows();
  TestBlockedThreadLeavesTheWaitWhenStopped();
  if (g_failures == 0) {
    std::printf("PASS: crackdown_guest_stop_tests\n");
    return 0;
  }
  std::printf("FAIL: crackdown_guest_stop_tests (%d failure(s))\n", g_failures);
  return 1;
}

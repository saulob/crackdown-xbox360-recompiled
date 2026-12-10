#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <functional>
#include <vector>

namespace crackdown {

struct FdSets {
  std::vector<uint32_t> read;
  std::vector<uint32_t> write;
  std::vector<uint32_t> except;
  bool empty() const { return read.empty() && write.empty() && except.empty(); }
};

struct SelectTimeout {
  bool infinite = false;
  uint32_t milliseconds = 0;
};

struct SelectOutcome {
  FdSets ready;
  int count = 0;
};

struct ShimReadiness {
  bool read = false;
  bool write = false;
  bool except = false;
};

// select over a mix of taken-over sockets (answered by `ready`) and real ones (answered by `real_select`, which gets the
// real handles and returns how many are ready, or -1). Real handles are polled with a zero timeout so a ready taken-over
// socket is never delayed; with nothing ready the caller's timeout is honoured by pumping and polling again. An
// infinite wait with nothing ready polls for at most `infinite_cap` milliseconds, so the caller's loop keeps running.
inline SelectOutcome SelectMixed(const FdSets& requested, const std::function<bool(uint32_t)>& owned,
                                 const std::function<ShimReadiness(uint32_t)>& ready,
                                 const std::function<int(FdSets&)>& real_select, SelectTimeout timeout,
                                 const std::function<uint32_t()>& now_milliseconds, const std::function<void()>& pause,
                                 uint32_t infinite_cap = 50) {
  FdSets shim, real;
  for (const uint32_t handle : requested.read) (owned(handle) ? shim : real).read.push_back(handle);
  for (const uint32_t handle : requested.write) (owned(handle) ? shim : real).write.push_back(handle);
  for (const uint32_t handle : requested.except) (owned(handle) ? shim : real).except.push_back(handle);
  const uint32_t started = now_milliseconds();
  const uint32_t limit = timeout.infinite ? infinite_cap : timeout.milliseconds;
  for (;;) {
    SelectOutcome outcome;
    for (const uint32_t handle : shim.read) {
      if (ready(handle).read) outcome.ready.read.push_back(handle);
    }
    for (const uint32_t handle : shim.write) {
      if (ready(handle).write) outcome.ready.write.push_back(handle);
    }
    for (const uint32_t handle : shim.except) {
      if (ready(handle).except) outcome.ready.except.push_back(handle);
    }
    outcome.count = int(outcome.ready.read.size() + outcome.ready.write.size() + outcome.ready.except.size());
    if (!real.empty()) {
      FdSets polled = real;
      const int count = real_select(polled);
      if (count < 0) return {{}, -1};
      outcome.ready.read.insert(outcome.ready.read.end(), polled.read.begin(), polled.read.end());
      outcome.ready.write.insert(outcome.ready.write.end(), polled.write.begin(), polled.write.end());
      outcome.ready.except.insert(outcome.ready.except.end(), polled.except.begin(), polled.except.end());
      outcome.count += count;
    }
    if (outcome.count > 0) return outcome;
    if (now_milliseconds() - started >= limit) return {};
    pause();
  }
}

inline constexpr uint32_t kInfiniteWait = 0xFFFFFFFF;
inline constexpr uint32_t kWaitSliceMilliseconds = 5;

// The next short wait of a wait cut into slices: never longer than what is left, and none left once
// `elapsed_milliseconds` has reached a finite wait. The first slice of a zero wait is zero, so it still polls once.
inline uint32_t NextWaitSlice(uint32_t wait_milliseconds, uint32_t elapsed_milliseconds) {
  if (wait_milliseconds == kInfiniteWait) return kWaitSliceMilliseconds;
  const uint32_t left = wait_milliseconds > elapsed_milliseconds ? wait_milliseconds - elapsed_milliseconds : 0;
  return left < kWaitSliceMilliseconds ? left : kWaitSliceMilliseconds;
}

// WSA_WAIT_TIMEOUT.
inline constexpr uint32_t kWaitSliceTimedOut = 258;

// One logical wait: a completion `pump` makes before a slice is seen by that slice, the last one included, so only a
// wait with nothing signaled at its very end reports a timeout.
template <typename Pump, typename WaitSlice, typename Elapsed>
uint32_t WaitInSlices(uint32_t wait_milliseconds, Pump pump, WaitSlice wait_slice, Elapsed elapsed_milliseconds) {
  for (;;) {
    pump();
    const uint32_t slice = NextWaitSlice(wait_milliseconds, elapsed_milliseconds());
    const uint32_t status = wait_slice(slice);
    if (status != kWaitSliceTimedOut || slice == 0) return status;
  }
}

// The title's WSAWaitForMultipleEvents(count, events, wait all, milliseconds, alertable) made of short waits: `wait`
// runs the real call on `ctx`, which reads the milliseconds from r6 and answers in r3.
template <typename Context, typename Pump, typename Wait>
void WaitForEventsInSlices(Context& ctx, Pump pump, Wait wait) {
  const Context saved = ctx;
  const uint32_t milliseconds = ctx.r6.u32;
  const auto started = std::chrono::steady_clock::now();
  const uint32_t result = WaitInSlices(
      milliseconds, pump,
      [&](uint32_t slice) {
        ctx = saved;
        ctx.r6.u64 = slice;
        wait();
        return ctx.r3.u32;
      },
      [&] {
        const auto elapsed = std::chrono::steady_clock::now() - started;
        return uint32_t(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count());
      });
  ctx = saved;
  ctx.r3.u64 = result;
}

}  // namespace crackdown

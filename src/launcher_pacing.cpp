#include "launcher_pacing.h"

#include <chrono>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <time.h>
#endif

namespace crackdown {

int64_t NowMonotonicNs() noexcept {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

int64_t QueryCurrentThreadCpuTimeNs() noexcept {
#if defined(_WIN32)
  FILETIME created{};
  FILETIME exited{};
  FILETIME kernel{};
  FILETIME user{};
  if (!GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user)) {
    return -1;
  }
  auto to_u64 = [](const FILETIME& ft) {
    return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | static_cast<uint64_t>(ft.dwLowDateTime);
  };
  // FILETIME is in 100-nanosecond intervals.
  return static_cast<int64_t>((to_u64(kernel) + to_u64(user)) * 100ULL);
#elif defined(CLOCK_THREAD_CPUTIME_ID)
  struct timespec ts{};
  if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) != 0) {
    return -1;
  }
  return static_cast<int64_t>(ts.tv_sec) * kLauncherNsPerSecond + static_cast<int64_t>(ts.tv_nsec);
#else
  return -1;
#endif
}

}  // namespace crackdown

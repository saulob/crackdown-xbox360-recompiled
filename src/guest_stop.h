#pragma once

#include <atomic>

#include <rex/platform/thread.h>
#include <rex/ppc/context.h>

namespace crackdown {

// Hooks that wait without entering the kernel never reach the runtime's stop checks, so a title that is shutting down
// would leave the thread in the wait. The stop is delivered the way the runtime's own hooks deliver it.
inline void ThrowIfStopRequested(const PPCContext& ctx) {
  if (ctx.stop_requested && ctx.stop_requested->load(std::memory_order_acquire)) {
    throw rex::ThreadStop{};
  }
}

}  // namespace crackdown

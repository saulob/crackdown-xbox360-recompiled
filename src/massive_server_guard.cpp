#include "massive_server_guard.h"

#include <atomic>

#include <rex/logging/log_category.h>
#include <rex/ppc/call.h>
#include <rex/ppc/context.h>
#include <rex/memory/mapped_ptr.h>

#include "guest_memory.h"

// Codegen hook before the load of the count XamEnumerate returned: r1+100 holds it, and the loop reloads it on every
// pass.
void crackdown_massive_server_count_guard(PPCContext& ctx) {
  uint8_t* base = crackdown::guest::Membase();
  const uint32_t address = ctx.r1.u32 + rex::ppc::kRedZone + 100;
  const uint32_t count = crackdown::guest::Load32(base, address);
  const uint32_t safe_count = crackdown::ClampMassiveServerCount(count);
  if (safe_count == count) {
    return;
  }
  crackdown::guest::Store32(base, address, safe_count);
  static std::atomic_flag logged;
  if (!logged.test_and_set()) {
    REXLOG_WARN("[XAM_GUARD] Clamped enumeration count from 0x{:08X} to {}", count, safe_count);
  }
}

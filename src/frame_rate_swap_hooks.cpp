#include <atomic>

#include <rex/kernel/export.h>
#include <rex/kernel/xboxkrnl.h>
#include <rex/ppc/hook.h>

#include "diagnostics.h"
#include "frame_rate.h"
#include "guest_hooks.h"
#include "guest_layout.h"
#include "lifecycle.h"
#include "orb_map.h"

namespace {

// The D3D thread presents the last frame again after 30 ms without a swap; that swap is no new frame.
thread_local bool t_repeat_present = false;

std::atomic<bool> g_first_frame{false};

}  // namespace

// The swap builder; its call to VdSwap is the only one.
void crackdown::hooks::SwapBuilder(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  t_repeat_present = uint32_t(ctx.lr) == crackdown::Layout().repeat_present_return;
  original(ctx, base);
  t_repeat_present = false;
}

#if defined(__ELF__)
// Keep the hook local to the executable. Otherwise librexkernel's export table points back to
// this hook and the recursion guard skips the original VdSwap that writes PM4_XE_SWAP.
REX_EXTERN(__imp__VdSwap) __attribute__((visibility("hidden")));
#endif

// Named like the SDK's export, so REX_EXTERN would call this hook again: the original comes from the SDK's export table.
REX_HOOK_RAW(__imp__VdSwap) {
  static PPCFunc* const original = [] {
    for (const rex::kernel::ExportEntry& entry : rex::kernel::GetExports(rex::kernel::ExportModule::kXboxkrnl)) {
      if (entry.name == "VdSwap") {
        // With default symbol interposition the table can resolve to this hook, which would call itself.
        return entry.fn == &__imp__VdSwap ? static_cast<PPCFunc*>(nullptr) : entry.fn;
      }
    }
    return static_cast<PPCFunc*>(nullptr);
  }();
  if (original) {
    original(ctx, base);
  }
  if (!g_first_frame.load(std::memory_order_relaxed) && !g_first_frame.exchange(true)) {
    crackdown::RecordStartupStep("first_guest_frame", "First guest frame submitted");
    crackdown::GlobalLifecycle().SetStartupPhase(crackdown::StartupPhase::kRunning);
  }
  if (!t_repeat_present) {
    crackdown::CountGuestFrame();
    crackdown::orb_map::NotePresentedFrame();
  }
}

// System Link is not part of this port: the host/join menu builds its System Link button like the others, and the
// button is hidden and left without a click handler. The other buttons, their order and their handlers stay the game's.
#include <atomic>
#include <cstdint>

#include <rex/logging/log_category.h>
#include <rex/ppc/hook.h>

#include "guest_hooks.h"
#include "guest_image.h"
#include "guest_memory.h"
#include "system_link_rules.h"

namespace {

constexpr int kMaxLines = 4;
std::atomic<int> g_lines{0};

}  // namespace

// The title attaches a click handler to a control: r3 is the control's handler slot and r5 the handler. The System
// Link handler is not attached, and the control it belongs to is hidden, which also takes it out of navigation.
void crackdown::hooks::SystemLinkHandlerBound(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const GuestCalls* calls = SelectedGuest().calls;
  if (!system_link::IsSystemLinkHandler(ctx.r5.u64, calls->system_link_handler)) {
    original(ctx, base);
    return;
  }
  bool hidden = false;
  if (ctx.r3.u32 > system_link::kSlotInControl) {
    // An XUI handle is a tagged table index, not an address.
    const uint32_t handle = guest::Load32(base, system_link::HandleAddress(ctx.r3.u32));
    if (handle) {
      const PPCContext saved = ctx;
      ctx.r3.u64 = handle;
      ctx.r4.u64 = 0;
      calls->element_show(ctx, base);
      ctx = saved;
      hidden = true;
    }
  }
  if (g_lines.fetch_add(1, std::memory_order_relaxed) < kMaxLines) {
    REXLOG_INFO("Online menu: System Link button {}", hidden ? "hidden" : "absent from the scene");
  }
}

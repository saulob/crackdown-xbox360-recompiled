#include "achievements_input.h"

#include <atomic>
#include <bit>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <utility>

#include <rex/ppc/hook.h>
#include <rex/memory/mapped_ptr.h>

#include "achievements_overlay_rules.h"
#include "cheat_hooks.h"
#include "cheat_menu_input.h"
#include "guest_hooks.h"
#include "input_context.h"

namespace crackdown {
namespace {

constexpr uint32_t kInputStateGamepadOffset = 4;
constexpr uint32_t kInputStateGamepadSize = 12;
constexpr uint32_t kThumbLeftYOffset = 6;

std::mutex g_gate_mutex;
AchievementsOverlayGate g_gate;  // guarded by g_gate_mutex
std::function<void()> g_close_request;
std::atomic<float> g_scroll_axis{0.0f};

uint16_t LoadBE16(uint8_t* base, uint32_t addr) {
  uint16_t value;
  std::memcpy(&value, rex::memory::GuestPtr<const uint8_t*>(base, addr), sizeof(value));
  return std::byteswap(value);
}

void StoreBE16(uint8_t* base, uint32_t addr, uint16_t value) {
  value = std::byteswap(value);
  std::memcpy(rex::memory::GuestPtr<uint8_t*>(base, addr), &value, sizeof(value));
}

void FilterGuestInput(PPCContext& ctx, uint8_t* base, uint32_t user, uint32_t state) {
  if (!state || ctx.r3.u32 != 0) return;
  const uint16_t buttons = LoadBE16(base, state + kInputStateGamepadOffset);
  const int thumb_y = static_cast<int16_t>(LoadBE16(base, state + kInputStateGamepadOffset + kThumbLeftYOffset));
  AchievementsOverlayGate::Verdict verdict;
  {
    std::lock_guard lock(g_gate_mutex);
    verdict = g_gate.Poll(user, buttons, thumb_y);
  }
  g_scroll_axis.store(verdict.scroll, std::memory_order_relaxed);
  if (verdict.close && g_close_request) g_close_request();
  if (verdict.hide_input) {
    std::memset(rex::memory::GuestPtr<uint8_t*>(base, state + kInputStateGamepadOffset), 0, kInputStateGamepadSize);
  } else if (verdict.clear_b) {
    StoreBE16(base, state + kInputStateGamepadOffset, buttons & ~kXinputButtonB);
  }
}

}  // namespace

void SetAchievementsCloseRequest(std::function<void()> request) { g_close_request = std::move(request); }

void SetAchievementsModal(bool modal) {
  {
    std::lock_guard lock(g_gate_mutex);
    g_gate.SetOpen(modal);
  }
  g_scroll_axis.store(0.0f, std::memory_order_relaxed);
}

float AchievementsScrollAxis() { return g_scroll_axis.load(std::memory_order_relaxed); }

bool AchievementsHoldInput() {
  std::lock_guard lock(g_gate_mutex);
  return g_gate.HoldsInput();
}

}  // namespace crackdown

// The game's XInputGetState wrapper: r3 is the user, r4 the state, and it passes flags 0 to XamInputGetState.
void crackdown::hooks::FilterPadState(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const uint32_t user = ctx.r3.u32;
  const uint32_t state = ctx.r4.u32;
  if (user == 0) {
    crackdown::input_context::BeforeTitlePadRead(base);
  }
  original(ctx, base);
  if (state && ctx.r3.u32 == 0) {
    crackdown::cheats::FilterMenuInput(base, user, state);
  }
  if (user == 0) {
    crackdown::cheats::RunGameTick(base);
  }
  crackdown::FilterGuestInput(ctx, base, user, state);
}

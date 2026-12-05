#include "input_context.h"

#include <atomic>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

#include <rex/hid/input_system.h>
#include <rex/logging/log_category.h>
#include <rex/ppc/context.h>

#include "guest_hooks.h"
#include "guest_layout.h"
#include "guest_memory.h"
#include "input_context_rules.h"
#include "settings.h"

namespace crackdown::input_context {
namespace {

struct GuestMemory {
  uint8_t* base;
  uint32_t Load32(uint32_t address) const { return guest::Load32(base, address); }
  uint8_t Load8(uint32_t address) const { return guest::Load8(base, address); }
};

std::atomic<rex::hid::IInputSystem*> g_input{nullptr};
GameplayHeartbeat g_heartbeat;
std::mutex g_mutex;
std::vector<LayerEntry> g_applied;  // guarded by g_mutex
bool g_driving = false;             // guarded by g_mutex

PortBindings CurrentBindings() {
  CrackdownSettings& settings = Settings();
  return {settings.pc_driving.Get(),       settings.keybind_next_weapon.Get(),
          settings.keybind_drive_accelerate.Get(), settings.keybind_drive_reverse.Get(),
          settings.keybind_drive_left.Get(),       settings.keybind_drive_right.Get()};
}

std::vector<rex::hid::KeyboardLayerBind> LayerBinds(const rex::hid::IInputSystem& input,
                                                    const std::vector<LayerEntry>& layer) {
  std::vector<rex::hid::KeyboardLayerBind> binds;
  for (const LayerEntry& entry : layer) {
    rex::hid::KeyboardLayerBind bind{entry.output, {}, entry.exclusive};
    for (const std::string& token : BindingTokens(entry.binding)) {
      if (const auto source = input.ParseInputSource(token)) {
        bind.sources.push_back(*source);
      }
    }
    binds.push_back(std::move(bind));
  }
  return binds;
}

}  // namespace

void Install(rex::hid::IInputSystem& input) {
  std::lock_guard lock(g_mutex);
  g_applied.clear();
  g_driving = false;
  g_heartbeat.Reset();
  g_input.store(&input);
}

void Uninstall() {
  std::lock_guard lock(g_mutex);
  if (rex::hid::IInputSystem* input = g_input.exchange(nullptr)) {
    input->SetKeyboardLayer({});
  }
  g_applied.clear();
}

void BeforeTitlePadRead(uint8_t* base) {
  Context context;
  context.gameplay = g_heartbeat.TakeRead();
  context.driving = context.gameplay && LocalPlayerDriving(GuestMemory{base}, Layout());

  std::lock_guard lock(g_mutex);
  rex::hid::IInputSystem* input = g_input.load();
  if (!input) {
    return;
  }
  const PortBindings bindings = CurrentBindings();
  std::vector<LayerEntry> layer = ComposeLayer(context, bindings);
  const bool driving = context.driving && bindings.pc_driving;
  if (driving != g_driving) {
    g_driving = driving;
    REXLOG_INFO("[INPUT] PC-style driving keys {}", driving ? "on" : "off");
  }
  if (layer != g_applied) {
    input->SetKeyboardLayer(LayerBinds(*input, layer));
    g_applied = std::move(layer);
  }
}

}  // namespace crackdown::input_context

// The local player's gameplay input update (r3 = controller): it reads the movement, equipment and driving actions, and
// does not run while a menu, the map or a cutscene holds the input.
void crackdown::hooks::GameplayInput(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  if (ctx.r3.u32 == guest::Load32(base, Layout().player_controller)) {
    input_context::g_heartbeat.Beat();
  }
  original(ctx, base);
}

#include "free_aim.h"

#include <atomic>
#include <chrono>
#include <optional>

#include <rex/logging/log_category.h>
#include <rex/ppc/context.h>
#include <rex/ppc/recompiled_code.h>

#include "free_aim_rules.h"
#include "guest_hooks.h"
#include "guest_layout.h"
#include "guest_memory.h"
#include "settings.h"

namespace {

using crackdown::free_aim::Engagement;

struct GuestMemory {
  uint8_t* base;
  uint32_t Load32(uint32_t address) const { return crackdown::guest::Load32(base, address); }
  uint8_t Load8(uint32_t address) const { return crackdown::guest::Load8(base, address); }
  void Store8(uint32_t address, uint8_t value) const { crackdown::guest::Store8(base, address, value); }
};

Engagement g_engagement;
std::atomic<bool> g_aim_view{false};
std::atomic<bool> g_candidate_ignored{false};
crackdown::free_aim::UnlockedView g_unlocked_view;
float g_native_exit_pitch = 0.0f;

int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

bool Enabled() {
  uint8_t* base = crackdown::guest::Membase();
  return base && crackdown::free_aim::Allowed(crackdown::Settings().free_aim.Get(), GuestMemory{base},
                                              crackdown::Layout());
}

bool EngagedFor(uint8_t* base, uint32_t targeting) {
  return Enabled() && g_engagement.EngagedFor(GuestMemory{base}, crackdown::Layout(), targeting, NowMs());
}

// Asks the game's input object whether the aim action is held, as its lock-on input does.
bool AimHeld(PPCContext& ctx, uint8_t* base, uint32_t input) {
  if (!crackdown::free_aim::IsObject(input)) {
    return false;
  }
  const uint32_t vtable = crackdown::guest::Load32(base, input);
  if (!crackdown::free_aim::IsObject(vtable)) {
    return false;
  }
  const uint32_t held_fn = crackdown::guest::Load32(base, vtable + crackdown::free_aim::kInputActionHeldSlot);
  PPCFunc* held = rex::ppc::ResolveFunction(held_fn);
  if (!held) {
    return false;
  }
  const PPCContext saved = ctx;
  ctx.r3.u64 = input;
  ctx.r4.u64 = crackdown::guest::Load32(base, crackdown::Layout().aim_action);
  held(ctx, base);
  const bool result = (ctx.r3.u32 & 0xFF) != 0;
  ctx = saved;
  return result;
}

void ApplyControllerAngle(PPCRegister& angle, const std::optional<float>& own) {
  if (own) {
    angle.f64 = double(*own);
  }
}

}  // namespace

void InstallFreeAim() {
  g_engagement.Reset();
  g_aim_view.store(false);
  g_candidate_ignored.store(false);
  g_unlocked_view.Drop();
  REXLOG_INFO("Free Aim: {}", crackdown::Settings().free_aim.Get() ? "on" : "off");
}

// The player's lock-on input (r3 = controller, r5 = input): LT requests the lock, then the lock is updated.
void crackdown::hooks::TargetingInput(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  if (Enabled()) {
    const free_aim::Sample sample = free_aim::ReadSample(GuestMemory{base}, Layout(), ctx.r3.u32);
    const bool engaged = free_aim::Engages(true, sample, true) && AimHeld(ctx, base, ctx.r5.u32);
    if (g_engagement.Record(sample.targeting, engaged, NowMs())) {
      REXLOG_INFO("[FREE_AIM] {}", engaged ? "aiming without lock-on" : "released");
    }
  }
  original(ctx, base);
}

// Locks the current candidate (r4 true) or releases the lock (r3 = targeting).
void crackdown::hooks::TargetLock(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const bool requested = (ctx.r4.u32 & 0xFF) != 0;
  if (requested && !free_aim::LockRequest(requested, EngagedFor(base, ctx.r3.u32))) {
    ctx.r4.u64 = 0;
  }
  original(ctx, base);
}

// Casts the camera's aim ray (r3 = targeting, r4 = point out, r5 = hit entity out). Free aim keeps the point and drops
// the entity, so whatever is under the crosshair never becomes the candidate.
void crackdown::hooks::AimRay(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const uint32_t targeting = ctx.r3.u32;
  const uint32_t entity_out = ctx.r5.u32;
  original(ctx, base);
  if (entity_out != 0 && EngagedFor(base, targeting)) {
    guest::Store32(base, entity_out, 0);
  }
}

// Picks the best target around the player into r4 (r3 = targeting); the caller has already emptied r4.
void crackdown::hooks::FindBestTarget(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  if (EngagedFor(base, ctx.r3.u32)) {
    return;
  }
  original(ctx, base);
}

// Codegen hook after the camera update has decided its lock flag (r31 = camera). The camera enters its original aim
// view on that flag, which the game raises only for a locked target.
void crackdown_free_aim_camera_lock(PPCRegister& camera) {
  uint8_t* base = crackdown::guest::Membase();
  bool view = false;
  if (base && Enabled()) {
    const GuestMemory memory{base};
    const crackdown::GuestLayout& layout = crackdown::Layout();
    const bool in_aim_view =
        int32_t(memory.Load32(camera.u32 + layout.camera_state)) == crackdown::free_aim::kAimCameraState;
    if (!in_aim_view && g_unlocked_view.Holds(camera.u32)) {
      g_unlocked_view.Drop();
    }
    view = crackdown::free_aim::RaiseCameraAim(memory, layout, g_engagement, camera.u32, NowMs()) && in_aim_view;
  }
  if (g_aim_view.exchange(view) != view) {
    REXLOG_INFO("[FREE_AIM] camera {}", view ? "aim view" : "normal view");
  }
}

// Codegen hook before the aim view sets the controller yaw on its no-target path (f1 = the yaw it would set, r31 = the
// camera).
void crackdown_free_aim_camera_yaw(PPCRegister& yaw, PPCRegister& camera) {
  uint8_t* base = crackdown::guest::Membase();
  if (!base || !Enabled()) {
    return;
  }
  const std::optional<float> own =
      crackdown::free_aim::CameraAimYaw(GuestMemory{base}, crackdown::Layout(), g_engagement, camera.u32, NowMs());
  if (own) {
    g_unlocked_view.Hold(camera.u32);
  } else {
    g_unlocked_view.Drop();
  }
  ApplyControllerAngle(yaw, own);
}

// Codegen hook before the aim view's no-target path compares its framing pitch (f13) with its lower limit and stores
// it to the controller (r31 = the camera).
void crackdown_free_aim_camera_pitch(PPCRegister& pitch, PPCRegister& camera) {
  uint8_t* base = crackdown::guest::Membase();
  if (!base || !Enabled()) {
    return;
  }
  ApplyControllerAngle(pitch, crackdown::free_aim::CameraAimPitch(GuestMemory{base}, crackdown::Layout(), g_engagement,
                                                                  camera.u32, NowMs()));
}

// Codegen hook after the aim view asked GetTarget for its target (r3), before it picks its branch (r31 = the camera).
void crackdown_free_aim_view_target(PPCRegister& target, PPCRegister& camera) {
  uint8_t* base = crackdown::guest::Membase();
  if (!base || !Enabled() || target.u32 == 0) {
    return;
  }
  const uint32_t kept = crackdown::free_aim::AimViewTarget(GuestMemory{base}, crackdown::Layout(), g_engagement,
                                                           camera.u32, target.u32, NowMs());
  const bool ignored = kept == 0;
  if (ignored) {
    target.u64 = 0;
  } else {
    g_unlocked_view.Drop();
  }
  if (g_candidate_ignored.exchange(ignored) != ignored) {
    REXLOG_INFO("[FREE_AIM] aim view {}", ignored ? "ignores the unlocked candidate" : "follows the locked target");
  }
}

// Codegen hook before the camera mode change, leaving the aim view, stores the pitch toward the view's target point to
// the controller (f0 = that pitch, r31 = the camera).
void crackdown_free_aim_exit_pitch(PPCRegister& pitch, PPCRegister& camera) {
  uint8_t* base = crackdown::guest::Membase();
  if (!base || !Enabled()) {
    return;
  }
  const crackdown::GuestLayout& layout = crackdown::Layout();
  g_native_exit_pitch = float(pitch.f64);
  ApplyControllerAngle(pitch, crackdown::free_aim::ExitAngle(GuestMemory{base}, layout, g_unlocked_view, camera.u32,
                                                             layout.controller_pitch));
}

// Codegen hook before the same mode change sets the controller yaw toward that point (f1 = that yaw, r31 = the camera).
void crackdown_free_aim_exit_yaw(PPCRegister& yaw, PPCRegister& camera) {
  uint8_t* base = crackdown::guest::Membase();
  if (!base || !Enabled()) {
    return;
  }
  const crackdown::GuestLayout& layout = crackdown::Layout();
  const std::optional<float> own = crackdown::free_aim::ExitAngle(GuestMemory{base}, layout, g_unlocked_view,
                                                                  camera.u32, layout.controller_yaw);
  if (own) {
    REXLOG_INFO("[FREE_AIM] camera exit keeps yaw {:.3f} (native {:.3f}); native pitch was {:.3f}", *own,
                float(yaw.f64), g_native_exit_pitch);
    g_unlocked_view.Drop();
  }
  ApplyControllerAngle(yaw, own);
}

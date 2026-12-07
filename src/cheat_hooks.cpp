#include "cheat_hooks.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <utility>

#include <rex/ppc/hook.h>
#include <rex/logging/log_category.h>

#include "cheats.h"
#include "content_state.h"
#include "grenade_cheat.h"
#include "guest_checked_memory.h"
#include "guest_hooks.h"
#include "guest_layout.h"
#include "guest_memory.h"

namespace crackdown::cheats {
namespace {

using guest::Load32;
using guest::LoadFloat;
using guest::Plausible;
using guest::Store32;
using guest::StoreFloat;

using GuestFunction = hooks::GuestFunction;

// The local player controller global (Layout().player_controller); its +292 holds the controlled Character plus the
// 32-byte base offset. Layout().coop_session is non-null while a co-op or network game session exists.
constexpr uint32_t kCharacterOffsetInController = 292;
constexpr uint32_t kCharacterBase = 32;

constexpr uint32_t kHealthOffset = 400;
constexpr uint32_t kHealthScaleOffset = 404;
constexpr uint32_t kHealthMultiplierOffset = 408;

constexpr uint32_t kDamageInfoTypeOffset = 128;
constexpr uint32_t kDamageTypeFall = 2;

constexpr uint32_t kMaxAmmoSanity = 100000;

constexpr uint8_t kDrivingFlags = 0x18;
constexpr uint32_t kVehicleWreckedState = 4;
constexpr uint32_t kEngineInstanceVehicleOffset = 232;
constexpr uint32_t kEngineInstanceTorqueScaleOffset = 728;
constexpr uint32_t kEngineOutputRpmOffset = 4;

constexpr uint32_t kActionOwnerOffset = 16;
constexpr uint32_t kCharacterMotionFlagsOffset = 2345;
constexpr uint8_t kUsesMotionFlag = 0x40;
constexpr uint32_t kLaunchVelocityOffset = 1876;

std::atomic<bool> g_available{false};

bool SinglePlayer(uint8_t* base) { return Load32(base, Layout().coop_session) == 0; }

bool ActsOn(uint8_t* base, Cheat cheat, uint32_t entity) {
  return Enabled(cheat) && entity && SinglePlayer(base) && entity == LocalPlayerCharacter(base);
}

// The vehicle the local player is driving, or 0.
uint32_t PlayerDrivenVehicle(uint8_t* base) {
  const uint32_t character = LocalPlayerCharacter(base);
  const uint8_t flags = character ? guest::Load8(base, character + Layout().character_vehicle_flags) : 0;
  if (!character || (flags & kDrivingFlags) != kDrivingFlags) {
    return 0;
  }
  const uint32_t vehicle = Load32(base, character + Layout().character_vehicle);
  return Plausible(vehicle) ? vehicle : 0;
}

GrenadeFields Grenades() {
  return {Layout().thrown_weapon_vtables, Layout().character_primary_equipment,
          Layout().character_secondary_equipment};
}

// Every weapon field the cheats read or write is on committed, writable guest pages.
bool WeaponMapped(uint32_t weapon) {
  return Plausible(weapon) && guest::CheckedMemory::ForGuestThread().Writable(weapon, kWeaponFieldsEnd);
}

bool IsThrownWeapon(uint8_t* base, uint32_t weapon) {
  const uint32_t vtable = Load32(base, weapon);
  const auto& thrown = Layout().thrown_weapon_vtables;
  return vtable && std::find(thrown.begin(), thrown.end(), vtable) != thrown.end();
}

bool OwnedByPlayer(uint8_t* base, uint32_t weapon, uint32_t character) {
  return WeaponMapped(weapon) && Load32(base, weapon + kWeaponOwnerOffset) == character;
}

void RefillWeapon(uint8_t* base, uint32_t weapon) {
  const uint32_t profile = Load32(base, weapon + kWeaponProfileOffset);
  if (!Plausible(profile) || !guest::CheckedMemory::ForGuestThread().Readable(profile + kProfileMaxClipOffset, 8)) {
    return;
  }
  const uint32_t max_clip = Load32(base, profile + kProfileMaxClipOffset);
  const uint32_t max_reserve = Load32(base, profile + kProfileMaxReserveOffset);
  if (max_clip && max_clip < kMaxAmmoSanity) {
    Store32(base, weapon + kWeaponClipOffset, max_clip);
  }
  if (max_reserve && max_reserve < kMaxAmmoSanity) {
    Store32(base, weapon + kWeaponReserveOffset, max_reserve);
  }
}

bool OwnedFirearm(uint8_t* base, uint32_t weapon, uint32_t character) {
  return OwnedByPlayer(base, weapon, character) && !IsThrownWeapon(base, weapon);
}

constexpr int kGrenadeLogBudget = 48;
constexpr int kLocalThrowLogBudget = 24;
constexpr int kRejectedThrowLogBudget = 12;
std::atomic<int> g_grenade_log_left{kGrenadeLogBudget};
std::atomic<int> g_local_throw_logs_left{kLocalThrowLogBudget};
std::atomic<int> g_rejected_throw_logs_left{kRejectedThrowLogBudget};
std::atomic<uint32_t> g_grenades_kept{0};
std::array<std::atomic<uint64_t>, 16> g_grenade_rejects_seen{};

bool Take(std::atomic<int>& budget) {
  int left = budget.load(std::memory_order_relaxed);
  while (left > 0) {
    if (budget.compare_exchange_weak(left, left - 1, std::memory_order_relaxed)) {
      return true;
    }
  }
  return false;
}

bool TakeGrenadeLog() { return Take(g_grenade_log_left); }

// A rejection is recorded once per reason and class, so a repeated check cannot flood the log.
bool FirstGrenadeReject(GrenadeReject reject, uint32_t vtable) {
  const uint64_t key = (uint64_t(reject) << 32) | vtable | (1ull << 40);
  for (auto& slot : g_grenade_rejects_seen) {
    uint64_t expected = 0;
    if (slot.compare_exchange_strong(expected, key, std::memory_order_relaxed) || expected == key) {
      return expected == 0;
    }
  }
  return false;
}

void LogGrenadeReject(const char* where, GrenadeReject reject, const GrenadeState& state) {
  if (reject == GrenadeReject::kClass || !FirstGrenadeReject(reject, state.vtable) || !TakeGrenadeLog()) {
    return;
  }
  const char* kind = reject == GrenadeReject::kOwner         ? "ownership"
                     : reject == GrenadeReject::kNoCharacter ? "player"
                     : reject == GrenadeReject::kNotHeld     ? "equipment"
                                                             : "invalid pointer";
  REXLOG_INFO("GRENADE_CHEAT {} rejection at {}: weapon {:08X} class {:08X} owner {:08X}: {}", kind, where,
              state.weapon, state.vtable, state.owner, GrenadeRejectText(reject));
}

// Carries one local throw from the native consumption decision to the point after it, within one guest call.
struct PendingThrow {
  GrenadeState equipped;
  GrenadeState hud;
  uint32_t character = 0;
  int number = 0;
  bool kept = false;
};
thread_local PendingThrow t_pending_throw;

// Decides one native throw: true leaves the equipped grenade unspent.
bool BeginGrenadeThrow(uint8_t* base, uint32_t component, uint32_t equipped, uint32_t thrown, bool native_keeps) {
  t_pending_throw = {};
  const guest::CheckedMemory memory = guest::CheckedMemory::ForGuestThread();
  if (!memory) {
    return false;
  }
  const bool enabled = Enabled(Cheat::InfiniteGrenades);
  const bool single_player = SinglePlayer(base);
  const uint32_t local = LocalPlayerCharacter(base);
  GrenadeThrow info;
  const GrenadeReject reject = ReadThrow(memory, Grenades(), Layout().action_character, component, equipped, thrown,
                                         local, info);
  if (reject != GrenadeReject::kNone) {
    if (enabled && Take(g_rejected_throw_logs_left)) {
      REXLOG_INFO("GRENADE_CHEAT throw rejected: character {:08X} (local {:08X}), equipped {:08X}, thrown {:08X} "
                  "class {:08X} owner {:08X}: {}",
                  info.character, local, equipped, thrown, info.thrown_vtable, info.thrown_owner,
                  GrenadeRejectText(reject));
    }
    return false;
  }
  const bool keep = enabled && single_player;
  if (keep) {
    g_grenades_kept.fetch_add(1, std::memory_order_relaxed);
  }
  if (Take(g_local_throw_logs_left)) {
    const int number = kLocalThrowLogBudget - g_local_throw_logs_left.load(std::memory_order_relaxed);
    t_pending_throw = {info.equipped, HudGrenade(memory, Grenades(), local), local, number, keep || native_keeps};
    REXLOG_INFO("GRENADE_CHEAT throw {} started by the local player {:08X}: equipped {:08X} class {:08X} owner {:08X}, "
                "thrown {:08X} class {:08X} owner {:08X} ({}), reserve {} clip {}, cheat {}, single player {}: native "
                "consumption {}",
                number, local, info.equipped.weapon, info.equipped.vtable, info.equipped.owner, info.thrown,
                info.thrown_vtable, info.thrown_owner,
                info.thrown == info.equipped.weapon ? "the equipped object" : "a new object", info.equipped.reserve,
                info.equipped.clip, enabled ? "on" : "off", single_player, keep || native_keeps ? "skipped" : "runs");
  }
  return keep;
}

void EndGrenadeThrow(uint32_t equipped) {
  const PendingThrow pending = std::exchange(t_pending_throw, {});
  const guest::CheckedMemory memory = guest::CheckedMemory::ForGuestThread();
  if (!pending.number || pending.equipped.weapon != equipped || !memory) {
    return;
  }
  GrenadeState after;
  const GrenadeReject reject = ReadGrenade(memory, Grenades(), equipped, pending.character, after);
  const GrenadeState hud = HudGrenade(memory, Grenades(), pending.character);
  const char* result = reject != GrenadeReject::kNone      ? "equipped weapon no longer valid"
                       : after.reserve < pending.equipped.reserve ? "one grenade consumed"
                       : pending.kept                             ? "count kept"
                                                                  : "nothing consumed";
  REXLOG_INFO("GRENADE_CHEAT throw {} after consumption: equipped {:08X} reserve {} -> {}, clip {} -> {}; HUD source "
              "character+{} weapon {:08X} reserve+clip {} -> {}: {}",
              pending.number, equipped, pending.equipped.reserve, after.reserve, pending.equipped.clip, after.clip,
              Layout().character_secondary_equipment, hud.weapon, pending.hud.reserve + pending.hud.clip,
              hud.reserve + hud.clip, result);
}

template <typename Owned>
void RefillHeldWeapons(uint8_t* base, uint32_t character, Owned owned) {
  for (const uint32_t slot : {Layout().character_primary_equipment, Layout().character_secondary_equipment}) {
    const uint32_t weapon = Load32(base, character + slot);
    if (owned(base, weapon, character)) {
      RefillWeapon(base, weapon);
    }
  }
}

void RefillVehicleHealth(uint8_t* base) {
  const uint32_t vehicle = PlayerDrivenVehicle(base);
  if (!vehicle || Load32(base, vehicle + Layout().vehicle_state) == kVehicleWreckedState) {
    return;
  }
  const float full = LoadFloat(base, vehicle + kHealthScaleOffset) * LoadFloat(base, vehicle + kHealthMultiplierOffset);
  if (full > 0.0f) {
    StoreFloat(base, vehicle + kHealthOffset, full);
  }
}

// Vehicle damage entry: r3 = vehicle, r4 = damage info. The player's own vehicle takes no damage.
void GuardVehicle(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  if (Enabled(Cheat::InfiniteVehicleHealth) && SinglePlayer(base) && ctx.r3.u32 == PlayerDrivenVehicle(base)) {
    ctx.f1.f64 = 0.0;
    return;
  }
  original(ctx, base);
}

std::atomic<uint32_t> g_boosted_vehicle{0};
std::atomic<int> g_jump_factor_logged{0};
std::atomic<bool> g_grenade_was_enabled{false};

// Engine torque: r5 = the Havok vehicle instance, r7 = the transmission output whose first float is the rpm, r8 = the
// engine output (torque, then rpm). The instance's torque scale and the rpm the engine sees change for that call only.
void BoostEngine(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const uint32_t instance = ctx.r5.u32;
  const uint32_t rpm_address = ctx.r7.u32;
  const uint32_t output = ctx.r8.u32;
  uint32_t scale_address = 0;
  float scale = 0.0f;
  float rpm = 0.0f;
  int factor = 1;
  if (Enabled(Cheat::VehicleSpeed) && Plausible(instance) && Plausible(rpm_address) && Plausible(output) &&
      SinglePlayer(base)) {
    const uint32_t subobject = Load32(base, instance + kEngineInstanceVehicleOffset);
    if (subobject && subobject - kCharacterBase == PlayerDrivenVehicle(base)) {
      factor = Factor(Cheat::VehicleSpeed);
      scale_address = instance + kEngineInstanceTorqueScaleOffset;
      scale = LoadFloat(base, scale_address);
      rpm = LoadFloat(base, rpm_address);
      StoreFloat(base, scale_address, scale * float(factor));
      StoreFloat(base, rpm_address, VirtualEngineRpm(rpm, factor));
      if (g_boosted_vehicle.exchange(subobject - kCharacterBase) != subobject - kCharacterBase) {
        REXLOG_INFO("Cheats: Vehicle Speed {}x on vehicle {:08X}: torque scale {:.3f} -> {:.3f}, engine rpm now {:.0f}",
                    factor, subobject - kCharacterBase, scale, scale * float(factor), rpm);
      }
    }
  }
  original(ctx, base);
  if (scale_address) {
    StoreFloat(base, scale_address, scale);
    StoreFloat(base, rpm_address, rpm);
    StoreFloat(base, output + kEngineOutputRpmOffset, LoadFloat(base, output + kEngineOutputRpmOffset) * float(factor));
  }
}

// The player's stick-to-world velocity (x at +0, z at +8): r3 = the player controller.
void ScaleWalkVelocity(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const uint32_t player = ctx.r3.u32;
  original(ctx, base);
  if (!Enabled(Cheat::MovementSpeed) || !Plausible(player) || player != Load32(base, Layout().player_controller) ||
      !SinglePlayer(base)) {
    return;
  }
  const float factor = float(Factor(Cheat::MovementSpeed));
  const uint32_t velocity = player + Layout().controller_desired_velocity;
  StoreFloat(base, velocity, LoadFloat(base, velocity) * factor);
  StoreFloat(base, velocity + 8, LoadFloat(base, velocity + 8) * factor);
}

// The ballistic launch solver: r3 = the action. The launch speed is scaled by the square root of the multiplier so
// the apex height scales by about the multiplier.
void ScaleJumpLaunch(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const uint32_t action = ctx.r3.u32;
  const uint32_t owner = Load32(base, action + kActionOwnerOffset);
  const uint32_t character = Plausible(owner) ? Load32(base, owner + Layout().action_character) : 0;
  original(ctx, base);
  if (!Layout().jump_height_cheat || !Enabled(Cheat::JumpHeight) || !Plausible(character) ||
      character != LocalPlayerCharacter(base) || !SinglePlayer(base) ||
      !(guest::Load8(base, character + kCharacterMotionFlagsOffset) & kUsesMotionFlag)) {
    return;
  }
  const float launch = LoadFloat(base, character + kLaunchVelocityOffset);
  const float scaled = launch * std::sqrt(float(Factor(Cheat::JumpHeight)));
  StoreFloat(base, character + kLaunchVelocityOffset, scaled);
  if (g_jump_factor_logged.exchange(Factor(Cheat::JumpHeight)) != Factor(Cheat::JumpHeight)) {
    REXLOG_INFO("Cheats: Jump Height {}x, launch velocity {:.3f} -> {:.3f}", Factor(Cheat::JumpHeight), launch, scaled);
  }
}

void RefillHealth(uint8_t* base, uint32_t character) {
  const float current = LoadFloat(base, character + kHealthOffset);
  const float full = LoadFloat(base, character + kHealthScaleOffset) * LoadFloat(base, character + kHealthMultiplierOffset);
  if (current > 0.0f && full > current) {
    StoreFloat(base, character + kHealthOffset, full);
  }
}

// The weapon's clip is put back after a call that spent ammo, so the shot goes out and the count stays.
template <typename Owned>
void KeepClip(PPCContext& ctx, uint8_t* base, GuestFunction original, Owned owned) {
  const uint32_t weapon = ctx.r3.u32;
  const uint32_t character = LocalPlayerCharacter(base);
  uint32_t clip_before = 0;
  bool keep = false;
  if (Plausible(weapon) && SinglePlayer(base) && character) {
    keep = owned(base, weapon, character);
    clip_before = keep ? Load32(base, weapon + kWeaponClipOffset) : 0;
  }
  original(ctx, base);
  if (!keep) {
    return;
  }
  const uint32_t clip_after = Load32(base, weapon + kWeaponClipOffset);
  if (clip_after < clip_before) {
    Store32(base, weapon + kWeaponClipOffset, clip_before);
  }
}

constexpr uint32_t kHeldGrenadeCheckTicks = 30;
std::atomic<uint64_t> g_logged_grenade{0};

// Reads the grenade in the local player's equipment slots again on every check, so loading, death, respawn and
// inventory changes never leave a stale weapon pointer; the last one is kept only to log a change once.
void ReportHeldGrenade(uint32_t character) {
  const guest::CheckedMemory memory = guest::CheckedMemory::ForGuestThread();
  if (!memory) {
    return;
  }
  GrenadeState held;
  const GrenadeReject reject = HeldGrenade(memory, Grenades(), character, held);
  const uint64_t key = reject == GrenadeReject::kNone ? (uint64_t(held.vtable) << 32) | held.weapon
                                                      : uint64_t(reject) | (1ull << 63);
  if (g_logged_grenade.exchange(key, std::memory_order_relaxed) == key) {
    return;
  }
  if (reject != GrenadeReject::kNone) {
    LogGrenadeReject("equipment check", reject, held);
    return;
  }
  if (TakeGrenadeLog()) {
    REXLOG_INFO("GRENADE_CHEAT validated grenade: weapon {:08X} class {:08X} owner {:08X} clip {} reserve {}, throws "
                "kept {}",
                held.weapon, held.vtable, held.owner, held.clip, held.reserve,
                g_grenades_kept.load(std::memory_order_relaxed));
  }
}

void TrackGrenadeCheat(uint32_t character, bool available) {
  static uint32_t ticks = 0;
  const bool enabled = Enabled(Cheat::InfiniteGrenades);
  if (g_grenade_was_enabled.exchange(enabled, std::memory_order_relaxed) != enabled) {
    g_grenade_log_left.store(kGrenadeLogBudget, std::memory_order_relaxed);
    g_local_throw_logs_left.store(kLocalThrowLogBudget, std::memory_order_relaxed);
    g_rejected_throw_logs_left.store(kRejectedThrowLogBudget, std::memory_order_relaxed);
    for (auto& slot : g_grenade_rejects_seen) {
      slot.store(0, std::memory_order_relaxed);
    }
    g_logged_grenade.store(0, std::memory_order_relaxed);
    ticks = 0;
    REXLOG_INFO("GRENADE_CHEAT {} on guest {}", enabled ? "enabled" : "disabled", GuestBuildName(RunningBuild()));
  }
  if (enabled && available && ticks++ % kHeldGrenadeCheckTicks == 0) {
    ReportHeldGrenade(character);
  }
}

void RefillPlayerGrenade(uint32_t character) {
  const guest::CheckedMemory memory = guest::CheckedMemory::ForGuestThread();
  GrenadeState held;
  if (memory && HeldGrenade(memory, Grenades(), character, held) == GrenadeReject::kNone &&
      RefillGrenade(memory, held) && TakeGrenadeLog()) {
    REXLOG_INFO("GRENADE_CHEAT refilled weapon {:08X} class {:08X} from clip {} reserve {}", held.weapon, held.vtable,
                held.clip, held.reserve);
  }
}

}  // namespace

bool Available() { return g_available.load(std::memory_order_relaxed); }

uint32_t LocalPlayerCharacter(uint8_t* base) {
  const uint32_t controller = Load32(base, Layout().player_controller);
  if (!Plausible(controller)) {
    return 0;
  }
  const uint32_t subobject = Load32(base, controller + kCharacterOffsetInController);
  return Plausible(subobject) ? subobject - kCharacterBase : 0;
}

void RunGameTick(uint8_t* base) {
  const uint32_t character = LocalPlayerCharacter(base);
  const bool available = character && SinglePlayer(base);
  g_available.store(available, std::memory_order_relaxed);
  TrackGrenadeCheat(character, available);
  if (!Enabled(Cheat::JumpHeight)) {
    g_jump_factor_logged.store(0, std::memory_order_relaxed);
  }
  if (g_boosted_vehicle.load(std::memory_order_relaxed) &&
      (!Enabled(Cheat::VehicleSpeed) || !available || PlayerDrivenVehicle(base) != g_boosted_vehicle.load())) {
    g_boosted_vehicle.store(0, std::memory_order_relaxed);
    REXLOG_INFO("Cheats: Vehicle Speed released, engine values are the native ones");
  }
  for (const CheatInfo& info : kCheats) {
    if (!Enabled(info.cheat) || !TakeRefillRequest(info.cheat)) {
      continue;
    }
    if (!available) {
      RequestRefill(info.cheat);
      continue;
    }
    switch (info.cheat) {
      case Cheat::InfiniteHealth:
        RefillHealth(base, character);
        break;
      case Cheat::InfiniteVehicleHealth:
        RefillVehicleHealth(base);
        break;
      case Cheat::InfiniteAmmo:
        RefillHeldWeapons(base, character, OwnedFirearm);
        break;
      case Cheat::InfiniteGrenades:
        RefillPlayerGrenade(character);
        break;
      default:
        break;
    }
  }
}

}  // namespace crackdown::cheats

// Codegen hook before the launch call of the Title Update 6 jump solver: f1 is the displacement, f2 the air time, r3 the
// launch component whose +228 is the gravity scale, and r30 the jumping character.
void crackdown_jump_launch_displacement(PPCRegister& displacement, PPCRegister& time, PPCRegister& component,
                                        PPCRegister& character) {
  using namespace crackdown::cheats;
  uint8_t* base = crackdown::guest::Membase();
  constexpr uint32_t kGravityScaleOffset = 228;
  if (!crackdown::Layout().jump_height_cheat || !Enabled(Cheat::JumpHeight) || !SinglePlayer(base) ||
      character.u32 != LocalPlayerCharacter(base) || !Plausible(component.u32)) {
    return;
  }
  const float gravity_term = LoadFloat(base, crackdown::Layout().jump_gravity_constant) *
                             LoadFloat(base, component.u32 + kGravityScaleOffset);
  const float original = float(displacement.f64);
  displacement.f64 = double(ScaledLaunchDisplacement(original, float(time.f64), gravity_term, Factor(Cheat::JumpHeight)));
  if (g_jump_factor_logged.exchange(Factor(Cheat::JumpHeight)) != Factor(Cheat::JumpHeight)) {
    REXLOG_INFO("Cheats: Jump Height {}x, launch displacement {:.3f} -> {:.3f} over {:.3f} s", Factor(Cheat::JumpHeight),
                original, float(displacement.f64), float(time.f64));
  }
}

// Codegen hook where the native throw action tests the character's keep-grenade bit before spending the equipped
// grenade's reserve: r10 the tested bit, r11 the action's component, r31 the equipped grenade, r30 the new thrown object.
void crackdown_grenade_throw_decision(PPCRegister& keep_bit, PPCRegister& component, PPCRegister& equipped,
                                      PPCRegister& thrown) {
  using namespace crackdown::cheats;
  if (BeginGrenadeThrow(crackdown::guest::Membase(), component.u32, equipped.u32, thrown.u32, keep_bit.u32 != 0)) {
    keep_bit.u64 = kThrowKeepsGrenadeBit;
  }
}

void crackdown_grenade_throw_spent(PPCRegister& equipped) { crackdown::cheats::EndGrenadeThrow(equipped.u32); }

// The character's damage entry. Skipping it is what the game's own god mode does.
void crackdown::hooks::DamageEntry(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  using namespace crackdown::cheats;
  const uint32_t character = ctx.r3.u32;
  if (ActsOn(base, Cheat::InfiniteHealth, character)) {
    return;
  }
  if (ActsOn(base, Cheat::NoFallDamage, character) &&
      Load32(base, ctx.r4.u32 + kDamageInfoTypeOffset) == kDamageTypeFall) {
    return;
  }
  original(ctx, base);
}

// The two weapon fire paths that spend the clip.
void crackdown::hooks::FireWeaponTracked(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  using namespace crackdown::cheats;
  KeepClip(ctx, base, original, [](uint8_t* memory, uint32_t weapon, uint32_t character) {
    return Enabled(Cheat::InfiniteAmmo) && OwnedFirearm(memory, weapon, character);
  });
}

void crackdown::hooks::VehicleDamage(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  crackdown::cheats::GuardVehicle(ctx, base, original);
}

void crackdown::hooks::EngineTorque(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  crackdown::cheats::BoostEngine(ctx, base, original);
}

void crackdown::hooks::WalkVelocity(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  crackdown::cheats::ScaleWalkVelocity(ctx, base, original);
}

void crackdown::hooks::JumpLaunch(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  crackdown::cheats::ScaleJumpLaunch(ctx, base, original);
}

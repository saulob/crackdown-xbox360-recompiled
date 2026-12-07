#pragma once

#include <cstdint>
#include <span>

#include "guest_checked_memory.h"

namespace crackdown::cheats {

// Where a guest build keeps the thrown weapon classes and the character's two equipment slots.
struct GrenadeFields {
  std::span<const uint32_t> thrown_vtables;
  uint32_t primary_slot = 0;
  uint32_t secondary_slot = 0;
};

enum class GrenadeReject : uint8_t { kNone, kNoCharacter, kBadPointer, kUnmapped, kClass, kOwner, kNotHeld };

const char* GrenadeRejectText(GrenadeReject reject);

struct GrenadeState {
  uint32_t weapon = 0;
  uint32_t vtable = 0;
  uint32_t owner = 0;
  uint32_t clip = 0;
  uint32_t reserve = 0;
};

inline constexpr uint32_t kWeaponProfileOffset = 152;
inline constexpr uint32_t kWeaponOwnerOffset = 160;
inline constexpr uint32_t kWeaponClipOffset = 1312;
inline constexpr uint32_t kWeaponReserveOffset = 1316;
inline constexpr uint32_t kWeaponFieldsEnd = kWeaponReserveOffset + 4;
inline constexpr uint32_t kProfileMaxClipOffset = 576;
inline constexpr uint32_t kProfileMaxReserveOffset = 580;
inline constexpr uint32_t kCharacterSubobject = 32;

// The weapon's class, owner and counts, read only after every field the cheat touches is on committed pages, the class
// is a known thrown weapon and the weapon belongs to the character.
GrenadeReject ReadGrenade(const guest::CheckedMemory& memory, const GrenadeFields& fields, uint32_t weapon,
                          uint32_t character, GrenadeState& out);

// The thrown weapon in the character's equipment slots.
GrenadeReject HeldGrenade(const guest::CheckedMemory& memory, const GrenadeFields& fields, uint32_t character,
                          GrenadeState& out);

// The character flag bit the native throw action tests to leave the equipped grenade's reserve unspent.
inline constexpr uint32_t kThrowKeepsGrenadeBit = 0x10;

// The native throw action's objects: `equipped` supplies the grenade, `thrown` is the new object it launches.
struct GrenadeThrow {
  uint32_t character = 0;
  GrenadeState equipped;
  uint32_t thrown = 0;
  uint32_t thrown_vtable = 0;
  uint32_t thrown_owner = 0;
};

// kNone only when the action belongs to the local player and spends the validated grenade in their secondary slot.
// `action_character` is the offset of the character pointer in the action's component.
GrenadeReject ReadThrow(const guest::CheckedMemory& memory, const GrenadeFields& fields, uint32_t action_character,
                        uint32_t component, uint32_t equipped, uint32_t thrown, uint32_t local_character,
                        GrenadeThrow& out);

// The weapon the HUD counts (the secondary slot) and the number it shows, reserve plus clip.
GrenadeState HudGrenade(const guest::CheckedMemory& memory, const GrenadeFields& fields, uint32_t character);

// Fills clip and reserve to the weapon profile's maxima.
bool RefillGrenade(const guest::CheckedMemory& memory, const GrenadeState& grenade);

}  // namespace crackdown::cheats

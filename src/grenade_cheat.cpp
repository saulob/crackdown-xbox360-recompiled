#include "grenade_cheat.h"

#include <algorithm>

namespace crackdown::cheats {
namespace {

constexpr uint32_t kMinObjectAddress = 0x10000;
constexpr uint32_t kMaxAmmo = 100000;

bool PlausiblePointer(uint32_t address) { return address >= kMinObjectAddress && (address & 3) == 0; }

bool InEquipment(const guest::CheckedMemory& memory, const GrenadeFields& fields, uint32_t weapon,
                 uint32_t character) {
  for (const uint32_t slot : {fields.primary_slot, fields.secondary_slot}) {
    if (memory.Load32(character + slot) == weapon) {
      return true;
    }
  }
  return false;
}

}  // namespace

const char* GrenadeRejectText(GrenadeReject reject) {
  switch (reject) {
    case GrenadeReject::kNone:
      return "local player's grenade";
    case GrenadeReject::kNoCharacter:
      return "no readable local player character";
    case GrenadeReject::kBadPointer:
      return "weapon pointer is null or misaligned";
    case GrenadeReject::kUnmapped:
      return "weapon or its fields are not on committed guest pages";
    case GrenadeReject::kClass:
      return "class is not a known thrown weapon";
    case GrenadeReject::kOwner:
      return "owner is not the local player";
    case GrenadeReject::kNotHeld:
      return "no thrown weapon in the equipment slots";
  }
  return "";
}

GrenadeReject ReadGrenade(const guest::CheckedMemory& memory, const GrenadeFields& fields, uint32_t weapon,
                          uint32_t character, GrenadeState& out) {
  out = {};
  if (!PlausiblePointer(character) ||
      !memory.Readable(character + std::min(fields.primary_slot, fields.secondary_slot), 8)) {
    return GrenadeReject::kNoCharacter;
  }
  if (!PlausiblePointer(weapon)) {
    return GrenadeReject::kBadPointer;
  }
  if (!memory.Writable(weapon, kWeaponFieldsEnd)) {
    return GrenadeReject::kUnmapped;
  }
  const uint32_t vtable = *memory.Load32(weapon);
  if (std::find(fields.thrown_vtables.begin(), fields.thrown_vtables.end(), vtable) == fields.thrown_vtables.end()) {
    return GrenadeReject::kClass;
  }
  const uint32_t owner = *memory.Load32(weapon + kWeaponOwnerOffset);
  if (owner != character && owner != character + kCharacterSubobject && !InEquipment(memory, fields, weapon, character)) {
    out.weapon = weapon;
    out.vtable = vtable;
    out.owner = owner;
    return GrenadeReject::kOwner;
  }
  out = {weapon, vtable, owner, *memory.Load32(weapon + kWeaponClipOffset),
         *memory.Load32(weapon + kWeaponReserveOffset)};
  return GrenadeReject::kNone;
}

GrenadeReject HeldGrenade(const guest::CheckedMemory& memory, const GrenadeFields& fields, uint32_t character,
                          GrenadeState& out) {
  GrenadeReject first = GrenadeReject::kNotHeld;
  for (const uint32_t slot : {fields.secondary_slot, fields.primary_slot}) {
    const std::optional<uint32_t> weapon = memory.Load32(character + slot);
    if (!weapon) {
      out = {};
      return GrenadeReject::kNoCharacter;
    }
    if (!*weapon) {
      continue;
    }
    const GrenadeReject reject = ReadGrenade(memory, fields, *weapon, character, out);
    if (reject == GrenadeReject::kNone) {
      return reject;
    }
    if (reject != GrenadeReject::kClass && first == GrenadeReject::kNotHeld) {
      first = reject;
    }
  }
  out = {};
  return first;
}

GrenadeReject ReadThrow(const guest::CheckedMemory& memory, const GrenadeFields& fields, uint32_t action_character,
                        uint32_t component, uint32_t equipped, uint32_t thrown, uint32_t local_character,
                        GrenadeThrow& out) {
  out = {};
  out.thrown = thrown;
  out.equipped.weapon = equipped;
  if (PlausiblePointer(thrown) && memory.Readable(thrown, kWeaponOwnerOffset + 4)) {
    out.thrown_vtable = *memory.Load32(thrown);
    out.thrown_owner = *memory.Load32(thrown + kWeaponOwnerOffset);
  }
  const std::optional<uint32_t> character =
      PlausiblePointer(component) ? memory.Load32(component + action_character) : std::nullopt;
  if (!character) {
    return GrenadeReject::kNoCharacter;
  }
  out.character = *character;
  if (!local_character || *character != local_character) {
    return GrenadeReject::kOwner;
  }
  if (memory.Load32(local_character + fields.secondary_slot) != equipped) {
    return GrenadeReject::kNotHeld;
  }
  GrenadeState state;
  const GrenadeReject reject = ReadGrenade(memory, fields, equipped, local_character, state);
  if (reject == GrenadeReject::kNone) {
    out.equipped = state;
  }
  return reject;
}

GrenadeState HudGrenade(const guest::CheckedMemory& memory, const GrenadeFields& fields, uint32_t character) {
  GrenadeState state;
  const std::optional<uint32_t> weapon = memory.Load32(character + fields.secondary_slot);
  if (!weapon || ReadGrenade(memory, fields, *weapon, character, state) != GrenadeReject::kNone) {
    return {};
  }
  return state;
}

bool RefillGrenade(const guest::CheckedMemory& memory, const GrenadeState& grenade) {
  const std::optional<uint32_t> profile = memory.Load32(grenade.weapon + kWeaponProfileOffset);
  if (!profile || !PlausiblePointer(*profile) || !memory.Readable(*profile + kProfileMaxClipOffset, 8)) {
    return false;
  }
  const uint32_t max_clip = *memory.Load32(*profile + kProfileMaxClipOffset);
  const uint32_t max_reserve = *memory.Load32(*profile + kProfileMaxReserveOffset);
  bool changed = false;
  if (max_clip && max_clip < kMaxAmmo) {
    changed |= memory.Store32(grenade.weapon + kWeaponClipOffset, max_clip);
  }
  if (max_reserve && max_reserve < kMaxAmmo) {
    changed |= memory.Store32(grenade.weapon + kWeaponReserveOffset, max_reserve);
  }
  return changed;
}

}  // namespace crackdown::cheats

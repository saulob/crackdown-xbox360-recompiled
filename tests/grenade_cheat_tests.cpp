// Infinite Grenades on the production guest heap: the native throw is attributed to the local player's equipped grenade,
// and unmapped, freed, decommitted and foreign objects are refused without a host fault.
// Run: crackdown_grenade_cheat_tests   (exit code 0 = all checks passed)

#include <array>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include <rex/kernel/heap.h>

#include "grenade_cheat.h"
#include "guest_layout.h"

namespace {

using crackdown::cheats::GrenadeFields;
using crackdown::cheats::GrenadeReject;
using crackdown::cheats::GrenadeState;
using crackdown::cheats::GrenadeThrow;
using crackdown::guest::CheckedMemory;
using rex::kernel::BaseHeap;
using rex::kernel::GuestAddressSpace;

constexpr uint32_t kCommit = rex::kernel::kMemoryAllocationReserve | rex::kernel::kMemoryAllocationCommit;
constexpr uint32_t kReadWrite = rex::kernel::kMemoryProtectRead | rex::kernel::kMemoryProtectWrite;
constexpr uint32_t kFirearmVtable = 0x820A2AD8;
constexpr uint32_t kGrenadeVtable = 0x8209C2B0;

int g_failures = 0;

void Check(bool condition, const char* text) {
  if (!condition) {
    std::printf("CHECK failed: %s\n", text);
    ++g_failures;
  }
}

struct World {
  GuestAddressSpace& space;
  BaseHeap& heap;
  uint32_t block = 0;
  uint32_t character = 0;
  uint32_t grenade = 0;
  uint32_t firearm = 0;
  uint32_t profile = 0;
  GrenadeFields fields;

  void Put(uint32_t address, uint32_t value) {
    value = std::byteswap(value);
    std::memcpy(space.TranslateVirtual<uint8_t*>(address), &value, 4);
  }
  uint32_t Get(uint32_t address) {
    uint32_t value = 0;
    std::memcpy(&value, space.TranslateVirtual<const uint8_t*>(address), 4);
    return std::byteswap(value);
  }
  void Weapon(uint32_t weapon, uint32_t vtable, uint32_t owner, uint32_t clip, uint32_t reserve) {
    Put(weapon, vtable);
    Put(weapon + crackdown::cheats::kWeaponProfileOffset, profile);
    Put(weapon + crackdown::cheats::kWeaponOwnerOffset, owner);
    Put(weapon + crackdown::cheats::kWeaponClipOffset, clip);
    Put(weapon + crackdown::cheats::kWeaponReserveOffset, reserve);
  }
};

// The Title Update 6 shapes the session log showed: a firearm at +4304 and the grenade at +4308, owned by the character.
World Build(GuestAddressSpace& space, BaseHeap& heap) {
  World world{space, heap, 0, 0, 0, 0, 0, {}};
  Check(heap.Alloc(0x10000, 0x10000, kCommit, kReadWrite, false, &world.block), "allocate the object block");
  const auto& layout = crackdown::kLayoutTitleUpdate6;
  world.fields = {layout.thrown_weapon_vtables, layout.character_primary_equipment,
                  layout.character_secondary_equipment};
  world.character = world.block + 0x100;
  world.firearm = world.block + 0x3000;
  world.grenade = world.block + 0x4000;
  world.profile = world.block + 0x6000;
  world.Put(world.profile + crackdown::cheats::kProfileMaxClipOffset, 1);
  world.Put(world.profile + crackdown::cheats::kProfileMaxReserveOffset, 7);
  world.Weapon(world.firearm, kFirearmVtable, world.character, 12, 180);
  world.Weapon(world.grenade, kGrenadeVtable, world.character, 1, 6);
  world.Put(world.character + layout.character_primary_equipment, world.firearm);
  world.Put(world.character + layout.character_secondary_equipment, world.grenade);
  return world;
}

void TestCheckedMemoryRefusesWhatTheCrashRead(GuestAddressSpace& space) {
  std::printf("checked reads refuse 0x00020000 and other addresses with no committed readable page\n");
  const CheckedMemory memory(&space);
  Check(!memory.Load32(0x00020000), "the free page the crash read is refused");
  Check(!memory.Readable(0x00020000, 4), "the crash address is not readable");
  Check(!memory.Load32(0), "null is refused");
  Check(!memory.Load32(0xFFFFFFFC), "the last word of the address space is refused");
  Check(!memory.Readable(0xFFFFFFF0, 0x20), "a range that wraps the address space is refused");
  Check(!CheckedMemory(nullptr).Load32(0x40000000), "no address space refuses everything");
  Check(!CheckedMemory(nullptr), "an empty view is false");
}

void TestValidatedGrenadeIsTheSecondarySlot(World& world) {
  std::printf("the held grenade is the validated thrown weapon in the equipment slots\n");
  const CheckedMemory memory(&world.space);
  GrenadeState held;
  Check(crackdown::cheats::HeldGrenade(memory, world.fields, world.character, held) == GrenadeReject::kNone,
        "the grenade in +4308 is accepted");
  Check(held.weapon == world.grenade && held.vtable == kGrenadeVtable, "the grenade object and class are reported");
  Check(held.clip == 1 && held.reserve == 6, "clip and reserve are read from +1312 and +1316");
  GrenadeState firearm;
  Check(crackdown::cheats::ReadGrenade(memory, world.fields, world.firearm, world.character, firearm) ==
            GrenadeReject::kClass,
        "the firearm is not a grenade, so Infinite Ammo stays separate");
}

constexpr uint32_t kActionCharacter = 252;

// The throw action's component and the new, ownerless object it launches.
struct Throw {
  uint32_t component;
  uint32_t thrown;
};

Throw MakeThrow(World& world, uint32_t character) {
  const Throw action{world.block + 0x7000, world.block + 0x9000};
  world.Put(action.component + kActionCharacter, character);
  world.Weapon(action.thrown, kGrenadeVtable, 0, 0, 0);
  return action;
}

GrenadeReject Read(World& world, const Throw& action, uint32_t equipped, uint32_t local, GrenadeThrow& out) {
  return crackdown::cheats::ReadThrow(CheckedMemory(&world.space), world.fields, kActionCharacter, action.component,
                                      equipped, action.thrown, local, out);
}

// The guest's consumption branch: the keep bit leaves the equipped reserve, otherwise one grenade is spent.
void NativeConsume(World& world, uint32_t keep_bit) {
  const uint32_t reserve = world.Get(world.grenade + crackdown::cheats::kWeaponReserveOffset);
  if (!keep_bit && reserve) {
    world.Put(world.grenade + crackdown::cheats::kWeaponReserveOffset, reserve - 1);
  }
}

void TestThrowIsAttributedThroughTheActionNotTheThrownObject(World& world) {
  std::printf("the ownerless thrown object differs from the equipped grenade; the action's character attributes it\n");
  const Throw action = MakeThrow(world, world.character);
  GrenadeThrow info;
  Check(Read(world, action, world.grenade, world.character, info) == GrenadeReject::kNone, "the local throw is accepted");
  Check(info.equipped.weapon == world.grenade && info.thrown == action.thrown && info.thrown != info.equipped.weapon,
        "equipped and thrown are different objects");
  Check(info.thrown_owner == 0 && info.equipped.owner == world.character && info.character == world.character,
        "only the thrown object has no owner");
  GrenadeState alone;
  Check(crackdown::cheats::ReadGrenade(CheckedMemory(&world.space), world.fields, action.thrown, world.character,
                                       alone) == GrenadeReject::kOwner,
        "the thrown object on its own is never accepted as the player's");
}

void TestOtherCharactersThrowsAreRefused(World& world) {
  std::printf("an NPC's throw, a stale slot and a missing player are refused\n");
  const uint32_t npc = world.block + 0x8000;
  const Throw action = MakeThrow(world, npc);
  GrenadeThrow info;
  Check(Read(world, action, world.grenade, world.character, info) == GrenadeReject::kOwner,
        "an NPC's action is refused even with the player's grenade pointer");
  Check(info.character == npc, "the other character is reported");
  Check(Read(world, action, world.grenade, 0, info) == GrenadeReject::kOwner, "no local player accepts nothing");
  const Throw mine = MakeThrow(world, world.character);
  Check(Read(world, mine, action.thrown, world.character, info) == GrenadeReject::kNotHeld,
        "a weapon that is not in the secondary slot is refused");
  Check(Read(world, mine, world.firearm, world.character, info) == GrenadeReject::kNotHeld,
        "the firearm is never a throw's grenade");
}

void TestRepeatedThrowsBeyondCapacity(World& world) {
  std::printf("the keep decision holds the count past the capacity; without it consumption resumes\n");
  const CheckedMemory memory(&world.space);
  const Throw action = MakeThrow(world, world.character);
  const uint32_t reserve = world.Get(world.grenade + crackdown::cheats::kWeaponReserveOffset);
  const uint32_t ammo = world.Get(world.firearm + crackdown::cheats::kWeaponClipOffset);
  GrenadeThrow info;
  for (int i = 0; i < 40; ++i) {
    Check(Read(world, action, world.grenade, world.character, info) == GrenadeReject::kNone, "every throw is accepted");
    NativeConsume(world, crackdown::cheats::kThrowKeepsGrenadeBit);
  }
  Check(world.Get(world.grenade + crackdown::cheats::kWeaponReserveOffset) == reserve, "40 throws spend nothing");
  const GrenadeState hud = crackdown::cheats::HudGrenade(memory, world.fields, world.character);
  Check(hud.weapon == world.grenade && hud.reserve + hud.clip == reserve + 1, "the HUD count is unchanged");
  NativeConsume(world, 0);
  Check(world.Get(world.grenade + crackdown::cheats::kWeaponReserveOffset) == reserve - 1,
        "a disabled cheat lets the native branch spend one");
  Check(world.Get(world.firearm + crackdown::cheats::kWeaponClipOffset) == ammo, "firearm ammo is untouched");
  world.Put(world.grenade + crackdown::cheats::kWeaponReserveOffset, reserve);
}

void TestEquipmentReplacement(World& world) {
  std::printf("a replaced grenade is picked up from the slot and the old one is refused\n");
  const uint32_t next = world.block + 0xA000;
  world.Weapon(next, kGrenadeVtable, world.character, 1, 4);
  world.Put(world.character + world.fields.secondary_slot, next);
  const Throw action = MakeThrow(world, world.character);
  GrenadeThrow info;
  Check(Read(world, action, next, world.character, info) == GrenadeReject::kNone && info.equipped.reserve == 4,
        "the new grenade is accepted");
  Check(Read(world, action, world.grenade, world.character, info) == GrenadeReject::kNotHeld,
        "the replaced grenade is refused");
  world.Put(world.character + world.fields.secondary_slot, 0);
  Check(crackdown::cheats::HudGrenade(CheckedMemory(&world.space), world.fields, world.character).weapon == 0,
        "an empty slot has no HUD grenade");
  world.Put(world.character + world.fields.secondary_slot, world.grenade);
}

void TestDestroyedThrowObjects(World& world) {
  std::printf("unmapped components, characters and thrown objects are refused or skipped without a fault\n");
  GrenadeThrow info;
  Throw action = MakeThrow(world, world.character);
  action.thrown = 0x00020000;
  Check(Read(world, action, world.grenade, world.character, info) == GrenadeReject::kNone && info.thrown_vtable == 0,
        "an unmapped thrown object is only reported, never needed");
  action.component = 0x00020000;
  Check(crackdown::cheats::ReadThrow(CheckedMemory(&world.space), world.fields, kActionCharacter, action.component,
                                     world.grenade, action.thrown, world.character, info) ==
            GrenadeReject::kNoCharacter,
        "an unmapped component is refused");
  action = MakeThrow(world, world.character);
  world.Put(world.character + world.fields.secondary_slot, 0x00020000);
  Check(Read(world, action, 0x00020000, world.character, info) == GrenadeReject::kUnmapped,
        "an unmapped equipped grenade is refused");
  world.Put(world.character + world.fields.secondary_slot, world.grenade);
  Check(crackdown::cheats::ReadThrow(CheckedMemory(nullptr), world.fields, kActionCharacter, action.component,
                                     world.grenade, action.thrown, world.character, info) != GrenadeReject::kNone,
        "a thread without a guest address space accepts nothing");
}

void TestOwnershipAndClass(World& world) {
  std::printf("another character's grenade and an unknown class are refused\n");
  const CheckedMemory memory(&world.space);
  const uint32_t npc = world.block + 0x5000;
  world.Weapon(npc, kGrenadeVtable, world.block + 0x8000, 1, 3);
  GrenadeState state;
  Check(crackdown::cheats::ReadGrenade(memory, world.fields, npc, world.character, state) == GrenadeReject::kOwner,
        "a grenade owned by an NPC is an ownership rejection");
  Check(state.owner == world.block + 0x8000, "the rejected owner is reported");
  world.Put(world.character + world.fields.secondary_slot, npc);
  Check(crackdown::cheats::HeldGrenade(memory, world.fields, world.character, state) == GrenadeReject::kNone &&
            state.weapon == npc,
        "a grenade in the player's own equipment slot is the player's, whatever its owner field holds");
  world.Put(world.character + world.fields.secondary_slot, world.grenade);
  world.Put(world.grenade, 0x82001234);
  Check(crackdown::cheats::ReadGrenade(memory, world.fields, world.grenade, world.character, state) ==
            GrenadeReject::kClass,
        "an unknown class is refused");
  world.Put(world.grenade, kGrenadeVtable);
  world.Put(world.grenade + crackdown::cheats::kWeaponOwnerOffset, world.character + 32);
  Check(crackdown::cheats::ReadGrenade(memory, world.fields, world.grenade, world.character, state) ==
            GrenadeReject::kNone,
        "an owner that is the character's +32 subobject is the player");
}

void TestInvalidAndFreedPointers(World& world) {
  std::printf("unmapped, misaligned, freed and decommitted weapons are refused without a host fault\n");
  const CheckedMemory memory(&world.space);
  GrenadeState state;
  for (const uint32_t bad : {0x00020000u, 0x00000000u, 0x00000004u, world.grenade + 2, 0x7FFF0000u}) {
    const GrenadeReject reject = crackdown::cheats::ReadGrenade(memory, world.fields, bad, world.character, state);
    Check(reject == GrenadeReject::kBadPointer || reject == GrenadeReject::kUnmapped, "a bad weapon pointer is refused");
  }
  world.Put(world.character + world.fields.secondary_slot, 0x00020000);
  Check(crackdown::cheats::HeldGrenade(memory, world.fields, world.character, state) == GrenadeReject::kUnmapped,
        "the 0x00020000 slot value of the crash is refused, not dereferenced");
  world.Put(world.character + world.fields.secondary_slot, world.grenade);
  Check(crackdown::cheats::ReadGrenade(memory, world.fields, world.grenade, 0x00020000, state) ==
            GrenadeReject::kNoCharacter,
        "an unmapped character is refused");

  uint32_t lone = 0;
  Check(world.heap.Alloc(0x10000, 0x10000, kCommit, kReadWrite, false, &lone), "allocate a weapon to free");
  world.Weapon(lone, kGrenadeVtable, world.character, 1, 6);
  GrenadeState before;
  Check(crackdown::cheats::ReadGrenade(memory, world.fields, lone, world.character, before) == GrenadeReject::kNone,
        "the weapon is valid before it is destroyed");
  Check(world.heap.Decommit(lone, 0x10000), "decommit the weapon");
  Check(crackdown::cheats::ReadGrenade(memory, world.fields, lone, world.character, state) == GrenadeReject::kUnmapped,
        "a decommitted weapon is refused");
  Check(world.heap.Release(lone, nullptr), "release the weapon");
  Check(crackdown::cheats::ReadGrenade(memory, world.fields, lone, world.character, state) == GrenadeReject::kUnmapped,
        "a freed weapon is refused");
  Check(!crackdown::cheats::RefillGrenade(memory, before), "a freed weapon is never refilled");

  uint32_t locked = 0;
  Check(world.heap.Alloc(0x10000, 0x10000, kCommit, kReadWrite, false, &locked), "allocate a weapon to protect");
  world.Weapon(locked, kGrenadeVtable, world.character, 1, 6);
  Check(world.heap.Protect(locked, 0x10000, rex::kernel::kMemoryProtectRead), "make the weapon read only");
  Check(crackdown::cheats::ReadGrenade(memory, world.fields, locked, world.character, state) == GrenadeReject::kUnmapped,
        "a weapon on a read-only page is refused before any write");
  Check(world.heap.Protect(locked, 0x10000, kReadWrite), "restore access");
  Check(world.heap.Release(locked, nullptr), "release the protected weapon");
}

void TestRefillUsesTheValidatedProfile(World& world) {
  std::printf("a refill reads the profile only through checked reads\n");
  const CheckedMemory memory(&world.space);
  GrenadeState held;
  Check(crackdown::cheats::HeldGrenade(memory, world.fields, world.character, held) == GrenadeReject::kNone,
        "the grenade is held");
  Check(crackdown::cheats::RefillGrenade(memory, held), "the refill writes the maxima");
  Check(world.Get(world.grenade + crackdown::cheats::kWeaponClipOffset) == 1 &&
            world.Get(world.grenade + crackdown::cheats::kWeaponReserveOffset) == 7,
        "clip and reserve are the profile maxima");
  world.Put(world.grenade + crackdown::cheats::kWeaponProfileOffset, 0x00020000);
  Check(!crackdown::cheats::RefillGrenade(memory, held), "an unmapped profile is refused");
}

void TestBaseLayoutFields() {
  std::printf("the base game uses the same object fields with its own equipment slots\n");
  const auto& base = crackdown::kLayoutBase;
  Check(base.action_character == 260 && crackdown::kLayoutTitleUpdate6.action_character == kActionCharacter,
        "each build's throw component holds its character where the layout says");
  Check(base.character_secondary_equipment == base.character_primary_equipment + 4, "base slots are adjacent");
  const auto& tu6 = crackdown::kLayoutTitleUpdate6;
  Check(tu6.character_secondary_equipment == tu6.character_primary_equipment + 4, "TU6 slots are adjacent");
}

}  // namespace

int main() {
  GuestAddressSpace space;
  if (!space.Initialize()) {
    std::printf("GuestAddressSpace::Initialize failed\n");
    return 2;
  }
  auto* heap = const_cast<BaseHeap*>(space.LookupHeap(0x40000000));
  if (!heap) {
    std::printf("no heap at 40000000\n");
    return 2;
  }
  TestCheckedMemoryRefusesWhatTheCrashRead(space);
  World world = Build(space, *heap);
  TestValidatedGrenadeIsTheSecondarySlot(world);
  TestThrowIsAttributedThroughTheActionNotTheThrownObject(world);
  TestOtherCharactersThrowsAreRefused(world);
  TestRepeatedThrowsBeyondCapacity(world);
  TestEquipmentReplacement(world);
  TestDestroyedThrowObjects(world);
  TestOwnershipAndClass(world);
  TestInvalidAndFreedPointers(world);
  TestRefillUsesTheValidatedProfile(world);
  TestBaseLayoutFields();
  Check(heap->Release(world.block, nullptr), "cleanup release");
  std::printf(g_failures == 0 ? "PASS\n" : "FAIL\n");
  return g_failures == 0 ? 0 : 1;
}

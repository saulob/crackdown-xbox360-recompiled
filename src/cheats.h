#pragma once

#include <array>
#include <cstddef>
#include <cmath>
#include <cstdint>
#include <span>

#include "guest_layout.h"

namespace crackdown::cheats {

enum class Cheat : uint8_t {
  InfiniteHealth,
  MovementSpeed,
  JumpHeight,
  NoFallDamage,
  InfiniteAmmo,
  InfiniteGrenades,
  InfiniteVehicleHealth,
  VehicleSpeed,
  AgilityOrbsOnMap,
  HiddenOrbsOnMap,
};

enum class Section : uint8_t { Player, Weapons, Vehicle, Map };

// A toggle is Off or On. A multiplier is Off or one of its listed factors. A map display is Off, the minimap, or the
// minimap and the world map.
enum class Kind : uint8_t { Toggle, Multiplier, MapDisplay };

inline constexpr int kMapOff = 0;
inline constexpr int kMapMinimap = 1;
inline constexpr int kMapMinimapAndWorld = 2;

inline constexpr std::array kToggleValues = {0, 1};
inline constexpr std::array kMovementValues = {0, 2, 4, 6, 8, 10};
inline constexpr std::array kJumpValues = {0, 2, 4, 6, 8, 10, 15, 20, 25, 30};
inline constexpr std::array kVehicleValues = {0, 2, 4, 6};
inline constexpr std::array kMapValues = {kMapOff, kMapMinimap, kMapMinimapAndWorld};

struct CheatInfo {
  Cheat cheat;
  Section section;
  Kind kind;
  const char* label;
  const char* key;
  std::span<const int> values;
};

inline constexpr std::array kCheats = {
    CheatInfo{Cheat::InfiniteHealth, Section::Player, Kind::Toggle, "Infinite Health", "cheat_infinite_health",
              kToggleValues},
    CheatInfo{Cheat::MovementSpeed, Section::Player, Kind::Multiplier, "Movement Speed", "cheat_movement_speed",
              kMovementValues},
    CheatInfo{Cheat::JumpHeight, Section::Player, Kind::Multiplier, "Jump Height", "cheat_jump_height",
              kJumpValues},
    CheatInfo{Cheat::NoFallDamage, Section::Player, Kind::Toggle, "No Fall Damage", "cheat_no_fall_damage",
              kToggleValues},
    CheatInfo{Cheat::InfiniteAmmo, Section::Weapons, Kind::Toggle, "Infinite Ammo", "cheat_infinite_ammo",
              kToggleValues},
    CheatInfo{Cheat::InfiniteGrenades, Section::Weapons, Kind::Toggle, "Infinite Grenades",
              "cheat_infinite_grenades", kToggleValues},
    CheatInfo{Cheat::InfiniteVehicleHealth, Section::Vehicle, Kind::Toggle, "Infinite Vehicle Health",
              "cheat_infinite_vehicle_health", kToggleValues},
    CheatInfo{Cheat::VehicleSpeed, Section::Vehicle, Kind::Multiplier, "Vehicle Speed", "cheat_vehicle_speed",
              kVehicleValues},
    CheatInfo{Cheat::AgilityOrbsOnMap, Section::Map, Kind::MapDisplay, "Agility Orbs on Map",
              "cheat_agility_orbs_on_map", kMapValues},
    CheatInfo{Cheat::HiddenOrbsOnMap, Section::Map, Kind::MapDisplay, "Hidden Orbs on Map",
              "cheat_hidden_orbs_on_map", kMapValues},
};

inline constexpr size_t kCheatCount = kCheats.size();

inline constexpr const char* SectionLabel(Section section) {
  switch (section) {
    case Section::Player:
      return "PLAYER";
    case Section::Weapons:
      return "WEAPONS";
    case Section::Vehicle:
      return "VEHICLE";
    case Section::Map:
      return "MAP";
  }
  return "";
}

inline constexpr const CheatInfo& InfoOf(Cheat cheat) { return kCheats[static_cast<size_t>(cheat)]; }

// Whether this build's guest has what the cheat needs. An unsupported cheat is always Off.
inline bool Supported(Cheat cheat) { return cheat != Cheat::JumpHeight || Layout().jump_height_cheat; }

// The jump solver turns a target displacement over the air time into a launch velocity,
// (displacement - gravity_term * time^2) / time. This returns the displacement that makes that velocity sqrt(factor)
// times the original, so the apex height scales by factor.
inline float ScaledLaunchDisplacement(float displacement, float time, float gravity_term, int factor) {
  if (!(time > 0.0f) || factor <= 1) {
    return displacement;
  }
  const float velocity_times_time = displacement - gravity_term * time * time;
  return displacement + (std::sqrt(float(factor)) - 1.0f) * velocity_times_time;
}

// The engine is shown its rpm divided by the factor, so its rev limiter and torque curve act at factor times the
// wheel speed: the native limit is what held the vehicle at its original top speed.
inline float VirtualEngineRpm(float rpm, int factor) { return factor > 1 ? rpm / float(factor) : rpm; }

// The value after `value` in the cheat's list, wrapping to Off after the last one.
constexpr int NextValue(const CheatInfo& info, int value) {
  for (size_t i = 0; i < info.values.size(); ++i) {
    if (info.values[i] == value) {
      return info.values[(i + 1) % info.values.size()];
    }
  }
  return info.values.front();
}

// Off, On for a toggle, the factor as "2x" for a multiplier, or Minimap / Minimap + World for a map display.
const char* ValueLabel(Kind kind, int value);

// The value in effect: this session's change, or else the launcher's saved value.
int Value(Cheat cheat);
bool Enabled(Cheat cheat);
int Factor(Cheat cheat);

// Changes the cheat for this session only and returns the new value. Turning a cheat on asks for a refill.
int Cycle(Cheat cheat);

// The launcher's saved value. A value the cheat does not offer counts as Off.
void SetSavedValue(Cheat cheat, int value);
// Drops every change made this session, so the saved values apply again.
void ResetSession();

// While Online Play is on every cheat reads Off and cannot be changed, whether or not a session is open. Locking drops
// this session's changes and nothing brings them back, so a cheat the player wants again is turned on again by hand.
void SetOnlineLocked(bool locked);
bool OnlineLocked();

// Shown wherever a cheat would have been offered while the lock holds.
inline constexpr const char* kOnlineLockoutText = "Cheats are disabled while Online Play is enabled";

// A cheat turned on asks the game thread to refill once; the request is consumed by the first thread to take it.
bool TakeRefillRequest(Cheat cheat);
void RequestRefill(Cheat cheat);

}  // namespace crackdown::cheats

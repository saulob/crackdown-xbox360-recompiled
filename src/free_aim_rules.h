#pragma once

#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <optional>

#include "guest_layout.h"

namespace crackdown::free_aim {

inline constexpr char kSetting[] = "crackdown_free_aim";

// The controller links its character as character + 32; the targeting object keeps its owner at +4.
inline constexpr uint32_t kControllerCharacter = 292;
inline constexpr uint32_t kCharacterLinkBias = 32;
inline constexpr uint32_t kTargetingOwner = 4;
// The input object's "action held" virtual, the one the lock-on input calls with the aim action.
inline constexpr uint32_t kInputActionHeldSlot = 12;
// The input hook runs every on-foot frame; a sample older than this means it stopped (vehicle, cutscene, menu).
inline constexpr int64_t kStaleMs = 250;
// The camera state the original lock-on view runs in; its handler has a path for a missing target.
inline constexpr int32_t kAimCameraState = 4;

inline bool IsObject(uint32_t address) {
  return address >= 0x10000 && address < 0xE0000000 && (address & 3) == 0;
}

// `Memory` reads big-endian guest memory: Load32(address) and Load8(address).
template <typename Memory>
uint32_t CharacterOf(const Memory& memory, uint32_t controller) {
  const uint32_t link = memory.Load32(controller + kControllerCharacter);
  return IsObject(link) ? link - kCharacterLinkBias : 0;
}

template <typename Memory>
bool OnFoot(const Memory& memory, const GuestLayout& layout, uint32_t character) {
  return IsObject(character) && memory.Load32(character + layout.character_vehicle) == 0;
}

// What decides whether LT aims freely this frame for the controller the lock-on input runs for.
struct Sample {
  uint32_t targeting = 0;
  bool local_player = false;
  bool on_foot = false;
  bool zoomed = false;
  bool forced_target = false;
};

template <typename Memory>
Sample ReadSample(const Memory& memory, const GuestLayout& layout, uint32_t controller) {
  Sample sample;
  if (!IsObject(controller)) {
    return sample;
  }
  sample.local_player = memory.Load32(layout.player_controller) == controller;
  const uint32_t character = CharacterOf(memory, controller);
  if (!IsObject(character)) {
    return sample;
  }
  const uint32_t targeting = memory.Load32(character + layout.character_targeting);
  if (!IsObject(targeting) || memory.Load32(targeting + kTargetingOwner) != character) {
    return sample;
  }
  sample.targeting = targeting;
  sample.on_foot = OnFoot(memory, layout, character);
  sample.zoomed = memory.Load8(controller + layout.controller_zoomed) != 0;
  sample.forced_target = memory.Load32(targeting + layout.targeting_forced_target) != 0;
  return sample;
}

// Off in co-op: it changes only the local player's targeting, which the other peer simulates unchanged.
template <typename Memory>
bool Allowed(bool setting, const Memory& memory, const GuestLayout& layout) {
  return setting && memory.Load32(layout.coop_session) == 0;
}

// Scoped aiming and a scripted target keep the game's own lock-on.
inline bool Engages(bool enabled, const Sample& sample, bool aim_held) {
  return enabled && aim_held && sample.local_player && sample.targeting != 0 && sample.on_foot && !sample.zoomed &&
         !sample.forced_target;
}

inline bool LockRequest(bool requested, bool engaged) {
  return requested && !engaged;
}

// The lock-on input records each frame; the targeting hooks then ask about the object they were called for. Written
// and read on the game thread; atomics only keep a late reader from seeing a torn state.
class Engagement {
 public:
  // True when the engaged state changed.
  bool Record(uint32_t targeting, bool engaged, int64_t now_ms) {
    targeting_.store(targeting, std::memory_order_relaxed);
    stamp_ms_.store(now_ms, std::memory_order_relaxed);
    return engaged_.exchange(engaged, std::memory_order_relaxed) != engaged;
  }

  bool EngagedFor(uint32_t targeting, int64_t now_ms) const {
    if (targeting == 0 || !engaged_.load(std::memory_order_relaxed) ||
        targeting_.load(std::memory_order_relaxed) != targeting) {
      return false;
    }
    const int64_t age = now_ms - stamp_ms_.load(std::memory_order_relaxed);
    return age >= 0 && age <= kStaleMs;
  }

  template <typename Memory>
  bool EngagedFor(const Memory& memory, const GuestLayout& layout, uint32_t targeting, int64_t now_ms) const {
    return EngagedFor(targeting, now_ms) && OnFoot(memory, layout, memory.Load32(targeting + kTargetingOwner));
  }

  void Reset() {
    targeting_.store(0, std::memory_order_relaxed);
    engaged_.store(false, std::memory_order_relaxed);
    stamp_ms_.store(0, std::memory_order_relaxed);
  }

 private:
  std::atomic<uint32_t> targeting_{0};
  std::atomic<bool> engaged_{false};
  std::atomic<int64_t> stamp_ms_{0};
};

// The targeting object of the player whose camera aims freely, or 0: the camera follows the local player's controller,
// the engagement is live, and nothing that keeps the original targeting (vehicle, scope, scripted target) holds.
template <typename Memory>
uint32_t AimingTargeting(const Memory& memory, const GuestLayout& layout, const Engagement& engagement, uint32_t camera,
                         int64_t now_ms) {
  if (!IsObject(camera)) {
    return 0;
  }
  const Sample sample = ReadSample(memory, layout, memory.Load32(camera + layout.camera_controller));
  return Engages(true, sample, true) && engagement.EngagedFor(memory, layout, sample.targeting, now_ms) ? sample.targeting
                                                                                                         : 0;
}

// The camera enters the original aim view only when its lock flag is set, and the game sets that flag only for a real
// target. While free aim is engaged the flag is raised, so the camera's own state change, blend and collision run.
template <typename Memory>
bool RaiseCameraAim(Memory& memory, const GuestLayout& layout, const Engagement& engagement, uint32_t camera,
                    int64_t now_ms) {
  if (AimingTargeting(memory, layout, engagement, camera, now_ms) == 0) {
    return false;
  }
  memory.Store8(camera + layout.camera_aim_framing, 1);
  return true;
}

// GetTarget returns the locked target, else the candidate; the aim view's target branch then reads the locked target
// unchecked, which the game guarantees by raising the lock flag only for a lock. With the flag raised for free aim an
// unlocked candidate must take the no-target branch.
template <typename Memory>
uint32_t AimViewTarget(const Memory& memory, const GuestLayout& layout, const Engagement& engagement, uint32_t camera,
                       uint32_t target, int64_t now_ms) {
  if (target == 0) {
    return 0;
  }
  const uint32_t targeting = AimingTargeting(memory, layout, engagement, camera, now_ms);
  return targeting != 0 && memory.Load32(targeting + layout.targeting_locked) == 0 ? 0 : target;
}

// The aim view's no-target path turns the controller to the character's heading and overwrites its pitch with a
// framing pitch; free aim keeps the controller's own angles, which its stick, mouse, sensitivity, inversion and pitch
// limits already produced this frame.
template <typename Memory>
std::optional<float> ControllerAngle(const Memory& memory, const GuestLayout& layout, const Engagement& engagement,
                                     uint32_t camera, uint32_t angle_offset, int64_t now_ms) {
  if (AimingTargeting(memory, layout, engagement, camera, now_ms) == 0) {
    return std::nullopt;
  }
  const uint32_t controller = memory.Load32(camera + layout.camera_controller);
  const float angle = std::bit_cast<float>(memory.Load32(controller + angle_offset));
  return std::isfinite(angle) ? std::optional<float>(angle) : std::nullopt;
}

template <typename Memory>
std::optional<float> CameraAimYaw(const Memory& memory, const GuestLayout& layout, const Engagement& engagement,
                                  uint32_t camera, int64_t now_ms) {
  return ControllerAngle(memory, layout, engagement, camera, layout.controller_yaw, now_ms);
}

template <typename Memory>
std::optional<float> CameraAimPitch(const Memory& memory, const GuestLayout& layout, const Engagement& engagement,
                                    uint32_t camera, int64_t now_ms) {
  return ControllerAngle(memory, layout, engagement, camera, layout.controller_pitch, now_ms);
}

// The camera whose aim view is running without a lock. Leaving it, the game turns the controller toward the aim view's
// target point, which only a locked target writes.
class UnlockedView {
 public:
  void Hold(uint32_t camera) { camera_.store(camera, std::memory_order_relaxed); }
  void Drop() { camera_.store(0, std::memory_order_relaxed); }
  bool Holds(uint32_t camera) const { return camera != 0 && camera_.load(std::memory_order_relaxed) == camera; }

 private:
  std::atomic<uint32_t> camera_{0};
};

// The angle the controller keeps while its camera leaves an unlocked aim view, or nullopt for the game's own re-aim.
// The engagement has already ended by then.
template <typename Memory>
std::optional<float> ExitAngle(const Memory& memory, const GuestLayout& layout, const UnlockedView& view, uint32_t camera,
                               uint32_t angle_offset) {
  if (!view.Holds(camera) || int32_t(memory.Load32(camera + layout.camera_state)) != kAimCameraState) {
    return std::nullopt;
  }
  const uint32_t controller = memory.Load32(camera + layout.camera_controller);
  if (!IsObject(controller)) {
    return std::nullopt;
  }
  const float angle = std::bit_cast<float>(memory.Load32(controller + angle_offset));
  return std::isfinite(angle) ? std::optional<float>(angle) : std::nullopt;
}

}  // namespace crackdown::free_aim

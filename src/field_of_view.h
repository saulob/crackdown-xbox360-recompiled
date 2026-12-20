#pragma once

#include <bit>
#include <cmath>
#include <cstdint>

#include "field_of_view_math.h"
#include "guest_layout.h"
#include "guest_memory.h"
#include "lockstep_timing.h"

namespace crackdown {

// Takes the view scale from the Field of View setting; the hooks read only that scale.
void ApplyFieldOfView();

namespace fov {

double ActiveScale();

// The aspect the title ships with.
inline constexpr float kOriginalAspect = 16.0f / 9.0f;

// The camera manager's link to the camera on screen.
inline constexpr uint32_t kDrawnCamera = 272;

inline bool IsPlayerView(uint8_t* base, const GuestLayout& layout, uint32_t camera) {
  return guest::Plausible(camera) && FollowsPlayer(guest::Load32(base, camera + layout.camera_state));
}

// Runs `original` on a camera whose angle is scaled, then puts the title's own angle and zoom back.
template <typename Original>
void WithScaledCamera(uint8_t* base, const GuestLayout& layout, uint32_t camera, double scale, Original&& original) {
  if (scale == 1.0 || !IsPlayerView(base, layout, camera)) {
    original();
    return;
  }
  const uint32_t degrees = guest::Load32(base, camera + layout.camera_fov);
  const uint32_t zoom = guest::Load32(base, camera + layout.camera_zoom);
  const float shown = std::bit_cast<float>(degrees) * std::bit_cast<float>(zoom);
  const float scaled = ScaledDegrees(shown, scale);
  if (scaled == shown || !std::isfinite(scaled)) {
    original();
    return;
  }
  guest::StoreFloat(base, camera + layout.camera_fov, scaled);
  guest::StoreFloat(base, camera + layout.camera_zoom, 1.0f);
  original();
  guest::Store32(base, camera + layout.camera_fov, degrees);
  guest::Store32(base, camera + layout.camera_zoom, zoom);
}

// The camera's frustum and projection matrix (visibility, targeting, markers). Co-op simulates both players' cameras on
// both PCs, so there they keep the title's angle and only the drawn view follows the local setting.
template <typename Original>
void SimulatedView(uint8_t* base, const GuestLayout& layout, uint32_t camera, double scale, Original&& original) {
  WithScaledCamera(base, layout, camera, lockstep::Active(base, layout) ? 1.0 : scale, original);
}

// The aspect the frustum and projection are built with: in co-op the title's own, for the same reason.
inline double SimulatedAspect(uint8_t* base, const GuestLayout& layout, double drawn) {
  return lockstep::Active(base, layout) ? double(kOriginalAspect) : drawn;
}

// The copy of a camera the renderer draws with; `view` starts with the camera's address.
template <typename Original>
void DrawnView(uint8_t* base, const GuestLayout& layout, uint32_t view, double scale, Original&& original) {
  WithScaledCamera(base, layout, guest::Load32(base, view), scale, original);
}

// The scale between a HUD marker's projection and the drawn picture; 1 where both use the same view.
inline double MarkerScale(uint8_t* base, const GuestLayout& layout, double scale) {
  if (scale == 1.0 || !lockstep::Active(base, layout)) {
    return 1.0;
  }
  const uint32_t manager = guest::Load32(base, layout.camera_manager);
  if (!guest::Plausible(manager)) {
    return 1.0;
  }
  return IsPlayerView(base, layout, guest::Load32(base, manager + kDrawnCamera)) ? scale : 1.0;
}

// The horizontal part of it that the picture's aspect adds.
inline double MarkerAspectScale(uint8_t* base, const GuestLayout& layout, double drawn) {
  return drawn / SimulatedAspect(base, layout, drawn);
}

}  // namespace fov
}  // namespace crackdown

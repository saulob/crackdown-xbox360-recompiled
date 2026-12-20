#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace crackdown::fov {

inline constexpr char kSetting[] = "crackdown_field_of_view";

// The title counts its angles in degrees across a 4:3 picture and derives the vertical one from them.
inline constexpr int kOriginalDegrees = 70;
inline constexpr int kMinDegrees = 60;
inline constexpr int kMaxDegrees = 110;
// No adjusted view reaches this, whatever angle the title asks for.
inline constexpr double kWidestDegrees = 170.0;

inline double HalfTangent(double degrees) {
  constexpr double kHalfRadiansPerDegree = 3.14159265358979323846 / 360.0;
  return std::tan(degrees * kHalfRadiansPerDegree);
}

// How much wider the chosen angle is than the original on the picture plane; exactly 1 for the original.
inline double ScaleFor(int degrees) {
  const int chosen = std::clamp(degrees, kMinDegrees, kMaxDegrees);
  return chosen == kOriginalDegrees ? 1.0 : HalfTangent(chosen) / HalfTangent(kOriginalDegrees);
}

// Scaling the half angle's tangent keeps every zoom's magnification and composes with the aspect ratio's own factor.
inline float ScaledDegrees(float degrees, double scale) {
  if (scale == 1.0 || !std::isfinite(scale) || !(scale > 0.0) || !(degrees > 0.0f && degrees < kWidestDegrees)) {
    return degrees;
  }
  constexpr double kDegreesPerHalfRadian = 360.0 / 3.14159265358979323846;
  return float(std::min(std::atan(HalfTangent(degrees) * scale) * kDegreesPerHalfRadian, kWidestDegrees));
}

// The camera states that show the player's own view. The others frame a scripted, cinematic, front-end or debug shot.
constexpr bool FollowsPlayer(uint32_t state) {
  constexpr uint32_t kPlayerStates = 0x01C80FFF;  // 0-11, 19, 22, 23, 24
  return state < 32 && (kPlayerStates >> state & 1) != 0;
}

// Where a frame position projected with the original view lies in the scaled one.
constexpr double RescaledPosition(double position, double center, double scale) {
  return center + (position - center) / scale;
}

}  // namespace crackdown::fov

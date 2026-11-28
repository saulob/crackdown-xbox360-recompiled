#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace crackdown {

inline constexpr int kBaseDpi = 96;

inline float DpiScaleFromDpi(std::uint32_t dpi) {
  return dpi ? float(dpi) / float(kBaseDpi) : 1.0f;
}

inline float ValidDpiScale(float scale) {
  return scale > 0.0f ? scale : 1.0f;
}

struct DpiWindowSize {
  int width = 0;
  int height = 0;

  bool operator==(const DpiWindowSize&) const = default;
};

inline int ScalePhysicalToLogical(int physical, float scale) {
  const float valid_scale = ValidDpiScale(scale);
  return std::max(1, int(std::lround(double(physical) / double(valid_scale))));
}

inline int ScaleLogicalToPhysical(int logical, float scale) {
  const float valid_scale = ValidDpiScale(scale);
  return std::max(1, int(std::lround(double(logical) * double(valid_scale))));
}

// The window size is logical; the work area is in physical screen pixels.
inline DpiWindowSize FitWindowToWorkArea(int width, int height, int work_width, int work_height, float scale,
                                         double max_share) {
  const float valid_scale = ValidDpiScale(scale);
  const int max_width = int(double(work_width) * max_share / double(valid_scale));
  const int max_height = int(double(work_height) * max_share / double(valid_scale));
  return {std::min(width, max_width), std::min(height, max_height)};
}

// Shrinks a requested physical client size by one common factor until it fits the work area minus frame borders.
inline DpiWindowSize FitClientToWorkArea(DpiWindowSize requested, DpiWindowSize work, DpiWindowSize frame) {
  const int room_width = work.width - frame.width;
  const int room_height = work.height - frame.height;
  if (requested.width <= 0 || requested.height <= 0 || room_width <= 0 || room_height <= 0) {
    return requested;
  }
  if (requested.width <= room_width && requested.height <= room_height) {
    return requested;
  }
  const bool width_limited =
      int64_t(room_width) * requested.height <= int64_t(room_height) * requested.width;
  const int w = width_limited ? room_width : int(int64_t(room_height) * requested.width / requested.height);
  const int h = width_limited ? int(int64_t(room_width) * requested.height / requested.width) : room_height;
  return {std::max(1, w), std::max(1, h)};
}

}  // namespace crackdown

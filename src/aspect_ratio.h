#pragma once

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <string_view>

namespace crackdown {

enum class AspectRatio { k16x9, k16x10, k21x9, k32x9, k4x3, k5x4, kAuto };

// The game draws 720 lines at every format; only the width follows the format.
inline constexpr int kCanvasHeight = 720;
// Canvas widths are rounded to this, the alignment the render targets and resolves need.
inline constexpr int kCanvasWidthStep = 16;

struct WindowSize {
  int width = 0;
  int height = 0;
};

struct AspectRatioInfo {
  AspectRatio aspect;
  const char* key;
  const char* label;
  int ratio_x;
  int ratio_y;
  WindowSize default_window;
};

inline constexpr AspectRatioInfo kAspectRatios[] = {
    {AspectRatio::k16x9, "16:9", "16:9 Original", 16, 9, {1280, 720}},
    {AspectRatio::k16x10, "16:10", "16:10", 16, 10, {1280, 800}},
    {AspectRatio::k21x9, "21:9", "21:9 Ultrawide", 21, 9, {2560, 1080}},
    {AspectRatio::k32x9, "32:9", "32:9 Super Ultrawide", 32, 9, {3840, 1080}},
    {AspectRatio::k4x3, "4:3", "4:3", 4, 3, {1024, 768}},
    {AspectRatio::k5x4, "5:4", "5:4", 5, 4, {1280, 1024}},
    // The ratio fields are unused: Auto takes the shape of the display the game shows on.
    {AspectRatio::kAuto, "auto", "Auto (match display)", 16, 9, {1280, 720}},
};

struct AspectWindowSize {
  int width;
  int height;
  AspectRatio aspect;
};

// Client areas in physical pixels, each listed under the format it is sold as: 3440x1440 is an ultrawide size, though
// its shape is 2.39:1, not 21:9. The launcher lists the sizes that fit the selected display.
inline constexpr AspectWindowSize kWindowSizes[] = {
    {1280, 720, AspectRatio::k16x9},   {1600, 900, AspectRatio::k16x9},   {1920, 1080, AspectRatio::k16x9},
    {2560, 1440, AspectRatio::k16x9},  {3840, 2160, AspectRatio::k16x9},  {1280, 800, AspectRatio::k16x10},
    {1440, 900, AspectRatio::k16x10},  {1680, 1050, AspectRatio::k16x10}, {1920, 1200, AspectRatio::k16x10},
    {2560, 1600, AspectRatio::k16x10}, {1680, 720, AspectRatio::k21x9},   {2560, 1080, AspectRatio::k21x9},
    {3440, 1440, AspectRatio::k21x9},  {3840, 1600, AspectRatio::k21x9},  {5120, 2160, AspectRatio::k21x9},
    {1920, 540, AspectRatio::k32x9},   {2560, 720, AspectRatio::k32x9},   {3840, 1080, AspectRatio::k32x9},
    {5120, 1440, AspectRatio::k32x9},  {1024, 768, AspectRatio::k4x3},    {1280, 960, AspectRatio::k4x3},
    {1600, 1200, AspectRatio::k4x3},   {1280, 1024, AspectRatio::k5x4},
};

constexpr const AspectRatioInfo& InfoFor(AspectRatio aspect) {
  for (const AspectRatioInfo& info : kAspectRatios) {
    if (info.aspect == aspect) {
      return info;
    }
  }
  return kAspectRatios[0];
}

// A missing or unknown value is the original 16:9 picture.
constexpr AspectRatio ParseAspectRatio(std::string_view key) {
  for (const AspectRatioInfo& info : kAspectRatios) {
    if (key == info.key) {
      return info.aspect;
    }
  }
  return AspectRatio::k16x9;
}

// Whether a window has the shape of the format, to within 1%.
constexpr bool WindowMatchesAspect(WindowSize size, AspectRatio aspect) {
  if (size.width <= 0 || size.height <= 0 || aspect == AspectRatio::kAuto) {
    return false;
  }
  const AspectRatioInfo& info = InfoFor(aspect);
  const long long window = static_cast<long long>(size.width) * info.ratio_y;
  const long long format = static_cast<long long>(size.height) * info.ratio_x;
  return std::llabs(window - format) * 100 <= format;
}

// The display shape Auto follows: the whole monitor in fullscreen, the window's client area otherwise.
constexpr WindowSize AutoAspectShape(bool fullscreen, WindowSize monitor, WindowSize client) {
  return fullscreen && monitor.width > 0 && monitor.height > 0 ? monitor : client;
}

// Auto's canvas: the shape's width at 720 lines, kept between 5:4 and 32:9. A shape within 1% of 16:9, or none, is the
// original picture.
constexpr int AutoCanvasWidth(WindowSize shape) {
  constexpr int kOriginal = 1280;
  if (shape.width <= 0 || shape.height <= 0 || WindowMatchesAspect(shape, AspectRatio::k16x9)) {
    return kOriginal;
  }
  const long long min_width = kCanvasHeight * 5LL / 4;
  const long long max_width = kCanvasHeight * 32LL / 9;
  const long long width = std::clamp(kCanvasHeight * static_cast<long long>(shape.width) / shape.height, min_width,
                                     max_width);
  return static_cast<int>((width + kCanvasWidthStep / 2) / kCanvasWidthStep * kCanvasWidthStep);
}

// `auto_shape` is the display shape, used only by Auto.
constexpr int CanvasWidth(AspectRatio aspect, WindowSize auto_shape = {}) {
  if (aspect == AspectRatio::kAuto) {
    return AutoCanvasWidth(auto_shape);
  }
  const AspectRatioInfo& info = InfoFor(aspect);
  const int half_step = kCanvasWidthStep / 2;
  return (kCanvasHeight * info.ratio_x + half_step * info.ratio_y) / (kCanvasWidthStep * info.ratio_y) *
         kCanvasWidthStep;
}

// Whether the format draws the game's own 16:9 picture: 16:9 Original, or Auto on a 16:9 display.
constexpr bool IsOriginalPicture(AspectRatio aspect, WindowSize auto_shape = {}) {
  return aspect == AspectRatio::k16x9 || (aspect == AspectRatio::kAuto && AutoCanvasWidth(auto_shape) == 1280);
}

// The render resolution at 1x for a format. Render resolution multiplies it, and Internal render resolution scales that.
constexpr WindowSize RenderPicture(AspectRatio aspect, WindowSize auto_shape = {}) {
  return {CanvasWidth(aspect, auto_shape), kCanvasHeight};
}

// The guest video mode a format pins. 16:9 Original pins none, so the title keeps the shipped mode.
constexpr std::optional<WindowSize> PinnedVideoMode(AspectRatio aspect, WindowSize auto_shape = {}) {
  if (aspect == AspectRatio::k16x9) {
    return std::nullopt;
  }
  return RenderPicture(aspect, auto_shape);
}

// The camera aspect of the format's canvas, or nullopt when the game's own 16:9 camera stays.
constexpr std::optional<double> CameraAspectOverride(AspectRatio aspect, WindowSize auto_shape = {}) {
  if (IsOriginalPicture(aspect, auto_shape)) {
    return std::nullopt;
  }
  return double(CanvasWidth(aspect, auto_shape)) / kCanvasHeight;
}

// Whether a Window size belongs to the format: listed under it, or of its shape.
constexpr bool WindowInAspectFamily(WindowSize size, AspectRatio aspect) {
  for (const AspectWindowSize& listed : kWindowSizes) {
    if (listed.width == size.width && listed.height == size.height) {
      return listed.aspect == aspect;
    }
  }
  return WindowMatchesAspect(size, aspect);
}

// The current Window size when it already belongs to the format, else the format's default when it fits, else the
// largest listed size of the format that fits. Auto keeps any size. `fits` says whether a size fits the display.
template <typename Fits>
WindowSize WindowSizeForAspect(AspectRatio aspect, WindowSize current, Fits fits) {
  if (WindowInAspectFamily(current, aspect) || (aspect == AspectRatio::kAuto && current.width > 0)) {
    return current;
  }
  const WindowSize preferred = InfoFor(aspect).default_window;
  if (fits(preferred)) {
    return preferred;
  }
  WindowSize largest;
  for (const AspectWindowSize& size : kWindowSizes) {
    const WindowSize listed{size.width, size.height};
    if (size.aspect == aspect && listed.width > largest.width && fits(listed)) {
      largest = listed;
    }
  }
  return largest.width > 0 ? largest : preferred;
}

constexpr std::optional<double> AspectFromDimensions(int width, int height) {
  if (width <= 0 || height <= 0) {
    return std::nullopt;
  }
  return double(width) / double(height);
}

inline std::optional<double> HorizontalFovFromVertical(double vertical_fov_radians, double aspect_ratio) {
  constexpr double kPi = 3.14159265358979323846;
  if (!(vertical_fov_radians > 0.0 && vertical_fov_radians < kPi && aspect_ratio > 0.0)) {
    return std::nullopt;
  }
  return 2.0 * std::atan(std::tan(vertical_fov_radians * 0.5) * aspect_ratio);
}

struct FitRect {
  float x = 0.0f;
  float y = 0.0f;
  float width = 0.0f;
  float height = 0.0f;
};

// Fits content_w x content_h whole and centered inside viewport_w x viewport_h without stretching or cropping.
inline FitRect AspectFit(float viewport_w, float viewport_h, float content_w, float content_h) {
  if (!(viewport_w > 0.0f && viewport_h > 0.0f && content_w > 0.0f && content_h > 0.0f)) {
    return {};
  }
  const float scale = std::min(viewport_w / content_w, viewport_h / content_h);
  const float w = content_w * scale;
  const float h = content_h * scale;
  return {(viewport_w - w) * 0.5f, (viewport_h - h) * 0.5f, w, h};
}

}  // namespace crackdown

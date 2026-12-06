#pragma once

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace crackdown {

// The HUD and XUI lay out on the title's 1280x720 frame, which presentation then widens or narrows to the picture's
// aspect. Scaling the 2D layer about the frame's centre by the inverse keeps its 16:9 proportions, the way a 16:9 box
// inside the picture would show it. The 3D projection is corrected separately and never passes through these.
inline constexpr float kUiFrameWidth = 1280.0f;
inline constexpr float kUiFrameHeight = 720.0f;
inline constexpr double kUiFrameAspect = 16.0 / 9.0;

struct UiFit {
  float x = 1.0f;
  float y = 1.0f;

  constexpr bool Active() const { return x != 1.0f || y != 1.0f; }
};

// Wider pictures compress the 2D layer horizontally, narrower ones vertically, so nothing leaves the picture.
constexpr UiFit UiFitFor(double picture_aspect) {
  const double difference = picture_aspect - kUiFrameAspect;
  if (!(picture_aspect > 0.0) || (difference < 1e-6 && difference > -1e-6)) {
    return {};
  }
  if (picture_aspect > kUiFrameAspect) {
    return {float(kUiFrameAspect / picture_aspect), 1.0f};
  }
  return {1.0f, float(picture_aspect / kUiFrameAspect)};
}

constexpr float FitUiX(float x, UiFit fit) {
  return kUiFrameWidth * 0.5f + (x - kUiFrameWidth * 0.5f) * fit.x;
}

constexpr float FitUiY(float y, UiFit fit) {
  return kUiFrameHeight * 0.5f + (y - kUiFrameHeight * 0.5f) * fit.y;
}

// A world marker's frame position is placed where the fit will move it back onto its projection.
constexpr float UnfitUiX(float x, UiFit fit) {
  return kUiFrameWidth * 0.5f + (x - kUiFrameWidth * 0.5f) / fit.x;
}

constexpr float UnfitUiY(float y, UiFit fit) {
  return kUiFrameHeight * 0.5f + (y - kUiFrameHeight * 0.5f) / fit.y;
}

// XUI maps pixels to clip space with a viewport ortho whose x and y rows it uploads as shader constants; clip space is
// centred, so the fit is a scale of those rows. Only the title's own frame is fitted: XUI scenes rendered into other
// targets keep their texture layout.
constexpr bool IsUiFrameViewport(uint32_t width, uint32_t height) {
  return width == uint32_t(kUiFrameWidth) && height == uint32_t(kUiFrameHeight);
}

constexpr bool IsUiFrameViewportRect(float x, float y, float width, float height) {
  return x == 0.0f && y == 0.0f && width == kUiFrameWidth && height == kUiFrameHeight;
}

// The font shader's pixel-to-clip scale (2 / target width, 2 / target height): only text on the frame is fitted.
constexpr bool IsUiFrameFontScale(float x, float y) {
  const auto matches = [](float value, float expected) {
    const float difference = value - expected;
    return difference < expected * 1e-4f && difference > -expected * 1e-4f;
  };
  return matches(x, 2.0f / kUiFrameWidth) && matches(y, 2.0f / kUiFrameHeight);
}

// The HUD vertex batches the hooks see; anything larger is not one of the title's 2D batches.
inline constexpr uint32_t kHudVertexStride = 24;
inline constexpr uint32_t kVideoVertexStride = 20;
inline constexpr uint32_t kMaxHudVertices = 4096;
inline constexpr uint32_t kHudQuadVertices = 6;
inline constexpr uint32_t kFillVertexStride = 8;

inline uint32_t LoadBigEndian32(const uint8_t* at) {
  uint32_t value;
  std::memcpy(&value, at, sizeof(value));
  return std::byteswap(value);
}

inline void StoreBigEndian32(uint8_t* at, uint32_t value) {
  value = std::byteswap(value);
  std::memcpy(at, &value, sizeof(value));
}

// Fits the frame positions (big-endian floats at +0 and +4 of each vertex) of a batch in place and keeps their bits in
// backup: some HUD elements hand the draw their cached vertices, which must be put back once the draw has copied them.
inline void FitHudVertices(uint8_t* vertices, uint32_t count, UiFit fit, std::vector<uint32_t>& backup) {
  backup.resize(size_t(count) * 2);
  for (uint32_t i = 0; i < count; ++i) {
    uint8_t* vertex = vertices + size_t(i) * kHudVertexStride;
    const uint32_t x = LoadBigEndian32(vertex);
    const uint32_t y = LoadBigEndian32(vertex + 4);
    backup[size_t(i) * 2] = x;
    backup[size_t(i) * 2 + 1] = y;
    StoreBigEndian32(vertex, std::bit_cast<uint32_t>(FitUiX(std::bit_cast<float>(x), fit)));
    StoreBigEndian32(vertex + 4, std::bit_cast<uint32_t>(FitUiY(std::bit_cast<float>(y), fit)));
  }
}

inline void RestoreHudVertices(uint8_t* vertices, const std::vector<uint32_t>& backup) {
  for (size_t i = 0; i < backup.size() / 2; ++i) {
    uint8_t* vertex = vertices + i * kHudVertexStride;
    StoreBigEndian32(vertex, backup[i * 2]);
    StoreBigEndian32(vertex + 4, backup[i * 2 + 1]);
  }
}

// Vertices the caller rebuilds for every draw, frame position first.
inline void FitFrameVertices(uint8_t* vertices, uint32_t count, uint32_t stride, UiFit fit) {
  for (uint32_t i = 0; i < count; ++i) {
    uint8_t* vertex = vertices + size_t(i) * stride;
    StoreBigEndian32(vertex, std::bit_cast<uint32_t>(FitUiX(std::bit_cast<float>(LoadBigEndian32(vertex)), fit)));
    StoreBigEndian32(vertex + 4,
                     std::bit_cast<uint32_t>(FitUiY(std::bit_cast<float>(LoadBigEndian32(vertex + 4)), fit)));
  }
}

// A video quad that reaches every edge of the frame is a menu background or a full-screen movie, not framed content.
inline bool CoversUiFrame(const uint8_t* vertices, uint32_t count, uint32_t stride) {
  float left = kUiFrameWidth, top = kUiFrameHeight, right = 0.0f, bottom = 0.0f;
  for (uint32_t i = 0; i < count; ++i) {
    const uint8_t* vertex = vertices + size_t(i) * stride;
    const float x = std::bit_cast<float>(LoadBigEndian32(vertex));
    const float y = std::bit_cast<float>(LoadBigEndian32(vertex + 4));
    left = x < left ? x : left;
    top = y < top ? y : top;
    right = x > right ? x : right;
    bottom = y > bottom ? y : bottom;
  }
  return left <= 1.0f && top <= 1.0f && right >= kUiFrameWidth - 1.0f && bottom >= kUiFrameHeight - 1.0f;
}

// An XUI element's local-to-frame transform as uploaded: the x row (c0) and the y row (c1), translation in .w.
struct UiElementTransform {
  float xx = 1.0f, xy = 0.0f, xw = 0.0f;
  float yx = 0.0f, yy = 1.0f, yw = 0.0f;

  static UiElementTransform FromRows(const uint8_t* rows) {
    const auto load = [&](int i) { return std::bit_cast<float>(LoadBigEndian32(rows + i * 4)); };
    return {load(0), load(1), load(3), load(4), load(5), load(7)};
  }

  float X(float x, float y) const { return xx * x + xy * y + xw; }
  float Y(float x, float y) const { return yx * x + yy * y + yw; }
};

struct FrameBounds {
  float left = kUiFrameWidth, top = kUiFrameHeight, right = 0.0f, bottom = 0.0f;

  bool CoversFrame() const {
    return left <= 1.0f && top <= 1.0f && right >= kUiFrameWidth - 1.0f && bottom >= kUiFrameHeight - 1.0f;
  }
};

// Where a shape's local vertices (float2 first in each) land on the frame through its transform.
inline FrameBounds FrameBoundsOf(const uint8_t* vertices, uint32_t count, uint32_t stride, const UiElementTransform& t) {
  FrameBounds bounds;
  for (uint32_t i = 0; i < count; ++i) {
    const uint8_t* vertex = vertices + size_t(i) * stride;
    const float x = std::bit_cast<float>(LoadBigEndian32(vertex));
    const float y = std::bit_cast<float>(LoadBigEndian32(vertex + 4));
    bounds.left = std::min(bounds.left, t.X(x, y));
    bounds.top = std::min(bounds.top, t.Y(x, y));
    bounds.right = std::max(bounds.right, t.X(x, y));
    bounds.bottom = std::max(bounds.bottom, t.Y(x, y));
  }
  return bounds;
}

inline bool CoversUiFrame(const uint8_t* vertices, uint32_t count, uint32_t stride, const UiElementTransform& t) {
  return count > 0 && FrameBoundsOf(vertices, count, stride, t).CoversFrame();
}

// Moves a full-frame shape's local vertices so that, through its transform and the fitted 2D layer, it lands where
// the unfitted frame would: across the whole picture. backup keeps the vertices' (x, y) bits for RestoreFrameVertices.
inline bool SpanPictureWithShape(uint8_t* vertices, uint32_t count, uint32_t stride, const UiElementTransform& t,
                                 UiFit fit, std::vector<uint32_t>& backup) {
  const float determinant = t.xx * t.yy - t.xy * t.yx;
  if (!fit.Active() || !(std::abs(determinant) > 1e-6f) || !CoversUiFrame(vertices, count, stride, t)) {
    return false;
  }
  backup.resize(size_t(count) * 2);
  for (uint32_t i = 0; i < count; ++i) {
    uint8_t* vertex = vertices + size_t(i) * stride;
    backup[size_t(i) * 2] = LoadBigEndian32(vertex);
    backup[size_t(i) * 2 + 1] = LoadBigEndian32(vertex + 4);
    const float x = std::bit_cast<float>(backup[size_t(i) * 2]);
    const float y = std::bit_cast<float>(backup[size_t(i) * 2 + 1]);
    const float fx = UnfitUiX(t.X(x, y), fit) - t.xw;
    const float fy = UnfitUiY(t.Y(x, y), fit) - t.yw;
    StoreBigEndian32(vertex, std::bit_cast<uint32_t>((t.yy * fx - t.xy * fy) / determinant));
    StoreBigEndian32(vertex + 4, std::bit_cast<uint32_t>((t.xx * fy - t.yx * fx) / determinant));
  }
  return true;
}

inline void RestoreFrameVertices(uint8_t* vertices, uint32_t stride, const std::vector<uint32_t>& backup) {
  for (size_t i = 0; i < backup.size() / 2; ++i) {
    uint8_t* vertex = vertices + i * stride;
    StoreBigEndian32(vertex, backup[i * 2]);
    StoreBigEndian32(vertex + 4, backup[i * 2 + 1]);
  }
}

// The scale that keeps a full-frame picture's aspect while still filling the screen: the axis the fit leaves alone is
// stretched to match the one presentation stretches, and the excess is cropped.
constexpr UiFit UiCoverFor(UiFit fit) {
  return {1.0f / fit.y, 1.0f / fit.x};
}

// A pixel-space row-vector matrix as uploaded: frame x is column 0 and frame y column 1, translation in the last row.
inline void FitPixelMatrix(uint8_t* rows, UiFit fit) {
  const auto load = [&](int i) { return std::bit_cast<float>(LoadBigEndian32(rows + i * 4)); };
  const auto store = [&](int i, float value) { StoreBigEndian32(rows + i * 4, std::bit_cast<uint32_t>(value)); };
  for (int row = 0; row < 3; ++row) {
    store(row * 4, load(row * 4) * fit.x);
    store(row * 4 + 1, load(row * 4 + 1) * fit.y);
  }
  store(12, FitUiX(load(12), fit));
  store(13, FitUiY(load(13), fit));
}

// The font's glyph-to-frame transform as uploaded: a transposed row-vector matrix, so frame x is row 0 and frame y
// row 1, each with its translation in the last column. Fitting the output keeps every glyph, its advance and its
// alignment in proportion. backup keeps both rows (8 words).
inline void FitFontTransform(uint8_t* rows, UiFit fit, uint32_t backup[8]) {
  for (int i = 0; i < 8; ++i) {
    backup[i] = LoadBigEndian32(rows + i * 4);
  }
  const auto load = [&](int i) { return std::bit_cast<float>(backup[i]); };
  const auto store = [&](int i, float value) { StoreBigEndian32(rows + i * 4, std::bit_cast<uint32_t>(value)); };
  for (int column = 0; column < 3; ++column) {
    store(column, load(column) * fit.x);
    store(4 + column, load(4 + column) * fit.y);
  }
  store(3, FitUiX(load(3), fit));
  store(7, FitUiY(load(7), fit));
}

inline void RestoreFontTransform(uint8_t* rows, const uint32_t backup[8]) {
  for (int i = 0; i < 8; ++i) {
    StoreBigEndian32(rows + i * 4, backup[i]);
  }
}

// A scissor RECT (big-endian left, top, right, bottom) in frame pixels, widened to whole pixels.
inline void FitScissorRect(uint8_t* rect, UiFit fit) {
  const auto load = [&](int i) { return float(int32_t(LoadBigEndian32(rect + i * 4))); };
  const auto store = [&](int i, float value) { StoreBigEndian32(rect + i * 4, uint32_t(int32_t(value))); };
  const float left = FitUiX(load(0), fit);
  const float top = FitUiY(load(1), fit);
  const float right = FitUiX(load(2), fit);
  const float bottom = FitUiY(load(3), fit);
  store(0, std::floor(left));
  store(1, std::floor(top));
  store(2, std::ceil(right));
  store(3, std::ceil(bottom));
}

// XUI's viewport ortho, transposed for upload: the x row at +0 and the y row at +16, four big-endian floats each.
inline void FitUiFrameOrtho(uint8_t* rows, UiFit fit) {
  for (int column = 0; column < 4; ++column) {
    uint8_t* x = rows + column * 4;
    uint8_t* y = rows + 16 + column * 4;
    StoreBigEndian32(x, std::bit_cast<uint32_t>(std::bit_cast<float>(LoadBigEndian32(x)) * fit.x));
    StoreBigEndian32(y, std::bit_cast<uint32_t>(std::bit_cast<float>(LoadBigEndian32(y)) * fit.y));
  }
}

}  // namespace crackdown

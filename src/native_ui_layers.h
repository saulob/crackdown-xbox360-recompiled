#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <optional>
#include <string_view>

#include "ui_fit.h"

namespace crackdown {

// What a presented frame showed of the title's own minimap and pause map: each one's drawn opacity and how much of it
// the full-frame layers drawn after it hid.
struct NativeMapVisibility {
  float minimap_opacity = 0.0f;
  float minimap_cover = 0.0f;
  float map_opacity = 0.0f;
  float map_cover = 0.0f;

  float Minimap() const { return minimap_opacity * (1.0f - minimap_cover); }
  float Map() const { return map_opacity * (1.0f - map_cover); }
};

// Collects, in draw order, what one guest frame drew that decides whether the native maps can be seen: the minimap's
// own batch at its vertex opacity, the pause map image at its XUI opacity, and the full-frame layers (fades, loading
// covers, full-screen videos) drawn over everything before them. Nothing carries over to the next frame.
class NativeUiFrame {
 public:
  void MinimapDrawn(float opacity) {
    minimap_ = ++sequence_;
    minimap_opacity_ = std::max(minimap_opacity_, std::clamp(opacity, 0.0f, 1.0f));
  }

  void MapImageDrawn(float opacity) {
    map_ = ++sequence_;
    map_opacity_ = std::max(map_opacity_, std::clamp(opacity, 0.0f, 1.0f));
  }

  void FullFrameLayer(float opacity) {
    const float clamped = std::clamp(opacity, 0.0f, 1.0f);
    if (clamped <= 0.0f) {
      return;
    }
    if (layer_count_ < layers_.size()) {
      layers_[layer_count_++] = {++sequence_, clamped};
    } else {
      // Past the cap, the newest layer still has to count, merged into the last slot.
      Layer& last = layers_.back();
      last = {++sequence_, 1.0f - (1.0f - last.opacity) * (1.0f - clamped)};
    }
  }

  NativeMapVisibility Present() {
    NativeMapVisibility shown;
    if (minimap_) {
      shown.minimap_opacity = minimap_opacity_;
      shown.minimap_cover = CoverageAfter(minimap_);
    }
    if (map_) {
      shown.map_opacity = map_opacity_;
      shown.map_cover = CoverageAfter(map_);
    }
    *this = {};
    return shown;
  }

 private:
  struct Layer {
    uint32_t sequence = 0;
    float opacity = 0.0f;
  };

  // How much of what was drawn at `sequence` the later full-frame layers hide.
  float CoverageAfter(uint32_t sequence) const {
    float through = 1.0f;
    for (size_t i = 0; i < layer_count_; ++i) {
      if (layers_[i].sequence > sequence) {
        through *= 1.0f - layers_[i].opacity;
      }
    }
    return 1.0f - through;
  }

  uint32_t sequence_ = 0;
  uint32_t minimap_ = 0;
  float minimap_opacity_ = 0.0f;
  uint32_t map_ = 0;
  float map_opacity_ = 0.0f;
  std::array<Layer, 16> layers_{};
  size_t layer_count_ = 0;
};

// The pause and supply point map images: the city map's WorldMap.png label (XUI_MainMap.xur) and the district map's
// island scene (XUI_DistrictMap.xur), by element id.
inline bool IsMapImageId(std::u16string_view id) {
  return id == u"XuiLabel_Graphic_WorldMap" || id == u"XuiScene_Los Muertos Map";
}

// A HUD batch as drawn: 24-byte vertices, frame x and y at +0 and +4, ARGB colour at +12.
struct HudBatchBounds : FrameBounds {
  float opacity = 0.0f;

  static HudBatchBounds Of(const uint8_t* vertices, uint32_t count) {
    HudBatchBounds bounds;
    for (uint32_t i = 0; i < count; ++i) {
      const uint8_t* vertex = vertices + size_t(i) * kHudVertexStride;
      const float x = std::bit_cast<float>(LoadBigEndian32(vertex));
      const float y = std::bit_cast<float>(LoadBigEndian32(vertex + 4));
      bounds.left = std::min(bounds.left, x);
      bounds.top = std::min(bounds.top, y);
      bounds.right = std::max(bounds.right, x);
      bounds.bottom = std::max(bounds.bottom, y);
      bounds.opacity = std::max(bounds.opacity, float(LoadBigEndian32(vertex + 12) >> 24) / 255.0f);
    }
    return bounds;
  }
};

// The minimap's map image is the HUD batch that holds the minimap's centre and is at least minimap-sized; markers and
// counters are far smaller, and a full-frame batch is a fade, not the map.
inline constexpr float kMinimapMinimumSize = 96.0f;

inline std::optional<float> MinimapBatchOpacity(const HudBatchBounds& batch, float centre_x, float centre_y) {
  if (batch.CoversFrame() || batch.right - batch.left < kMinimapMinimumSize ||
      batch.bottom - batch.top < kMinimapMinimumSize || centre_x < batch.left || centre_x > batch.right ||
      centre_y < batch.top || centre_y > batch.bottom) {
    return std::nullopt;
  }
  return batch.opacity;
}

}  // namespace crackdown

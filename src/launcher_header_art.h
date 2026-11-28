#pragma once

#include <algorithm>
#include <cmath>

namespace crackdown {

// Native dimensions and aspect ratio of assets/launcher/header-art.png (2272x464).
inline constexpr int kHeaderArtWidth = 2272;
inline constexpr int kHeaderArtHeight = 464;
inline constexpr float kHeaderArtAspect = float(kHeaderArtWidth) / float(kHeaderArtHeight);

// Matches TMNT commit 76d98d60 and Dragon's Crown header placement: the artwork fills the header
// down to the panels with a slight top crop and right-side anchoring.
inline constexpr float kHeaderArtScale = 1.15f;
inline constexpr float kHeaderArtTopCrop = 0.12f;
inline constexpr float kHeaderFade = 0.35f;
// Share of the artwork's left edge that is dark/feathered for title legibility.
inline constexpr float kHeaderArtLeftFadeShare = 0.16f;

struct HeaderArtRect {
  float min_x = 0.0f;
  float min_y = 0.0f;
  float max_x = 0.0f;
  float max_y = 0.0f;
};

struct HeaderArtDrawPlan {
  // Clipped destination rectangle inside the header [clip_min_x..clip_max_x, clip_min_y..clip_max_y].
  float draw_min_x = 0.0f;
  float draw_min_y = 0.0f;
  float draw_max_x = 0.0f;
  float draw_max_y = 0.0f;
  // Matching texture UVs in [0, 1].
  float uv_min_x = 0.0f;
  float uv_min_y = 0.0f;
  float uv_max_x = 1.0f;
  float uv_max_y = 1.0f;
  // Unclipped right-anchored artwork bounds.
  HeaderArtRect full_rect{};
};

// Right-anchored, aspect-preserving placement matching TMNT 76d98d60.
inline HeaderArtRect PlaceHeaderArt(float top, float right, float bottom, float viewport_height, float scale,
                                    float aspect) {
  const float valid_scale = scale > 0.0f ? scale : 1.0f;
  const float valid_aspect = aspect > 0.0f ? aspect : kHeaderArtAspect;
  const float art_height =
      std::clamp(viewport_height * 0.2f, 120.0f * valid_scale, 190.0f * valid_scale) * kHeaderArtScale;
  const float height = std::ceil(std::max(bottom - top, art_height));
  const float width = std::round(height * valid_aspect);
  const float above = std::floor(std::min(height - (bottom - top), height * kHeaderArtTopCrop));
  return {right - width, top - above, right, top - above + height};
}

// Clips the right-anchored artwork strictly to [left..right, top..bottom] and computes exact UVs.
inline HeaderArtDrawPlan ComputeHeaderArtDrawPlan(float left, float top, float right, float bottom,
                                                  float viewport_height, float scale, float aspect) {
  HeaderArtDrawPlan plan;
  plan.full_rect = PlaceHeaderArt(top, right, bottom, viewport_height, scale, aspect);
  const float art_w = std::max(1.0f, plan.full_rect.max_x - plan.full_rect.min_x);
  const float art_h = std::max(1.0f, plan.full_rect.max_y - plan.full_rect.min_y);

  plan.draw_min_x = std::max(left, plan.full_rect.min_x);
  plan.draw_max_x = std::min(right, plan.full_rect.max_x);
  plan.draw_min_y = top;
  plan.draw_max_y = bottom;

  plan.uv_min_x = std::clamp((plan.draw_min_x - plan.full_rect.min_x) / art_w, 0.0f, 1.0f);
  plan.uv_max_x = std::clamp((plan.draw_max_x - plan.full_rect.min_x) / art_w, 0.0f, 1.0f);
  plan.uv_min_y = std::clamp((top - plan.full_rect.min_y) / art_h, 0.0f, 1.0f);
  plan.uv_max_y = std::clamp((bottom - plan.full_rect.min_y) / art_h, 0.0f, 1.0f);
  return plan;
}

// X coordinate where the opaque city artwork begins (after the dark feathered left margin).
inline float HeaderArtTextSafeRight(const HeaderArtDrawPlan& plan) {
  const float art_w = plan.full_rect.max_x - plan.full_rect.min_x;
  return plan.full_rect.min_x + art_w * kHeaderArtLeftFadeShare;
}

}  // namespace crackdown

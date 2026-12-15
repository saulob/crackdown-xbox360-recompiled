#pragma once

#include <algorithm>
#include <bit>
#include <cstdint>

#include "internal_render_scale.h"

namespace crackdown {

inline constexpr int kNativeUiLogicalHeight = 720;
inline constexpr uint32_t kMinFontAtlasScale = 2;
inline constexpr uint32_t kMaxFontAtlasScale = 4;

// The native UI is drawn into the game's own render targets, so its physical height is the render height. The font atlas
// holds at least one texel per physical pixel of a logical 720p unit, without growing past what a 4K output can show.
// The scale is a power of two: the game loads the font with D3DX_DEFAULT sizes, which round a non-power-of-two atlas up
// and resample every BC3 level on the guest, leaving the glyph rects pointing at the wrong texels.
inline uint32_t NativeUiAtlasScale(int render_height) {
  const int units = (std::max(render_height, 1) + kNativeUiLogicalHeight - 1) / kNativeUiLogicalHeight;
  return std::clamp<uint32_t>(std::bit_ceil(uint32_t(units)), kMinFontAtlasScale, kMaxFontAtlasScale);
}

inline int NativeUiRenderHeight(int resolution_scale, int internal_percent) {
  return InternalRenderHeight(WindowSize{0, kNativeUiLogicalHeight}, std::max(1, resolution_scale), internal_percent);
}

// Bytes of a BC3 texture with its full mip chain.
inline uint64_t Bc3ChainBytes(uint32_t width, uint32_t height) {
  uint64_t total = 0;
  while (true) {
    total += uint64_t((width + 3) / 4) * ((height + 3) / 4) * 16;
    if (width == 1 && height == 1) {
      return total;
    }
    width = std::max(1u, width / 2);
    height = std::max(1u, height / 2);
  }
}

}  // namespace crackdown

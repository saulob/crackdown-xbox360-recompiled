#pragma once

#include <cstdint>
#include <cstring>

#include "ui_fit.h"

namespace crackdown {

// Splash\splash1.xur draws a white full-screen figure behind its logo screens; it is all that shows while the intro
// videos are skipped and the engine is still loading. The logo images are opaque, so a black figure changes none of them.
inline constexpr uint32_t kSplashXurSize = 970;
inline constexpr uint32_t kSplashFigureOffset = 0x2D8;
inline constexpr uint32_t kSplashFillOffset = 0x2EF;
inline constexpr uint8_t kSplashFigure[kSplashFillOffset - kSplashFigureOffset] = {
    0x00, 0x06, 0x01, 0x00, 0x05, 0x0A, 0x00, 0x06, 0x44, 0xA0, 0x00, 0x00,
    0x44, 0x34, 0x00, 0x00, 0x11, 0x0E, 0x00, 0x01, 0x02, 0x00, 0x02};

// xur is a XUI binary scene about to be parsed; only the exact splash scene is changed.
inline bool BlackenSplashBackdrop(uint8_t* xur) {
  if (std::memcmp(xur, "XUIB", 4) != 0 || LoadBigEndian32(xur + 4) != 5 || LoadBigEndian32(xur + 14) != kSplashXurSize ||
      std::memcmp(xur + kSplashFigureOffset, kSplashFigure, sizeof(kSplashFigure)) != 0 ||
      LoadBigEndian32(xur + kSplashFillOffset) != 0xFFFFFFFFu) {
    return false;
  }
  StoreBigEndian32(xur + kSplashFillOffset, 0xFF000000u);
  return true;
}

}  // namespace crackdown

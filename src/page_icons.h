#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "launcher_pages.h"

namespace crackdown {

struct PageIconAsset {
  LauncherPage page;
  const char* file;
  float optical_scale;
};

std::span<const PageIconAsset> PageIconAssets();
const PageIconAsset* FindPageIcon(LauncherPage page);

// Square RGBA: white RGB with artwork alpha so one texture takes every sidebar color.
std::vector<uint8_t> RasterizeIcon(const uint8_t* svg, size_t size, float optical_scale, int pixels);
std::vector<uint8_t> RenderPageIcon(LauncherPage page, int pixels);

}  // namespace crackdown

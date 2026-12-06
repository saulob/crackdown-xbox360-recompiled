#pragma once

#include <cstdint>

#include "guest_memory.h"
#include "ui_fit.h"

namespace crackdown {

// D3D device state, the same in both builds: the vertex and pixel shader float constants (16 bytes each), the
// viewport (x, y, w, h floats) and the scissor RECT. XUI's render device keeps its D3D device at +12, and an XUI
// render context its render device at +0.
inline constexpr uint32_t kDeviceVertexConstants = 1792;
inline constexpr uint32_t kDevicePixelConstants = 5888;
inline constexpr uint32_t kDeviceViewport = 12368;
inline constexpr uint32_t kDeviceScissorRect = 12396;
inline constexpr uint32_t kXuiDeviceD3D = 12;

// XUI's solid fill mesh: its float2 vertices, their count when indexed, the indices (null for a fan) and the fan's
// triangle count.
inline constexpr uint32_t kFillMeshVertices = 4;
inline constexpr uint32_t kFillMeshVertexCount = 8;
inline constexpr uint32_t kFillMeshIndices = 12;
inline constexpr uint32_t kFillMeshTriangles = 36;

inline bool DrawsOnUiFrame(uint8_t* base, uint32_t device) {
  if (!guest::Plausible(device)) {
    return false;
  }
  const auto viewport = [&](uint32_t field) { return guest::LoadFloat(base, device + kDeviceViewport + field * 4); };
  return IsUiFrameViewportRect(viewport(0), viewport(1), viewport(2), viewport(3));
}

inline uint32_t XuiContextD3DDevice(uint8_t* base, uint32_t context) {
  if (!guest::Plausible(context)) {
    return 0;
  }
  const uint32_t device = guest::Load32(base, context);
  return guest::Plausible(device) ? guest::Load32(base, device + kXuiDeviceD3D) : 0;
}

}  // namespace crackdown

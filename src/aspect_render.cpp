#include <algorithm>
#include <array>
#include <bit>
#include <climits>
#include <cstdint>
#include <cstring>
#include <format>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <rex/logging/log_category.h>
#include <rex/ppc/hook.h>

#include "aspect_ratio.h"
#include "field_of_view.h"
#include "guest_hooks.h"
#include "guest_layout.h"
#include "guest_memory.h"
#include "native_ui_layers.h"
#include "orb_map.h"
#include "settings.h"
#include "ui_device.h"
#include "ui_fit.h"

namespace crackdown {
namespace {

void StoreBEFloat(uint8_t* base, uint32_t addr, float value) {
  const uint32_t bits = std::byteswap(std::bit_cast<uint32_t>(value));
  std::memcpy(rex::memory::GuestPtr<uint8_t*>(base, addr), &bits, sizeof(bits));
}

struct PendingHudBatch {
  uint8_t* vertices = nullptr;
  std::vector<uint32_t> backup;
};

thread_local PendingHudBatch g_hud_batch;

double ActiveMarkerScale() {
  const double scale = fov::ActiveScale();
  uint8_t* base = scale == 1.0 ? nullptr : guest::Membase();
  return base ? fov::MarkerScale(base, Layout(), scale) : 1.0;
}

double ActiveMarkerAspectScale() {
  const std::optional<double> aspect = ActiveCameraAspect();
  uint8_t* base = aspect ? guest::Membase() : nullptr;
  return base ? fov::MarkerAspectScale(base, Layout(), *aspect) : 1.0;
}

struct PendingFontTransform {
  uint8_t* rows = nullptr;
  uint32_t backup[8] = {};
};

thread_local PendingFontTransform g_font_transform;

struct PendingFigureFill {
  uint8_t* vertices = nullptr;
  uint32_t stride = 0;
  std::vector<uint32_t> backup;
};

thread_local PendingFigureFill g_figure_fill;

constexpr size_t kLoggedVideoQuads = 8;
constexpr size_t kLoggedFills = 6;

// Logs the first few distinct rects of one kind of full-frame candidate, so the session log shows what each hook saw.
void LogFillOnce(const char* what, float left, float top, float right, float bottom, float opacity, const char* verdict,
                 const char* detail = "") {
  static std::mutex mutex;
  static std::set<std::pair<std::string, std::array<int, 4>>> seen;
  const std::pair<std::string, std::array<int, 4>> key = {what, {int(left), int(top), int(right), int(bottom)}};
  const std::lock_guard lock(mutex);
  if (seen.size() < kLoggedFills * 3 && seen.insert(key).second) {
    REXLOG_INFO("{} ({:.0f},{:.0f})-({:.0f},{:.0f}) opacity {:.2f}: {}{}", what, left, top, right, bottom, opacity,
                verdict, detail);
  }
}

// Records the first few distinct video rects, so the session log shows which were covered and which fitted.
void LogVideoQuad(const uint8_t* quad, uint32_t count, uint32_t stride, bool full_frame) {
  static std::mutex mutex;
  static std::set<std::array<int, 4>> seen;
  std::array<int, 4> rect = {INT_MAX, INT_MAX, INT_MIN, INT_MIN};
  for (uint32_t i = 0; i < count; ++i) {
    const uint8_t* vertex = quad + size_t(i) * stride;
    const int x = int(std::bit_cast<float>(LoadBigEndian32(vertex)));
    const int y = int(std::bit_cast<float>(LoadBigEndian32(vertex + 4)));
    rect = {std::min(rect[0], x), std::min(rect[1], y), std::max(rect[2], x), std::max(rect[3], y)};
  }
  const std::lock_guard lock(mutex);
  if (seen.size() < kLoggedVideoQuads && seen.insert(rect).second) {
    REXLOG_INFO("XUI video quad ({},{})-({},{}): {}", rect[0], rect[1], rect[2], rect[3],
                full_frame ? "covers the picture" : "fitted to the 16:9 frame");
  }
}

}  // namespace
}  // namespace crackdown

// Codegen hooks before each HUD DrawVerticesUP call: r5 is the vertex count and r6 the 24-byte vertices, whose frame
// positions are fitted for the draw and put back by the hook after the call.
void crackdown_hud_fit_vertices(PPCRegister& count, PPCRegister& vertices) {
  uint8_t* base = crackdown::guest::Membase();
  if (!base || count.u32 == 0 || count.u32 > crackdown::kMaxHudVertices ||
      !crackdown::guest::Plausible(vertices.u32)) {
    return;
  }
  uint8_t* host = rex::memory::GuestPtr<uint8_t*>(base, vertices.u32);
  const crackdown::HudBatchBounds bounds = crackdown::HudBatchBounds::Of(host, count.u32);
  // One full-frame quad is a screen fade: it spans the picture and hides what was drawn before it.
  const bool fade = bounds.CoversFrame() && count.u32 <= crackdown::kHudQuadVertices;
  if (fade) {
    crackdown::orb_map::NoteFullFrameLayer(bounds.opacity);
  } else {
    crackdown::orb_map::NoteHudBatch(bounds);
  }
  const crackdown::UiFit fit = crackdown::ActiveUiFit();
  if (!fit.Active()) {
    return;
  }
  if (fade) {
    crackdown::LogFillOnce("HUD full-frame quad", bounds.left, bounds.top, bounds.right, bounds.bottom, bounds.opacity,
                           "spans the picture");
  }
  crackdown::FitHudVertices(host, count.u32, fade ? crackdown::UiCoverFor(fit) : fit, crackdown::g_hud_batch.backup);
  crackdown::g_hud_batch.vertices = host;
}

void crackdown_hud_restore_vertices() {
  if (crackdown::g_hud_batch.vertices) {
    crackdown::RestoreHudVertices(crackdown::g_hud_batch.vertices, crackdown::g_hud_batch.backup);
    crackdown::g_hud_batch.vertices = nullptr;
  }
}

// Codegen hooks on the HUD's two world-to-frame projections (the HUD matrix one before it stores x from f13 and y from
// f0, and the camera one where the lock-on reticle stores f0/f13): the marker is moved so the fit lands it back on its
// world position.
void crackdown_hud_marker_x(PPCRegister& x) {
  if (const double scale = crackdown::ActiveMarkerScale() * crackdown::ActiveMarkerAspectScale(); scale != 1.0) {
    x.f64 = double(float(crackdown::fov::RescaledPosition(x.f64, crackdown::kUiFrameWidth * 0.5, scale)));
  }
  const crackdown::UiFit fit = crackdown::ActiveUiFit();
  if (fit.x != 1.0f) {
    x.f64 = double(crackdown::UnfitUiX(float(x.f64), fit));
  }
}

void crackdown_hud_marker_y(PPCRegister& y) {
  if (const double scale = crackdown::ActiveMarkerScale(); scale != 1.0) {
    y.f64 = double(float(crackdown::fov::RescaledPosition(y.f64, crackdown::kUiFrameHeight * 0.5, scale)));
  }
  const crackdown::UiFit fit = crackdown::ActiveUiFit();
  if (fit.y != 1.0f) {
    y.f64 = double(crackdown::UnfitUiY(float(y.f64), fit));
  }
}

void crackdown_hud_target_marker(PPCRegister& x, PPCRegister& y) {
  crackdown_hud_marker_x(x);
  crackdown_hud_marker_y(y);
}

// Codegen hook after XUI transposes its viewport ortho and before it uploads it: r5 points at the rows, and the
// D3DVIEWPORT9 they were built from lies 32 bytes below (Width at -24, Height at -20).
void crackdown_xui_frame_ortho(PPCRegister& rows) {
  const crackdown::UiFit fit = crackdown::ActiveUiFit();
  uint8_t* base = crackdown::guest::Membase();
  if (!fit.Active() || !base || !crackdown::guest::Plausible(rows.u32)) {
    return;
  }
  uint8_t* ortho = rex::memory::GuestPtr<uint8_t*>(base, rows.u32);
  if (crackdown::IsUiFrameViewport(crackdown::LoadBigEndian32(ortho - 24), crackdown::LoadBigEndian32(ortho - 20))) {
    crackdown::FitUiFrameOrtho(ortho, fit);
  }
}

// Codegen hooks around the font's upload of its glyph-to-frame transform (r5, c3-c6) to device r3, the one transform
// every HUD and XUI string goes through; the font object's own copy is put back once the upload has copied it.
void crackdown_font_fit_transform(PPCRegister& device, PPCRegister& rows) {
  const crackdown::UiFit fit = crackdown::ActiveUiFit();
  uint8_t* base = crackdown::guest::Membase();
  if (!fit.Active() || !base || !crackdown::guest::Plausible(device.u32) || !crackdown::guest::Plausible(rows.u32)) {
    return;
  }
  const uint32_t scale = device.u32 + crackdown::kDeviceVertexConstants;
  if (!crackdown::IsUiFrameFontScale(crackdown::guest::LoadFloat(base, scale),
                                     crackdown::guest::LoadFloat(base, scale + 4))) {
    return;
  }
  uint8_t* host = rex::memory::GuestPtr<uint8_t*>(base, rows.u32);
  crackdown::FitFontTransform(host, fit, crackdown::g_font_transform.backup);
  crackdown::g_font_transform.rows = host;
}

void crackdown_font_restore_transform() {
  if (crackdown::g_font_transform.rows) {
    crackdown::RestoreFontTransform(crackdown::g_font_transform.rows, crackdown::g_font_transform.backup);
    crackdown::g_font_transform.rows = nullptr;
  }
}

// Codegen hook before XUI text sets its clip RECT (r4) on device r3, computed from the unfitted element transform.
void crackdown_xui_text_scissor(PPCRegister& device, PPCRegister& rect) {
  const crackdown::UiFit fit = crackdown::ActiveUiFit();
  uint8_t* base = crackdown::guest::Membase();
  if (fit.Active() && base && crackdown::guest::Plausible(rect.u32) && crackdown::DrawsOnUiFrame(base, device.u32)) {
    crackdown::FitScissorRect(rex::memory::GuestPtr<uint8_t*>(base, rect.u32), fit);
  }
}

// Codegen hook before the XUI video element's DrawVerticesUP on device r3: r5 vertices of stride r7 at r6, in frame
// pixels taken from the element's rect, rebuilt on the stack for every draw. Full-frame videos cover the picture.
void crackdown_xui_video_fit_vertices(PPCRegister& device, PPCRegister& count, PPCRegister& vertices,
                                      PPCRegister& stride) {
  const crackdown::UiFit fit = crackdown::ActiveUiFit();
  uint8_t* base = crackdown::guest::Membase();
  if (!base || count.u32 == 0 || count.u32 > crackdown::kMaxHudVertices ||
      stride.u32 != crackdown::kVideoVertexStride || !crackdown::guest::Plausible(vertices.u32) ||
      !crackdown::DrawsOnUiFrame(base, device.u32)) {
    return;
  }
  uint8_t* quad = rex::memory::GuestPtr<uint8_t*>(base, vertices.u32);
  const bool full_frame = crackdown::CoversUiFrame(quad, count.u32, stride.u32);
  if (full_frame) {
    crackdown::orb_map::NoteFullFrameLayer(1.0f);
  }
  if (fit.Active()) {
    crackdown::LogVideoQuad(quad, count.u32, stride.u32, full_frame);
    crackdown::FitFrameVertices(quad, count.u32, stride.u32, full_frame ? crackdown::UiCoverFor(fit) : fit);
  }
}

// Codegen hooks around XUI's solid shape fill (XuiFigure): r11 = the fill mesh, r4 =
// the render context, before either of its draws, and on the shared exit after them. The mesh holds float2 local
// vertices (stride 8) at +4, a triangle fan of +36 triangles, or, with indices at +12, +8 vertices. The element
// transform is VS c0/c1; the fill's colour is PS c0 times the colour factor (the element's opacity) in PS c1. A fill
// reaching every edge of the frame is a fade or a backdrop: it spans the picture and hides what was drawn before it.
void crackdown_xui_figure_fill(PPCRegister& context, PPCRegister& mesh) {
  uint8_t* base = crackdown::guest::Membase();
  if (!base || !crackdown::guest::Plausible(mesh.u32)) {
    return;
  }
  static std::once_flag running;
  std::call_once(running, [] { REXLOG_INFO("XUI fill hook running: crackdown_xui_figure_fill"); });
  const uint32_t d3d = crackdown::XuiContextD3DDevice(base, context.u32);
  const uint32_t vertices = crackdown::guest::Load32(base, mesh.u32 + crackdown::kFillMeshVertices);
  const bool indexed = crackdown::guest::Load32(base, mesh.u32 + crackdown::kFillMeshIndices) != 0;
  const uint32_t count = indexed ? crackdown::guest::Load32(base, mesh.u32 + crackdown::kFillMeshVertexCount)
                                 : crackdown::guest::Load32(base, mesh.u32 + crackdown::kFillMeshTriangles) + 2;
  if (!crackdown::DrawsOnUiFrame(base, d3d) || !crackdown::guest::Plausible(vertices) || count < 3 ||
      count > crackdown::kMaxHudVertices) {
    return;
  }
  const crackdown::UiElementTransform transform = crackdown::UiElementTransform::FromRows(
      rex::memory::GuestPtr<uint8_t*>(base, d3d + crackdown::kDeviceVertexConstants));
  uint8_t* strip = rex::memory::GuestPtr<uint8_t*>(base, vertices);
  const crackdown::FrameBounds bounds = crackdown::FrameBoundsOf(strip, count, crackdown::kFillVertexStride, transform);
  const auto alpha = [&](uint32_t constant) {
    return crackdown::guest::LoadFloat(base, d3d + crackdown::kDevicePixelConstants + constant * 16 + 12);
  };
  const float opacity = alpha(0) * alpha(1);
  if (!bounds.CoversFrame()) {
    if (bounds.right - bounds.left >= crackdown::kUiFrameWidth * 0.9f ||
        bounds.bottom - bounds.top >= crackdown::kUiFrameHeight * 0.9f) {
      crackdown::LogFillOnce("XUI fill rejected", bounds.left, bounds.top, bounds.right, bounds.bottom, opacity,
                             "not full-frame", indexed ? " (indexed)" : " (fan)");
    }
    return;
  }
  crackdown::orb_map::NoteFullFrameLayer(opacity);
  crackdown::PendingFigureFill& pending = crackdown::g_figure_fill;
  if (crackdown::SpanPictureWithShape(strip, count, crackdown::kFillVertexStride, transform, crackdown::ActiveUiFit(),
                                      pending.backup)) {
    pending.vertices = strip;
    pending.stride = crackdown::kFillVertexStride;
    const uint32_t scissor = d3d + crackdown::kDeviceScissorRect;
    crackdown::LogFillOnce("XUI full-frame fill", bounds.left, bounds.top, bounds.right, bounds.bottom, opacity,
                           "spans the picture",
                           std::format(" (scissor {},{}-{},{})", int32_t(crackdown::guest::Load32(base, scissor)),
                                       int32_t(crackdown::guest::Load32(base, scissor + 4)),
                                       int32_t(crackdown::guest::Load32(base, scissor + 8)),
                                       int32_t(crackdown::guest::Load32(base, scissor + 12)))
                               .c_str());
  }
}

void crackdown_xui_figure_fill_restore() {
  crackdown::PendingFigureFill& pending = crackdown::g_figure_fill;
  if (pending.vertices) {
    crackdown::RestoreFrameVertices(pending.vertices, pending.stride, pending.backup);
    pending.vertices = nullptr;
  }
}

// Codegen hook before the garage's masked vehicle picture uploads its own pixel-space matrix (r5) to device r3; the
// matrix is rebuilt from the element transform for every draw.
void crackdown_xui_picture_matrix(PPCRegister& device, PPCRegister& rows) {
  const crackdown::UiFit fit = crackdown::ActiveUiFit();
  uint8_t* base = crackdown::guest::Membase();
  if (!fit.Active() || !base || !crackdown::guest::Plausible(rows.u32) ||
      !crackdown::DrawsOnUiFrame(base, device.u32)) {
    return;
  }
  crackdown::FitPixelMatrix(rex::memory::GuestPtr<uint8_t*>(base, rows.u32), fit);
  static std::once_flag logged;
  std::call_once(logged, [] { REXLOG_INFO("XUI vehicle picture: fitted to the 16:9 frame"); });
}

// Codegen hook after the camera's frustum and projection builders load the picture's aspect.
void crackdown_simulated_camera_aspect(PPCRegister& aspect) {
  if (uint8_t* base = crackdown::guest::Membase()) {
    aspect.f64 = crackdown::fov::SimulatedAspect(base, crackdown::Layout(), aspect.f64);
  }
}

// The camera constructor is the only writer of the camera aspect the view and projection builders read. Replaces the
// 16:9 it stores; the title's vertical field of view stays, so a wider format shows more of the scene to the sides.
void crackdown::hooks::CameraConstructed(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  original(ctx, base);
  const std::optional<double> aspect = crackdown::ActiveCameraAspect();
  if (aspect) {
    crackdown::StoreBEFloat(base, crackdown::Layout().camera_aspect, float(*aspect));
  }
}

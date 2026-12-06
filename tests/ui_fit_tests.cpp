// The HUD and XUI frame fit: every aspect keeps 2D shapes in proportion, centred and inside the picture, world markers
// and the reticle on their 3D positions, and the hook sites are the same guest instructions in both builds.

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

#include "aspect_ratio.h"
#include "check.h"
#include "ui_fit.h"

using namespace crackdown;
namespace fs = std::filesystem;

namespace {

bool Near(double a, double b, double tolerance = 1e-4) {
  return std::fabs(a - b) <= tolerance;
}

// The picture the presenter shows for a canvas: the 1280x720 frame widened to canvas x 720, at a height of 1.
struct Picture {
  double aspect;
  // Display units per frame pixel.
  double sx() const { return aspect / kUiFrameWidth; }
  double sy() const { return 1.0 / kUiFrameHeight; }
};

Picture PictureFor(int canvas_width) {
  return {double(canvas_width) / kCanvasHeight};
}

UiFit FitFor(int canvas_width) {
  return canvas_width == 1280 ? UiFit{} : UiFitFor(double(canvas_width) / kCanvasHeight);
}

struct Case {
  const char* name;
  int canvas;
};

// Every fixed format and real Auto displays (fullscreen monitors and windows).
std::vector<Case> Cases() {
  std::vector<Case> cases;
  for (const AspectRatioInfo& info : kAspectRatios) {
    if (info.aspect != AspectRatio::kAuto) {
      cases.push_back({info.key, CanvasWidth(info.aspect)});
    }
  }
  const WindowSize displays[] = {{3440, 1440}, {2560, 1080}, {5120, 1440}, {1920, 1200}, {1024, 768},
                                 {1280, 1024}, {2560, 1600}, {1920, 1080}, {2880, 1800}, {3840, 1600}};
  for (const WindowSize display : displays) {
    cases.push_back({"auto", CanvasWidth(AspectRatio::kAuto, AutoAspectShape(true, display, {}))});
  }
  return cases;
}

void TestOriginalIsUntouched() {
  std::printf("16:9 Original and a 16:9 Auto display fit nothing\n");
  CHECK(!UiFitFor(16.0 / 9.0).Active());
  CHECK(!FitFor(CanvasWidth(AspectRatio::k16x9)).Active());
  CHECK(!FitFor(CanvasWidth(AspectRatio::kAuto, {1920, 1080})).Active());
  CHECK(!UiFitFor(0.0).Active());
  CHECK(FitUiX(123.5f, UiFit{}) == 123.5f && FitUiY(77.25f, UiFit{}) == 77.25f);
}

void TestCirclesStayCircular() {
  std::printf("a circular HUD element (minimap, reticle) is round on screen at every aspect\n");
  for (const Case& c : Cases()) {
    const UiFit fit = FitFor(c.canvas);
    const Picture picture = PictureFor(c.canvas);
    const float radius = 90.0f;
    const float cx = 160.0f, cy = 580.0f;
    const double width = (FitUiX(cx + radius, fit) - FitUiX(cx - radius, fit)) * picture.sx();
    const double height = (FitUiY(cy + radius, fit) - FitUiY(cy - radius, fit)) * picture.sy();
    CHECK(Near(width / height, 1.0, 1e-4));
  }
}

void TestMenusStayCentredAndVisible() {
  std::printf("the frame centre stays put and the whole frame becomes a centred 16:9 box inside the picture\n");
  for (const Case& c : Cases()) {
    const UiFit fit = FitFor(c.canvas);
    const Picture picture = PictureFor(c.canvas);
    CHECK(FitUiX(640.0f, fit) == 640.0f && FitUiY(360.0f, fit) == 360.0f);
    const double left = FitUiX(0.0f, fit) * picture.sx();
    const double right = FitUiX(kUiFrameWidth, fit) * picture.sx();
    const double top = FitUiY(0.0f, fit) * picture.sy();
    const double bottom = FitUiY(kUiFrameHeight, fit) * picture.sy();
    CHECK(left >= -1e-6 && right <= picture.aspect + 1e-6 && top >= -1e-6 && bottom <= 1.0 + 1e-6);
    CHECK(Near(left, picture.aspect - right) && Near(top, 1.0 - bottom));
    CHECK(Near((right - left) / (bottom - top), 16.0 / 9.0));
    // The box touches the picture on its limiting side: no wasted margin on both axes.
    CHECK(Near(left, 0.0) || Near(top, 0.0));
  }
}

void TestEdgeAnchoring() {
  std::printf("elements anchored to the frame's edges sit on the 16:9 box's edges, in the same order\n");
  for (const Case& c : Cases()) {
    const UiFit fit = FitFor(c.canvas);
    const Picture picture = PictureFor(c.canvas);
    const double box_width = std::fmin(picture.aspect, 16.0 / 9.0);
    const double box_left = (picture.aspect - box_width) / 2.0;
    // Health in the top-left safe area, ammo in the top-right one.
    CHECK(Near(FitUiX(64.0f, fit) * picture.sx(), box_left + 64.0 / kUiFrameWidth * box_width));
    CHECK(Near(FitUiX(1216.0f, fit) * picture.sx(), box_left + 1216.0 / kUiFrameWidth * box_width));
    CHECK(FitUiX(64.0f, fit) < FitUiX(640.0f, fit) && FitUiX(640.0f, fit) < FitUiX(1216.0f, fit));
  }
}

void TestWorldMarkersStayOnTheirTargets() {
  std::printf("a world marker lands on its 3D projection, keeps its size and is not stretched\n");
  for (const Case& c : Cases()) {
    const UiFit fit = FitFor(c.canvas);
    const Picture picture = PictureFor(c.canvas);
    for (const double ndc : {-0.95, -0.4, 0.0, 0.3, 0.99}) {
      // The title projects to the frame as ndc * 640 + 640 across the whole (widened) picture.
      const float projected_x = float(ndc * 640.0 + 640.0);
      const float projected_y = float(-ndc * 360.0 + 360.0);
      const float placed_x = fit.Active() ? UnfitUiX(projected_x, fit) : projected_x;
      const float placed_y = fit.Active() ? UnfitUiY(projected_y, fit) : projected_y;
      CHECK(Near(FitUiX(placed_x, fit), projected_x, 1e-3));
      CHECK(Near(FitUiY(placed_y, fit), projected_y, 1e-3));
      // The marker quad around that position is drawn through the same fit: square on screen.
      const float half = 24.0f;
      const double width = (FitUiX(placed_x + half, fit) - FitUiX(placed_x - half, fit)) * picture.sx();
      const double height = (FitUiY(placed_y + half, fit) - FitUiY(placed_y - half, fit)) * picture.sy();
      CHECK(Near(width / height, 1.0, 1e-4));
    }
  }
}

void TestReticleAndFreeAimCentre() {
  std::printf("the reticle and the Free Aim aim point stay on the screen centre\n");
  for (const Case& c : Cases()) {
    const UiFit fit = FitFor(c.canvas);
    CHECK(FitUiX(640.0f, fit) == 640.0f && FitUiY(360.0f, fit) == 360.0f);
    if (fit.Active()) {
      CHECK(UnfitUiX(640.0f, fit) == 640.0f && UnfitUiY(360.0f, fit) == 360.0f);
    }
  }
}

void TestCompensationMatchesTheProjection() {
  std::printf("the fit is the inverse of the presentation stretch on exactly one axis\n");
  for (const Case& c : Cases()) {
    const UiFit fit = FitFor(c.canvas);
    const double stretch = (double(c.canvas) / kCanvasHeight) / (16.0 / 9.0);
    if (c.canvas > 1280) {
      CHECK(Near(fit.x * stretch, 1.0, 1e-6) && fit.y == 1.0f);
    } else if (c.canvas < 1280) {
      CHECK(fit.x == 1.0f && Near(fit.y, stretch, 1e-6));
    } else {
      CHECK(!fit.Active());
    }
  }
  // The canvas is aligned to 16 pixels, and the fit follows the canvas, not the nominal format.
  CHECK(CanvasWidth(AspectRatio::k21x9) == 1680);
  CHECK(Near(FitFor(1680).x, (16.0 / 9.0) / (1680.0 / 720.0), 1e-6));
  CHECK(CanvasWidth(AspectRatio::kAuto, {3440, 1440}) == 1728);
  CHECK(Near(FitFor(1728).x, (16.0 / 9.0) / (1728.0 / 720.0), 1e-6));
}

void TestLetterboxedWindowsKeepTheFit() {
  std::printf("a letterboxed window (F11, resize) shows the canvas aspect, so the fit is not applied twice\n");
  const int canvas = CanvasWidth(AspectRatio::k21x9);
  const UiFit fit = FitFor(canvas);
  for (const WindowSize window : {WindowSize{1920, 1080}, WindowSize{3440, 1440}, WindowSize{1280, 1024}}) {
    // The presenter keeps the video mode's aspect inside any window.
    const double picture_aspect = double(canvas) / kCanvasHeight;
    const double scale = std::fmin(double(window.width) / picture_aspect, double(window.height));
    const double px = picture_aspect * scale / kUiFrameWidth;
    const double py = scale / kUiFrameHeight;
    const double width = (FitUiX(250.0f, fit) - FitUiX(70.0f, fit)) * px;
    const double height = (FitUiY(250.0f, fit) - FitUiY(70.0f, fit)) * py;
    CHECK(Near(width / height, 1.0, 1e-4));
  }
}

std::vector<uint8_t> Batch(const std::vector<std::pair<float, float>>& positions) {
  std::vector<uint8_t> bytes(positions.size() * kHudVertexStride, 0xAB);
  for (size_t i = 0; i < positions.size(); ++i) {
    StoreBigEndian32(&bytes[i * kHudVertexStride], std::bit_cast<uint32_t>(positions[i].first));
    StoreBigEndian32(&bytes[i * kHudVertexStride + 4], std::bit_cast<uint32_t>(positions[i].second));
  }
  return bytes;
}

float VertexX(const std::vector<uint8_t>& bytes, size_t i) {
  return std::bit_cast<float>(LoadBigEndian32(&bytes[i * kHudVertexStride]));
}

float VertexY(const std::vector<uint8_t>& bytes, size_t i) {
  return std::bit_cast<float>(LoadBigEndian32(&bytes[i * kHudVertexStride + 4]));
}

void TestCachedVerticesDoNotCompound() {
  std::printf("a batch is fitted for its draw and restored bit for bit, so cached vertices never shrink\n");
  const UiFit fit = FitFor(CanvasWidth(AspectRatio::k32x9));
  std::vector<uint8_t> batch = Batch({{100.0f, 50.0f}, {300.5f, 50.0f}, {100.0f, 250.0f}, {300.5f, 250.0f}});
  const std::vector<uint8_t> original = batch;
  std::vector<uint32_t> backup;
  for (int frame = 0; frame < 3; ++frame) {
    FitHudVertices(batch.data(), 4, fit, backup);
    CHECK(Near(VertexX(batch, 0), FitUiX(100.0f, fit)) && Near(VertexY(batch, 3), FitUiY(250.0f, fit)));
    // z, colour and texture coordinates are not the fit's.
    for (size_t i = 0; i < 4; ++i) {
      for (size_t b = 8; b < kHudVertexStride; ++b) {
        CHECK(batch[i * kHudVertexStride + b] == 0xAB);
      }
    }
    RestoreHudVertices(batch.data(), backup);
    CHECK(batch == original);
  }
}

void TestXuiOrthoFit() {
  std::printf("XUI's viewport ortho maps the frame into the centred box; other targets are not fitted\n");
  const UiFit fit = FitFor(CanvasWidth(AspectRatio::k21x9));
  // Transposed ortho rows as XUI uploads them: x = 2/W * px - 1, y = -2/H * py + 1.
  std::vector<uint8_t> rows(32);
  const float x_row[4] = {2.0f / 1280.0f, 0.0f, 0.0f, -1.0f};
  const float y_row[4] = {0.0f, -2.0f / 720.0f, 0.0f, 1.0f};
  for (int i = 0; i < 4; ++i) {
    StoreBigEndian32(&rows[i * 4], std::bit_cast<uint32_t>(x_row[i]));
    StoreBigEndian32(&rows[16 + i * 4], std::bit_cast<uint32_t>(y_row[i]));
  }
  FitUiFrameOrtho(rows.data(), fit);
  auto clip_x = [&](float px) {
    return std::bit_cast<float>(LoadBigEndian32(&rows[0])) * px + std::bit_cast<float>(LoadBigEndian32(&rows[12]));
  };
  CHECK(Near(clip_x(640.0f), 0.0));
  CHECK(Near(clip_x(0.0f), -fit.x) && Near(clip_x(1280.0f), fit.x));
  // Clip space -1..1 covers the picture: the fitted frame is the same transform as the HUD's.
  CHECK(Near((clip_x(200.0f) + 1.0) * 640.0, FitUiX(200.0f, fit), 1e-3));
  CHECK(Near(std::bit_cast<float>(LoadBigEndian32(&rows[20])), -2.0f / 720.0f, 1e-9));
  CHECK(IsUiFrameViewport(1280, 720));
  CHECK(!IsUiFrameViewport(512, 512) && !IsUiFrameViewport(1280, 1024) && !IsUiFrameViewport(640, 360));
}

// The font's uploaded transform for a row-vector XUI matrix with uniform `scale` and translation (tx, ty): transposed,
// so row 0 gives frame x and row 1 frame y.
std::vector<uint8_t> FontRows(float scale, float tx, float ty) {
  const float rows[8] = {scale, 0.0f, 0.0f, tx, 0.0f, scale, 0.0f, ty};
  std::vector<uint8_t> bytes(64, 0xCD);
  for (int i = 0; i < 8; ++i) {
    StoreBigEndian32(&bytes[i * 4], std::bit_cast<uint32_t>(rows[i]));
  }
  return bytes;
}

float Row(const std::vector<uint8_t>& rows, int i) {
  return std::bit_cast<float>(LoadBigEndian32(&rows[i * 4]));
}

// What the font shader computes for a glyph corner (gx, gy): the frame position through rows 0 and 1.
std::pair<float, float> GlyphOnFrame(const std::vector<uint8_t>& rows, float gx, float gy) {
  return {Row(rows, 0) * gx + Row(rows, 1) * gy + Row(rows, 3), Row(rows, 4) * gx + Row(rows, 5) * gy + Row(rows, 7)};
}

std::vector<UiFit> WideAndNarrowFits() {
  return {FitFor(CanvasWidth(AspectRatio::k21x9)), FitFor(CanvasWidth(AspectRatio::k32x9)),
          FitFor(CanvasWidth(AspectRatio::k4x3)), FitFor(CanvasWidth(AspectRatio::k5x4)),
          FitFor(CanvasWidth(AspectRatio::k16x10)),
          FitFor(CanvasWidth(AspectRatio::kAuto, AutoAspectShape(true, {3440, 1440}, {})))};
}

void TestTextFollowsItsBackground() {
  std::printf("HUD counters and XUI labels go through the same fit as the backgrounds they sit on\n");
  for (const UiFit fit : WideAndNarrowFits()) {
    // HUD text: the identity transform and glyphs in frame pixels; left (health, skills) and right (ammo, grenades).
    for (const float left : {48.0f, 1150.0f}) {
      std::vector<uint8_t> background =
          Batch({{left, 600.0f}, {left + 90.0f, 600.0f}, {left, 660.0f}, {left + 90.0f, 660.0f}});
      std::vector<uint32_t> backup;
      FitHudVertices(background.data(), 4, fit, backup);
      std::vector<uint8_t> rows = FontRows(1.0f, 0.0f, 0.0f);
      uint32_t font_backup[8];
      FitFontTransform(rows.data(), fit, font_backup);
      const auto [x0, y0] = GlyphOnFrame(rows, left + 20.0f, 615.0f);
      const auto [x1, y1] = GlyphOnFrame(rows, left + 70.0f, 645.0f);
      CHECK(x0 > VertexX(background, 0) && x1 < VertexX(background, 1));
      CHECK(y0 > VertexY(background, 0) && y1 < VertexY(background, 2));
      CHECK(Near(x0, FitUiX(left + 20.0f, fit), 1e-3) && Near(y1, FitUiY(645.0f, fit), 1e-3));
      // Glyph width and advance shrink with the background, so the number keeps its place inside it.
      CHECK(Near((x1 - x0) / (VertexX(background, 1) - VertexX(background, 0)), 50.0 / 90.0, 1e-4));
    }
    // XUI label: element transform scale 1.25 at (420, 180); the panel goes through the fitted XUI ortho.
    std::vector<uint8_t> rows = FontRows(1.25f, 420.0f, 180.0f);
    uint32_t font_backup[8];
    FitFontTransform(rows.data(), fit, font_backup);
    const auto [title_x, title_y] = GlyphOnFrame(rows, 8.0f, 4.0f);
    CHECK(Near(title_x, FitUiX(420.0f + 10.0f, fit), 1e-3) && Near(title_y, FitUiY(180.0f + 5.0f, fit), 1e-3));
    std::vector<uint8_t> ortho(32);
    const float x_row[4] = {2.0f / 1280.0f, 0.0f, 0.0f, -1.0f};
    for (int i = 0; i < 4; ++i) {
      StoreBigEndian32(&ortho[i * 4], std::bit_cast<uint32_t>(x_row[i]));
    }
    FitUiFrameOrtho(ortho.data(), fit);
    const auto panel_x = [&](float px) {
      const float scale = std::bit_cast<float>(LoadBigEndian32(&ortho[0]));
      const float offset = std::bit_cast<float>(LoadBigEndian32(&ortho[12]));
      return (scale * px + offset + 1.0f) * 640.0f;
    };
    CHECK(panel_x(400.0f) < title_x && Near(panel_x(430.0f), title_x, 1e-2));
  }
}

void TestTextClippingFollowsTheText() {
  std::printf("XUI text clip rectangles move with the fitted text and never cut it\n");
  for (const UiFit fit : WideAndNarrowFits()) {
    std::vector<uint8_t> rect(16);
    const int32_t edges[4] = {100, 200, 501, 260};
    for (int i = 0; i < 4; ++i) {
      StoreBigEndian32(&rect[i * 4], uint32_t(edges[i]));
    }
    FitScissorRect(rect.data(), fit);
    const auto edge = [&](int i) { return float(int32_t(LoadBigEndian32(&rect[i * 4]))); };
    CHECK(edge(0) <= FitUiX(100.0f, fit) && edge(0) > FitUiX(100.0f, fit) - 1.0f);
    CHECK(edge(2) >= FitUiX(501.0f, fit) && edge(2) < FitUiX(501.0f, fit) + 1.0f);
    CHECK(edge(1) <= FitUiY(200.0f, fit) && edge(3) >= FitUiY(260.0f, fit));
    // Text laid out inside the element stays inside its clip after both are fitted.
    std::vector<uint8_t> rows = FontRows(1.0f, 0.0f, 0.0f);
    uint32_t backup[8];
    FitFontTransform(rows.data(), fit, backup);
    const auto [first, top] = GlyphOnFrame(rows, 101.0f, 201.0f);
    const auto [last, bottom] = GlyphOnFrame(rows, 500.0f, 259.0f);
    CHECK(first >= edge(0) && last <= edge(2) && top >= edge(1) && bottom <= edge(3));
  }
}

void TestVideoMatchesItsFrame() {
  std::printf("embedded XUI video quads fill the same box as their fitted frame\n");
  for (const UiFit fit : WideAndNarrowFits()) {
    std::vector<uint8_t> quad(4 * kVideoVertexStride, 0x5A);
    const float corners[4][2] = {{820.0f, 140.0f}, {1180.0f, 140.0f}, {820.0f, 520.0f}, {1180.0f, 520.0f}};
    for (int i = 0; i < 4; ++i) {
      StoreBigEndian32(&quad[i * kVideoVertexStride], std::bit_cast<uint32_t>(corners[i][0]));
      StoreBigEndian32(&quad[i * kVideoVertexStride + 4], std::bit_cast<uint32_t>(corners[i][1]));
    }
    FitFrameVertices(quad.data(), 4, kVideoVertexStride, fit);
    std::vector<uint8_t> frame = Batch({{820.0f, 140.0f}, {1180.0f, 140.0f}, {820.0f, 520.0f}, {1180.0f, 520.0f}});
    std::vector<uint32_t> backup;
    FitHudVertices(frame.data(), 4, fit, backup);
    for (int i = 0; i < 4; ++i) {
      CHECK(std::bit_cast<float>(LoadBigEndian32(&quad[i * kVideoVertexStride])) == VertexX(frame, i));
      CHECK(std::bit_cast<float>(LoadBigEndian32(&quad[i * kVideoVertexStride + 4])) == VertexY(frame, i));
      for (uint32_t b = 8; b < kVideoVertexStride; ++b) {
        CHECK(quad[i * kVideoVertexStride + b] == 0x5A);
      }
    }
  }
}

std::vector<uint8_t> VideoQuad(float left, float top, float right, float bottom) {
  std::vector<uint8_t> quad(4 * kVideoVertexStride, 0x5A);
  const float corners[4][2] = {{left, top}, {right, top}, {left, bottom}, {right, bottom}};
  for (int i = 0; i < 4; ++i) {
    StoreBigEndian32(&quad[i * kVideoVertexStride], std::bit_cast<uint32_t>(corners[i][0]));
    StoreBigEndian32(&quad[i * kVideoVertexStride + 4], std::bit_cast<uint32_t>(corners[i][1]));
  }
  return quad;
}

void TestFullScreenVideoCoversThePicture() {
  std::printf("menu backgrounds and full-screen movies fill the picture without bars or stretching\n");
  for (const UiFit fit : WideAndNarrowFits()) {
    std::vector<uint8_t> quad = VideoQuad(0.0f, 0.0f, 1280.0f, 720.0f);
    CHECK(CoversUiFrame(quad.data(), 4, kVideoVertexStride));
    FitFrameVertices(quad.data(), 4, kVideoVertexStride, UiCoverFor(fit));
    const Picture picture{fit.x != 1.0f ? (16.0 / 9.0) / fit.x : (16.0 / 9.0) * fit.y};
    const auto at = [&](int i, int axis) {
      return double(std::bit_cast<float>(LoadBigEndian32(&quad[i * kVideoVertexStride + axis * 4])));
    };
    const double left = at(0, 0) * picture.sx(), right = at(1, 0) * picture.sx();
    const double top = at(0, 1) * picture.sy(), bottom = at(2, 1) * picture.sy();
    CHECK(left <= 1e-4 && top <= 1e-4 && right >= picture.aspect - 1e-4 && bottom >= 1.0 - 1e-4);
    CHECK(Near((right - left) / (bottom - top), 16.0 / 9.0, 1e-3));
    CHECK(Near(left + right, picture.aspect, 1e-3) && Near(top + bottom, 1.0, 1e-3));
  }
  // An embedded video stays framed content, whichever edge it does not reach.
  for (const auto& rect : {std::vector<float>{820, 140, 1180, 520}, {0, 40, 1280, 720}, {0, 0, 1200, 720},
                           {64, 0, 1280, 720}, {0, 0, 1280, 640}}) {
    const std::vector<uint8_t> quad = VideoQuad(rect[0], rect[1], rect[2], rect[3]);
    CHECK(!CoversUiFrame(quad.data(), 4, kVideoVertexStride));
  }
}

void TestVehiclePictureMatchesItsFrame() {
  std::printf("the garage's masked vehicle pictures land inside their fitted selection frames\n");
  for (const UiFit fit : WideAndNarrowFits()) {
    for (const float left : {120.0f, 520.0f, 920.0f}) {
      // Unit quad times the element size, then its full transform, as row-vector rows.
      const float rows[16] = {240.0f, 0, 0, 0, 0, 160.0f, 0, 0, 0, 0, 1, 0, left, 300.0f, 0, 1};
      std::vector<uint8_t> matrix(64);
      for (int i = 0; i < 16; ++i) {
        StoreBigEndian32(&matrix[i * 4], std::bit_cast<uint32_t>(rows[i]));
      }
      FitPixelMatrix(matrix.data(), fit);
      const auto row = [&](int i) { return std::bit_cast<float>(LoadBigEndian32(&matrix[i * 4])); };
      for (const float u : {0.0f, 1.0f}) {
        for (const float v : {0.0f, 1.0f}) {
          const float x = u * row(0) + v * row(4) + row(12), y = u * row(1) + v * row(5) + row(13);
          CHECK(Near(x, FitUiX(left + u * 240.0f, fit), 1e-3) && Near(y, FitUiY(300.0f + v * 160.0f, fit), 1e-3));
        }
      }
      CHECK(row(10) == 1.0f && row(15) == 1.0f);
    }
  }
}

std::vector<uint8_t> FillStrip(float left, float top, float right, float bottom) {
  const float corners[4][2] = {{left, top}, {right, top}, {left, bottom}, {right, bottom}};
  std::vector<uint8_t> strip(4 * 8);
  for (int i = 0; i < 4; ++i) {
    StoreBigEndian32(&strip[i * 8], std::bit_cast<uint32_t>(corners[i][0]));
    StoreBigEndian32(&strip[i * 8 + 4], std::bit_cast<uint32_t>(corners[i][1]));
  }
  return strip;
}

UiElementTransform TransformOf(float scale_x, float scale_y, float x, float y) {
  std::vector<uint8_t> rows(32);
  const float values[8] = {scale_x, 0.0f, 0.0f, x, 0.0f, scale_y, 0.0f, y};
  for (int i = 0; i < 8; ++i) {
    StoreBigEndian32(&rows[i * 4], std::bit_cast<uint32_t>(values[i]));
  }
  return UiElementTransform::FromRows(rows.data());
}

void TestFullFrameFillSpansThePicture() {
  std::printf("full-frame fades and backdrops span the whole picture; panels keep the fitted 16:9 layout\n");
  struct Shape {
    UiElementTransform transform;
    std::vector<uint8_t> strip;
  };
  for (const UiFit fit : WideAndNarrowFits()) {
    // The loading cover as authored (1280x720 at the origin), a half-size fade scaled up, and one past the edges.
    for (Shape shape : {Shape{TransformOf(1, 1, 0, 0), FillStrip(0, 0, 1280, 720)},
                        Shape{TransformOf(2, 2, 0, 0), FillStrip(0, 0, 640, 360)},
                        Shape{TransformOf(1, 1, -20, -10), FillStrip(0, 0, 1320, 740)}}) {
      const std::vector<uint8_t> authored = shape.strip;
      std::vector<uint32_t> backup;
      CHECK(SpanPictureWithShape(shape.strip.data(), 4, 8, shape.transform, fit, backup));
      for (int i = 0; i < 4; ++i) {
        const auto at = [&](const std::vector<uint8_t>& strip, int axis) {
          return std::bit_cast<float>(LoadBigEndian32(&strip[i * 8 + axis * 4]));
        };
        // Through the fitted layer each corner lands where the unfitted frame puts it: the picture's own corners.
        const float moved_x = shape.transform.X(at(shape.strip, 0), at(shape.strip, 1));
        const float moved_y = shape.transform.Y(at(shape.strip, 0), at(shape.strip, 1));
        CHECK(Near(FitUiX(moved_x, fit), shape.transform.X(at(authored, 0), at(authored, 1)), 1e-2));
        CHECK(Near(FitUiY(moved_y, fit), shape.transform.Y(at(authored, 0), at(authored, 1)), 1e-2));
      }
      RestoreFrameVertices(shape.strip.data(), 8, backup);
      CHECK(shape.strip == authored);
    }
    // A menu panel, a footer bar and a side strip are ordinary UI.
    for (const auto& rect : {std::vector<float>{100, 80, 1180, 640}, {0, 620, 1280, 720}, {0, 0, 300, 720}}) {
      std::vector<uint8_t> strip = FillStrip(rect[0], rect[1], rect[2], rect[3]);
      const std::vector<uint8_t> before = strip;
      std::vector<uint32_t> backup;
      CHECK(!SpanPictureWithShape(strip.data(), 4, 8, TransformOf(1, 1, 0, 0), fit, backup));
      CHECK(strip == before);
    }
  }
  // 16:9 Original: nothing to span.
  std::vector<uint8_t> strip = FillStrip(0, 0, 1280, 720);
  const std::vector<uint8_t> before = strip;
  std::vector<uint32_t> backup;
  CHECK(CoversUiFrame(strip.data(), 4, 8, TransformOf(1, 1, 0, 0)));
  CHECK(!SpanPictureWithShape(strip.data(), 4, 8, TransformOf(1, 1, 0, 0), UiFit{}, backup));
  CHECK(strip == before);
}

void TestMinimapMarkersStayInside() {
  std::printf("minimap blips are local to the map: fitted with it, never given the world-marker inverse\n");
  for (const UiFit fit : WideAndNarrowFits()) {
    const Picture picture{fit.x != 1.0f ? (16.0 / 9.0) / fit.x : (16.0 / 9.0) * fit.y};
    const float cx = 170.0f, cy = 560.0f, radius = 100.0f;
    bool unfitted_blip_escapes = false;
    for (const float angle : {0.0f, 0.7f, 1.6f, 2.9f, 4.4f}) {
      // A blip clamped to the rim, drawn as a glyph (identity font transform) or a HUD quad.
      const float bx = cx + radius * std::cos(angle), by = cy + radius * std::sin(angle);
      std::vector<uint8_t> rows = FontRows(1.0f, 0.0f, 0.0f);
      uint32_t backup[8];
      FitFontTransform(rows.data(), fit, backup);
      const auto [gx, gy] = GlyphOnFrame(rows, bx, by);
      const double dx = (gx - FitUiX(cx, fit)) * picture.sx(), dy = (gy - FitUiY(cy, fit)) * picture.sy();
      const double rim = (FitUiX(cx + radius, fit) - FitUiX(cx, fit)) * picture.sx();
      CHECK(std::sqrt(dx * dx + dy * dy) <= rim * (1.0 + 1e-4));
      // The reported defect: a blip left in raw frame pixels while the map is fitted.
      const double rx = (bx - FitUiX(cx, fit)) * picture.sx(), ry = (by - FitUiY(cy, fit)) * picture.sy();
      unfitted_blip_escapes |= std::sqrt(rx * rx + ry * ry) > rim * 1.01;
    }
    CHECK(unfitted_blip_escapes);
  }
}

void TestFontFitIsNotCompounded() {
  std::printf("the font transform is fitted for its upload and restored, gated on the frame's pixel scale\n");
  const UiFit fit = FitFor(CanvasWidth(AspectRatio::k32x9));
  std::vector<uint8_t> rows = FontRows(1.0f, 0.0f, 0.0f);
  const std::vector<uint8_t> original = rows;
  for (int begin = 0; begin < 3; ++begin) {
    uint32_t backup[8];
    FitFontTransform(rows.data(), fit, backup);
    CHECK(Near(GlyphOnFrame(rows, 0.0f, 0.0f).first, FitUiX(0.0f, fit), 1e-3));
    // Rows 2 and 3 (z, w) are not the fit's.
    CHECK(std::equal(rows.begin() + 32, rows.end(), original.begin() + 32));
    RestoreFontTransform(rows.data(), backup);
    CHECK(rows == original);
  }
  CHECK(IsUiFrameFontScale(2.0f / 1280.0f, 2.0f / 720.0f));
  CHECK(!IsUiFrameFontScale(2.0f / 512.0f, 2.0f / 512.0f) && !IsUiFrameFontScale(2.0f / 1280.0f, 2.0f / 1024.0f));
  CHECK(IsUiFrameViewportRect(0.0f, 0.0f, 1280.0f, 720.0f));
  CHECK(!IsUiFrameViewportRect(0.0f, 0.0f, 512.0f, 512.0f) && !IsUiFrameViewportRect(640.0f, 0.0f, 1280.0f, 720.0f));
  // 16:9 Original: the hooks see an inactive fit; were one applied, it would change nothing.
  std::vector<uint8_t> untouched = FontRows(1.25f, 420.0f, 180.0f);
  const std::vector<uint8_t> before = untouched;
  uint32_t backup[8];
  FitFontTransform(untouched.data(), UiFit{}, backup);
  CHECK(untouched == before);
}

struct SiteRow {
  std::string tu0, tu6;
  uint32_t tu0_word = 0, tu6_word = 0;
};

std::multimap<std::string, SiteRow> UiFitSites() {
  std::multimap<std::string, SiteRow> sites;
  std::istringstream in(check::ReadText(fs::path(CRACKDOWN_SRC_DIR) / ".." / "config" / "tu6" / "address-map.csv"));
  std::string line;
  while (std::getline(in, line)) {
    std::vector<std::string> fields;
    std::stringstream cells(line);
    std::string cell;
    while (fields.size() < 8 && std::getline(cells, cell, ',')) {
      fields.push_back(cell);
    }
    // Sites of one build only (the TU6 vehicle picture) are checked on their own.
    if (fields.size() < 6 || fields[0] != "site" || fields[2].empty() ||
        (fields[1].rfind("crackdown_hud_", 0) != 0 && fields[1].rfind("crackdown_xui_", 0) != 0 &&
         fields[1].rfind("crackdown_font_", 0) != 0)) {
      continue;
    }
    sites.insert({fields[1], {fields[2], fields[3], uint32_t(std::stoul(fields[4], nullptr, 16)),
                              uint32_t(std::stoul(fields[5], nullptr, 16))}});
  }
  return sites;
}

uint32_t BranchTarget(uint32_t address, uint32_t word) {
  int32_t displacement = int32_t(word & 0x03FFFFFC);
  if (displacement & 0x02000000) {
    displacement -= 0x04000000;
  }
  return address + uint32_t(displacement);
}

void TestHookSitesInBothBuilds() {
  std::printf("each build's hook sites are the same instructions: draw calls, the post-draw restore, the projection "
              "stores and the XUI upload\n");
  const std::multimap<std::string, SiteRow> sites = UiFitSites();
  CHECK(sites.count("crackdown_hud_fit_vertices") == 5);
  CHECK(sites.count("crackdown_hud_restore_vertices") == 5);
  CHECK(sites.count("crackdown_hud_marker_x") == 1 && sites.count("crackdown_hud_marker_y") == 1);
  CHECK(sites.count("crackdown_hud_target_marker") == 1 && sites.count("crackdown_xui_frame_ortho") == 1);
  std::vector<uint32_t> restore_base, restore_tu6;
  for (auto [it, end] = sites.equal_range("crackdown_hud_restore_vertices"); it != end; ++it) {
    restore_base.push_back(uint32_t(std::stoul(it->second.tu0, nullptr, 16)));
    restore_tu6.push_back(uint32_t(std::stoul(it->second.tu6, nullptr, 16)));
    CHECK(it->second.tu0_word == it->second.tu6_word);
  }
  for (auto [it, end] = sites.equal_range("crackdown_hud_fit_vertices"); it != end; ++it) {
    const uint32_t base = uint32_t(std::stoul(it->second.tu0, nullptr, 16));
    const uint32_t tu6 = uint32_t(std::stoul(it->second.tu6, nullptr, 16));
    // bl to each build's DrawVerticesUP, followed by its restore hook.
    CHECK((it->second.tu0_word >> 26) == 18 && (it->second.tu0_word & 3) == 1);
    CHECK((it->second.tu6_word >> 26) == 18 && (it->second.tu6_word & 3) == 1);
    CHECK(BranchTarget(base, it->second.tu0_word) == 0x826B9688);
    CHECK(BranchTarget(tu6, it->second.tu6_word) == 0x82742A20);
    CHECK(std::count(restore_base.begin(), restore_base.end(), base + 4) == 1);
    CHECK(std::count(restore_tu6.begin(), restore_tu6.end(), tu6 + 4) == 1);
  }
  // stfs fS,d(rA): source register and displacement.
  auto stfs = [](uint32_t word, uint32_t source, int16_t displacement) {
    return (word >> 26) == 52 && ((word >> 21) & 31) == source && int16_t(word & 0xFFFF) == displacement;
  };
  const SiteRow x = sites.find("crackdown_hud_marker_x")->second;
  const SiteRow y = sites.find("crackdown_hud_marker_y")->second;
  const SiteRow target = sites.find("crackdown_hud_target_marker")->second;
  CHECK(stfs(x.tu0_word, 13, -16) && stfs(x.tu6_word, 13, -16));
  CHECK(stfs(y.tu0_word, 0, -12) && stfs(y.tu6_word, 0, -12));
  CHECK(stfs(target.tu0_word, 0, 4) && stfs(target.tu6_word, 0, 4));
  const SiteRow xui = sites.find("crackdown_xui_frame_ortho")->second;
  CHECK(xui.tu0_word == 0x38800004 && xui.tu6_word == 0x38800004);
  // The font upload (SetVertexShaderConstantF), XUI text clip (SetScissorRect) and XUI video draw (DrawVerticesUP).
  const struct {
    const char* name;
    uint32_t base_target, tu6_target;
  } calls[] = {{"crackdown_font_fit_transform", 0x826B2F68, 0x8273C300},
               {"crackdown_xui_text_scissor", 0x826B1B60, 0x8273AEF8},
               {"crackdown_xui_video_fit_vertices", 0x826B9688, 0x82742A20}};
  for (const auto& call : calls) {
    CHECK(sites.count(call.name) == 1);
    const SiteRow site = sites.find(call.name)->second;
    CHECK((site.tu0_word >> 26) == 18 && (site.tu0_word & 3) == 1 && (site.tu6_word >> 26) == 18);
    CHECK(BranchTarget(uint32_t(std::stoul(site.tu0, nullptr, 16)), site.tu0_word) == call.base_target);
    CHECK(BranchTarget(uint32_t(std::stoul(site.tu6, nullptr, 16)), site.tu6_word) == call.tu6_target);
  }
  const SiteRow font = sites.find("crackdown_font_fit_transform")->second;
  const SiteRow font_restore = sites.find("crackdown_font_restore_transform")->second;
  CHECK(std::stoul(font_restore.tu0, nullptr, 16) == std::stoul(font.tu0, nullptr, 16) + 4);
  CHECK(std::stoul(font_restore.tu6, nullptr, 16) == std::stoul(font.tu6, nullptr, 16) + 4);
  // TU6 only: the masked vehicle picture's own matrix upload (SetVertexShaderConstantF).
  const std::string map = check::ReadText(fs::path(CRACKDOWN_SRC_DIR) / ".." / "config" / "tu6" / "address-map.csv");
  CHECK(map.find("site,crackdown_xui_picture_matrix,,8269A44C,,480A1EB5,,,") != std::string::npos);
  CHECK(BranchTarget(0x8269A44C, 0x480A1EB5) == 0x8273C300);
  // XUI's solid fill: its first read of the mesh (lwz r10,8(r11)) and its shared exit (addi r1,r1,112); and the
  // element render state's bl XuiRenderSetColorFactor.
  const SiteRow fill = sites.find("crackdown_xui_figure_fill")->second;
  const SiteRow fill_restore = sites.find("crackdown_xui_figure_fill_restore")->second;
  CHECK(fill.tu0 == "8270A0D0" && fill.tu6 == "827933C0");
  CHECK(fill.tu0_word == 0x814B0008 && fill.tu6_word == 0x814B0008);
  CHECK(fill_restore.tu0_word == 0x38210070 && fill_restore.tu6_word == 0x38210070);
  CHECK(std::stoul(fill_restore.tu0, nullptr, 16) == std::stoul(fill.tu0, nullptr, 16) + 0x90);
  CHECK(std::stoul(fill_restore.tu6, nullptr, 16) == std::stoul(fill.tu6, nullptr, 16) + 0x90);
  const SiteRow opacity = sites.find("crackdown_xui_element_opacity")->second;
  CHECK(BranchTarget(uint32_t(std::stoul(opacity.tu0, nullptr, 16)), opacity.tu0_word) == 0x8270B210);
  CHECK(BranchTarget(uint32_t(std::stoul(opacity.tu6, nullptr, 16)), opacity.tu6_word) == 0x82794500);
  // Each hook's registers in both override files are the ones the instructions use.
  for (const char* path : {"config/overrides.toml", "config/tu6/overrides.toml"}) {
    const std::string text = check::ReadText(fs::path(CRACKDOWN_SRC_DIR) / ".." / path);
    const std::regex hook(R"re(name = "(crackdown_(?:hud_\w+|xui_\w+|font_\w+))"\r?\nregisters = \[([^\]]*)\]\r?\n)re"
                          R"re(after_instruction = false)re");
    std::map<std::string, std::string> registers;
    size_t count = 0;
    for (auto it = std::sregex_iterator(text.begin(), text.end(), hook); it != std::sregex_iterator(); ++it) {
      registers[(*it)[1].str()] = (*it)[2].str();
      ++count;
    }
    const bool title_update = std::string(path).find("tu6") != std::string::npos;
    CHECK(count == (title_update ? 22 : 21));
    CHECK(registers["crackdown_xui_figure_fill"] == "\"r4\", \"r11\"");
    CHECK(registers["crackdown_xui_figure_fill_restore"].empty());
    CHECK(registers["crackdown_xui_element_opacity"] == "\"r3\", \"r4\", \"r31\"");
    CHECK(registers["crackdown_xui_picture_matrix"] == (title_update ? "\"r3\", \"r5\"" : ""));
    CHECK(registers["crackdown_hud_fit_vertices"] == "\"r5\", \"r6\"");
    CHECK(registers["crackdown_hud_restore_vertices"].empty());
    CHECK(registers["crackdown_hud_marker_x"] == "\"f13\"" && registers["crackdown_hud_marker_y"] == "\"f0\"");
    CHECK(registers["crackdown_hud_target_marker"] == "\"f0\", \"f13\"");
    CHECK(registers["crackdown_xui_frame_ortho"] == "\"r5\"");
    CHECK(registers["crackdown_font_fit_transform"] == "\"r3\", \"r5\"");
    CHECK(registers["crackdown_font_restore_transform"].empty());
    CHECK(registers["crackdown_xui_text_scissor"] == "\"r3\", \"r4\"");
    CHECK(registers["crackdown_xui_video_fit_vertices"] == "\"r3\", \"r5\", \"r6\", \"r7\"");
  }
}

// The hooks' guest functions are the traced rendering paths: the font begin uploads c3-c6 from the font object (+148)
// after writing its pixel scale to c0, XUI text sets its clip before drawing, and the video quad is 20-byte stride.
void TestTracedPathsInGeneratedCode() {
  std::printf("the generated guest code calls each hook at its traced instruction in both builds\n");
  for (const char* dir : {"default", "tu6"}) {
    const fs::path generated = fs::path(CRACKDOWN_SRC_DIR) / ".." / "generated" / dir;
    if (!fs::exists(generated)) {
      std::printf("  %s: no generated code, skipped\n", dir);
      continue;
    }
    std::map<std::string, int> calls;
    for (const fs::directory_entry& entry : fs::directory_iterator(generated)) {
      if (entry.path().extension() != ".cpp") {
        continue;
      }
      const std::string text = check::ReadText(entry.path());
      for (const char* name : {"crackdown_font_fit_transform(ctx.r3, ctx.r5)", "\tcrackdown_font_restore_transform();",
                               "crackdown_xui_text_scissor(ctx.r3, ctx.r4)",
                               "crackdown_xui_video_fit_vertices(ctx.r3, ctx.r5, ctx.r6, ctx.r7)",
                               "crackdown_hud_fit_vertices(ctx.r5, ctx.r6)",
                               "crackdown_xui_picture_matrix(ctx.r3, ctx.r5)",
                               "crackdown_xui_figure_fill(ctx.r4, ctx.r11)",
                               "\tcrackdown_xui_figure_fill_restore();",
                               "crackdown_xui_element_opacity(ctx.r3, ctx.r4, ctx.r31)"}) {
        for (size_t at = text.find(name); at != std::string::npos; at = text.find(name, at + 1)) {
          ++calls[name];
        }
      }
    }
    CHECK(calls["crackdown_font_fit_transform(ctx.r3, ctx.r5)"] == 1);
    CHECK(calls["\tcrackdown_font_restore_transform();"] == 1);
    CHECK(calls["crackdown_xui_text_scissor(ctx.r3, ctx.r4)"] == 1);
    CHECK(calls["crackdown_xui_video_fit_vertices(ctx.r3, ctx.r5, ctx.r6, ctx.r7)"] == 1);
    CHECK(calls["crackdown_hud_fit_vertices(ctx.r5, ctx.r6)"] == 5);
    CHECK(calls["crackdown_xui_picture_matrix(ctx.r3, ctx.r5)"] == (std::string(dir) == "tu6" ? 1 : 0));
    CHECK(calls["crackdown_xui_figure_fill(ctx.r4, ctx.r11)"] == 1);
    CHECK(calls["\tcrackdown_xui_figure_fill_restore();"] == 1);
    CHECK(calls["crackdown_xui_element_opacity(ctx.r3, ctx.r4, ctx.r31)"] == 1);
  }
}

// The hooked fill is the one XuiFigure's render calls with the solid shader selected, not the stroke it draws next,
// and its hook runs at the mesh read that both of the fill's draws follow.
void TestFillHookIsTheFigureFill() {
  std::printf("the fill hook sits in the fill XuiFigure's render calls, ahead of both of its draws\n");
  const struct {
    const char* dir;
    const char* render;
    const char* fill_call;
    const char* stroke_call;
    const char* hooked_label;
  } builds[] = {{"default", "DEFINE_REX_FUNC(sub_826EBBD8)", "// bl 0x8270a0a8", "// bl 0x827095d8", "loc_8270A0D0:"},
                {"tu6", "DEFINE_REX_FUNC(sub_82774E40)", "// bl 0x82793398", "// bl 0x827928c8", "loc_827933C0:"}};
  for (const auto& build : builds) {
    const fs::path generated = fs::path(CRACKDOWN_SRC_DIR) / ".." / "generated" / build.dir;
    if (!fs::exists(generated)) {
      std::printf("  %s: no generated code, skipped\n", build.dir);
      continue;
    }
    bool render_checked = false, hook_checked = false;
    for (const fs::directory_entry& entry : fs::directory_iterator(generated)) {
      if (entry.path().extension() != ".cpp") {
        continue;
      }
      std::string text = check::ReadText(entry.path());
      std::erase(text, '\r');
      if (const size_t render = text.find(build.render); render != std::string::npos) {
        const std::string body = text.substr(render, text.find("DEFINE_REX_FUNC(", render + 1) - render);
        const size_t fill = body.find(build.fill_call), stroke = body.find(build.stroke_call);
        CHECK(fill != std::string::npos && stroke != std::string::npos);
        render_checked = true;
      }
      if (const size_t label = text.find(build.hooked_label); label != std::string::npos) {
        const std::string next = text.substr(label, 160);
        CHECK(next.find("// lwz r10,8(r11)") != std::string::npos &&
              next.find("crackdown_xui_figure_fill(ctx.r4, ctx.r11);") != std::string::npos);
        hook_checked = true;
      }
    }
    CHECK(render_checked && hook_checked);
  }
}

void TestFillMeshAndHudFadeFormats() {
  std::printf("a full-frame fan mesh through its uploaded rows, and a HUD fade quad, both span the picture\n");
  for (const UiFit fit : WideAndNarrowFits()) {
    // The fill mesh: float2 fan vertices at stride 8, element rows c0 = (sx, 0, 0, tx), c1 = (0, sy, 0, ty).
    std::vector<uint8_t> fan = FillStrip(0, 0, 640, 360);
    const UiElementTransform rows = TransformOf(2, 2, 0, 0);
    const FrameBounds bounds = FrameBoundsOf(fan.data(), 4, kFillVertexStride, rows);
    CHECK(bounds.CoversFrame() && Near(bounds.right, 1280.0f, 1e-3) && Near(bounds.bottom, 720.0f, 1e-3));
    std::vector<uint32_t> backup;
    CHECK(SpanPictureWithShape(fan.data(), 4, kFillVertexStride, rows, fit, backup));
    // The HUD fade: one quad of 24-byte vertices over the frame, given the cover scale instead of the fit.
    std::vector<uint8_t> quad = Batch({{0, 0}, {1280, 0}, {0, 720}, {1280, 720}});
    std::vector<uint32_t> hud_backup;
    FitHudVertices(quad.data(), 4, UiCoverFor(fit), hud_backup);
    const auto at = [&](int i, int axis) {
      return double(std::bit_cast<float>(LoadBigEndian32(&quad[i * kHudVertexStride + axis * 4])));
    };
    const Picture picture{fit.x != 1.0f ? (16.0 / 9.0) / fit.x : (16.0 / 9.0) * fit.y};
    CHECK(at(0, 0) * picture.sx() <= 1e-4 && at(3, 0) * picture.sx() >= picture.aspect - 1e-4);
    CHECK(at(0, 1) * picture.sy() <= 1e-4 && at(3, 1) * picture.sy() >= 1.0 - 1e-4);
  }
  // A large fill that stops short of an edge (a panel) is not spanned.
  std::vector<uint8_t> panel = FillStrip(0, 0, 1200, 720);
  CHECK(!FrameBoundsOf(panel.data(), 4, kFillVertexStride, TransformOf(1, 1, 0, 0)).CoversFrame());
}

}  // namespace

int main() {
  TestOriginalIsUntouched();
  TestCirclesStayCircular();
  TestMenusStayCentredAndVisible();
  TestEdgeAnchoring();
  TestWorldMarkersStayOnTheirTargets();
  TestReticleAndFreeAimCentre();
  TestCompensationMatchesTheProjection();
  TestLetterboxedWindowsKeepTheFit();
  TestCachedVerticesDoNotCompound();
  TestXuiOrthoFit();
  TestTextFollowsItsBackground();
  TestTextClippingFollowsTheText();
  TestVideoMatchesItsFrame();
  TestFullScreenVideoCoversThePicture();
  TestVehiclePictureMatchesItsFrame();
  TestFullFrameFillSpansThePicture();
  TestMinimapMarkersStayInside();
  TestFontFitIsNotCompounded();
  TestHookSitesInBothBuilds();
  TestTracedPathsInGeneratedCode();
  TestFillHookIsTheFigureFill();
  TestFillMeshAndHudFadeFormats();
  return check::Finish("ui_fit_tests");
}

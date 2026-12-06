#include <cmath>
#include <iterator>
#include <string_view>

#include "aspect_ratio.h"
#include "check.h"

using namespace crackdown;

namespace {

bool Same(WindowSize a, WindowSize b) {
  return a.width == b.width && a.height == b.height;
}

WindowSize Scaled(WindowSize size, int scale) {
  return {size.width * scale, size.height * scale};
}

void TestDefaultAndParsing() {
  CHECK(ParseAspectRatio("16:9") == AspectRatio::k16x9);
  CHECK(ParseAspectRatio("") == AspectRatio::k16x9);
  CHECK(ParseAspectRatio("16:9 Original") == AspectRatio::k16x9);
  CHECK(ParseAspectRatio("21") == AspectRatio::k16x9);
  CHECK(ParseAspectRatio("21:9") == AspectRatio::k21x9);
  CHECK(ParseAspectRatio("5:4") == AspectRatio::k5x4);
  CHECK(ParseAspectRatio("auto") == AspectRatio::kAuto);
  CHECK(ParseAspectRatio("Auto") == AspectRatio::k16x9);
  for (const AspectRatioInfo& info : kAspectRatios) {
    CHECK(ParseAspectRatio(info.key) == info.aspect);
  }
}

void TestLaunchChoices() {
  const std::string_view labels[] = {"16:9 Original", "16:10", "21:9 Ultrawide", "32:9 Super Ultrawide",
                                     "4:3",           "5:4",   "Auto (match display)"};
  static_assert(sizeof(kAspectRatios) / sizeof(kAspectRatios[0]) == std::size(labels));
  for (size_t i = 0; i < std::size(labels); ++i) {
    CHECK(std::string_view(kAspectRatios[i].label) == labels[i]);
  }
  CHECK(kAspectRatios[0].aspect == AspectRatio::k16x9);
}

void TestSixteenNineOriginalIsNoOp() {
  CHECK(!PinnedVideoMode(AspectRatio::k16x9));
  CHECK(!CameraAspectOverride(AspectRatio::k16x9));
  CHECK(Same(RenderPicture(AspectRatio::k16x9), {1280, 720}));
  CHECK(IsOriginalPicture(AspectRatio::k16x9));
  // The shape passed for Auto never reaches a fixed format.
  CHECK(!CameraAspectOverride(AspectRatio::k16x9, {3440, 1440}));
  CHECK(CanvasWidth(AspectRatio::k21x9, {1920, 1080}) == 1680);
}

void TestRenderPictures() {
  CHECK(CanvasWidth(AspectRatio::k16x10) == 1152);
  CHECK(CanvasWidth(AspectRatio::k21x9) == 1680);
  CHECK(CanvasWidth(AspectRatio::k32x9) == 2560);
  CHECK(CanvasWidth(AspectRatio::k4x3) == 960);
  CHECK(CanvasWidth(AspectRatio::k5x4) == 896);
  for (const AspectRatioInfo& info : kAspectRatios) {
    CHECK(CanvasWidth(info.aspect) % kCanvasWidthStep == 0);
  }

  CHECK(Same(RenderPicture(AspectRatio::k21x9), {1680, 720}));
  CHECK(Same(Scaled(RenderPicture(AspectRatio::k21x9), 2), {3360, 1440}));
  CHECK(Same(Scaled(RenderPicture(AspectRatio::k21x9), 3), {5040, 2160}));
  CHECK(Same(Scaled(RenderPicture(AspectRatio::k21x9), 4), {6720, 2880}));
  CHECK(Same(Scaled(RenderPicture(AspectRatio::k16x10), 2), {2304, 1440}));
  CHECK(Same(RenderPicture(AspectRatio::k32x9), {2560, 720}));
}

// A fixed format's picture comes from the format alone, whatever the window size.
void TestPictureIgnoresWindowSize() {
  for (const AspectWindowSize& size : kWindowSizes) {
    if (size.aspect == AspectRatio::k21x9) {
      CHECK(Same(*PinnedVideoMode(size.aspect, {size.width, size.height}), {1680, 720}));
    }
  }
}

void TestCameraAspects() {
  CHECK(*CameraAspectOverride(AspectRatio::k16x10) == 16.0 / 10.0);
  CHECK(*CameraAspectOverride(AspectRatio::k21x9) == 21.0 / 9.0);
  CHECK(*CameraAspectOverride(AspectRatio::k32x9) == 32.0 / 9.0);
  CHECK(*CameraAspectOverride(AspectRatio::k4x3) == 4.0 / 3.0);
  CHECK(std::abs(*CameraAspectOverride(AspectRatio::k5x4) - 5.0 / 4.0) < 0.01);
}

// Hor+: the vertical field of view stays, the horizontal one widens with the shape.
void TestHorPlus() {
  const double vertical = 60.0 * 3.14159265358979323846 / 180.0;
  const double original = *HorizontalFovFromVertical(vertical, 16.0 / 9.0);
  const double ultrawide = *HorizontalFovFromVertical(vertical, *CameraAspectOverride(AspectRatio::k21x9));
  const double super = *HorizontalFovFromVertical(vertical, *CameraAspectOverride(AspectRatio::k32x9));
  const double narrow = *HorizontalFovFromVertical(vertical, *CameraAspectOverride(AspectRatio::k4x3));
  CHECK(narrow < original && original < ultrawide && ultrawide < super);
  // tan(h/2) / tan(v/2) is the aspect: the vertical extent is the same at every format.
  CHECK(std::abs(std::tan(ultrawide / 2) / std::tan(vertical / 2) - 21.0 / 9.0) < 1e-9);
  CHECK(!HorizontalFovFromVertical(0.0, 16.0 / 9.0));
}

void TestWindowSizeList() {
  int sixteen_nine = 0;
  for (const AspectWindowSize& size : kWindowSizes) {
    CHECK(WindowInAspectFamily({size.width, size.height}, size.aspect));
    CHECK(size.aspect != AspectRatio::kAuto);
    sixteen_nine += size.aspect == AspectRatio::k16x9;
  }
  CHECK(sixteen_nine == 5);
  for (const AspectRatioInfo& info : kAspectRatios) {
    if (info.aspect == AspectRatio::kAuto) {
      continue;
    }
    CHECK(WindowInAspectFamily(info.default_window, info.aspect));
    int listed = 0;
    for (const AspectWindowSize& size : kWindowSizes) {
      listed += size.aspect == info.aspect;
    }
    CHECK(listed >= 1);
  }
  const WindowSize standard[] = {{1280, 720},  {1600, 900},  {1920, 1080}, {2560, 1440}, {3840, 2160},
                                 {1280, 800},  {1920, 1200}, {2560, 1080}, {3440, 1440}, {5120, 1440}};
  for (const WindowSize size : standard) {
    bool found = false;
    for (const AspectWindowSize& listed : kWindowSizes) {
      found |= listed.width == size.width && listed.height == size.height;
    }
    CHECK(found);
  }
  // Ultrawide monitors are sold as 21:9 and 32:9 but are not exactly that shape.
  CHECK(!WindowMatchesAspect({3440, 1440}, AspectRatio::k21x9));
  CHECK(!WindowMatchesAspect({2560, 1080}, AspectRatio::k21x9));
  CHECK(WindowInAspectFamily({3440, 1440}, AspectRatio::k21x9));
  CHECK(WindowInAspectFamily({5120, 1440}, AspectRatio::k32x9));
  CHECK(!WindowInAspectFamily({3440, 1440}, AspectRatio::k16x9));
  CHECK(!WindowMatchesAspect({1280, 720}, AspectRatio::k21x9));
  CHECK(!WindowMatchesAspect({0, 720}, AspectRatio::k16x9));
  CHECK(!WindowMatchesAspect({1280, 720}, AspectRatio::kAuto));
}

void TestWindowSizeForAspect() {
  const auto anyFits = [](WindowSize) { return true; };
  CHECK(Same(WindowSizeForAspect(AspectRatio::k21x9, {2560, 1080}, anyFits), {2560, 1080}));
  CHECK(Same(WindowSizeForAspect(AspectRatio::k21x9, {3440, 1440}, anyFits), {3440, 1440}));
  CHECK(Same(WindowSizeForAspect(AspectRatio::k16x9, {1600, 900}, anyFits), {1600, 900}));
  CHECK(Same(WindowSizeForAspect(AspectRatio::k21x9, {1280, 720}, anyFits), {2560, 1080}));
  CHECK(Same(WindowSizeForAspect(AspectRatio::k16x10, {1920, 1080}, anyFits), {1280, 800}));
  CHECK(Same(WindowSizeForAspect(AspectRatio::k32x9, {1280, 720}, anyFits), {3840, 1080}));
  CHECK(Same(WindowSizeForAspect(AspectRatio::k4x3, {1280, 720}, anyFits), {1024, 768}));
  CHECK(Same(WindowSizeForAspect(AspectRatio::k5x4, {1280, 720}, anyFits), {1280, 1024}));
  CHECK(Same(WindowSizeForAspect(AspectRatio::kAuto, {3440, 1440}, anyFits), {3440, 1440}));
  CHECK(Same(WindowSizeForAspect(AspectRatio::kAuto, {0, 0}, anyFits), {1280, 720}));

  // A 1920x1080 display: a 1920x1040 work area under a 16x39 frame.
  const auto fitsFullHd = [](WindowSize size) { return size.width + 16 <= 1920 && size.height + 39 <= 1040; };
  CHECK(Same(WindowSizeForAspect(AspectRatio::k21x9, {1280, 720}, fitsFullHd), {1680, 720}));
  CHECK(Same(WindowSizeForAspect(AspectRatio::k16x9, {2560, 1440}, fitsFullHd), {2560, 1440}));
  CHECK(Same(WindowSizeForAspect(AspectRatio::k16x10, {1280, 720}, fitsFullHd), {1280, 800}));

  const auto nothingFits = [](WindowSize) { return false; };
  CHECK(Same(WindowSizeForAspect(AspectRatio::k21x9, {1280, 720}, nothingFits), {2560, 1080}));
}

void TestAutoAspect() {
  // 16:9 displays, and shapes within 1% of it, keep the original picture and camera.
  for (const WindowSize shape : {WindowSize{1920, 1080}, WindowSize{2560, 1440}, WindowSize{3840, 2160},
                                 WindowSize{1366, 768}, WindowSize{1280, 720}}) {
    CHECK(AutoCanvasWidth(shape) == 1280);
    CHECK(IsOriginalPicture(AspectRatio::kAuto, shape));
    CHECK(!CameraAspectOverride(AspectRatio::kAuto, shape));
    CHECK(Same(*PinnedVideoMode(AspectRatio::kAuto, shape), {1280, 720}));
  }
  CHECK(AutoCanvasWidth({}) == 1280);
  CHECK(AutoCanvasWidth({0, 1080}) == 1280);

  // The display's own shape, not the nearest named format.
  CHECK(AutoCanvasWidth({3440, 1440}) == 1728);
  CHECK(AutoCanvasWidth({2560, 1080}) == 1712);
  CHECK(AutoCanvasWidth({5120, 1440}) == CanvasWidth(AspectRatio::k32x9));
  CHECK(AutoCanvasWidth({1920, 1200}) == CanvasWidth(AspectRatio::k16x10));
  CHECK(AutoCanvasWidth({1024, 768}) == CanvasWidth(AspectRatio::k4x3));
  CHECK(AutoCanvasWidth({1280, 1024}) == CanvasWidth(AspectRatio::k5x4));
  CHECK(AutoCanvasWidth({7680, 1080}) == CanvasWidth(AspectRatio::k32x9));
  CHECK(AutoCanvasWidth({1080, 1920}) == CanvasWidth(AspectRatio::k5x4));
  for (const WindowSize shape : {WindowSize{3440, 1440}, WindowSize{2560, 1080}, WindowSize{1680, 1050}}) {
    CHECK(AutoCanvasWidth(shape) % kCanvasWidthStep == 0);
    const double camera = *CameraAspectOverride(AspectRatio::kAuto, shape);
    const double display = double(shape.width) / shape.height;
    CHECK(std::abs(camera - display) / display < 0.01);
  }

  // Borderless fullscreen follows the monitor, windowed the client area.
  CHECK(Same(AutoAspectShape(true, {3440, 1440}, {1280, 720}), {3440, 1440}));
  CHECK(Same(AutoAspectShape(false, {3440, 1440}, {1280, 720}), {1280, 720}));
  CHECK(Same(AutoAspectShape(true, {}, {1600, 900}), {1600, 900}));
}

// The presenter fits the canvas whole: Auto fills a 3440x1440 display to within a few lines, 21:9 leaves side bars,
// and neither is stretched.
void TestNoStretch() {
  const FitRect fixed = AspectFit(3440, 1440, float(CanvasWidth(AspectRatio::k21x9)), 720);
  CHECK(fixed.width < 3440 && std::abs(fixed.height - 1440) < 0.5f);
  CHECK(std::abs(fixed.width / fixed.height - 1680.0f / 720.0f) < 1e-4f);
  const float auto_width = float(AutoCanvasWidth({3440, 1440}));
  const FitRect matched = AspectFit(3440, 1440, auto_width, 720);
  CHECK(std::abs(matched.width - 3440) < 0.5f && 1440 - matched.height < 8.0f);
  CHECK(std::abs(matched.width / matched.height - auto_width / 720.0f) < 1e-4f);
}

}  // namespace

int main() {
  TestDefaultAndParsing();
  TestLaunchChoices();
  TestSixteenNineOriginalIsNoOp();
  TestRenderPictures();
  TestPictureIgnoresWindowSize();
  TestCameraAspects();
  TestHorPlus();
  TestWindowSizeList();
  TestWindowSizeForAspect();
  TestAutoAspect();
  TestNoStretch();
  return check::Finish("aspect_ratio_tests");
}

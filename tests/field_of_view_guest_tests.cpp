// Runs the game's own camera functions (tests/guest/fov_*.guest) through the production Field of View hooks: the
// frustum and projection builders, the renderer's view copy and builder, the visibility test and the marker projection.
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <span>
#include <vector>

#include "check.h"
#include "field_of_view.h"
#include "guest/guest_world.h"

using namespace crackdown;
using namespace guest_test;

namespace {

const GuestLayout& kLayout = kTitleUpdate6 ? kLayoutTitleUpdate6 : kLayoutBase;

struct ImageWord {
  uint32_t address;
  uint32_t bits;
};

constexpr ImageWord kBaseImage[] = {
    {0x820722DCu, 0x00000000u}, {0x8207047Cu, 0x3F000000u}, {0x8206F070u, 0x3C8EFA35u}, {0x820708BCu, 0x3F400000u},
    {0x82072F40u, 0x40000000u}, {0x820722CCu, 0x3F800000u}, {0x82BAE5DCu, 0x3F800000u}, {0x820ED468u, 0xBF000000u},
    {0x82BAE5D8u, 0x00000000u}, {0x82070428u, 0x38D1B717u}, {0x82070DE0u, 0x44A00000u}, {0x82070DE4u, 0x44340000u},
};
constexpr ImageWord kTitleUpdate6Image[] = {
    {0x820725DCu, 0x00000000u}, {0x82070594u, 0x3F000000u}, {0x8206F098u, 0x3C8EFA35u}, {0x820709D4u, 0x3F400000u},
    {0x82073310u, 0x40000000u}, {0x82070F68u, 0x3F800000u}, {0x82C3EECCu, 0x3F800000u}, {0x820F7DF0u, 0xBF000000u},
    {0x82C3EEC8u, 0x00000000u}, {0x82070530u, 0x38D1B717u}, {0x82070F04u, 0x44A00000u}, {0x82070F08u, 0x44340000u},
};
constexpr uint32_t kViewRecordIndex = kTitleUpdate6 ? 0x82E79B64u : 0x82DE2708u;
constexpr uint32_t kRenderRecordIndex = kTitleUpdate6 ? 0x82C39738u : 0x82BA9060u;

// Fields next to the layout's: the camera's activity and its clip distances follow the angle in both builds.
const uint32_t kActivity = kLayout.camera_fov - 20;
const uint32_t kNear = kLayout.camera_fov + 48;
const uint32_t kFar = kLayout.camera_fov + 52;
constexpr uint32_t kRenderedPose = 272;
constexpr uint32_t kPoseGetter = 0x82001000;
constexpr uint32_t kDrawnWidth = 92;
constexpr uint32_t kDrawnHeight = 96;

constexpr float kWide = 16.0f / 9.0f;
constexpr uint32_t kNormal = 0;

double g_scale = 1.0;

struct World {
  uint8_t* base = nullptr;
  uint32_t camera = 0;
  uint32_t pose = 0;
  uint32_t record = 0;
  uint32_t view = 0;
  uint32_t scratch = 0;
  uint32_t manager = 0;

  void Store(uint32_t address, uint32_t value) const { guest::Store32(base, address, value); }
  void StoreF(uint32_t address, float value) const { guest::StoreFloat(base, address, value); }
  float LoadF(uint32_t address) const { return guest::LoadFloat(base, address); }
  std::vector<uint8_t> Bytes(uint32_t address, size_t size) const { return {base + address, base + address + size}; }
};

World g;

void Reset(float aspect = kWide, float degrees = 70.0f, float zoom = 1.0f, uint32_t state = kNormal, bool coop = false) {
  std::memset(g.base + kHeap, 0, kHeapBytes);
  for (const ImageWord& w : kTitleUpdate6 ? std::span<const ImageWord>(kTitleUpdate6Image)
                                         : std::span<const ImageWord>(kBaseImage)) {
    g.Store(w.address, w.bits);
  }
  g.StoreF(kLayout.camera_aspect, aspect);
  g.Store(kLayout.coop_session, coop ? 0x40700000u : 0u);
  g.Store(kViewRecordIndex, 1);
  g.Store(kRenderRecordIndex, 1);

  g.camera = kHeap + 0x1000;
  g.pose = kHeap + 0x4000;
  g.record = kHeap + 0x5000;
  g.view = kHeap + 0x6000;
  g.scratch = kHeap + 0x7000;
  g.manager = kHeap + 0x8000;
  const uint32_t vtable = kHeap + 0x9000;
  g.Store(vtable + 160, kPoseGetter);
  g.Store(vtable + 336, kPoseGetter);
  g.Store(g.camera, vtable);
  g.Store(g.record, g.camera);
  g.Store(kLayout.camera_manager, g.manager);
  g.Store(g.manager + fov::kDrawnCamera, g.camera);
  for (const uint32_t pose : {g.pose, g.camera + kRenderedPose}) {
    for (uint32_t i = 0; i < 4; ++i) g.StoreF(pose + i * 20, 1.0f);
  }
  g.StoreF(g.camera + kNear, 0.25f);
  g.StoreF(g.camera + kFar, 4000.0f);
  g.Store(g.camera + kActivity, 3);
  g.Store(g.camera + kLayout.camera_state, state);
  g.StoreF(g.camera + kLayout.camera_fov, degrees);
  g.StoreF(g.camera + kLayout.camera_zoom, zoom);
}

void Simulate() {
  PPCContext frustum = Registers(g.camera);
  camera_frustum(frustum, g.base);
  PPCContext projection = Registers(g.camera);
  camera_projection(projection, g.base);
}

struct Drawn {
  double width = 0.0;   // half width of the picture at distance 1
  double height = 0.0;
};

Drawn Draw() {
  PPCContext copy = Registers(g.record);
  camera_view(copy, g.base);
  PPCContext build = Registers(g.record, g.view, g.scratch + 0x100);
  render_view(build, g.base);
  return {g.LoadF(g.view + kDrawnWidth), g.LoadF(g.view + kDrawnHeight)};
}

struct Frame {
  double x = 0.0;
  double y = 0.0;
};

Frame Project(float x, float y, float z) {
  g.StoreF(g.scratch, x);
  g.StoreF(g.scratch + 4, y);
  g.StoreF(g.scratch + 8, z);
  g.StoreF(g.scratch + 12, 1.0f);
  PPCContext ctx = Registers(g.camera, g.scratch + 0x20, g.scratch);
  world_to_frame(ctx, g.base);
  return {g.LoadF(g.scratch + 0x20), g.LoadF(g.scratch + 0x24)};
}

bool Visible(float x, float y, float z) {
  g.StoreF(g.scratch + 0x40, x);
  g.StoreF(g.scratch + 0x44, y);
  g.StoreF(g.scratch + 0x48, z);
  g.StoreF(g.scratch + 0x50, z * 0.0005f);
  PPCContext ctx = Registers(g.camera, g.scratch + 0x40);
  sphere_visible(ctx, g.base);
  return ctx.r3.u32 != 0;
}

bool Near(double a, double b, double tolerance = 1e-4) { return std::abs(a - b) <= tolerance * std::max(1.0, std::abs(b)); }

// The whole camera, the renderer's record and its view after one frame.
std::vector<uint8_t> FrameBytes(bool hooked) {
  if (hooked) {
    Simulate();
    Draw();
  } else {
    PPCContext frustum = Registers(g.camera), projection = Registers(g.camera), copy = Registers(g.record);
    camera_frustum_original(frustum, g.base);
    camera_projection_original(projection, g.base);
    camera_view_original(copy, g.base);
    PPCContext build = Registers(g.record, g.view, g.scratch + 0x100);
    render_view(build, g.base);
  }
  std::vector<uint8_t> bytes = g.Bytes(g.camera, kLayout.camera_bytes);
  for (const uint32_t block : {g.record, g.view}) {
    const std::vector<uint8_t> more = g.Bytes(block, 0x200);
    bytes.insert(bytes.end(), more.begin(), more.end());
  }
  return bytes;
}

bool SameAsTheGame(float degrees, float zoom, uint32_t state, double scale, bool coop = false) {
  g_scale = scale;
  Reset(kWide, degrees, zoom, state, coop);
  const std::vector<uint8_t> hooked = FrameBytes(true);
  Reset(kWide, degrees, zoom, state, coop);
  return hooked == FrameBytes(false);
}

void TestTheGamesOwnAngle() {
  std::printf("70 degrees span a 4:3 picture: the view keeps that height and 16:9 adds the sides\n");
  g_scale = 1.0;
  for (const float aspect : {4.0f / 3.0f, 1.6f, kWide, 64.0f / 27.0f, 32.0f / 9.0f}) {
    Reset(aspect);
    const Drawn drawn = Draw();
    CHECK(Near(drawn.height, fov::HalfTangent(70.0) * 0.75));
    CHECK(Near(drawn.width, fov::HalfTangent(70.0) * 0.75 * aspect));
  }
}

void TestDefaultIsTheGame() {
  std::printf("the default leaves the camera, the view record and the drawn view byte for byte the game's\n");
  CHECK(fov::ScaleFor(fov::kOriginalDegrees) == 1.0);
  for (const float degrees : {22.5f, 61.0f, 70.0f, 83.7f, 130.0f}) {
    for (const float zoom : {0.1f, 0.65f, 1.0f, 1.2f}) {
      CHECK(SameAsTheGame(degrees, zoom, kNormal, 1.0));
    }
  }
  CHECK(!SameAsTheGame(70.0f, 1.0f, kNormal, fov::ScaleFor(71)));
}

void TestOnlyPlayerViewsChange() {
  std::printf("scripted, cinematic, front-end and debug cameras keep the original framing at every setting\n");
  uint32_t changed = 0;
  for (uint32_t state = 0; state < 25; ++state) {
    const bool player = state <= 11 || state == 19 || state >= 22;
    for (const int degrees : {fov::kMinDegrees, fov::kMaxDegrees}) {
      const bool same = SameAsTheGame(70.0f, 1.0f, state, fov::ScaleFor(degrees));
      CHECK(same == !player);
      changed += !same;
    }
  }
  CHECK(changed == 32);
  CHECK(SameAsTheGame(70.0f, 1.0f, 0xFFFFFFFFu, fov::ScaleFor(110)));
}

void TestProportionsAndAspect() {
  std::printf("both axes grow by the same factor at every aspect ratio, so Hor+ is applied once\n");
  for (const float aspect : {4.0f / 3.0f, 1.6f, kWide, 64.0f / 27.0f, 32.0f / 9.0f}) {
    g_scale = 1.0;
    Reset(aspect);
    const Drawn original = Draw();
    double last = 0.0;
    for (int degrees = fov::kMinDegrees; degrees <= fov::kMaxDegrees; ++degrees) {
      g_scale = fov::ScaleFor(degrees);
      Reset(aspect);
      const Drawn drawn = Draw();
      CHECK(Near(drawn.width / drawn.height, aspect));
      CHECK(Near(drawn.width / original.width, drawn.height / original.height));
      CHECK(Near(drawn.height, fov::HalfTangent(degrees) * 0.75));
      CHECK(drawn.width > last);
      last = drawn.width;
    }
  }
}

void TestZoomKeepsItsMagnification() {
  std::printf("aim, sniper and vehicle angles magnify the scene as much as the game does\n");
  struct Shot {
    float degrees, zoom;
    uint32_t state;
  };
  const Shot shots[] = {{70.0f, 0.65f, 4}, {70.0f, 0.3f, 10}, {70.0f, 0.05f, 10}, {61.0f, 1.0f, 6}, {78.0f, 1.1f, 11}};
  for (const Shot& shot : shots) {
    g_scale = 1.0;
    Reset();
    const double normal = Draw().width;
    Reset(kWide, shot.degrees, shot.zoom, shot.state);
    const double magnification = normal / Draw().width;
    for (const int degrees : {60, 85, 110}) {
      g_scale = fov::ScaleFor(degrees);
      Reset();
      const double wide = Draw().width;
      Reset(kWide, shot.degrees, shot.zoom, shot.state);
      CHECK(Near(wide / Draw().width, magnification, 1e-3));
    }
  }
}

void TestNothingAccumulates() {
  std::printf("2000 frames at a wide setting leave the game's angle and zoom untouched and the view constant\n");
  g_scale = fov::ScaleFor(110);
  Reset(kWide, 70.0f, 0.85f);
  Simulate();
  const Drawn first = Draw();
  const std::vector<uint8_t> camera = g.Bytes(g.camera, kLayout.camera_bytes);
  for (int frame = 0; frame < 2000; ++frame) {
    Simulate();
    const Drawn drawn = Draw();
    CHECK(drawn.width == first.width && drawn.height == first.height);
  }
  CHECK(g.Bytes(g.camera, kLayout.camera_bytes) == camera);
  CHECK(g.LoadF(g.camera + kLayout.camera_fov) == 70.0f && g.LoadF(g.camera + kLayout.camera_zoom) == 0.85f);

  // A camera left modified would widen again on the next frame.
  g.StoreF(g.camera + kLayout.camera_fov, fov::ScaledDegrees(70.0f, g_scale));
  CHECK(Draw().width > first.width * 1.2);
}

// Points around the edge of the drawn picture at distance `depth`, `inside` times the half size away from the centre.
std::vector<std::array<float, 3>> Ring(const Drawn& drawn, double inside, double depth) {
  std::vector<std::array<float, 3>> points;
  for (const int x : {-1, 0, 1}) {
    for (const int y : {-1, 0, 1}) {
      if (x || y) {
        points.push_back({float(x * drawn.width * inside * depth), float(y * drawn.height * inside * depth), float(depth)});
      }
    }
  }
  return points;
}

void TestVisibilityMatchesThePicture() {
  std::printf("the visibility frustum, the projection and the drawn view share their edges\n");
  for (const float aspect : {4.0f / 3.0f, kWide, 32.0f / 9.0f}) {
    for (const int degrees : {60, 70, 90, 110}) {
      for (const float zoom : {1.0f, 0.4f}) {
        g_scale = fov::ScaleFor(degrees);
        Reset(aspect, 70.0f, zoom);
        Simulate();
        const Drawn drawn = Draw();
        for (const double depth : {2.0, 60.0, 900.0}) {
          for (const auto& [x, y, z] : Ring(drawn, 0.98, depth)) {
            const Frame frame = Project(x, y, z);
            CHECK(Visible(x, y, z));
            CHECK(frame.x > 0.0 && frame.x < 1280.0 && frame.y > 0.0 && frame.y < 720.0);
          }
          for (const auto& [x, y, z] : Ring(drawn, 1.02, depth)) {
            const Frame frame = Project(x, y, z);
            CHECK(!Visible(x, y, z));
            CHECK(frame.x < 0.0 || frame.x > 1280.0 || frame.y < 0.0 || frame.y > 720.0);
          }
        }
      }
    }
  }

  // Widening the picture alone would hide what its edges show.
  g_scale = fov::ScaleFor(110);
  Reset();
  const Drawn wide = Draw();
  g_scale = 1.0;
  Simulate();
  for (const auto& [x, y, z] : Ring(wide, 0.98, 60.0)) CHECK(!Visible(x, y, z));
}

void TestTheAimPointStaysCentred() {
  std::printf("what the camera points at projects to the middle of the frame at every setting\n");
  for (int degrees = fov::kMinDegrees; degrees <= fov::kMaxDegrees; degrees += 5) {
    g_scale = fov::ScaleFor(degrees);
    Reset(kWide, 70.0f, 0.65f, 4);
    Simulate();
    const Frame frame = Project(0.0f, 0.0f, 35.0f);
    CHECK(Near(frame.x, 640.0) && Near(frame.y, 360.0));
  }
}

void TestInvalidAngles() {
  std::printf("angles no projection can use pass through to the game unchanged\n");
  constexpr float kNan = std::numeric_limits<float>::quiet_NaN();
  constexpr float kInfinity = std::numeric_limits<float>::infinity();
  for (const float degrees : {kNan, kInfinity, -kInfinity, 0.0f, -30.0f, 180.0f, 400.0f}) {
    CHECK(SameAsTheGame(degrees, 1.0f, kNormal, fov::ScaleFor(110)));
  }
  g_scale = fov::ScaleFor(110);
  for (const float degrees : {0.01f, 130.0f, 165.0f, 169.9f}) {
    Reset(kWide, degrees);
    Simulate();
    const Drawn drawn = Draw();
    CHECK(std::isfinite(drawn.width) && drawn.width > 0.0 && drawn.height > 0.0);
  }
  g.Store(g.record, 0);
  PPCContext empty = Registers(g.record);
  camera_view(empty, g.base);
}

void TestCoopSimulatesTheOriginalCamera() {
  std::printf("co-op peers with different settings simulate the same camera and only draw another view\n");
  std::vector<uint8_t> cameras[3];
  double widths[3] = {};
  const int settings[3] = {60, 70, 110};
  for (int i = 0; i < 3; ++i) {
    g_scale = fov::ScaleFor(settings[i]);
    Reset(kWide, 70.0f, 0.9f, kNormal, true);
    Simulate();
    widths[i] = Draw().width;
    cameras[i] = g.Bytes(g.camera, kLayout.camera_bytes);
  }
  CHECK(cameras[0] == cameras[1] && cameras[1] == cameras[2]);
  CHECK(widths[0] < widths[1] && widths[1] < widths[2]);

  g_scale = fov::ScaleFor(110);
  Reset(kWide, 70.0f, 0.9f, kNormal, false);
  Simulate();
  CHECK(g.Bytes(g.camera, kLayout.camera_bytes) != cameras[1]);
}

void TestCoopSimulatesTheOriginalAspect() {
  std::printf("co-op peers with different aspect ratios simulate the same camera and only draw another picture\n");
  g_scale = 1.0;
  std::vector<uint8_t> original;
  for (const float aspect : {kWide, 5.0f / 4.0f, 4.0f / 3.0f, 1.6f, 64.0f / 27.0f, 32.0f / 9.0f}) {
    Reset(aspect, 70.0f, 0.9f, kNormal, true);
    Simulate();
    const std::vector<uint8_t> camera = g.Bytes(g.camera, kLayout.camera_bytes);
    if (original.empty()) original = camera;
    CHECK(camera == original);
    const Drawn drawn = Draw();
    CHECK(Near(drawn.width / drawn.height, aspect));

    Reset(aspect, 70.0f, 0.9f);
    Simulate();
    CHECK((g.Bytes(g.camera, kLayout.camera_bytes) == original) == (aspect == kWide));
  }
}

void TestCoopMarkersFollowTheDrawnAspect() {
  std::printf("co-op markers land on the drawn position of their object at every aspect ratio\n");
  for (const float aspect : {4.0f / 3.0f, kWide, 64.0f / 27.0f, 32.0f / 9.0f}) {
    for (const int degrees : {70, 110}) {
      g_scale = fov::ScaleFor(degrees);
      Reset(aspect);
      Simulate();
      const Frame drawn = Project(4.0f, 1.5f, 10.0f);
      CHECK(fov::MarkerAspectScale(g.base, kLayout, aspect) == 1.0);

      Reset(aspect, 70.0f, 1.0f, kNormal, true);
      Simulate();
      const Frame marker = Project(4.0f, 1.5f, 10.0f);
      const double scale = fov::MarkerScale(g.base, kLayout, g_scale);
      const double across = scale * fov::MarkerAspectScale(g.base, kLayout, aspect);
      CHECK(std::abs(fov::RescaledPosition(marker.x, 640.0, across) - drawn.x) < 0.05);
      CHECK(std::abs(fov::RescaledPosition(marker.y, 360.0, scale) - drawn.y) < 0.05);
    }
  }
}

void TestCoopMarkersFollowTheDrawnView() {
  std::printf("co-op markers land on the drawn position of their object\n");
  const std::array<float, 3> points[] = {{4.0f, 1.5f, 10.0f}, {-60.0f, -8.0f, 90.0f}, {0.0f, 0.0f, 20.0f}};
  for (const int degrees : {60, 110}) {
    g_scale = fov::ScaleFor(degrees);
    for (const auto& [x, y, z] : points) {
      Reset();
      Simulate();
      const Frame drawn = Project(x, y, z);
      CHECK(fov::MarkerScale(g.base, kLayout, g_scale) == 1.0);

      Reset(kWide, 70.0f, 1.0f, kNormal, true);
      Simulate();
      const Frame marker = Project(x, y, z);
      const double scale = fov::MarkerScale(g.base, kLayout, g_scale);
      CHECK(scale == g_scale);
      CHECK(std::abs(fov::RescaledPosition(marker.x, 640.0, scale) - drawn.x) < 0.05);
      CHECK(std::abs(fov::RescaledPosition(marker.y, 360.0, scale) - drawn.y) < 0.05);
      CHECK(x == 0.0f || std::abs(marker.x - drawn.x) > 20.0);
    }
  }
  Reset(kWide, 70.0f, 1.0f, 21, true);
  CHECK(fov::MarkerScale(g.base, kLayout, g_scale) == 1.0);
  g.Store(kLayout.camera_manager, 0);
  CHECK(fov::MarkerScale(g.base, kLayout, g_scale) == 1.0);
}

}  // namespace

void GuestIndirectCall(PPCContext& ctx, u8*, u32 target) {
  if (target != kPoseGetter || ctx.r3.u32 != g.camera) {
    std::printf("unexpected indirect call to %08X\n", target);
    std::exit(1);
  }
  ctx.r3.u64 = g.pose;
}

void GuestUnexpected(const char* symbol) {
  std::printf("unexpected guest call %s\n", symbol);
  std::exit(1);
}

REX_EXTERN(camera_frustum) {
  fov::SimulatedView(base, kLayout, ctx.r3.u32, g_scale, [&] { camera_frustum_original(ctx, base); });
}
REX_EXTERN(camera_projection) {
  fov::SimulatedView(base, kLayout, ctx.r3.u32, g_scale, [&] { camera_projection_original(ctx, base); });
}
REX_EXTERN(camera_view) {
  fov::DrawnView(base, kLayout, ctx.r3.u32, g_scale, [&] { camera_view_original(ctx, base); });
}
void crackdown_simulated_camera_aspect(PPCRegister& aspect) {
  aspect.f64 = fov::SimulatedAspect(g.base, kLayout, aspect.f64);
}
REX_EXTERN(guest_tan) { ctx.f1.f64 = std::tan(ctx.f1.f64); }

int main() {
  g.base = ReserveGuestMemory();
  if (!g.base) return 1;
  TestTheGamesOwnAngle();
  TestDefaultIsTheGame();
  TestOnlyPlayerViewsChange();
  TestProportionsAndAspect();
  TestZoomKeepsItsMagnification();
  TestNothingAccumulates();
  TestVisibilityMatchesThePicture();
  TestTheAimPointStaysCentred();
  TestInvalidAngles();
  TestCoopSimulatesTheOriginalCamera();
  TestCoopMarkersFollowTheDrawnView();
  TestCoopSimulatesTheOriginalAspect();
  TestCoopMarkersFollowTheDrawnAspect();
  return check::Finish(kTitleUpdate6 ? "field_of_view_guest_tu6_tests" : "field_of_view_guest_base_tests");
}

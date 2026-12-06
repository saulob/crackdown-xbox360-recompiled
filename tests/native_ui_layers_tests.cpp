// The orb dots follow what each presented frame showed of the native minimap and map image, read from the title's own
// draws in their real formats.

#include <bit>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "check.h"
#include "native_ui_layers.h"

using namespace crackdown;
namespace fs = std::filesystem;

namespace {

const fs::path kRepo = fs::path(CRACKDOWN_SRC_DIR) / "..";
constexpr float kCentreX = 211.5f, kCentreY = 577.5f;

bool Near(float a, float b) { return a - b < 1e-3f && b - a < 1e-3f; }

// A HUD batch as the title builds it: x, y, z, ARGB colour, u, v.
std::vector<uint8_t> HudQuad(float left, float top, float right, float bottom, uint8_t alpha) {
  const float corners[4][2] = {{left, top}, {right, top}, {left, bottom}, {right, bottom}};
  std::vector<uint8_t> batch(4 * kHudVertexStride);
  for (int i = 0; i < 4; ++i) {
    uint8_t* vertex = &batch[i * kHudVertexStride];
    StoreBigEndian32(vertex, std::bit_cast<uint32_t>(corners[i][0]));
    StoreBigEndian32(vertex + 4, std::bit_cast<uint32_t>(corners[i][1]));
    StoreBigEndian32(vertex + 8, std::bit_cast<uint32_t>(0.0f));
    StoreBigEndian32(vertex + 12, uint32_t(alpha) << 24 | 0xFFFFFF);
    StoreBigEndian32(vertex + 16, std::bit_cast<uint32_t>(float(i & 1)));
    StoreBigEndian32(vertex + 20, std::bit_cast<uint32_t>(float(i >> 1)));
  }
  return batch;
}

HudBatchBounds Bounds(const std::vector<uint8_t>& batch) {
  return HudBatchBounds::Of(batch.data(), uint32_t(batch.size() / kHudVertexStride));
}

// Draws a HUD batch the way the HUD hook reports it.
void DrawHud(NativeUiFrame& frame, const std::vector<uint8_t>& batch) {
  const HudBatchBounds bounds = Bounds(batch);
  if (bounds.CoversFrame() && batch.size() / kHudVertexStride <= kHudQuadVertices) {
    frame.FullFrameLayer(bounds.opacity);
  } else if (const std::optional<float> opacity = MinimapBatchOpacity(bounds, kCentreX, kCentreY)) {
    frame.MinimapDrawn(*opacity);
  }
}

// The minimap's map texture: scrolled under the circular mask, so its quad holds the centre without being centred.
std::vector<uint8_t> MinimapImage(uint8_t alpha) { return HudQuad(60.0f, 380.0f, 420.0f, 700.0f, alpha); }

void TestMinimapBatchIsRecognised() {
  std::printf("the minimap image batch is the large HUD batch over the minimap centre, read in the HUD vertex format\n");
  const HudBatchBounds image = Bounds(MinimapImage(200));
  CHECK(Near(image.left, 60.0f) && Near(image.bottom, 700.0f) && Near(image.opacity, 200.0f / 255.0f));
  CHECK(MinimapBatchOpacity(image, kCentreX, kCentreY).has_value());
  // Marker icons, counters, a panel elsewhere and a full-screen fade are not the minimap.
  for (const auto& batch : {HudQuad(200, 566, 222, 588, 255), HudQuad(1000, 600, 1240, 700, 255),
                            HudQuad(0, 0, 1280, 720, 255), HudQuad(240, 400, 600, 700, 255)}) {
    CHECK(!MinimapBatchOpacity(Bounds(batch), kCentreX, kCentreY).has_value());
  }
}

void TestMinimapFollowsItsOpacity() {
  std::printf("minimap dots take the native minimap's opacity as it fades, and need it drawn\n");
  NativeUiFrame frame;
  CHECK(frame.Present().Minimap() == 0.0f);
  for (const uint8_t alpha : {0, 30, 128, 255, 90, 0}) {
    DrawHud(frame, HudQuad(200, 566, 222, 588, 255));  // a marker icon alone proves nothing
    DrawHud(frame, MinimapImage(alpha));
    CHECK(Near(frame.Present().Minimap(), alpha / 255.0f));
  }
  DrawHud(frame, HudQuad(1000, 600, 1240, 700, 255));  // other HUD drawn, minimap not
  CHECK(frame.Present().Minimap() == 0.0f);
}

void TestFadeOverTheMinimapAppliesOnce() {
  std::printf("a fade drawn after the minimap dims the dots once; one drawn before it does not\n");
  NativeUiFrame frame;
  DrawHud(frame, MinimapImage(255));
  DrawHud(frame, HudQuad(0, 0, 1280, 720, 204));
  NativeMapVisibility shown = frame.Present();
  CHECK(Near(shown.minimap_opacity, 1.0f) && Near(shown.minimap_cover, 0.8f) && Near(shown.Minimap(), 0.2f));
  // The minimap at half opacity under a half fade: one product, not opacity applied twice.
  DrawHud(frame, MinimapImage(128));
  frame.FullFrameLayer(0.5f);
  CHECK(Near(frame.Present().Minimap(), 128.0f / 255.0f * 0.5f));
  frame.FullFrameLayer(1.0f);
  DrawHud(frame, MinimapImage(255));
  CHECK(Near(frame.Present().Minimap(), 1.0f));
  // Under the opaque loading cover the dots are gone.
  DrawHud(frame, MinimapImage(255));
  frame.FullFrameLayer(1.0f);
  CHECK(frame.Present().Minimap() == 0.0f);
}

void TestMapImageNotItsScene() {
  std::printf("map dots wait for the map image itself, at its XUI opacity (parents included)\n");
  NativeUiFrame frame;
  // The scene, its background panel and the tabs are drawn while the map image is still hidden.
  CHECK(frame.Present().Map() == 0.0f);
  // The colour factor already multiplies the element's opacity by its parents'.
  const float scene = 0.8f, panel = 0.5f, image = 0.75f;
  frame.MapImageDrawn(scene * panel * image);
  CHECK(Near(frame.Present().Map(), 0.3f));
  for (const float opacity : {0.1f, 0.4f, 0.9f, 1.0f}) {
    frame.MapImageDrawn(opacity);
    CHECK(Near(frame.Present().Map(), opacity));
  }
  CHECK(frame.Present().Map() == 0.0f);
}

void TestSupplyPointAndLoading() {
  std::printf("supply point: the menu video behind the map does not hide it; loading and fades after it do\n");
  NativeUiFrame frame;
  frame.FullFrameLayer(1.0f);
  CHECK(frame.Present().Map() == 0.0f);
  frame.FullFrameLayer(1.0f);
  frame.MapImageDrawn(1.0f);
  CHECK(Near(frame.Present().Map(), 1.0f));
  frame.MapImageDrawn(1.0f);
  frame.FullFrameLayer(0.5f);
  frame.FullFrameLayer(0.5f);
  CHECK(Near(frame.Present().Map(), 0.25f));
  frame.FullFrameLayer(1.0f);
  CHECK(frame.Present().Map() == 0.0f);
}

void TestNothingCarriesOver() {
  std::printf("each presented frame stands alone: no stale map, minimap or cover\n");
  NativeUiFrame frame;
  frame.MapImageDrawn(1.0f);
  DrawHud(frame, MinimapImage(255));
  frame.FullFrameLayer(0.5f);
  frame.Present();
  const NativeMapVisibility next = frame.Present();
  CHECK(next.Map() == 0.0f && next.Minimap() == 0.0f && next.map_cover == 0.0f && next.minimap_cover == 0.0f);
  DrawHud(frame, MinimapImage(255));
  CHECK(Near(frame.Present().Minimap(), 1.0f));
}

void TestManyLayers() {
  std::printf("more full-frame layers than the record holds still count the last one\n");
  NativeUiFrame frame;
  frame.MapImageDrawn(1.0f);
  for (int i = 0; i < 40; ++i) {
    frame.FullFrameLayer(0.01f);
  }
  frame.FullFrameLayer(1.0f);
  CHECK(frame.Present().Map() == 0.0f);
}

void TestMapImageIds() {
  std::printf("the map images are recognised by their shipped element ids; scenes, panels and icons are not\n");
  CHECK(IsMapImageId(u"XuiLabel_Graphic_WorldMap") && IsMapImageId(u"XuiScene_Los Muertos Map"));
  for (const char16_t* other : {u"NewMap", u"NewDistrictMap", u"Xui_Map Background", u"map icon", u"agencyIsland",
                                u"XuiLabel_Graphic_WorldMap2", u""}) {
    CHECK(!IsMapImageId(other));
  }
  const fs::path package = kRepo / "game" / "assets" / "XUIFrontEnd" / "Scene.xzp";
  if (!fs::exists(package)) {
    std::printf("  no game assets, the shipped ids are not checked\n");
    return;
  }
  std::ifstream in(package, std::ios::binary);
  const std::string data{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  for (const char16_t* id : {u"XuiLabel_Graphic_WorldMap", u"XuiScene_Los Muertos Map"}) {
    std::string utf16be;
    for (const char16_t* c = id; *c; ++c) {
      utf16be += char(*c >> 8);
      utf16be += char(*c & 0xFF);
    }
    CHECK(data.find(utf16be) != std::string::npos);
  }
}

void TestWiredToTheTitle() {
  std::printf("the overlay draws from the frame latched at each new VdSwap, from the hooks' own evidence\n");
  const std::string orb_map = check::ReadText(kRepo / "src" / "orb_map.cpp");
  CHECK(orb_map.find("now = g_presented = g_native_frame.Present();") != std::string::npos);
  CHECK(orb_map.find("const NativeMapVisibility shown = Presented();") != std::string::npos);
  CHECK(orb_map.find("g_native_frame.MinimapDrawn(*opacity);") != std::string::npos);
  CHECK(orb_map.find("g_native_frame.MapImageDrawn(") != std::string::npos);
  CHECK(orb_map.find("Quiet") == std::string::npos && orb_map.find("kStaleAfter") == std::string::npos);
  const std::string swap = check::ReadText(kRepo / "src" / "frame_rate_swap_hooks.cpp");
  const size_t repeat = swap.find("if (!t_repeat_present) {");
  const size_t latch = swap.find("crackdown::orb_map::NotePresentedFrame();");
  CHECK(repeat != std::string::npos && latch > repeat);
  const std::string render = check::ReadText(kRepo / "src" / "aspect_render.cpp");
  CHECK(render.find("crackdown::orb_map::NoteHudBatch(bounds);") != std::string::npos);
  CHECK(render.find("crackdown::orb_map::NoteFullFrameLayer(bounds.opacity);") != std::string::npos);
  CHECK(render.find("crackdown::orb_map::NoteFullFrameLayer(opacity);") != std::string::npos);
  CHECK(render.find("crackdown::orb_map::NoteFullFrameLayer(1.0f);") != std::string::npos);
}

}  // namespace

int main() {
  TestMinimapBatchIsRecognised();
  TestMinimapFollowsItsOpacity();
  TestFadeOverTheMinimapAppliesOnce();
  TestMapImageNotItsScene();
  TestSupplyPointAndLoading();
  TestNothingCarriesOver();
  TestManyLayers();
  TestMapImageIds();
  TestWiredToTheTitle();
  return check::Finish("native_ui_layers_tests");
}

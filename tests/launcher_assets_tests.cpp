// Launcher header artwork, responsive placement, asset wiring, and CMake/packaging dependency tests.

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "check.h"
#include "launcher_assets.h"
#include "launcher_header_art.h"

namespace {

uint32_t ReadBe32(const uint8_t* p) {
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

struct PngHeaderInfo {
  bool valid = false;
  uint32_t width = 0;
  uint32_t height = 0;
  uint8_t bit_depth = 0;
  uint8_t color_type = 0;
  size_t file_size = 0;
};

PngHeaderInfo ParsePngHeader(const std::filesystem::path& path) {
  PngHeaderInfo info;
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    return info;
  }
  const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  info.file_size = bytes.size();
  if (bytes.size() < 33) {
    return info;
  }
  static constexpr uint8_t kSig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
  for (size_t i = 0; i < 8; ++i) {
    if (bytes[i] != kSig[i]) {
      return info;
    }
  }
  if (bytes[12] != 'I' || bytes[13] != 'H' || bytes[14] != 'D' || bytes[15] != 'R') {
    return info;
  }
  info.width = ReadBe32(bytes.data() + 16);
  info.height = ReadBe32(bytes.data() + 20);
  info.bit_depth = bytes[24];
  info.color_type = bytes[25];
  info.valid = info.width > 0 && info.height > 0;
  return info;
}

void TestInstalledRoot() {
  check::TempDir temp;
  const std::filesystem::path install = temp.path() / "install root";
  const std::filesystem::path art = install / "assets" / "launcher" / "header-art.png";
  const std::filesystem::path heart = install / "assets" / "launcher" / "sponsor-heart.png";
  check::WriteText(art, "header art");
  check::WriteText(heart, "sponsor heart");

  const std::filesystem::path elsewhere = temp.path() / "elsewhere";
  std::filesystem::create_directories(elsewhere);
  const std::filesystem::path before = std::filesystem::current_path();
  std::filesystem::current_path(elsewhere);
  const std::filesystem::path resolved = crackdown::LauncherHeaderArtPath(install);
  const std::filesystem::path resolved_heart = crackdown::LauncherSponsorHeartPath(install);
  std::filesystem::current_path(before);

  CHECK(resolved == art);
  CHECK(resolved.is_absolute());
  CHECK(std::filesystem::exists(resolved));
  CHECK(resolved != elsewhere / "assets" / "launcher" / "header-art.png");
  CHECK(resolved_heart == heart);
  CHECK(std::filesystem::exists(resolved_heart));
}

void TestCanonicalArtworkPng() {
  const std::filesystem::path repo = std::filesystem::path(CRACKDOWN_SRC_DIR).parent_path();
  const std::filesystem::path header_png = repo / "assets" / "launcher" / "header-art.png";
  const std::filesystem::path heart_png = repo / "assets" / "launcher" / "sponsor-heart.png";

  CHECK(std::filesystem::is_regular_file(header_png));
  const PngHeaderInfo hdr = ParsePngHeader(header_png);
  CHECK(hdr.valid);
  CHECK(hdr.width == uint32_t(crackdown::kHeaderArtWidth));
  CHECK(hdr.height == uint32_t(crackdown::kHeaderArtHeight));
  CHECK(hdr.bit_depth == 8);
  CHECK(hdr.color_type == 6);  // 8-bit RGBA
  CHECK(hdr.file_size > 100000);
  const float aspect = float(hdr.width) / float(hdr.height);
  CHECK(std::abs(aspect - crackdown::kHeaderArtAspect) < 0.001f);

  CHECK(std::filesystem::is_regular_file(heart_png));
  const PngHeaderInfo heart = ParsePngHeader(heart_png);
  CHECK(heart.valid);
  CHECK(heart.width == 64 && heart.height == 64);
  CHECK(heart.bit_depth == 8 && heart.color_type == 6);
}

void TestResponsiveHeaderPlacement() {
  struct Case {
    float width;
    float height;
    float dpi_scale;
  };
  const Case cases[] = {
      {900.0f, 560.0f, 1.0f},     // minimum window @ 100%
      {1280.0f, 720.0f, 1.0f},    // default @ 100%
      {1920.0f, 1080.0f, 1.0f},   // maximized 1080p @ 100%
      {2560.0f, 1440.0f, 1.5f},   // 1440p @ 150%
      {1280.0f, 720.0f, 1.5f},    // default @ 150%
      {3840.0f, 2160.0f, 2.25f},  // 4K @ 225%
      {1280.0f, 720.0f, 2.25f},   // default @ 225%
  };

  for (const Case& tc : cases) {
    // Launcher logical header height mirrors trg::layout::HeaderHeight (clamp(h*0.145, 88*s, 140*s)).
    const float s = 1.0f;
    const float header_h = std::clamp(tc.height * 0.145f, 88.0f * s, 140.0f * s);
    const float body_gap = 6.0f * s;
    const float bottom = header_h + body_gap;

    const crackdown::HeaderArtDrawPlan plan =
        crackdown::ComputeHeaderArtDrawPlan(0.0f, 0.0f, tc.width, bottom, tc.height, s, crackdown::kHeaderArtAspect);

    // Right-side anchored and clipped strictly to header region [0..width, 0..bottom].
    CHECK(std::abs(plan.full_rect.max_x - tc.width) < 0.01f);
    CHECK(plan.draw_min_x >= 0.0f);
    CHECK(plan.draw_max_x <= tc.width);
    CHECK(plan.draw_min_y == 0.0f);
    CHECK(plan.draw_max_y == bottom);
    CHECK(plan.draw_max_x > plan.draw_min_x);
    CHECK(plan.draw_max_y > plan.draw_min_y);

    // Never overlaps sidebar, content body (below `bottom`), or footer.
    CHECK(plan.draw_max_y <= header_h + body_gap + 0.01f);

    // Aspect ratio preserved (no stretching).
    const float full_w = plan.full_rect.max_x - plan.full_rect.min_x;
    const float full_h = plan.full_rect.max_y - plan.full_rect.min_y;
    CHECK(full_w > 0.0f && full_h > 0.0f);
    CHECK(std::abs((full_w / full_h) - crackdown::kHeaderArtAspect) < 0.02f);

    // Valid UV bounds.
    CHECK(plan.uv_min_x >= 0.0f && plan.uv_min_x < plan.uv_max_x && plan.uv_max_x <= 1.0f);
    CHECK(plan.uv_min_y >= 0.0f && plan.uv_min_y < plan.uv_max_y && plan.uv_max_y <= 1.0f);

    // Left-side title safe region: opaque city starts well right of the title origin.
    CHECK(crackdown::HeaderArtTextSafeRight(plan) >= 220.0f * s);
  }
}

void TestWiringAndDependencies() {
  const std::filesystem::path src = CRACKDOWN_SRC_DIR;
  const std::filesystem::path repo = src.parent_path();

  const std::string launcher = check::ReadText(src / "launcher.cpp");
  CHECK(launcher.find("LauncherImagePath(rex::filesystem::GetExecutableFolder(), file)") != std::string::npos);
  CHECK(launcher.find("ComputeHeaderArtDrawPlan") != std::string::npos);
  CHECK(launcher.find("header-art.png") != std::string::npos);
  CHECK(launcher.find("sponsor-heart.png") != std::string::npos);
  CHECK(launcher.find("Gemini_Generated_Image") == std::string::npos);

  const std::string app = check::ReadText(src / "crackdown_app.h");
  CHECK(app.find("game_settings_, {nullptr, immediate_drawer(), nullptr}") != std::string::npos);

  const std::string cmake = check::ReadText(repo / "CMakeLists.txt");
  CHECK(cmake.find("crackdown_launcher_assets") != std::string::npos);
  CHECK(cmake.find("header-art.png") != std::string::npos);
  CHECK(cmake.find("sponsor-heart.png") != std::string::npos);
  CHECK(cmake.find("header-art.svg") == std::string::npos);
  CHECK(cmake.find("Gemini_Generated_Image") == std::string::npos);

  const std::string pkg_win = check::ReadText(repo / "tools" / "package-release.ps1");
  CHECK(pkg_win.find("assets\\launcher\\header-art.png") != std::string::npos);
  CHECK(pkg_win.find("assets\\launcher\\sponsor-heart.png") != std::string::npos);
  CHECK(pkg_win.find("Gemini_Generated_Image") == std::string::npos);

  const std::string pkg_linux = check::ReadText(repo / "tools" / "package-linux.sh");
  CHECK(pkg_linux.find("assets/launcher/header-art.png") != std::string::npos);
  CHECK(pkg_linux.find("assets/launcher/sponsor-heart.png") != std::string::npos);
  CHECK(pkg_linux.find("Gemini_Generated_Image") == std::string::npos);
}

}  // namespace

int main() {
  TestInstalledRoot();
  TestCanonicalArtworkPng();
  TestResponsiveHeaderPlacement();
  TestWiringAndDependencies();
  return check::Finish("launcher_assets_tests");
}

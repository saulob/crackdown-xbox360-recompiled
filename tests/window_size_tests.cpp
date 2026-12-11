// Window size units: the setting is the game's client area in physical pixels. Covers the fit rule the launcher lists
// sizes by, the one-time conversion of files written while sizes were logical, and the frame-aware fit at start.

#include <cmath>
#include <filesystem>
#include <string>

#include "check.h"
#include "dpi.h"
#include "settings_file.h"
#include "window_size.h"

using namespace crackdown;

namespace {

const std::string kMarker = "crackdown.window_size_units = \"physical\"";
const std::string kLegacyMarker = "crackdown_window_size_units = \"physical\"";

// A 1920x1080 display at 100%: a 1920x1040 work area, and the frame Windows puts around a decorated window at 96 DPI.
constexpr DpiWindowSize kFullHdWork{1920, 1040};
constexpr DpiWindowSize kFrame100{16, 39};

void TestPhysicalSizeIsTheClientArea() {
  // 1280x720 is a 1280x720 client area: nothing scales it, at any display scaling.
  for (const float scale : {1.0f, 1.25f, 1.5f, 2.25f}) {
    const DpiWindowSize work{int(2560 * scale), int(1400 * scale)};
    CHECK(FitClientToWorkArea({1280, 720}, work, kFrame100) == DpiWindowSize({1280, 720}));
  }
  CHECK(ClientFitsWorkArea({1280, 720}, kFullHdWork, kFrame100));
  CHECK(ClientFitsWorkArea({1600, 900}, kFullHdWork, kFrame100));
  CHECK(!ClientFitsWorkArea({1920, 1080}, kFullHdWork, kFrame100));
  CHECK(!ClientFitsWorkArea({0, 720}, kFullHdWork, kFrame100));
  // The frame counts: a client exactly the work area's size does not fit a decorated window.
  CHECK(!ClientFitsWorkArea({1920, 1040}, kFullHdWork, kFrame100));
  CHECK(ClientFitsWorkArea({1920, 1040}, kFullHdWork, {}));
  // 3440x1440 at 100% fits a 3440x1440 display only without its frame.
  CHECK(!ClientFitsWorkArea({3440, 1440}, {3440, 1400}, kFrame100));
  CHECK(ClientFitsWorkArea({2560, 1080}, {3440, 1400}, kFrame100));
}

// A window too large for the display shrinks by one factor, so it keeps its shape.
void TestFitKeepsShape() {
  const DpiWindowSize fit = FitClientToWorkArea({1920, 1080}, kFullHdWork, kFrame100);
  CHECK(ClientFitsWorkArea(fit, kFullHdWork, kFrame100));
  CHECK(fit.height == 1040 - 39);
  CHECK(std::abs(double(fit.width) / fit.height - 16.0 / 9.0) < 0.01);
  const DpiWindowSize wide = FitClientToWorkArea({5120, 1440}, {2560, 1400}, kFrame100);
  CHECK(wide.width == 2560 - 16);
  CHECK(std::abs(double(wide.width) / wide.height - 32.0 / 9.0) < 0.01);
}

void TestUnitsMigration() {
  // The reported case: 1280x720 chosen at 125% showed 1600x900 on screen, and becomes 1600x900.
  CHECK(MigrateWindowSizeUnits("window_width = 1280\nwindow_height = 720\n", 1.25) ==
        "window_width = 1600\nwindow_height = 900\n" + kMarker + "\n");
  CHECK(MigrateWindowSizeUnits("window_width = 1280\nwindow_height = 720\n", 1.5) ==
        "window_width = 1920\nwindow_height = 1080\n" + kMarker + "\n");
  // At 100% the numbers are already physical; only the marker is added.
  CHECK(MigrateWindowSizeUnits("window_width = 1600\nwindow_height = 900\n", 1.0) ==
        "window_width = 1600\nwindow_height = 900\n" + kMarker + "\n");

  // Once marked, a file is never converted again, so sizes chosen as physical stay physical.
  const std::string once = MigrateWindowSizeUnits("window_width = 1280\nwindow_height = 720\n", 1.5);
  CHECK(MigrateWindowSizeUnits(once, 1.5) == once);
  const std::string marked = "window_width = 1280\n" + kMarker + "\nwindow_height = 720\n";
  CHECK(MigrateWindowSizeUnits(marked, 2.25) == marked);

  // Other settings, comments, zero sizes and the launcher's own placement are not window sizes.
  const std::string other =
      "# Crackdown player settings\ncrackdown_launcher_width = 1280\nwindow_width = 0\nvideo_mode_width = 1280\n"
      "fullscreen = true\n";
  CHECK(MigrateWindowSizeUnits(other, 1.5) == other + kMarker + "\n");
  CHECK(MigrateWindowSizeUnits("window_width = 1280 # mine\n", 2.0) == "window_width = 2560\n" + kMarker + "\n");
  CHECK(MigrateWindowSizeUnits("window_height = abc\n", 2.0) == "window_height = abc\n" + kMarker + "\n");

  // Line endings, a missing last newline, an empty file, and a TOML table that must stay last.
  CHECK(MigrateWindowSizeUnits("window_width = 1280\r\nx = 1\r\n", 1.5) ==
        "window_width = 1920\r\nx = 1\r\n" + kMarker + "\r\n");
  CHECK(MigrateWindowSizeUnits("window_height = 720", 1.5) == "window_height = 1080\n" + kMarker + "\n");
  CHECK(MigrateWindowSizeUnits("", 1.5) == kMarker + "\n");
  const std::string legacy_marked = "window_width = 1280\n" + kLegacyMarker + "\n";
  CHECK(MigrateWindowSizeUnits(legacy_marked, 2.0) == legacy_marked);
  CHECK(MigrateWindowSizeUnits("window_width = 1280\n[ui]\nmonitor = 2\n", 1.5) ==
        "window_width = 1920\n" + kMarker + "\n[ui]\nmonitor = 2\n");
}

// Wayland reports windows and displays in points: Window size stays physical pixels on screen at every scaling, and
// the fit runs in physical pixels before the size is handed to SDL in points.
void TestWaylandPointsConvert() {
  CHECK(WindowUnitsToPhysical({1920, 1050}, 1.0f) == DpiWindowSize({1920, 1050}));
  CHECK(WindowUnitsToPhysical({1920, 1050}, 0.0f) == DpiWindowSize({1920, 1050}));
  CHECK(WindowUnitsToPhysical({1920, 1050}, 2.0f) == DpiWindowSize({3840, 2100}));
  CHECK(WindowUnitsToPhysical({1536, 840}, 1.25f) == DpiWindowSize({1920, 1050}));
  CHECK(PhysicalToWindowUnits({2560, 1440}, 2.0f) == DpiWindowSize({1280, 720}));
  CHECK(PhysicalToWindowUnits({1920, 1080}, 1.5f) == DpiWindowSize({1280, 720}));
  CHECK(PhysicalToWindowUnits({1920, 1080}, 1.0f) == DpiWindowSize({1920, 1080}));
  // A 3840x2160 panel at 200% is a 1920x1080-point display: 2560x1440 fits it, and goes to SDL as 1280x720 points.
  const DpiWindowSize work = WindowUnitsToPhysical({1920, 1050}, 2.0f);
  CHECK(ClientFitsWorkArea({2560, 1440}, work, {0, 80}));
  CHECK(!ClientFitsWorkArea({2560, 1440}, {1920, 1050}, {0, 80}));
  for (const float density : {1.0f, 1.25f, 1.5f, 2.0f, 3.0f}) {
    const DpiWindowSize units = PhysicalToWindowUnits({2560, 1440}, density);
    const DpiWindowSize back = WindowUnitsToPhysical(units, density);
    CHECK(std::abs(back.width - 2560) <= int(density) && std::abs(back.height - 1440) <= int(density));
  }
}

// The player's file is rewritten once, in an isolated folder, with the original kept as a .bak.
void TestFileMigration() {
  check::TempDir dir;
  const std::filesystem::path file = dir.path() / "settings.toml";
  const auto migrate = [](const std::string& text) { return MigrateWindowSizeUnits(text, 1.5); };
  CHECK(!MigratePlayerSettings(file, migrate));

  const std::string original = "window_width = 1280\nwindow_height = 720\ncrackdown_frame_rate = 60\n";
  check::WriteText(file, original);
  CHECK(MigratePlayerSettings(file, migrate));
  CHECK(check::ReadText(file) == "window_width = 1920\nwindow_height = 1080\ncrackdown_frame_rate = 60\n" + kMarker +
                                     "\n");
  CHECK(check::ReadText(dir.path() / "settings.toml.bak") == original);
  CHECK(CheckPlayerSettings(file).state == SettingsFileState::kValid);

  const std::string migrated = check::ReadText(file);
  CHECK(!MigratePlayerSettings(file, migrate));
  CHECK(check::ReadText(file) == migrated);
}

}  // namespace

int main() {
  TestPhysicalSizeIsTheClientArea();
  TestFitKeepsShape();
  TestUnitsMigration();
  TestWaylandPointsConvert();
  TestFileMigration();
  return check::Finish("window_size_tests");
}

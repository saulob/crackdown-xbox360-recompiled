// The Field of View setting outside the game: the angle math, how the choice is stored and restored, and its place in
// the launcher, the settings and both guests' bindings.
#include <cmath>
#include <filesystem>
#include <iterator>
#include <limits>
#include <string>

#include <toml++/toml.hpp>

#include "aspect_ratio.h"
#include "check.h"
#include "field_of_view_math.h"
#include "launcher_l10n.h"
#include "setting_names.h"
#include "settings_file.h"
#include "stored_settings.h"
#include "trg/settings.h"

using namespace crackdown;

// The launcher's file helpers live with its window code; these test paths are plain ASCII.
namespace trg {
FILE* OpenFile(const std::string& path, const char* mode) { return std::fopen(path.c_str(), mode); }
bool RemoveFile(const std::string& path) { return std::remove(path.c_str()) == 0; }
bool MoveFileOver(const std::string& from, const std::string& to) {
  std::error_code error;
  std::filesystem::rename(from, to, error);
  return !error;
}
}  // namespace trg

namespace {

constexpr double kPi = 3.14159265358979323846;

bool Near(double a, double b, double tolerance) { return std::abs(a - b) <= tolerance; }

bool Has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

std::string Source(const char* name) { return check::ReadText(std::filesystem::path(CRACKDOWN_SRC_DIR) / name); }

void TestRange() {
  std::printf("the setting covers 60 to 110 degrees around the original 70\n");
  CHECK(fov::ScaleFor(70) == 1.0);
  CHECK(Near(fov::ScaleFor(60), 0.8245, 1e-3));
  CHECK(Near(fov::ScaleFor(110), 2.0396, 1e-3));
  CHECK(fov::ScaleFor(59) == fov::ScaleFor(60) && fov::ScaleFor(-400) == fov::ScaleFor(60));
  CHECK(fov::ScaleFor(111) == fov::ScaleFor(110) && fov::ScaleFor(9000) == fov::ScaleFor(110));
  for (int degrees = 61; degrees <= 110; ++degrees) {
    CHECK(fov::ScaleFor(degrees) > fov::ScaleFor(degrees - 1));
    CHECK(Near(fov::ScaledDegrees(70.0f, fov::ScaleFor(degrees)), degrees, 1e-4));
  }
}

void TestScreenAngles() {
  std::printf("known angles on a 16:9 and a 21:9 screen\n");
  struct Known {
    int degrees;
    double vertical, wide, ultrawide;
  };
  for (const Known& known : {Known{60, 46.83, 75.18, 91.49}, Known{70, 55.41, 86.07, 102.45},
                             Known{90, 73.74, 106.26, 121.28}, Known{110, 93.93, 124.57, 136.91}}) {
    const double vertical = 2.0 * std::atan(std::tan(double(fov::ScaledDegrees(70.0f, fov::ScaleFor(known.degrees))) *
                                                     kPi / 360.0) * 0.75);
    CHECK(Near(vertical * 180.0 / kPi, known.vertical, 0.02));
    CHECK(Near(*HorizontalFovFromVertical(vertical, 16.0 / 9.0) * 180.0 / kPi, known.wide, 0.02));
    CHECK(Near(*HorizontalFovFromVertical(vertical, 64.0 / 27.0) * 180.0 / kPi, known.ultrawide, 0.35));
  }
}

void TestUnusableValues() {
  std::printf("an angle or a scale no view can use changes nothing\n");
  const double wide = fov::ScaleFor(110);
  constexpr float kInfinity = std::numeric_limits<float>::infinity();
  for (const float degrees : {0.0f, -1.0f, 170.0f, 180.0f, 1e30f, kInfinity, -kInfinity}) {
    CHECK(fov::ScaledDegrees(degrees, wide) == degrees);
  }
  CHECK(std::isnan(fov::ScaledDegrees(std::numeric_limits<float>::quiet_NaN(), wide)));
  for (const double scale : {0.0, -1.0, double(kInfinity), std::numeric_limits<double>::quiet_NaN()}) {
    CHECK(fov::ScaledDegrees(70.0f, scale) == 70.0f);
  }
  CHECK(fov::ScaledDegrees(169.0f, 1000.0) == 170.0f);
  CHECK(!fov::FollowsPlayer(32) && !fov::FollowsPlayer(0xFFFFFFFFu));
}

void TestPersistence() {
  std::printf("the choice is saved under the current name, read back, and absent in older files\n");
  check::TempDir dir;
  const auto file = dir.path() / "settings.toml";
  check::WriteText(file, "crackdown.aspect_ratio = \"21:9\"\n");
  {
    trg::TextFileSettings store(file.string());
    StoredSettingsView view(store);
    CHECK(view.Get(fov::kSetting, "70") == "70");
    view.Set(fov::kSetting, "95");
    CHECK(store.Save());
  }
  const std::string saved = check::ReadText(file);
  CHECK(Has(saved, "crackdown.field_of_view = 95"));
  CHECK(Has(saved, "crackdown.aspect_ratio = \"21:9\""));
  CHECK(!Has(saved, fov::kSetting));
  CHECK(toml::parse(saved)["crackdown"]["field_of_view"].value_exact<int64_t>() == 95);
  {
    trg::TextFileSettings store(file.string());
    StoredSettingsView view(store);
    CHECK(view.Get(fov::kSetting, "70") == "95");
    view.Set(fov::kSetting, "70");
    CHECK(store.Save());
  }
  trg::TextFileSettings store(file.string());
  CHECK(StoredSettingsView(store).Get(fov::kSetting, "0") == "70");
}

void TestSettingsIntegration() {
  std::printf("the setting has one definition, resets with the others and applies on every way into the game\n");
  const std::string header = Source("settings.h");
  CHECK(Has(header, "REX_SETTING(rex::i32, field_of_view, fov::kOriginalDegrees,"));
  CHECK(Has(header, "rex::Range{fov::kMinDegrees, fov::kMaxDegrees}"));
  const std::string settings = Source("settings.cpp");
  const size_t keys = settings.find("kGameSettingKeys = []");
  CHECK(settings.find("fov::kSetting,", keys) < settings.find("return keys;", keys));
  const size_t apply = settings.find("void GameSettings::Apply() const {");
  CHECK(settings.find("ApplyFieldOfView();", apply) < settings.find("\n}\n", apply));
  const std::string app = Source("crackdown_app.h");
  const size_t derived = app.find("void ApplyDerivedSettings() {");
  CHECK(app.find("crackdown::ApplyFieldOfView();", derived) < app.find("ApplyPipelineWorkerLimit();", derived));
}

void TestLauncher() {
  std::printf("the Graphics page has the slider, its way back to 70 degrees and both launcher languages\n");
  const std::string launcher = Source("launcher.cpp");
  const size_t page = launcher.find("void PageGraphics(");
  const size_t row = launcher.find("FieldOfViewRow(ui);", page);
  CHECK(launcher.find("\"Internal render resolution\"", page) < row && row < launcher.find("\"Anti-aliasing\"", page));
  const std::string body = launcher.substr(launcher.find("void FieldOfViewRow("), page - launcher.find("void FieldOfViewRow("));
  CHECK(Has(body, "SliderInt(\"##slider\", &degrees, fov::kMinDegrees, fov::kMaxDegrees"));
  CHECK(Has(body, "ImGuiSliderFlags_AlwaysClamp"));
  CHECK(Has(body, "SetInt(fov::kSetting, fov::kOriginalDegrees)"));

  const std::string help = "How much of the scene the game camera shows. 70\xC2\xB0 is the original view, measured across a "
                           "4:3 picture; wider aspect ratios add to the sides on top of it. Aiming, sniper and vehicle "
                           "views keep their zoom, and cinematics keep the original framing. Higher values draw more of "
                           "the city and can lower the frame rate.";
  SetActiveLanguage("en-US");
  CHECK(Tr(std::string("Field of View")) == "Field of View");
  SetActiveLanguage("pt-BR");
  CHECK(Tr(std::string("Field of View")) == "Campo de vis\xC3\xA3o");
  CHECK(Has(Tr(help), "70\xC2\xB0 \xC3\xA9 a vis\xC3\xA3o original"));
  SetActiveLanguage("fr-FR");
  CHECK(Tr(std::string("Field of View")) == "Field of View");
}

void TestBothGuestsBindTheCamera() {
  std::printf("Base and Title Update 6 bind the same three camera functions\n");
  for (const char* file : {"guest_bindings_base.cpp", "guest_bindings_tu6.cpp"}) {
    const std::string bindings = Source(file);
    for (const char* hook : {", CameraFrustum)", ", CameraProjection)", ", CameraView)"}) {
      const size_t at = bindings.find(hook);
      CHECK(at != std::string::npos && bindings.find(hook, at + 1) == std::string::npos);
    }
  }
}

}  // namespace

int main() {
  TestRange();
  TestScreenAngles();
  TestUnusableValues();
  TestPersistence();
  TestSettingsIntegration();
  TestLauncher();
  TestBothGuestsBindTheCamera();
  return check::Finish("field_of_view_tests");
}

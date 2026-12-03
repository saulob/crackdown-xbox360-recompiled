#include "check.h"
#include "multisampling.h"
#include "settings_file.h"

using namespace crackdown;

namespace {

void TestParseAndInvalidValues() {
  CHECK(ParseMultisampling("off") == Multisampling::kOff);
  CHECK(ParseMultisampling("2x") == Multisampling::k2x);
  CHECK(ParseMultisampling("4x") == Multisampling::k4x);
  for (const char* invalid : {"", "Off", "OFF", "4X", "8x", "1x", "true", "false", "0", " 4x", "4x "}) {
    CHECK(ParseMultisampling(invalid) == Multisampling::k2x);
  }
  for (Multisampling mode : {Multisampling::kOff, Multisampling::k2x, Multisampling::k4x}) {
    CHECK(ParseMultisampling(MultisamplingText(mode)) == mode);
  }
}

void TestRendererSettingsPerMode() {
  CHECK(Native2xMsaaFor(Multisampling::k2x) && !SingleSampleSurfacesFor(Multisampling::k2x));
  CHECK(!Native2xMsaaFor(Multisampling::k4x) && !SingleSampleSurfacesFor(Multisampling::k4x));
  CHECK(SingleSampleSurfacesFor(Multisampling::kOff));
}

// The guest sample layout never changes with the mode; only the host sample count does.
void TestHostSampleCounts() {
  for (bool native_2x : {true, false}) {
    CHECK(HostSampleCount(Multisampling::kOff, 1, native_2x) == 1);
    CHECK(HostSampleCount(Multisampling::kOff, 2, native_2x) == 1);
    CHECK(HostSampleCount(Multisampling::kOff, 4, native_2x) == 1);
    CHECK(HostSampleCount(Multisampling::k2x, 1, native_2x) == 1);
    CHECK(HostSampleCount(Multisampling::k2x, 4, native_2x) == 4);
    CHECK(HostSampleCount(Multisampling::k4x, 1, native_2x) == 1);
    CHECK(HostSampleCount(Multisampling::k4x, 2, native_2x) == 4);
    CHECK(HostSampleCount(Multisampling::k4x, 4, native_2x) == 4);
  }
  CHECK(HostSampleCount(Multisampling::k2x, 2, true) == 2);
  CHECK(HostSampleCount(Multisampling::k2x, 2, false) == 4);
}

void TestMigrationKeepsThePlayersChoice() {
  CHECK(MigrateLegacyMsaaSetting("crackdown_msaa_compatibility = false\n") == "crackdown_msaa_mode = \"2x\"\n");
  CHECK(MigrateLegacyMsaaSetting("crackdown_msaa_compatibility = true\n") == "crackdown_msaa_mode = \"4x\"\n");
  CHECK(ParseMultisampling("2x") == Multisampling::k2x && ParseMultisampling("4x") == Multisampling::k4x);

  const std::string before = "# note\r\nwindow_width = 1920\r\ncrackdown_msaa_compatibility = true # gpu\r\nfullscreen = true";
  const std::string after = "# note\r\nwindow_width = 1920\r\ncrackdown_msaa_mode = \"4x\"\r\nfullscreen = true";
  CHECK(MigrateLegacyMsaaSetting(before) == after);
  CHECK(MigrateLegacyMsaaSetting(after) == after);

  CHECK(MigrateLegacyMsaaSetting("a = 1\ncrackdown_msaa_compatibility=true") == "a = 1\ncrackdown_msaa_mode = \"4x\"");
}

void TestMigrationLeavesEverythingElse() {
  const std::string untouched = "# crackdown_msaa_compatibility = true\nwindow_width = 1280\ncrackdown_msaa_mode = \"off\"\n";
  CHECK(MigrateLegacyMsaaSetting(untouched) == untouched);
  CHECK(MigrateLegacyMsaaSetting("") == "");
  CHECK(MigrateLegacyMsaaSetting("fullscreen = true\n") == "fullscreen = true\n");

  const std::string explicit_choice = "crackdown_msaa_mode = \"off\"\ncrackdown_msaa_compatibility = true\nx = 1\n";
  CHECK(MigrateLegacyMsaaSetting(explicit_choice) == "crackdown_msaa_mode = \"off\"\nx = 1\n");

  CHECK(MigrateLegacyMsaaSetting("x = 1\ncrackdown_msaa_compatibility = maybe\ny = 2\n") == "x = 1\ny = 2\n");
  CHECK(MigrateLegacyMsaaSetting("crackdown_msaa_compatibility_extra = true\n") ==
        "crackdown_msaa_compatibility_extra = true\n");
}

void TestFileMigration() {
  check::TempDir dir;
  const auto file = dir.path() / "settings.toml";
  CHECK(!MigratePlayerSettings(file, MigrateLegacyMsaaSetting));

  const std::string original = "window_width = 1280\ncrackdown_msaa_compatibility = true\ncrackdown_frame_rate = 60\n";
  check::WriteText(file, original);
  CHECK(MigratePlayerSettings(file, MigrateLegacyMsaaSetting));
  CHECK(check::ReadText(file) == "window_width = 1280\ncrackdown_msaa_mode = \"4x\"\ncrackdown_frame_rate = 60\n");
  CHECK(check::ReadText(dir.path() / "settings.toml.bak") == original);
  CHECK(CheckPlayerSettings(file).state == SettingsFileState::kValid);

  const std::string migrated = check::ReadText(file);
  CHECK(!MigratePlayerSettings(file, MigrateLegacyMsaaSetting));
  CHECK(check::ReadText(file) == migrated);
  CHECK(!std::filesystem::exists(dir.path() / "settings.toml.bak1"));
}

void TestOffPersists() {
  check::TempDir dir;
  const auto file = dir.path() / "settings.toml";
  check::WriteText(file, "crackdown_msaa_mode = \"off\"\n");
  CHECK(!MigratePlayerSettings(file, MigrateLegacyMsaaSetting));
  CHECK(check::ReadText(file) == "crackdown_msaa_mode = \"off\"\n");
}

}  // namespace

int main() {
  TestParseAndInvalidValues();
  TestRendererSettingsPerMode();
  TestHostSampleCounts();
  TestMigrationKeepsThePlayersChoice();
  TestMigrationLeavesEverythingElse();
  TestFileMigration();
  TestOffPersists();
  return check::Finish("multisampling_tests");
}

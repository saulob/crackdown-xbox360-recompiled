// The flat names ReXGlue v0.13 retired are rewritten to the settings that replace them, once, with a backup.
// Run: crackdown_retired_settings_tests

#include <set>
#include <string>

#include "check.h"
#include "retired_settings.h"
#include "settings_file.h"

using namespace crackdown;

namespace {

void TestTable() {
  std::printf("every retired name maps to one namespaced setting\n");
  std::set<std::string_view> seen;
  for (const RetiredSettingName& entry : kRetiredSettingNames) {
    CHECK(seen.insert(entry.legacy).second);
    CHECK(entry.legacy.find('.') == std::string_view::npos);
    CHECK(entry.name.find('.') != std::string_view::npos);
  }
  CHECK(RetiredSettingTarget("user_language") == "kernel.user_language");
  CHECK(RetiredSettingTarget("hid_mappings_file") == "hid.sdl.mappings_file");
  CHECK(RetiredSettingTarget("cache_root") == "app.cache_root");
  CHECK(RetiredSettingTarget("crackdown_language").empty());
  CHECK(RetiredSettingTarget("video_driver").empty());
}

void TestRename() {
  std::printf("retired keys are renamed and every other byte stays\n");
  CHECK(MigrateRetiredSettingNames("") == "");
  CHECK(MigrateRetiredSettingNames("crackdown_frame_rate = 60\n") == "crackdown_frame_rate = 60\n");
  CHECK(MigrateRetiredSettingNames("# Player settings\nuser_language = 3 # Portuguese\r\nwindow_width = 1280\n") ==
        "# Player settings\nkernel.user_language = 3 # Portuguese\r\nwindow_width = 1280\n");
  CHECK(MigrateRetiredSettingNames("  hid_mappings_file\t= \"C:/pads/db.txt\"") ==
        "  hid.sdl.mappings_file\t= \"C:/pads/db.txt\"");
  CHECK(MigrateRetiredSettingNames("license_mask=1\nuser_country = 103\nheadless = false\n") ==
        "kernel.license_mask=1\nkernel.user_country = 103\nkernel.headless = false\n");
}

void TestUnknownAndRemovedKeysStay() {
  std::printf("unknown keys, comments, removed names and table lines are kept\n");
  const std::string text = "a_key_from_a_newer_build = 'kept'\n"
                           "# user_language = 9\n"
                           "video_driver = 'x11'\n"
                           "user_language_extra = 1\n";
  CHECK(MigrateRetiredSettingNames(text) == text);
  const std::string tables = "x = 1\n[gpu]\nuser_language = 2\n";
  CHECK(MigrateRetiredSettingNames(tables) == tables);
}

void TestNewNameWins() {
  std::printf("a file that already sets the new name keeps it and drops the retired line\n");
  CHECK(MigrateRetiredSettingNames("user_language = 3\nkernel.user_language = 5\n") == "kernel.user_language = 5\n");
  CHECK(MigrateRetiredSettingNames("kernel.user_language = 5\nuser_language = 3\nx = 1\n") ==
        "kernel.user_language = 5\nx = 1\n");
  CHECK(MigrateRetiredSettingNames("user_language = 3\nuser_language = 4\n") == "kernel.user_language = 3\n");
}

void TestIdempotentFileMigration() {
  std::printf("the file is rewritten once, atomically, with the original kept\n");
  check::TempDir dir;
  const auto file = dir.path() / "settings.toml";
  CHECK(!MigratePlayerSettings(file, MigrateRetiredSettingNames));

  const std::string original = "window_width = 1280\nuser_language = 3\nsome_future_key = true\n";
  check::WriteText(file, original);
  CHECK(MigratePlayerSettings(file, MigrateRetiredSettingNames));
  const std::string migrated = check::ReadText(file);
  CHECK(migrated == "window_width = 1280\nkernel.user_language = 3\nsome_future_key = true\n");
  CHECK(check::ReadText(dir.path() / "settings.toml.bak") == original);
  CHECK(CheckPlayerSettings(file).state == SettingsFileState::kValid);
  CHECK(!std::filesystem::exists(dir.path() / "settings.toml.tmp"));

  CHECK(!MigratePlayerSettings(file, MigrateRetiredSettingNames));
  CHECK(check::ReadText(file) == migrated);
  CHECK(!std::filesystem::exists(dir.path() / "settings.toml.bak1"));
}

void TestCurrentFilesUntouched() {
  std::printf("files written by v0.6.x and v0.12 builds hold no retired name and are left alone\n");
  check::TempDir dir;
  const auto file = dir.path() / "settings.toml";
  const std::string written = "# Crackdown player settings, written by the launcher.\n"
                              "crackdown_language = \"pt\"\n"
                              "crackdown_msaa_mode = \"off\"\n"
                              "local_player_1_name = \"Agent\"\n"
                              "keybind_a = \"Space\"\n";
  check::WriteText(file, written);
  CHECK(!MigratePlayerSettings(file, MigrateRetiredSettingNames));
  CHECK(check::ReadText(file) == written);
  CHECK(!std::filesystem::exists(dir.path() / "settings.toml.bak"));
}

void TestLauncherLanguageLineDropped() {
  std::printf("the old launcher language line is removed and never decides the language\n");
  CHECK(DropRetiredLauncherLanguage("") == "");
  CHECK(DropRetiredLauncherLanguage("crackdown_language = \"fr-FR\"\ncrackdown_launcher_language = \"pt-BR\"\n") ==
        "crackdown_language = \"fr-FR\"\n");
  CHECK(DropRetiredLauncherLanguage("  crackdown.launcher_language\t= 'pt-BR'\r\nx = 1") == "x = 1");
  CHECK(DropRetiredLauncherLanguage("x = 1\n[crackdown]\nlauncher_language = \"pt-BR\"\nlanguage = \"pt-BR\"\n") ==
        "x = 1\n[crackdown]\nlanguage = \"pt-BR\"\n");
  const std::string kept = "# crackdown_launcher_language = \"pt-BR\"\n[gpu]\nlauncher_language = 1\n"
                           "crackdown_launcher_language_extra = 2\n";
  CHECK(DropRetiredLauncherLanguage(kept) == kept);

  check::TempDir dir;
  const auto file = dir.path() / "settings.toml";
  const std::string original = "crackdown_launcher_language = \"pt-BR\"\ncrackdown_language = \"en-US\"\n";
  check::WriteText(file, original);
  CHECK(MigratePlayerSettings(file, DropRetiredLauncherLanguage));
  CHECK(check::ReadText(file) == "crackdown_language = \"en-US\"\n");
  CHECK(check::ReadText(dir.path() / "settings.toml.bak") == original);
  CHECK(!MigratePlayerSettings(file, DropRetiredLauncherLanguage));
}

void TestDeadUpscalerSettingsDropped() {
  std::printf("the retired upscaler settings are removed once and nothing else changes\n");
  CHECK(DropDeadSettingNames("") == "");
  CHECK(DropDeadSettingNames("crackdown_upscaler = \"fsr3\"\ncrackdown_upscale_quality = 3\n"
                             "present_fsr_quality_mode = \"balanced\"\nvsync = true\n") == "vsync = true\n");
  CHECK(DropDeadSettingNames("  crackdown_upscaler\t=\t\"dlss\"\r\nx = 1") == "x = 1");
  // A value that is not valid TOML still goes: the line is matched by its name, not parsed.
  CHECK(DropDeadSettingNames("crackdown_upscaler = [\nx = 1\n") == "x = 1\n");
  const std::string kept = "# crackdown_upscaler = \"fsr3\"\ncrackdown_upscaler_extra = 1\nunknown_setting = 2\n"
                           "[gpu]\ncrackdown_upscaler = 4\npresent_fsr_quality_mode = 5\n";
  CHECK(DropDeadSettingNames(kept) == kept);

  check::TempDir dir;
  const auto file = dir.path() / "settings.toml";
  const std::string original = "crackdown_language = \"en-US\"\ncrackdown_upscaler = \"fsr3\"\n"
                               "present_fsr_quality_mode = \"quality\"\nmy_note = 1\ncrackdown_upscale_quality = 2\n";
  check::WriteText(file, original);
  // A temp file left by an interrupted write must not change the result.
  check::WriteText(dir.path() / "settings.toml.tmp", "half written");
  CHECK(MigratePlayerSettings(file, DropDeadSettingNames));
  CHECK(check::ReadText(file) == "crackdown_language = \"en-US\"\nmy_note = 1\n");
  CHECK(check::ReadText(dir.path() / "settings.toml.bak") == original);
  CHECK(!std::filesystem::exists(dir.path() / "settings.toml.tmp"));
  CHECK(!MigratePlayerSettings(file, DropDeadSettingNames));
  CHECK(check::ReadText(dir.path() / "settings.toml.bak") == original);
  CHECK(check::ReadText(file) == "crackdown_language = \"en-US\"\nmy_note = 1\n");
}

}  // namespace

int main() {
  TestTable();
  TestRename();
  TestUnknownAndRemovedKeysStay();
  TestNewNameWins();
  TestIdempotentFileMigration();
  TestCurrentFilesUntouched();
  TestLauncherLanguageLineDropped();
  TestDeadUpscalerSettingsDropped();
  return check::Finish("retired_settings_tests");
}

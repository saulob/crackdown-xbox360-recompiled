// The player's settings file moves to the current setting names once, keeps every value, and is never written with a
// v0.10 name again. Uses the production alias table, migration, atomic writer and launcher file store in isolated
// temporary folders. Run: crackdown_stored_settings_tests

#include <set>
#include <string>

#include <toml++/toml.hpp>

#include "check.h"
#include "online_setting.h"
#include "retired_settings.h"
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

std::string Migrate(const std::string& text) {
  return MigrateStoredSettingNames(text, StoredSettingName, IsValidToml);
}

bool Migrated(const std::filesystem::path& file) { return MigratePlayerSettings(file, Migrate); }

bool Has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

// Every top-level key of `text`, by name.
std::set<std::string> TopLevelKeys(const std::string& text) {
  std::set<std::string> keys;
  const toml::table table = toml::parse(text);
  const auto walk = [&](const auto& self, const toml::table& level, const std::string& prefix) -> void {
    for (const auto& [key, node] : level) {
      const std::string name = prefix.empty() ? std::string(key.str()) : prefix + "." + std::string(key.str());
      if (const toml::table* child = node.as_table()) {
        self(self, *child, name);
      } else {
        keys.insert(name);
      }
    }
  };
  walk(walk, table, {});
  return keys;
}

// What the launcher saved up to v0.6.2: flat v0.10 names, the removed settings, bindings and the player's own keys.
const char kV062File[] =
    "# Crackdown player settings, written by the launcher.\n"
    "crackdown_frame_rate = 60\n"
    "crackdown_language = \"pt-BR\"\n"
    "crackdown_aspect_ratio = \"16:9\"\n"
    "crackdown_msaa_mode = \"4x\"\n"
    "crackdown_getting_busy_enabled = false\n"
    "crackdown_online_name = \"Agent\"\n"
    "crackdown_online_enabled = true\n"
    "crackdown_keybind_next_weapon = \"R\"\n"
    "cheat_infinite_ammo = 0\n"
    "fullscreen = false\n"
    "window_width = 1600\n"
    "window_height = 900\n"
    "monitor = 2\n"
    "mnk_mode = true\n"
    "mnk_sensitivity = 1.5\n"
    "keybind_a = \"Space\"\n"
    "keybind_left_trigger = \"Q,RMB\"\n"
    "local_player_1_name = \"Pat\"\n"
    "gpu_plugin = \"xenos\"\n"
    "present_effect = \"bilinear\"\n"
    "log_max_files = 2\n"
    "my_note = \"keep me\"\n";

void TestV062Migration() {
  std::printf("a v0.6.2 file moves to the current names with every value and the player's own keys kept\n");
  check::TempDir dir;
  const auto file = dir.path() / "settings.toml";
  check::WriteText(file, kV062File);
  CHECK(Migrated(file));

  const std::string text = check::ReadText(file);
  CHECK(Has(text, "crackdown.frame_rate = 60\n"));
  CHECK(Has(text, "crackdown.language = \"pt-BR\"\n"));
  CHECK(Has(text, "crackdown.getting_busy_enabled = false\n"));
  CHECK(Has(text, "crackdown.online_name = \"Agent\"\n"));
  CHECK(Has(text, "crackdown.keybind_next_weapon = \"R\"\n"));
  CHECK(Has(text, "crackdown.cheat_infinite_ammo = 0\n"));
  CHECK(Has(text, "ui.window_width = 1600\n"));
  CHECK(Has(text, "ui.monitor = 2\n"));
  CHECK(Has(text, "hid.mnk_mode = true\n"));
  CHECK(Has(text, "hid.keybind_a = \"Space\"\n"));
  CHECK(Has(text, "hid.keybind_left_trigger = \"Q,RMB\"\n"));
  CHECK(Has(text, "kernel.local_player_1_name = \"Pat\"\n"));
  CHECK(Has(text, "my_note = \"keep me\"\n"));
  CHECK(Has(text, "# Crackdown player settings, written by the launcher.\n"));
  CHECK(!Has(text, "gpu_plugin") && !Has(text, "present_effect") && !Has(text, "log_max_files"));

  for (const std::string& key : TopLevelKeys(text)) {
    CHECK(StoredSettingName(key) == key);
  }
  CHECK(IsValidToml(text));
  CHECK(check::ReadText(dir.path() / "settings.toml.bak") == kV062File);
  CHECK(!std::filesystem::exists(dir.path() / "settings.toml.tmp"));
}

void TestIntermediateVersions() {
  std::printf("v0.10 retired paths, a half migrated file and conflicting names resolve with the current name winning\n");
  const std::string v013 = "user_data_root = \"D:/data\"\nuser_language = 2\nhid_mappings_file = \"map.txt\"\n"
                           "crackdown_frame_rate = 60\n";
  const std::string moved = Migrate(v013);
  CHECK(Has(moved, "app.user_root = \"D:/data\"\n"));
  CHECK(Has(moved, "kernel.user_language = 2\n"));
  CHECK(Has(moved, "hid.sdl.mappings_file = \"map.txt\"\n"));
  CHECK(Has(moved, "crackdown.frame_rate = 60\n"));

  const std::string mixed = "crackdown.frame_rate = 30\ncrackdown_frame_rate = 60\nui.fullscreen = true\nfullscreen = false\n"
                            "crackdown_show_fps = true\n";
  const std::string resolved = Migrate(mixed);
  CHECK(resolved == "crackdown.frame_rate = 30\nui.fullscreen = true\ncrackdown.show_fps = true\n");
  CHECK(Migrate(resolved) == resolved);

  const std::string reversed = "crackdown_frame_rate = 60\ncrackdown.frame_rate = 30\n";
  CHECK(Migrate(reversed) == "crackdown.frame_rate = 30\n");
}

void TestCurrentFilesAreUntouched() {
  std::printf("a file that already uses the current names is not rewritten and keeps no backup\n");
  check::TempDir dir;
  const auto file = dir.path() / "settings.toml";
  const std::string current = "crackdown.frame_rate = 60\nhid.keybind_a = \"Space\"\n[custom]\nx = 1\n";
  check::WriteText(file, current);
  CHECK(!Migrated(file));
  CHECK(check::ReadText(file) == current);
  CHECK(!std::filesystem::exists(dir.path() / "settings.toml.bak"));
  CHECK(!Migrated(dir.path() / "missing.toml"));
}

void TestTableAndInvalidInput() {
  std::printf("tables, comments and unknown keys stay, and a rename that would break the file is skipped\n");
  const std::string tables = "# crackdown_frame_rate = 30\n[crackdown]\nframe_rate = 60\n[mine]\ncrackdown_frame_rate = 1\n";
  CHECK(Migrate(tables) == tables);

  const std::string clash = "crackdown_frame_rate = 60\npresent_effect = \"x\"\n[crackdown]\nlanguage = \"en-US\"\n";
  const std::string safe = Migrate(clash);
  CHECK(safe == "crackdown_frame_rate = 60\n[crackdown]\nlanguage = \"en-US\"\n");
  CHECK(IsValidToml(safe));

  const std::string broken = "crackdown_frame_rate = [\nfullscreen = true\n";
  CHECK(Migrate(broken) == "crackdown.frame_rate = [\nui.fullscreen = true\n");
}

void TestLauncherEditsKeepCurrentNames() {
  std::printf("launcher and runtime edits are written with the current names and survive a restart\n");
  check::TempDir dir;
  const auto file = dir.path() / "settings.toml";
  check::WriteText(file, kV062File);
  CHECK(Migrated(file));
  const std::string after_migration = check::ReadText(file);

  {
    trg::TextFileSettings store(file.string());
    StoredSettingsView view(store);
    CHECK(view.Get("crackdown_frame_rate", "") == "60");
    CHECK(view.Get("window_width", "") == "1600");
    CHECK(view.Get("keybind_a", "") == "\"Space\"");
    view.Set("crackdown_frame_rate", "120");
    view.Set("window_width", "1920");
    view.Set("keybind_a", "\"F\"");
    view.Set("cheat_infinite_grenades", "1");
    view.Set("crackdown_window_size_units", "\"physical\"");
    CHECK(store.Save());
  }
  const std::string edited = check::ReadText(file);
  CHECK(Has(edited, "crackdown.frame_rate = 120\n") && !Has(edited, "crackdown.frame_rate = 60"));
  CHECK(Has(edited, "ui.window_width = 1920\n"));
  CHECK(Has(edited, "hid.keybind_a = \"F\"\n"));
  CHECK(Has(edited, "crackdown.cheat_infinite_grenades = 1\n"));
  CHECK(Has(edited, "crackdown.window_size_units = \"physical\"\n"));
  CHECK(Has(edited, "my_note = \"keep me\"\n"));
  for (const std::string& key : TopLevelKeys(edited)) {
    CHECK(StoredSettingName(key) == key);
  }

  CHECK(!Migrated(file));
  CHECK(check::ReadText(file) == edited);
  CHECK(IsValidToml(after_migration) && IsValidToml(edited));

  trg::TextFileSettings restarted(file.string());
  CHECK(StoredSettingsView(restarted).Get("crackdown_frame_rate", "") == "120");
}

void TestMigrationIsIdempotentAndKeepsOneBackup() {
  std::printf("a second launch changes nothing and leaves the first backup alone\n");
  check::TempDir dir;
  const auto file = dir.path() / "settings.toml";
  check::WriteText(file, kV062File);
  CHECK(Migrated(file));
  const std::string once = check::ReadText(file);
  const std::string backup = check::ReadText(dir.path() / "settings.toml.bak");
  CHECK(!Migrated(file));
  CHECK(check::ReadText(file) == once);
  CHECK(check::ReadText(dir.path() / "settings.toml.bak") == backup);
  CHECK(Migrate(once) == once);
}

void TestFailedPersistenceKeepsTheOriginal() {
  std::printf("a write that cannot finish leaves the original file and no stray temp file\n");
  check::TempDir dir;
  const auto file = dir.path() / "settings.toml";
  check::WriteText(file, kV062File);
  std::filesystem::create_directory(dir.path() / "settings.toml.tmp");
  CHECK(!Migrated(file));
  CHECK(check::ReadText(file) == kV062File);
  CHECK(!std::filesystem::exists(dir.path() / "settings.toml.tmp"));

  check::WriteText(dir.path() / "settings.toml.tmp", "left by an interrupted write");
  CHECK(Migrated(file));
  CHECK(IsValidToml(check::ReadText(file)));
  CHECK(!std::filesystem::exists(dir.path() / "settings.toml.tmp"));
}

void TestDeadNamesMatchTheAliasTable() {
  std::printf("every setting the table marks removed is dropped, and nothing else with an empty target\n");
  std::set<std::string_view> dead(kDeadSettingNames.begin(), kDeadSettingNames.end());
  for (const SettingAlias& alias : SettingAliases()) {
    CHECK(alias.name.empty() == (dead.count(alias.legacy) > 0 && alias.name.empty()));
    if (alias.name.empty()) {
      CHECK(dead.count(alias.legacy) == 1);
    } else {
      CHECK(dead.count(alias.legacy) == 0);
    }
  }
  for (const std::string_view name : kDeadSettingNames) {
    CHECK(StoredSettingName(name) == std::string(name));
    CHECK(Migrate(std::string(name) + " = 1\nx = 2\n") == "x = 2\n");
  }
}

void TestEveryStoredNameHasOneCurrentName() {
  std::printf("every stored name maps to a dotted current name that maps to itself\n");
  for (const SettingAlias& alias : SettingAliases()) {
    if (alias.name.empty()) {
      continue;
    }
    CHECK(StoredSettingName(alias.legacy) == std::string(alias.name));
    CHECK(StoredSettingName(alias.name) == std::string(alias.name));
    CHECK(Migrate(std::string(alias.legacy) + " = 1\n") == std::string(alias.name) + " = 1\n");
  }
  CHECK(StoredSettingName("keybind_unknown") == "hid.keybind_unknown");
  CHECK(StoredSettingName("hid.keybind_unknown") == "hid.keybind_unknown");
  CHECK(StoredSettingName("my_note") == "my_note");
}

// The online name the game takes from a player settings file: nested tables, the current name or its v0.10 alias.
std::string GameOnlineName(const std::string& text) {
  const toml::table table = toml::parse(text);
  for (const char* path : {"crackdown.online_name", "crackdown_online_name"}) {
    if (const auto value = table.at_path(path).value<std::string>()) {
      return *value;
    }
  }
  return {};
}

// What tests/online_instance_script_tests.ps1 asks of the files tools/online-instance.ps1 wrote: valid TOML, the game
// and the migration at startup both see the expected name, and (flat files) so does the launcher.
int CheckInstanceFile(const std::string& file, const std::string& expected, bool launcher_reads) {
  const std::string text = check::ReadText(file);
  CHECK(IsValidToml(text));
  CHECK(GameOnlineName(text) == expected);
  const std::string migrated = Migrate(text);
  CHECK(IsValidToml(migrated));
  CHECK(GameOnlineName(migrated) == expected);
  if (launcher_reads) {
    trg::TextFileSettings settings(file);
    StoredSettingsView stored(settings);
    std::string name = stored.Get(kOnlineNameSetting, "");
    if (name.size() >= 2 && name.front() == '"' && name.back() == '"') {
      name = name.substr(1, name.size() - 2);
    }
    CHECK(name == expected);
  }
  return check::Finish("online instance settings file");
}

}  // namespace

int main(int argc, char** argv) {
  if (argc == 5 && std::string(argv[1]) == "--online-instance-file") {
    return CheckInstanceFile(argv[2], argv[3], std::string(argv[4]) == "launcher");
  }
  TestV062Migration();
  TestIntermediateVersions();
  TestCurrentFilesAreUntouched();
  TestTableAndInvalidInput();
  TestLauncherEditsKeepCurrentNames();
  TestMigrationIsIdempotentAndKeepsOneBackup();
  TestFailedPersistenceKeepsTheOriginal();
  TestDeadNamesMatchTheAliasTable();
  TestEveryStoredNameHasOneCurrentName();
  return check::Finish("stored_settings_tests");
}

// A usable Connection test, written to the player file as the launcher writes it, must survive a restart.
#include <cstdio>
#include <string>

#include <toml++/toml.hpp>

#include "check.h"
#include "connection_test_gate.h"
#include "settings_file.h"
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

const std::string kUrl = "wss://crackdown.saulobenigno.workers.dev/";

std::string Stored(const std::filesystem::path& file) {
  const toml::table table = toml::parse_file(file.string());
  return table[kConnectionTestSetting].value_or(std::string());
}

// The player file after a test, plus another setting that must not be touched.
void Record(const std::filesystem::path& file, bool usable, const std::string& configuration) {
  trg::MemorySettings settings;
  settings.Set(kOnlineEnabledSetting, "true");
  const SaveSettingNow save_now = [&file](std::string_view key, const std::string& value) {
    trg::TextFileSettings player(file.string());
    player.Set(key, TomlString(value));
    return player.Save();
  };
  CHECK(RecordConnectionTest(settings, save_now, usable, configuration));
}

bool Needed(const std::filesystem::path& file, const std::string& configuration, bool online = true) {
  trg::MemorySettings settings;
  settings.Set(kOnlineEnabledSetting, online ? "true" : "false");
  settings.Set(kConnectionTestSetting, Stored(file));
  return ConnectionTestNeeded(settings, false, configuration);
}

void TestSurvivesARestart() {
  check::TempDir dir;
  const auto file = dir.path() / "settings.toml";
  check::WriteText(file, "# header\nwindow_width = 1280\n");
  const std::string configuration = OnlineTestConfiguration(kUrl, NetworkFingerprint({"192.168.68.4", "127.0.0.1"}));

  Record(file, true, configuration);
  CHECK(CheckPlayerSettings(file).state == SettingsFileState::kValid);
  CHECK(Stored(file) == configuration);
  CHECK(!Needed(file, configuration));
  CHECK(check::ReadText(file).find("window_width = 1280") != std::string::npos);

  Record(file, true, configuration);
  CHECK(CheckPlayerSettings(file).state == SettingsFileState::kValid);
  CHECK(!Needed(file, configuration));
}

void TestChangesAndFailuresAskAgain() {
  check::TempDir dir;
  const auto file = dir.path() / "settings.toml";
  const std::string configuration = OnlineTestConfiguration(kUrl, "192.168.68");
  Record(file, true, configuration);
  CHECK(Needed(file, OnlineTestConfiguration(kUrl, "10.0.0")));
  CHECK(Needed(file, OnlineTestConfiguration("wss://elsewhere/", "192.168.68")));
  CHECK(!Needed(file, configuration, false));

  Record(file, false, configuration);
  CHECK(CheckPlayerSettings(file).state == SettingsFileState::kValid);
  CHECK(Stored(file).empty());
  CHECK(Needed(file, configuration));

  check::WriteText(file, std::string(kConnectionTestSetting) + " = \"something else\"\n");
  CHECK(Needed(file, configuration));
}

// The line earlier builds wrote is not TOML: the player file check removes only it.
void TestUnquotedLineIsRemoved() {
  check::TempDir dir;
  const auto file = dir.path() / "settings.toml";
  check::WriteText(file, std::string("window_width = 1280\n") + kConnectionTestSetting + " = " +
                             OnlineTestConfiguration(kUrl, "192.168.68") + "\n");
  CHECK(CheckPlayerSettings(file).state == SettingsFileState::kRepaired);
  CHECK(check::ReadText(file) == "window_width = 1280\n");
}

void TestQuoting() {
  CHECK(TomlString("a \"b\" \\ c") == "\"a \\\"b\\\" \\\\ c\"");
  CHECK(TomlString("") == "\"\"");
}

}  // namespace

int main() {
  TestSurvivesARestart();
  TestChangesAndFailuresAskAgain();
  TestUnquotedLineIsRemoved();
  TestQuoting();
  return check::Finish("connection_persistence_tests");
}

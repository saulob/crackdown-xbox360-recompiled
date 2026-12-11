// The stored v0.10 setting names keep working on the v0.12 settings: aliases, obsolete names, layer precedence,
// unknown keys and the shipped config. Run: crackdown_settings_migration_tests

#include <algorithm>
#include <regex>
#include <set>
#include <sstream>
#include <string>

#include "check.h"
#include "setting_access.h"

namespace {

class ProjectSettings : public rex::SettingOwner {
 public:
  ProjectSettings() : SettingOwner("crackdown") {}
  REX_SETTING(rex::i32, log_max_file_size_mb, 30, "Log size cap", rex::Range{0, 1024});
  REX_SETTING(std::string, aspect_ratio, "16:9", "Aspect ratio");
  REX_SETTING(bool, cheat_infinite_ammo, false, "Infinite ammo");
};

class GpuSettings : public rex::SettingOwner {
 public:
  GpuSettings() : SettingOwner("gpu.xenos") {}
  REX_SETTING(rex::i32, readback_resolve_max_bytes, 262144, "Readback limit", rex::Range{0, 1 << 30});
};

std::string Source(const char* name) {
  return check::ReadText(std::filesystem::path(CRACKDOWN_SRC_DIR) / name);
}

void TestTableShape() {
  std::printf("the alias table has unique stored names and well-formed targets\n");
  std::set<std::string_view> seen;
  for (const crackdown::SettingAlias& alias : crackdown::SettingAliases()) {
    CHECK(!alias.legacy.empty());
    CHECK(seen.insert(alias.legacy).second);
    CHECK(alias.name.empty() || alias.name.find('.') != std::string_view::npos);
  }
  for (const char* removed : {"gpu_plugin", "present_effect", "log_max_files"}) {
    CHECK(crackdown::CanonicalSettingName(removed).empty());
  }
  CHECK(crackdown::CanonicalSettingName("log_max_file_size_mb") == "crackdown.log_max_file_size_mb");
  CHECK(crackdown::CanonicalSettingName("not_a_stored_name") == "not_a_stored_name");
}

void TestProjectTargetsAreDeclared() {
  std::printf("every crackdown.* target is a setting of CrackdownSettings\n");
  const std::string header = Source("settings.h");
  int project_targets = 0;
  for (const crackdown::SettingAlias& alias : crackdown::SettingAliases()) {
    if (!alias.name.starts_with("crackdown.")) {
      continue;
    }
    ++project_targets;
    const std::string member(alias.name.substr(std::string_view("crackdown.").size()));
    const std::regex declared("REX_SETTING\\([^,]+,\\s*" + member + ",");
    CHECK(std::regex_search(header, declared));
  }
  CHECK(project_targets >= 30);
}

void TestLayersAndUnknownKeys() {
  std::printf("a stored file loads through the aliases, keeps the rest and loses to the command line\n");
  check::TempDir temp;
  rex::SettingsRegistry& registry = rex::GetSettingsRegistry();
  ProjectSettings project;
  GpuSettings gpu;
  CHECK(registry.Register(project).has_value());
  CHECK(registry.Register(gpu).has_value());
  crackdown::RegisterSettingAliases(registry);

  const auto file = temp.path() / "settings.toml";
  check::WriteText(file,
                   "gpu_plugin = 'xenos'\n"
                   "present_effect = 'fsr3'\n"
                   "log_max_files = 2\n"
                   "log_max_file_size_mb = 5\n"
                   "crackdown_aspect_ratio = '21:9'\n"
                   "cheat_infinite_ammo = true\n"
                   "readback_resolve_max_bytes = 4096\n"
                   "a_key_from_a_newer_build = 'kept'\n");
  CHECK(registry.Load(file, rex::SettingLayer::kFile).has_value());
  CHECK(project.log_max_file_size_mb.Get() == 5);
  CHECK(project.aspect_ratio.Get() == "21:9");
  CHECK(project.cheat_infinite_ammo.Get());
  CHECK(gpu.readback_resolve_max_bytes.Get() == 4096);
  CHECK(!crackdown::FindSetting("gpu_plugin"));
  CHECK(!crackdown::FindSetting("present_effect"));
  CHECK(!crackdown::FindSetting("log_max_files"));
  CHECK(!crackdown::FindSetting("a_key_from_a_newer_build"));

  CHECK(crackdown::SetSettingText("log_max_file_size_mb", "7", rex::SettingLayer::kCommandLine));
  CHECK(registry.Load(file, rex::SettingLayer::kFile).has_value());
  CHECK(project.log_max_file_size_mb.Get() == 7);
  CHECK(crackdown::SettingText("log_max_file_size_mb") == "7");
  CHECK(crackdown::SettingText("crackdown.log_max_file_size_mb") == "7");

  CHECK(!crackdown::SetSettingText("log_max_file_size_mb", "5000"));
  CHECK(project.log_max_file_size_mb.Get() == 7);

  const auto saved = temp.path() / "saved.toml";
  CHECK(registry.Save(saved).has_value());
  CHECK(registry.Load(saved, rex::SettingLayer::kFile).has_value());
  CHECK(project.aspect_ratio.Get() == "21:9");
  CHECK(crackdown::ResetSetting("crackdown_aspect_ratio"));
  CHECK(project.aspect_ratio.Get() == "16:9");

  registry.Unregister(gpu);
  registry.Unregister(project);
}

void TestShippedConfig() {
  std::printf("the shipped config names no removed setting and keeps the log size cap\n");
  const std::string config =
      check::ReadText(std::filesystem::path(CRACKDOWN_SRC_DIR) / ".." / "config" / "crackdown.toml");
  CHECK(!config.empty());
  CHECK(config.find("gpu_plugin") == std::string::npos);
  CHECK(config.find("present_effect") == std::string::npos);
  CHECK(config.find("log_max_files") == std::string::npos);
  CHECK(config.find("crackdown.log_max_file_size_mb = 30") != std::string::npos);
  // No line of the shipped file may use a stored v0.10 name: the registry logs a warning for each one it loads.
  std::istringstream lines(config);
  for (std::string line; std::getline(lines, line);) {
    const size_t eq = line.find('=');
    if (line.empty() || line[0] == '#' || eq == std::string::npos) {
      continue;
    }
    std::string key = line.substr(0, eq);
    key.erase(key.find_last_not_of(" \t") + 1);
    CHECK(crackdown::StoredSettingName(key) == key);
  }
}

}  // namespace

int main() {
  TestTableShape();
  TestProjectTargetsAreDeclared();
  TestLayersAndUnknownKeys();
  TestShippedConfig();
  return check::Finish("settings_migration_tests");
}

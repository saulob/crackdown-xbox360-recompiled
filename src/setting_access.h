#pragma once

#include <span>
#include <string>
#include <string_view>

#include <rex/setting.h>
#include <rex/settings_registry.h>

namespace crackdown {

// The player's files and the launcher address settings by the names v0.10 used. The table maps each name the port
// still reads, writes or stores to the current setting; an empty target marks a setting that no longer exists.
struct SettingAlias {
  std::string_view legacy;
  std::string_view name;
};

std::span<const SettingAlias> SettingAliases();

// Returns the current name for a stored name, or the text unchanged when it is not a stored name.
std::string_view CanonicalSettingName(std::string_view key);

// Registers every alias with the registry so config files, the command line and SetText accept the stored names.
void RegisterSettingAliases(rex::SettingsRegistry& registry);

// Returns nullptr when the registry has no setting for the name, which includes settings of modules not loaded yet.
rex::SettingBase* FindSetting(std::string_view key);

// The setting's text, or an empty string when it is not registered.
std::string SettingText(std::string_view key);
bool SettingBool(std::string_view key);
int SettingInt(std::string_view key, int fallback = 0);

// Writes at the layer, the runtime one by default. Returns false when the setting is unknown or refuses the value.
bool SetSettingText(std::string_view key, std::string_view text,
                    rex::SettingLayer layer = rex::SettingLayer::kRuntime);
bool ResetSetting(std::string_view key);

}  // namespace crackdown

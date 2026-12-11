#pragma once

#include <span>
#include <string>
#include <string_view>

#include <rex/setting.h>
#include <rex/settings_registry.h>

#include "setting_names.h"

namespace crackdown {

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

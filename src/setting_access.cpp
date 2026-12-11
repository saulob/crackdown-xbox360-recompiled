#include "setting_access.h"

#include <algorithm>
#include <array>
#include <cstdlib>

#include <rex/result.h>


namespace crackdown {
namespace {

using setting_names_detail::IsKeybind;

std::string KeybindName(std::string_view key) { return "hid." + std::string(key); }

}  // namespace

void RegisterSettingAliases(rex::SettingsRegistry& registry) {
  for (const SettingAlias& alias : SettingAliases()) {
    registry.AddAlias(alias.legacy, alias.name);
  }
}

rex::SettingBase* FindSetting(std::string_view key) {
  std::string keybind;
  std::string_view name = CanonicalSettingName(key);
  if (name == key && IsKeybind(key)) {
    keybind = KeybindName(key);
    name = keybind;
  }
  if (name.empty()) {
    return nullptr;
  }
  const auto found = rex::GetSettingsRegistry().Find(name);
  return found ? *found : nullptr;
}

std::string SettingText(std::string_view key) {
  const rex::SettingBase* setting = FindSetting(key);
  return setting ? setting->GetText() : std::string();
}

bool SettingBool(std::string_view key) { return SettingText(key) == "true"; }

int SettingInt(std::string_view key, int fallback) {
  const std::string text = SettingText(key);
  return text.empty() ? fallback : std::atoi(text.c_str());
}

bool SetSettingText(std::string_view key, std::string_view text, rex::SettingLayer layer) {
  rex::SettingBase* setting = FindSetting(key);
  return setting && setting->SetText(layer, text).has_value();
}

bool ResetSetting(std::string_view key) {
  rex::SettingBase* setting = FindSetting(key);
  return setting && setting->Reset().has_value();
}

}  // namespace crackdown

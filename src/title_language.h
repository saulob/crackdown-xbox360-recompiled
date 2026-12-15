#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include <rex/setting.h>

#include "language_setting.h"

namespace crackdown {

// Resolves the player's language against the game folder and remembers the result for the title and the settings
// derived from it. Safe to call again when the setting changes.
const GameLanguage& SelectGameLanguage(const std::filesystem::path& game_root);

// Resolves the language and applies kernel.user_language and kernel.user_country at `layer`.
const GameLanguage& ApplyRuntimeLanguage(const std::filesystem::path& game_root,
                                         rex::SettingLayer layer = rex::SettingLayer::kRuntime);

// The language the title runs with: the selection, or the stored setting while nothing was selected yet.
const GameLanguage& ActiveGameLanguage();

// Full selection record including requested key and fallback reason.
LanguageChoice ActiveLanguageChoice();

// The session log line for the selection, empty before one was made.
std::string DescribeActiveLanguage();

// Offered languages whose Local\<folder> resources are present in `game_root`.
std::vector<std::string> AvailableGameLanguages(const std::filesystem::path& game_root);

void LogLocalizationDiagnostics(const std::filesystem::path& game_root, uint32_t title_id, uint32_t media_id,
                                std::string_view edition);

}  // namespace crackdown

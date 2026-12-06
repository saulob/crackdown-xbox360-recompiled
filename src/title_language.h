#pragma once

#include <filesystem>
#include <string>

#include "language_setting.h"

namespace crackdown {

// Resolves the player's language against the game folder and remembers the result for the title and the settings
// derived from it. Safe to call again when the setting changes.
const GameLanguage& SelectGameLanguage(const std::filesystem::path& game_root);

// The language the title runs with: the selection, or the stored setting while nothing was selected yet.
const GameLanguage& ActiveGameLanguage();

// The session log line for the selection, empty before one was made.
std::string DescribeActiveLanguage();

}  // namespace crackdown

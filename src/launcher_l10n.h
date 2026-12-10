#pragma once

#include <initializer_list>
#include <string>
#include <string_view>

namespace crackdown {

// The port's own text follows the game language setting: Brazilian Portuguese when it is pt-BR, English otherwise.
// Set from the saved setting at start and by the launcher as soon as the choice changes.
void SetActiveLanguage(std::string_view game_language_key);
bool PortugueseBrazilSelected();
// The game language key last set, en-US until then.
std::string ActiveLanguageKey();

// Translates an English launcher string to the active language; falls back to English.
const char* Tr(const char* english);
std::string Tr(const std::string& english);

// For a message built at run time (a name or a number inside known text): the known phrases are replaced, longest
// first and on word boundaries, and everything else is kept.
std::string TrMessage(const std::string& english);

// Tr(pattern) with each %s replaced, in order, by the next value.
std::string TrFormat(const char* pattern, std::initializer_list<std::string_view> values);

}  // namespace crackdown

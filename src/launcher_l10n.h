#pragma once

#include <string>
#include <string_view>

namespace crackdown {

inline constexpr char kLauncherLanguageSetting[] = "crackdown_launcher_language";
inline constexpr char kDefaultLauncherLanguage[] = "en";

struct LauncherLanguageOption {
  const char* key;
  const char* label;
};

inline constexpr LauncherLanguageOption kLauncherLanguages[] = {
    {"en", "English"},
    {"pt-BR", "Portugu\xC3\xAAs (Brasil)"},
};

std::string_view NormalizeLauncherLanguage(std::string_view key);
void SetLauncherLanguage(std::string_view key);
std::string_view ActiveLauncherLanguage();
bool IsPortugueseBrazilActive();

// Translates an English launcher string to the active launcher language; falls back to English.
const char* Tr(const char* english);
std::string Tr(const std::string& english);

}  // namespace crackdown

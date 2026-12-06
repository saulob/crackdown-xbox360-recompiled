#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace crackdown {

inline constexpr char kLanguageSetting[] = "crackdown_language";
inline constexpr char kDefaultLanguage[] = "en-US";
inline constexpr char kLanguageLabel[] = "Language";
inline constexpr char kLanguageHelp[] =
    "The language of the game's text, from the localized files in your game data. Korean and Chinese (Traditional) "
    "have no recorded dialogue of their own and keep the English voices. Applied when the game starts.";

// title_index is the position of the locale in the title's own locale table, which names the Local folder.
// xbox_language is the console language id the same choice reports to the kernel. voice_key names the language whose
// recorded dialogue the title plays for this one (its own when it has a voice bank), voice_bank that bank's file.
struct GameLanguage {
  const char* key;
  const char* label;
  uint32_t title_index;
  uint32_t xbox_language;
  const char* voice_key;
  const char* voice_bank;
};

// Locales the title can select with their own text, interface and font. The dropdown keeps this order.
inline constexpr GameLanguage kGameLanguages[] = {
    {"en-US", "English", 0, 1, "en-US", "VOA_Eng.xwb"},
    {"fr-FR", "French", 1, 4, "fr-FR", "VOA_Fre.xwb"},
    {"de-DE", "German", 3, 3, "de-DE", "VOA_Ger.xwb"},
    {"it-IT", "Italian", 2, 6, "it-IT", "VOA_Ita.xwb"},
    {"es-ES", "Spanish (Spain)", 4, 5, "es-ES", "VOA_SpaS.xwb"},
    {"es-LA", "Spanish (Latin America)", 5, 5, "es-LA", "VOA_SpaLA.xwb"},
    {"cs-CZ", "Czech", 6, 1, "cs-CZ", "VOA_Cze.xwb"},
    {"pl-PL", "Polish", 7, 11, "pl-PL", "VOA_Pol.xwb"},
    {"hu-HU", "Hungarian", 8, 1, "hu-HU", "VOA_Hun.xwb"},
    {"ja-JP", "Japanese", 9, 2, "ja-JP", "VOA_Jap.xwb"},
    {"ko-KR", "Korean", 10, 7, "en-US", "VOA_Eng.xwb"},
    {"zh-TW", "Chinese (Traditional)", 11, 8, "en-US", "VOA_Eng.xwb"},
};

// Local folders on the disc that are not offered. sk-SK is the title's Slovak slot, but every file under it is a
// byte-for-byte copy of cs-CZ's: choosing it would show Czech under a Slovak name.
inline constexpr std::string_view kUnofferedLocales[] = {"sk-SK"};
inline constexpr std::string_view kUnofferedLocaleTwin = "cs-CZ";

constexpr bool HasOwnVoice(const GameLanguage& language) {
  return std::string_view(language.voice_key) == language.key;
}

// An unknown value selects English.
constexpr const GameLanguage& LanguageFor(std::string_view key) {
  for (const GameLanguage& language : kGameLanguages) {
    if (key == language.key) {
      return language;
    }
  }
  return kGameLanguages[0];
}

constexpr bool IsOfferedLanguage(std::string_view key) {
  for (const GameLanguage& language : kGameLanguages) {
    if (key == language.key) {
      return true;
    }
  }
  return false;
}

enum class LanguageFallback {
  kNone,
  kUnknownValue,      // the stored value is not an offered language
  kMissingResources,  // the language's files are not (all) in the game folder
};

// What was asked for and what the game runs with, so the log can tell them apart.
struct LanguageChoice {
  std::string requested;
  const GameLanguage* effective = &kGameLanguages[0];
  LanguageFallback fallback = LanguageFallback::kNone;
  std::string detail;  // the first missing file, for the log
};

// `missing_file(key)` returns the first file of that language the game folder lacks, or an empty string. English is
// the fallback and is never checked: without it nothing else would work either.
template <typename MissingFile>
LanguageChoice ChooseLanguage(std::string_view requested, MissingFile&& missing_file) {
  LanguageChoice choice;
  choice.requested = std::string(requested);
  if (!IsOfferedLanguage(requested)) {
    choice.fallback = LanguageFallback::kUnknownValue;
    return choice;
  }
  const GameLanguage& language = LanguageFor(requested);
  if (&language != &kGameLanguages[0]) {
    if (std::string missing = missing_file(std::string_view(language.key)); !missing.empty()) {
      choice.fallback = LanguageFallback::kMissingResources;
      choice.detail = std::move(missing);
      return choice;
    }
  }
  choice.effective = &language;
  return choice;
}

inline std::string DescribeLanguageChoice(const LanguageChoice& choice) {
  const GameLanguage& effective = *choice.effective;
  std::string text;
  switch (choice.fallback) {
    case LanguageFallback::kNone:
      text = std::string(effective.label) + " (" + effective.key + ")";
      break;
    case LanguageFallback::kUnknownValue:
      text = std::string(effective.label) + " (" + effective.key + "), requested value \"" + choice.requested +
             "\" is not an available language";
      break;
    case LanguageFallback::kMissingResources:
      text = std::string(effective.label) + " (" + effective.key + "), requested " + choice.requested +
             " but the game folder lacks " + choice.detail;
      break;
  }
  const GameLanguage& voice = LanguageFor(effective.voice_key);
  text += HasOwnVoice(effective) ? ", own voices"
                                 : std::string(", ") + voice.label + " voices (no recorded dialogue for this language)";
  return text;
}

}  // namespace crackdown

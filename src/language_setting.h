#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace crackdown {

inline constexpr char kLanguageSetting[] = "crackdown_language";
inline constexpr char kDefaultLanguage[] = "en-US";
inline constexpr uint32_t kDefaultXboxCountry = 103;
inline constexpr char kLanguageLabel[] = "Language";
inline constexpr char kLanguageHelp[] =
    "The language of the game, the launcher and the port's own screens. Portugu\xC3\xAAs Brasil is an unofficial "
    "translation exclusive to Crackdown Recompiled: translated text and subtitles, with the original English voices. "
    "Korean and Chinese (Traditional) also keep the English voices. Other languages show the launcher in English. "
    "Applied to the game when it starts.";
inline constexpr char kPortugueseBrazil[] = "pt-BR";

// title_index is the position of the locale in the title's own locale table, which names the Local folder.
// xbox_language is the console language id the same choice reports to the kernel. voice_key names the language whose
// recorded dialogue the title plays for this one (its own when it has a voice bank), voice_bank that bank's file.
// local_folder is the Local folder the title reads: the key, except for a port language served through another one.
struct GameLanguage {
  const char* key;
  const char* label;
  uint32_t title_index;
  uint32_t xbox_language;
  const char* voice_key;
  const char* voice_bank;
  const char* local_folder;
};

// Locales the title can select with their own text, interface and font. pt-BR is the port's translation: the title
// runs its verified English locale (index 0, which every Base, Title Update 6 and DLC resource has) and reads the
// translated copies the port serves in Local\en-US. The dropdown order comes from LanguageMenuOrder.
inline constexpr GameLanguage kGameLanguages[] = {
    {"en-US", "English", 0, 1, "en-US", "VOA_Eng.xwb", "en-US"},
    {"fr-FR", "French", 1, 4, "fr-FR", "VOA_Fre.xwb", "fr-FR"},
    {"de-DE", "German", 3, 3, "de-DE", "VOA_Ger.xwb", "de-DE"},
    {"it-IT", "Italian", 2, 6, "it-IT", "VOA_Ita.xwb", "it-IT"},
    {"es-ES", "Spanish (Spain)", 4, 5, "es-ES", "VOA_SpaS.xwb", "es-ES"},
    {"es-LA", "Spanish (Latin America)", 5, 5, "es-LA", "VOA_SpaLA.xwb", "es-LA"},
    {"cs-CZ", "Czech", 6, 1, "cs-CZ", "VOA_Cze.xwb", "cs-CZ"},
    {"pl-PL", "Polish", 7, 11, "pl-PL", "VOA_Pol.xwb", "pl-PL"},
    {"hu-HU", "Hungarian", 8, 1, "hu-HU", "VOA_Hun.xwb", "hu-HU"},
    {"ja-JP", "Japanese", 9, 2, "ja-JP", "VOA_Jap.xwb", "ja-JP"},
    {"ko-KR", "Korean", 10, 7, "en-US", "VOA_Eng.xwb", "ko-KR"},
    {"zh-TW", "Chinese (Traditional)", 11, 8, "en-US", "VOA_Eng.xwb", "zh-TW"},
    {"pt-BR", "Portugu\xC3\xAAs Brasil", 0, 1, "en-US", "VOA_Eng.xwb", "en-US"},
};
inline constexpr size_t kGameLanguageCount = std::size(kGameLanguages);

constexpr bool IsPortugueseBrazil(std::string_view key) { return key == kPortugueseBrazil; }

// Letters folded for sorting: Latin-1 accented letters (UTF-8 C3 xx) compare as their base letter, case ignored.
inline std::string SortKey(std::string_view label) {
  static constexpr char kFold[64 + 1] = "aaaaaaaceeeeiiiidnooooo/ouuuuyts" "aaaaaaaceeeeiiiidnooooo/ouuuuyty";
  std::string key;
  for (size_t i = 0; i < label.size(); ++i) {
    const unsigned char c = static_cast<unsigned char>(label[i]);
    if (c == 0xC3 && i + 1 < label.size()) {
      const unsigned char next = static_cast<unsigned char>(label[++i]);
      key.push_back(next >= 0x80 && next < 0xC0 ? kFold[next - 0x80] : '?');
    } else {
      key.push_back(c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : char(c));
    }
  }
  return key;
}

// The dropdown: English, then pt-BR, then the rest by the name the player reads (`display` gives it,
// in the launcher's language). Positions in it are never guest indices: entries name their GameLanguage.
template <typename Display>
std::array<const GameLanguage*, kGameLanguageCount> LanguageMenuOrder(Display&& display) {
  std::array<const GameLanguage*, kGameLanguageCount> order{};
  size_t n = 0;
  for (const GameLanguage& language : kGameLanguages) {
    order[n++] = &language;
  }
  const auto rank = [](const GameLanguage* language) {
    return language == &kGameLanguages[0] ? 0 : IsPortugueseBrazil(language->key) ? 1 : 2;
  };
  std::stable_sort(order.begin(), order.end(), [&](const GameLanguage* a, const GameLanguage* b) {
    if (rank(a) != rank(b)) {
      return rank(a) < rank(b);
    }
    return rank(a) == 2 && SortKey(display(a->label)) < SortKey(display(b->label));
  });
  return order;
}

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
  if (std::string_view(language.local_folder) != kGameLanguages[0].local_folder) {
    if (std::string missing = missing_file(std::string_view(language.local_folder)); !missing.empty()) {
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
  if (IsPortugueseBrazil(effective.key)) {
    text += ", port translation served in Local\\en-US";
  }
  text += HasOwnVoice(effective) ? ", own voices"
                                 : std::string(", ") + voice.label + " voices (no recorded dialogue for this language)";
  return text;
}

inline constexpr const char* LanguageFallbackName(LanguageFallback fallback) {
  switch (fallback) {
    case LanguageFallback::kNone:
      return "none";
    case LanguageFallback::kUnknownValue:
      return "unknown_value";
    case LanguageFallback::kMissingResources:
      return "missing_resources";
  }
  return "none";
}

struct GuestLanguageOverride {
  uint32_t effective_index = 0;
  uint32_t guest_index = 0;
  uint32_t caller_lr = 0;
  bool from_console_path = false;
  bool overridden = false;
};

// Always enforces the launcher's resolved title_index, including when D:\language.ini calls ApplyLanguage.
constexpr GuestLanguageOverride ResolveGuestLanguageOverride(uint32_t caller_lr, uint32_t console_language_return,
                                                             uint32_t guest_index, const GameLanguage& active) {
  GuestLanguageOverride result;
  result.effective_index = active.title_index;
  result.guest_index = guest_index;
  result.caller_lr = caller_lr;
  result.from_console_path = caller_lr == console_language_return;
  result.overridden = !result.from_console_path || guest_index != active.title_index;
  return result;
}

struct LocalizationDiagnostics {
  uint32_t title_id = 0;
  uint32_t media_id = 0;
  std::string edition;
  LanguageChoice choice;
  uint32_t user_language = 0;
  uint32_t user_country = 0;
  std::vector<std::string> available;
};

inline std::vector<std::string> FormatLocalizationDiagnostics(const LocalizationDiagnostics& diag) {
  const GameLanguage& effective = diag.choice.effective ? *diag.choice.effective : kGameLanguages[0];
  const std::string requested = diag.choice.requested.empty() ? std::string(effective.key) : diag.choice.requested;
  char ids[128];
  std::snprintf(ids, sizeof(ids), "Localization: title_id=%08X media_id=%08X edition=%s", diag.title_id, diag.media_id,
                diag.edition.empty() ? "unknown" : diag.edition.c_str());
  std::string fallback = LanguageFallbackName(diag.choice.fallback);
  if (!diag.choice.detail.empty()) {
    fallback += " (" + diag.choice.detail + ")";
  }
  std::string available;
  for (size_t i = 0; i < diag.available.size(); ++i) {
    if (i != 0) {
      available += ",";
    }
    available += diag.available[i];
  }
  if (available.empty()) {
    available = "none";
  }
  return {
      "Localization: requested=" + requested + " effective=" + effective.key,
      std::string(ids),
      "Localization: text=" + std::string(effective.key) + " voice=" + effective.voice_key + " local_dir=Local\\" +
          effective.local_folder + " user_language=" + std::to_string(diag.user_language) +
          " user_country=" + std::to_string(diag.user_country) + " fallback=" + fallback,
      "Localization: available=" + available,
  };
}

}  // namespace crackdown

#include <array>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <set>
#include <string>
#include <string_view>

#include "check.h"
#include "content_catalog.h"
#include "game_files.h"
#include "game_manifest.h"
#include "language_setting.h"
#include "retired_settings.h"
#include "settings_file.h"

using namespace crackdown;

namespace {

namespace fs = std::filesystem;

// The title's locale table as both guest builds hold it (indices 0..15; Local\<name> is the folder).
constexpr std::array<std::string_view, 16> kGuestLocaleTable = {"en-US", "fr-FR", "it-IT", "de-DE", "es-ES", "es-LA",
                                                                "cs-CZ", "pl-PL", "hu-HU", "ja-JP", "ko-KR", "zh-TW",
                                                                "xx-XX", "sk-SK", "ru-RU", "pt-BR"};

// The guest's voice mapper (Base 0x82381A28, Title Update 6 0x823C1260): the locale index whose VOA bank plays.
constexpr uint32_t GuestVoiceIndex(uint32_t locale) {
  if (locale <= 9) return locale;
  return locale == 13 ? 6 : 0;
}

// The guest's console language switch (Base 0x82322898): Xbox language id to locale index, for the ids that name one
// language. Spanish is 4 or 5 by region, so it is not listed.
constexpr uint32_t GuestIndexForConsoleLanguage(uint32_t xbox_language) {
  switch (xbox_language) {
    case 1: return 0;
    case 2: return 9;
    case 3: return 3;
    case 4: return 1;
    case 6: return 2;
    case 7: return 10;
    case 8: return 11;
    case 9: return 15;
    case 10: return 11;
    default: return 0;
  }
}

const manifest::RequiredFile* ManifestEntry(std::string_view path) {
  for (const manifest::RequiredFile& file : manifest::kRequiredFiles) {
    if (std::string_view(file.path) == path) {
      return &file;
    }
  }
  return nullptr;
}

bool OnDisc(std::string_view folder) {
  const std::string prefix = "Local/" + std::string(folder) + "/";
  for (const manifest::RequiredFile& file : manifest::kRequiredFiles) {
    if (std::string_view(file.path).starts_with(prefix)) {
      return true;
    }
  }
  return false;
}

std::set<std::string> DiscLocales() {
  std::set<std::string> folders;
  for (const manifest::RequiredFile& file : manifest::kRequiredFiles) {
    const std::string_view path = file.path;
    if (path.starts_with("Local/")) {
      folders.insert(std::string(path.substr(6, path.find('/', 6) - 6)));
    }
  }
  return folders;
}

void WriteSized(const fs::path& file, size_t size) {
  fs::create_directories(file.parent_path());
  check::WriteText(file, std::string(size, 'x'));
}

void TestDefaultIsEnglishAtTitleIndexZero() {
  CHECK(std::string_view(kDefaultLanguage) == "en-US");
  CHECK(LanguageFor(kDefaultLanguage).title_index == 0);
  CHECK(std::string_view(kGameLanguages[0].key) == kDefaultLanguage);
  CHECK(std::string_view(kLanguageSetting) == "crackdown_language");
}

void TestInvalidValuesSelectEnglish() {
  for (std::string_view value : {"", "xx-XX", "fr-fr", "ru-RU", "pt-br", "pt_BR", "pt", "pt-PT", "french", " fr-FR",
                                 "fr-FR\n", "sk-SK", "ko-kr", "zh-CN", "ko-KR "}) {
    CHECK(std::string_view(LanguageFor(value).key) == "en-US");
    CHECK(!IsOfferedLanguage(value));
  }
}

void TestExistingLanguagesAreUnchanged() {
  struct Expected {
    std::string_view key;
    std::string_view label;
    uint32_t title_index;
    uint32_t xbox_language;
  };
  constexpr std::array<Expected, 10> expected = {{
      {"en-US", "English", 0, 1},
      {"fr-FR", "French", 1, 4},
      {"de-DE", "German", 3, 3},
      {"it-IT", "Italian", 2, 6},
      {"es-ES", "Spanish (Spain)", 4, 5},
      {"es-LA", "Spanish (Latin America)", 5, 5},
      {"cs-CZ", "Czech", 6, 1},
      {"pl-PL", "Polish", 7, 11},
      {"hu-HU", "Hungarian", 8, 1},
      {"ja-JP", "Japanese", 9, 2},
  }};
  for (size_t i = 0; i < expected.size(); ++i) {
    CHECK(std::string_view(kGameLanguages[i].key) == expected[i].key);
    CHECK(std::string_view(kGameLanguages[i].label) == expected[i].label);
    CHECK(kGameLanguages[i].title_index == expected[i].title_index);
    CHECK(kGameLanguages[i].xbox_language == expected[i].xbox_language);
    CHECK(HasOwnVoice(kGameLanguages[i]));
  }
}

void TestOfferedLanguagesAreOnTheDiscWithAllTheirFiles() {
  constexpr std::array<std::string_view, 5> resources = {"Crackdown_Font.abc", "Crackdown_Font.dds", "GameStrings.str",
                                                         "Subtitle.xzp", "XUIFrontEnd/Scene.xzp"};
  std::set<std::string> keys;
  std::set<uint32_t> indexes;
  std::set<std::string> labels;
  for (const GameLanguage& language : kGameLanguages) {
    CHECK(keys.insert(language.key).second);
    CHECK(labels.insert(language.label).second);
    CHECK(OnDisc(language.local_folder));
    CHECK(LanguageFor(language.key).title_index == language.title_index);
    if (IsPortugueseBrazil(language.key)) {
      continue;
    }
    CHECK(std::string_view(language.local_folder) == language.key);
    CHECK(indexes.insert(language.title_index).second);
    for (std::string_view resource : resources) {
      CHECK(ManifestEntry("Local/" + std::string(language.key) + "/" + std::string(resource)) != nullptr);
    }
  }
  CHECK(keys.size() == 13);
  CHECK(indexes.size() == 12);
  CHECK(!OnDisc("pt-BR"));
}

void TestMappingToTitleLocaleTable() {
  for (const GameLanguage& language : kGameLanguages) {
    CHECK(language.title_index < kGuestLocaleTable.size());
    CHECK(kGuestLocaleTable[language.title_index] == language.local_folder);
  }
  // The title's own pt-BR slot (15, console language 9) has no files on any disc, update or pack.
  CHECK(LanguageFor("pt-BR").title_index == 0);
  CHECK(LanguageFor("pt-BR").xbox_language == 1);
  CHECK(std::string_view(LanguageFor("pt-BR").local_folder) == "en-US");
  CHECK(LanguageFor("ko-KR").title_index == 10);
  CHECK(LanguageFor("zh-TW").title_index == 11);
}

void TestEveryDiscLocaleIsOfferedOrExplicitlyNot() {
  const std::set<std::string> on_disc = DiscLocales();
  CHECK(on_disc.size() == 13);
  std::set<std::string> accounted;
  for (const GameLanguage& language : kGameLanguages) {
    accounted.insert(language.local_folder);
  }
  for (std::string_view locale : kUnofferedLocales) {
    CHECK(accounted.insert(std::string(locale)).second);
    CHECK(!IsOfferedLanguage(locale));
  }
  CHECK(accounted == on_disc);
}

void TestUnofferedLocalesAreCopiesOfAnotherLanguage() {
  for (std::string_view locale : kUnofferedLocales) {
    size_t compared = 0;
    for (const manifest::RequiredFile& file : manifest::kRequiredFiles) {
      const std::string_view path = file.path;
      const std::string prefix = "Local/" + std::string(locale) + "/";
      if (!path.starts_with(prefix)) {
        continue;
      }
      const manifest::RequiredFile* twin =
          ManifestEntry("Local/" + std::string(kUnofferedLocaleTwin) + "/" + std::string(path.substr(prefix.size())));
      CHECK(twin != nullptr);
      CHECK(twin && twin->size == file.size);
      ++compared;
    }
    CHECK(compared == 5);
  }
  CHECK(ManifestEntry("Local/ko-KR/GameStrings.str")->size != ManifestEntry("Local/en-US/GameStrings.str")->size);
  CHECK(ManifestEntry("Local/zh-TW/GameStrings.str")->size != ManifestEntry("Local/en-US/GameStrings.str")->size);
}

void TestVoiceBanksAndTextOnlyLanguages() {
  std::set<std::string> own_banks;
  for (const GameLanguage& language : kGameLanguages) {
    CHECK(ManifestEntry("Audio/" + std::string(language.voice_bank)) != nullptr);
    CHECK(OnDisc(LanguageFor(language.voice_key).key));
    CHECK(std::string_view(LanguageFor(language.voice_key).voice_key) == language.voice_key);
    CHECK(std::string_view(LanguageFor(language.voice_key).voice_bank) == language.voice_bank);
    if (HasOwnVoice(language)) {
      CHECK(own_banks.insert(language.voice_bank).second);
    }
  }
  CHECK(own_banks.size() == 10);
  for (std::string_view key : {"ko-KR", "zh-TW", "pt-BR"}) {
    const GameLanguage& language = LanguageFor(key);
    CHECK(!HasOwnVoice(language));
    CHECK(std::string_view(language.voice_key) == "en-US");
    CHECK(std::string_view(language.voice_bank) == LanguageFor("en-US").voice_bank);
  }
}

void TestVoicesFollowTheGuestVoiceMapper() {
  for (const GameLanguage& language : kGameLanguages) {
    CHECK(GuestVoiceIndex(language.title_index) == LanguageFor(language.voice_key).title_index);
  }
  CHECK(GuestVoiceIndex(LanguageFor("ko-KR").title_index) == 0);
  CHECK(GuestVoiceIndex(LanguageFor("zh-TW").title_index) == 0);
}

void TestConsoleLanguageIdsMatchTheGuestSwitch() {
  for (std::string_view key : {"ja-JP", "de-DE", "fr-FR", "it-IT", "ko-KR", "zh-TW"}) {
    const GameLanguage& language = LanguageFor(key);
    CHECK(GuestIndexForConsoleLanguage(language.xbox_language) == language.title_index);
  }
  CHECK(LanguageFor("ko-KR").xbox_language == 7);
  CHECK(LanguageFor("zh-TW").xbox_language == 8);
}

void TestLabels() {
  CHECK(std::string_view(LanguageFor("fr-FR").label) == "French");
  CHECK(std::string_view(LanguageFor("es-LA").label) == "Spanish (Latin America)");
  CHECK(std::string_view(LanguageFor("ja-JP").label) == "Japanese");
  CHECK(std::string_view(LanguageFor("ko-KR").label) == "Korean");
  CHECK(std::string_view(LanguageFor("zh-TW").label) == "Chinese (Traditional)");
  CHECK(std::string_view(LanguageFor("pt-BR").label) == "Portugu\xC3\xAAs Brasil");
}

void TestTableKeysKeepTheirPositions() {
  constexpr std::array<std::string_view, 13> order = {"en-US", "fr-FR", "de-DE", "it-IT", "es-ES", "es-LA", "cs-CZ",
                                                      "pl-PL", "hu-HU", "ja-JP", "ko-KR", "zh-TW", "pt-BR"};
  CHECK(std::size(kGameLanguages) == order.size());
  for (size_t i = 0; i < order.size(); ++i) {
    CHECK(kGameLanguages[i].key == order[i]);
    CHECK(std::string_view(kGameLanguages[i].label).size() <= 24);
    CHECK(!std::string_view(kGameLanguages[i].label).empty());
  }
}

void TestMenuOrderInEnglish() {
  constexpr std::array<std::string_view, 13> expected = {
      "English", "Portugu\xC3\xAAs Brasil", "Chinese (Traditional)", "Czech", "French", "German", "Hungarian",
      "Italian", "Japanese", "Korean", "Polish", "Spanish (Latin America)", "Spanish (Spain)"};
  const auto order = LanguageMenuOrder([](const char* label) { return std::string_view(label); });
  for (size_t i = 0; i < expected.size(); ++i) {
    CHECK(std::string_view(order[i]->label) == expected[i]);
  }
  std::set<const GameLanguage*> distinct(order.begin(), order.end());
  CHECK(distinct.size() == kGameLanguageCount);
  for (const GameLanguage* language : order) {
    CHECK(std::string_view(language->key) != "sk-SK");
  }
}

void TestMenuOrderFoldsAccents() {
  CHECK(SortKey("\xC3\x89gua") == "egua");
  CHECK(SortKey("Tcheco") > SortKey("H\xC3\xBAngaro"));
  CHECK(SortKey("Espanhol (Am\xC3\xA9rica Latina)") < SortKey("Espanhol (Espanha)"));
  // Display names that sort before English or Portuguese still come after them.
  const auto order = LanguageMenuOrder([](const char* label) {
    return std::string_view(label) == "English" || std::string_view(label).starts_with("Portugu") ? "zz" : "aa";
  });
  CHECK(std::string_view(order[0]->key) == "en-US");
  CHECK(std::string_view(order[1]->key) == "pt-BR");
}

void TestChoiceUsesTheRequestedLanguageWhenItsFilesExist() {
  int checked = 0;
  const LanguageChoice choice = ChooseLanguage("ko-KR", [&](std::string_view key) {
    ++checked;
    CHECK(key == "ko-KR");
    return std::string();
  });
  CHECK(checked == 1);
  CHECK(choice.fallback == LanguageFallback::kNone);
  CHECK(std::string_view(choice.effective->key) == "ko-KR");
  CHECK(choice.requested == "ko-KR");
  CHECK(DescribeLanguageChoice(choice) == "Korean (ko-KR), English voices (no recorded dialogue for this language)");
}

void TestChoiceFallsBackToEnglishWhenFilesAreMissing() {
  const LanguageChoice choice = ChooseLanguage("zh-TW", [](std::string_view) {
    return std::string("Local/zh-TW/GameStrings.str");
  });
  CHECK(choice.fallback == LanguageFallback::kMissingResources);
  CHECK(std::string_view(choice.effective->key) == "en-US");
  CHECK(choice.requested == "zh-TW");
  CHECK(choice.detail == "Local/zh-TW/GameStrings.str");
  CHECK(DescribeLanguageChoice(choice) ==
        "English (en-US), requested zh-TW but the game folder lacks Local/zh-TW/GameStrings.str, own voices");
}

void TestChoiceForUnknownAndEnglishValues() {
  int checked = 0;
  auto count = [&](std::string_view) {
    ++checked;
    return std::string("never");
  };
  const LanguageChoice unknown = ChooseLanguage("sk-SK", count);
  CHECK(unknown.fallback == LanguageFallback::kUnknownValue);
  CHECK(std::string_view(unknown.effective->key) == "en-US");
  CHECK(DescribeLanguageChoice(unknown).find("\"sk-SK\" is not an available language") != std::string::npos);
  const LanguageChoice english = ChooseLanguage("en-US", count);
  CHECK(english.fallback == LanguageFallback::kNone);
  CHECK(checked == 0);
  CHECK(DescribeLanguageChoice(english) == "English (en-US), own voices");
}

void TestPortugueseRunsTheEnglishLocaleWithoutFileChecks() {
  int checked = 0;
  const LanguageChoice choice = ChooseLanguage("pt-BR", [&](std::string_view) {
    ++checked;
    return std::string("never");
  });
  CHECK(checked == 0);
  CHECK(choice.fallback == LanguageFallback::kNone);
  CHECK(std::string_view(choice.effective->key) == "pt-BR");
  CHECK(DescribeLanguageChoice(choice) ==
        "Portugu\xC3\xAAs Brasil (pt-BR), port translation served in Local\\en-US, English voices (no recorded dialogue "
        "for this language)");
}

void TestMissingLanguageFileWithTheRealManifest() {
  check::TempDir dir;
  const fs::path game = dir.path() / "game";
  CHECK(MissingLanguageFile(game, "ko-KR") == "Local/ko-KR/Crackdown_Font.abc");

  for (const manifest::RequiredFile& file : manifest::kRequiredFiles) {
    const std::string_view path = file.path;
    if (path.starts_with("Local/ko-KR/")) {
      WriteSized(game / fs::path(std::string(path)), size_t(file.size));
    }
  }
  CHECK(MissingLanguageFile(game, "ko-KR").empty());
  CHECK(MissingLanguageFile(game, "zh-TW") == "Local/zh-TW/Crackdown_Font.abc");
  CHECK(MissingLanguageFile(game, "sk-SK") == "Local/sk-SK/Crackdown_Font.abc");

  const fs::path strings = game / "Local" / "ko-KR" / "GameStrings.str";
  check::WriteText(strings, "short");
  CHECK(MissingLanguageFile(game, "ko-KR") == "Local/ko-KR/GameStrings.str");

  const LanguageChoice choice = ChooseLanguage("ko-KR", [&](std::string_view key) { return MissingLanguageFile(game, key); });
  CHECK(choice.fallback == LanguageFallback::kMissingResources);
  CHECK(std::string_view(choice.effective->key) == "en-US");
}

void TestMissingLanguageFileMatchesNamesIgnoringCase() {
  check::TempDir dir;
  GameDescriptor game;
  game.required_files = {{"Local/ko-KR/Crackdown_Font.abc", 3},
                         {"Local/ko-KR/GameStrings.str", 5},
                         {"Local/ko-KR/XUIFrontEnd/Scene.xzp", 7},
                         {"Local/en-US/GameStrings.str", 2}};
  const fs::path root = dir.path() / "game";
  WriteSized(root / "LOCAL" / "KO-kr" / "CRACKDOWN_FONT.ABC", 3);
  WriteSized(root / "LOCAL" / "KO-kr" / "gamestrings.STR", 5);
  WriteSized(root / "LOCAL" / "KO-kr" / "xuifrontend" / "SCENE.XZP", 7);
  CHECK(MissingLanguageFile(root, "ko-KR", game).empty());
  CHECK(FindGameFile(root, "Local/ko-KR/GameStrings.str").has_value());
  CHECK(!FindGameFile(root, "Local/ko-KR/Subtitle.xzp").has_value());
  CHECK(MissingLanguageFile(root, "en-US", game) == "Local/en-US/GameStrings.str");
  CHECK(MissingLanguageFile(root, "xx-XX", game) == "Local/xx-XX/");

  const auto scene = FindGameFile(root, "Local/ko-KR/XUIFrontEnd/Scene.xzp");
  CHECK(scene.has_value());
  if (scene) {
    WriteSized(*scene, 8);
  }
  CHECK(MissingLanguageFile(root, "ko-KR", game) == "Local/ko-KR/XUIFrontEnd/Scene.xzp");
}

void TestSettingsFileWithAndWithoutTheKey() {
  check::TempDir dir;
  const auto file = dir.path() / "settings.toml";

  const std::string old_file = "window_width = 1280\nfullscreen = true\n";
  check::WriteText(file, old_file);
  CHECK(CheckPlayerSettings(file).state == SettingsFileState::kValid);
  CHECK(check::ReadText(file) == old_file);

  for (const char* value : {"fr-FR", "ko-KR", "zh-TW", "pt-BR"}) {
    const std::string with_key = old_file + "crackdown_language = \"" + value + "\"\n";
    check::WriteText(file, with_key);
    CHECK(CheckPlayerSettings(file).state == SettingsFileState::kValid);
    CHECK(check::ReadText(file) == with_key);
    CHECK(std::string_view(LanguageFor(value).key) == value);
  }

  const std::string namespaced = old_file + "[crackdown]\nlanguage = \"ko-KR\"\n";
  check::WriteText(file, namespaced);
  CHECK(CheckPlayerSettings(file).state == SettingsFileState::kValid);
  CHECK(check::ReadText(file) == namespaced);

  const std::string bare = old_file + "crackdown_language = fr-FR\n";
  check::WriteText(file, bare);
  const auto result = CheckPlayerSettings(file);
  CHECK(result.state == SettingsFileState::kRepaired);
  CHECK(check::ReadText(file) == old_file);
}

void TestGuestLanguageOverrideEnforcesLauncherSelection() {
  const GameLanguage& english = LanguageFor("en-US");
  const auto ini_override = ResolveGuestLanguageOverride(0x823567D0u, 0x82356964u, 9u, english);
  CHECK(ini_override.effective_index == 0u);
  CHECK(ini_override.guest_index == 9u);
  CHECK(!ini_override.from_console_path);
  CHECK(ini_override.overridden);

  const auto console_override = ResolveGuestLanguageOverride(0x82356964u, 0x82356964u, 11u, english);
  CHECK(console_override.effective_index == 0u);
  CHECK(console_override.from_console_path);
  CHECK(console_override.overridden);

  const auto matching = ResolveGuestLanguageOverride(0x82356964u, 0x82356964u, 0u, english);
  CHECK(matching.effective_index == 0u);
  CHECK(matching.from_console_path);
  CHECK(!matching.overridden);
}

void TestLocalizationDiagnosticsFormatting() {
  LocalizationDiagnostics diag;
  diag.title_id = content::kTitleId;
  diag.media_id = content::kMediaId;
  diag.edition = "Title Update 6";
  diag.choice = ChooseLanguage("en-US", [](std::string_view) { return std::string(); });
  diag.user_language = diag.choice.effective->xbox_language;
  diag.user_country = kDefaultXboxCountry;
  diag.available = {"en-US", "ja-JP", "ko-KR", "zh-TW", "pt-BR"};
  const std::vector<std::string> lines = FormatLocalizationDiagnostics(diag);
  CHECK(lines.size() == 4);
  CHECK(lines[0] == "Localization: requested=en-US effective=en-US");
  CHECK(lines[1] == "Localization: title_id=4D5307DC media_id=596F9615 edition=Title Update 6");
  CHECK(lines[2] == "Localization: text=en-US voice=en-US local_dir=Local\\en-US user_language=1 user_country=103 fallback=none");
  CHECK(lines[3] == "Localization: available=en-US,ja-JP,ko-KR,zh-TW,pt-BR");

  diag.choice = ChooseLanguage("ja-JP", [](std::string_view) { return std::string("Local/ja-JP/GameStrings.str"); });
  const std::vector<std::string> fallback_lines = FormatLocalizationDiagnostics(diag);
  CHECK(fallback_lines[0] == "Localization: requested=ja-JP effective=en-US");
  CHECK(fallback_lines[2].find("fallback=missing_resources (Local/ja-JP/GameStrings.str)") != std::string::npos);
}

void TestLegacyUserLanguageAndCountryMigrationAndDefaultCountry() {
  CHECK(kDefaultXboxCountry == 103u);
  const std::string legacy = "user_language = 2\nuser_country = 50\ncrackdown_language = \"en-US\"\n";
  const std::string migrated = MigrateRetiredSettingNames(legacy);
  CHECK(migrated.find("kernel.user_language = 2") != std::string::npos);
  CHECK(migrated.find("kernel.user_country = 50") != std::string::npos);
  CHECK(migrated.find("crackdown_language = \"en-US\"") != std::string::npos);
}

void TestRealMedia596F9615AssetsWhenPresent() {
#ifdef CRACKDOWN_REPO_ROOT
  const fs::path game_assets = fs::path(CRACKDOWN_REPO_ROOT) / "game" / "assets";
  std::error_code ec;
  if (!fs::is_directory(game_assets, ec)) {
    return;
  }
  for (const GameLanguage& language : kGameLanguages) {
    CHECK(MissingLanguageFile(game_assets, language.local_folder).empty());
    const LanguageChoice choice =
        ChooseLanguage(language.key, [&](std::string_view folder) { return MissingLanguageFile(game_assets, folder); });
    CHECK(choice.fallback == LanguageFallback::kNone);
    CHECK(std::string_view(choice.effective->key) == language.key);
  }
#endif
}

}  // namespace

int main() {
  TestDefaultIsEnglishAtTitleIndexZero();
  TestInvalidValuesSelectEnglish();
  TestExistingLanguagesAreUnchanged();
  TestOfferedLanguagesAreOnTheDiscWithAllTheirFiles();
  TestMappingToTitleLocaleTable();
  TestEveryDiscLocaleIsOfferedOrExplicitlyNot();
  TestUnofferedLocalesAreCopiesOfAnotherLanguage();
  TestVoiceBanksAndTextOnlyLanguages();
  TestVoicesFollowTheGuestVoiceMapper();
  TestConsoleLanguageIdsMatchTheGuestSwitch();
  TestLabels();
  TestTableKeysKeepTheirPositions();
  TestMenuOrderInEnglish();
  TestMenuOrderFoldsAccents();
  TestChoiceUsesTheRequestedLanguageWhenItsFilesExist();
  TestChoiceFallsBackToEnglishWhenFilesAreMissing();
  TestChoiceForUnknownAndEnglishValues();
  TestPortugueseRunsTheEnglishLocaleWithoutFileChecks();
  TestMissingLanguageFileWithTheRealManifest();
  TestMissingLanguageFileMatchesNamesIgnoringCase();
  TestSettingsFileWithAndWithoutTheKey();
  TestGuestLanguageOverrideEnforcesLauncherSelection();
  TestLocalizationDiagnosticsFormatting();
  TestLegacyUserLanguageAndCountryMigrationAndDefaultCountry();
  TestRealMedia596F9615AssetsWhenPresent();
  return check::Finish("language_setting_tests");
}

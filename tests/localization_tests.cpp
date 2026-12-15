// The Brazilian Portuguese text: catalog rules, the container readers and writers, the embedded catalogs, and (when
// the player's English files are under game/assets and the update under build/user_data) the built resources.
// Run: localization_tests

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "check.h"
#include "localization/online_names.h"
#include "localization/pt_br_resources.h"
#include "localization/text_catalog.h"
#include "localization/text_formats.h"
#include "localization/xur_layout.h"
#include "localization/xur_text.h"

using namespace crackdown::localization;

namespace {

namespace fs = std::filesystem;

std::vector<uint8_t> Bytes(std::string_view text) { return std::vector<uint8_t>(text.begin(), text.end()); }

std::optional<std::vector<uint8_t>> ReadBytes(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    return std::nullopt;
  }
  return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), {});
}

void PutLe16(std::vector<uint8_t>& out, uint16_t v) {
  out.push_back(uint8_t(v));
  out.push_back(uint8_t(v >> 8));
}

void PutLe32(std::vector<uint8_t>& out, uint32_t v) {
  PutLe16(out, uint16_t(v));
  PutLe16(out, uint16_t(v >> 16));
}

void SetLe32(std::vector<uint8_t>& out, size_t at, uint32_t v) {
  for (int i = 0; i < 4; ++i) {
    out[at + size_t(i)] = uint8_t(v >> (8 * i));
  }
}

// A GameStrings.str laid out as the game's: header, strings, IDS_ names, comments.
std::vector<uint8_t> MakeStringTable(const std::vector<std::pair<std::string, std::u16string>>& rows) {
  std::vector<uint8_t> out = Bytes("LSB2");
  for (const uint32_t v : {0u, 0x200u, 0x24u, 4u, 0x24u, 0u, 0u, 0u}) {
    PutLe32(out, v);
  }
  std::vector<uint8_t> entries;
  std::vector<uint8_t> pool;
  for (size_t i = 0; i < rows.size(); ++i) {
    PutLe16(entries, uint16_t(100 + i));
    PutLe32(entries, uint32_t(pool.size() / 2));
    for (const char16_t c : rows[i].second) {
      PutLe16(pool, uint16_t(c));
    }
    PutLe16(pool, 0);
  }
  PutLe16(entries, 0xFFFF);
  PutLe32(entries, uint32_t(pool.size() / 2));
  PutLe16(pool, 0);
  PutLe32(out, uint32_t(8 + entries.size() + pool.size()));
  PutLe32(out, uint32_t(rows.size()));
  out.insert(out.end(), entries.begin(), entries.end());
  out.insert(out.end(), pool.begin(), pool.end());
  const size_t section_b = out.size();
  std::vector<uint8_t> names;
  std::vector<uint8_t> name_entries;
  for (size_t i = 0; i < rows.size(); ++i) {
    PutLe16(name_entries, uint16_t(100 + i));
    PutLe16(name_entries, 0);
    PutLe32(name_entries, uint32_t(names.size()));
    names.insert(names.end(), rows[i].first.begin(), rows[i].first.end());
    names.push_back(0);
  }
  PutLe32(out, uint32_t(8 + name_entries.size() + names.size()));
  PutLe32(out, uint32_t(rows.size()));
  out.insert(out.end(), name_entries.begin(), name_entries.end());
  out.insert(out.end(), names.begin(), names.end());
  const size_t section_c = out.size();
  const std::vector<uint8_t> comments = Bytes("comment section");
  out.insert(out.end(), comments.begin(), comments.end());
  SetLe32(out, 0x18, uint32_t(section_b));
  SetLe32(out, 0x1C, uint32_t(section_c));
  return out;
}

std::string Row(std::string_view key, std::string_view english, std::string_view text) {
  return std::string(key) + "\t" + Fingerprint(english) + "\t" + std::string(text) + "\n";
}

void TestFingerprintAndEscapes() {
  std::printf("fingerprints are the first 16 hex digits of SHA-256; escapes decode\n");
  CHECK(Fingerprint("") == "e3b0c44298fc1c14");
  CHECK(Fingerprint("abc") == "ba7816bf8f01cfea");
  std::string out;
  CHECK(DecodeText("a\\nb\\tc\\\\d\\r", out) && out == "a\nb\tc\\d\r");
  CHECK(DecodeText("Ag\xC3\xAAncia \xE2\x80\x93\\s", out) && out == "Ag\xC3\xAAncia \xE2\x80\x93 ");
  CHECK(!DecodeText("bad \\q escape", out));
  CHECK(!DecodeText("trailing \\", out));
}

void TestParseCatalog() {
  std::printf("malformed, duplicate and fingerprint-less rows are rejected, comments ignored\n");
  const std::string tsv = "# comment\n\n" + Row("IDS_A", "Play", "Jogar") + Row("IDS_B", "OK", "=") +
                          "IDS_C\tnot-hex-16-chars\tTexto\n" + "only two\tfields\n" + Row("IDS_A", "Play", "Outro") +
                          Row("IDS_D", "Line", "Linha\\nDois") + Row("IDS_E", "x", "bad \\q");
  const Catalog catalog = ParseCatalog(tsv);
  CHECK(catalog.rows.size() == 3);
  CHECK(catalog.errors.size() == 4);
  CHECK(catalog.rows.at("IDS_A").text == "Jogar");
  CHECK(catalog.rows.at("IDS_B").keep_english);
  CHECK(catalog.rows.at("IDS_D").text == "Linha\nDois");
  CHECK(!catalog.rows.contains("IDS_C"));
}

void TestTranslate() {
  std::printf("a row applies only to the English it was written for\n");
  const Catalog catalog = ParseCatalog(Row("A", "Play", "Jogar") + Row("B", "OK", "="));
  ApplyStats stats;
  const std::string* text = Translate(catalog, "A", "Play", &stats);
  CHECK(text && *text == "Jogar");
  CHECK(Translate(catalog, "A", "Play now", &stats) == nullptr);
  CHECK(Translate(catalog, "B", "OK", &stats) == nullptr);
  CHECK(Translate(catalog, "Z", "Anything", &stats) == nullptr);
  CHECK(stats.replaced == 1 && stats.stale == 1 && stats.kept == 1 && stats.untouched == 1);
}

void TestStringTable() {
  std::printf("GameStrings.str round-trips byte for byte and translated rows grow the pool safely\n");
  const std::vector<uint8_t> english =
      MakeStringTable({{"IDS_PLAY", u"Play"}, {"IDS_SCORE", u"Score: %d"}, {"IDS_EMPTY", u""}, {"IDS_KEEP", u"OK"}});
  const auto table = ReadStringTable(english);
  CHECK(table.has_value());
  if (!table) {
    return;
  }
  CHECK(table->names.size() == 4 && table->names[1] == "IDS_SCORE");
  CHECK(WriteStringTable(*table) == english);

  const Catalog catalog = ParseCatalog(Row("IDS_PLAY", "Play", "Jogar agora") + Row("IDS_SCORE", "Score: %d",
                                                                                     "Pontua\xC3\xA7\xC3\xA3o: %d") +
                                       Row("IDS_KEEP", "Changed", "Mudou"));
  const auto built = BuildStringTable(english, catalog);
  CHECK(built.has_value());
  if (!built) {
    return;
  }
  CHECK(built->stats.replaced == 2 && built->stats.stale == 1);
  const auto again = ReadStringTable(built->bytes);
  CHECK(again.has_value());
  if (again) {
    CHECK(again->strings[0] == u"Jogar agora");
    CHECK(again->strings[1] == u"Pontuação: %d");
    CHECK(again->strings[3] == u"OK");
    CHECK(again->names == table->names);
    CHECK(again->tail == table->tail);
  }

  for (const size_t cut : {size_t(0), size_t(0x10), size_t(0x30), english.size() - 20}) {
    CHECK(!ReadStringTable(std::span<const uint8_t>(english.data(), cut)).has_value());
  }
  std::vector<uint8_t> corrupt = english;
  corrupt[0x24] = 0xFF;  // section size no longer reaches the names
  CHECK(!ReadStringTable(corrupt).has_value());
  CHECK(!BuildStringTable(Bytes("not a string table"), catalog).has_value());
}

void TestArchiveAndScenes() {
  std::printf("XZP and XUS round-trip; only .Text and .ItemsText change; credits headings keep their spacing\n");
  SceneStrings scene;
  scene.pairs = {{u"Title.Text", u"Options"}, {u"Title.Font", u"Options"}, {u"List.ItemsText", u"Yes"},
                 {u"Count.Text", u"12"}};
  const std::vector<uint8_t> xus = WriteSceneStrings(scene);
  const auto scene_again = ReadSceneStrings(xus);
  CHECK(scene_again && scene_again->pairs == scene.pairs);

  const std::string html = "\xEF\xBB\xBF<p><b> Producer </b> Name<br><u>Lead\xC2\xA0</u><b>2007</b></p>";
  Archive archive;
  archive.files = {{u"menu.xus", xus}, {u"credits.html", Bytes(html)}, {u"art.png", Bytes("PNG")}};
  const std::vector<uint8_t> xzp = WriteArchive(archive);
  const auto archive_again = ReadArchive(xzp);
  CHECK(archive_again && archive_again->files == archive.files);
  CHECK(WriteArchive(*archive_again) == xzp);

  const Catalog scenes =
      ParseCatalog(Row("menu.xus|Title.Text", "Options", "Op\xC3\xA7\xC3\xB5""es") + Row("menu.xus|List.ItemsText",
                                                                                         "Yes", "Sim"));
  const Catalog credits = ParseCatalog(Row("Producer", "Producer", "Produtor") + Row("Lead", "Lead", "L\xC3\xAD""der"));
  const auto built = BuildScene(xzp, scenes, credits);
  CHECK(built.has_value());
  if (!built) {
    return;
  }
  CHECK(built->stats.replaced == 4 && built->stats.stale == 0);
  const auto out = ReadArchive(built->bytes);
  CHECK(out && out->files.size() == 3);
  if (!out) {
    return;
  }
  const auto menu = ReadSceneStrings(out->files[0].second);
  CHECK(menu && menu->pairs[0].second == u"Opções" && menu->pairs[1].second == u"Options" &&
        menu->pairs[2].second == u"Sim" && menu->pairs[3].second == u"12");
  const std::string credits_out(out->files[1].second.begin(), out->files[1].second.end());
  CHECK(credits_out == "\xEF\xBB\xBF<p><b> Produtor </b> Name<br><u>L\xC3\xAD""der\xC2\xA0</u><b>2007</b></p>");
  CHECK(out->files[2].second == Bytes("PNG"));

  CHECK(!ReadArchive(Bytes("XUIZ")).has_value());
  CHECK(!ReadSceneStrings(Bytes(std::string_view("XUIS\0\1", 6))).has_value());
  std::vector<uint8_t> short_xzp(xzp.begin(), xzp.end() - 3);
  CHECK(!ReadArchive(short_xzp).has_value());
}

void TestFreeForAllScene() {
  std::printf("Free-For-All's empty en-US tables stay empty; the credits pages translate\n");
  Archive archive;
  archive.files = {{u"menuHud_3.xus", WriteSceneStrings({})}, {u"other.xus", WriteSceneStrings({})},
                   {u"credits\\credits_5.html", Bytes("<p><b>Music Credits</b><p>\"Song\" Performed by Band.")},
                   {u"xui-assets-3\\logo.png", Bytes("PNG")}};
  const std::vector<uint8_t> xzp = WriteArchive(archive);
  const Catalog credits = ParseCatalog(Row("Music Credits", "Music Credits", "Cr\xC3\xA9""ditos Musicais") +
                                       Row("phrase|Performed by", "Performed by", "Interpretada por"));
  const auto built = BuildFreeForAllScene(xzp, credits);
  CHECK(built.has_value());
  if (!built) {
    return;
  }
  CHECK(built->stats.replaced == 2 && built->stats.stale == 0);
  const auto out = ReadArchive(built->bytes);
  CHECK(out && out->files.size() == 4);
  if (!out) {
    return;
  }
  CHECK(out->files[0].second == archive.files[0].second && out->files[1].second == archive.files[1].second);
  const std::string html(out->files[2].second.begin(), out->files[2].second.end());
  CHECK(html == "<p><b>Cr\xC3\xA9""ditos Musicais</b><p>\"Song\" Interpretada por Band.");
  CHECK(out->files[3].second == Bytes("PNG"));

  SceneStrings filled;
  filled.pairs = {{u"Menu.Text", u"Menu"}};
  Archive unexpected;
  unexpected.files = {{u"menuHud_3.xus", WriteSceneStrings(filled)}};
  CHECK(!BuildFreeForAllScene(WriteArchive(unexpected), credits).has_value());
}

void TestCreditPhrases() {
  std::printf("credits phrases replace whole words only, longest first, never inside tags or accented words\n");
  const Catalog credits = ParseCatalog(Row("phrase|Performed by", "Performed by", "Interpretada por") +
                                       Row("phrase|All Rights Reserved", "All Rights Reserved", "Todos os direitos reservados") +
                                       Row("phrase|All Rights Reserved.", "All Rights Reserved.", "Todos os direitos reservados.") +
                                       Row("phrase|courtesy of", "courtesy of", "cortesia de") +
                                       Row("phrase|Stale", "Something else", "Velho") +
                                       Row("phrase|Kept", "Kept", "="));
  Archive archive;
  archive.files = {{u"credits.html",
                    Bytes("<p title=\"Performed by\">\"Performed by\" Performed by X, courtesy of Y. All Rights Reserved."
                          " All Rights Reserved Performed byX unPerformed by \xC3\xA9""courtesy of Stale Kept")}};
  const auto built = BuildScene(WriteArchive(archive), Catalog{}, credits);
  CHECK(built.has_value());
  if (!built) {
    return;
  }
  const auto out = ReadArchive(built->bytes);
  CHECK(out && out->files.size() == 1);
  if (!out) {
    return;
  }
  const std::string html(out->files[0].second.begin(), out->files[0].second.end());
  CHECK(html == "<p title=\"Performed by\">\"Interpretada por\" Interpretada por X, cortesia de Y. Todos os direitos "
                "reservados. Todos os direitos reservados Performed byX unPerformed by \xC3\xA9""courtesy of Stale Kept");
  CHECK(built->stats.replaced == 5);
}

void TestSubtitles() {
  std::printf("subtitle lines keep timing and markup; text is escaped back into XML\n");
  const std::string xml =
      "\xEF\xBB\xBF<root>\n"
      "<dialog start=\"1\"><!-- _locID_text=\"STR#7\" -->Hello &amp; welcome</dialog>\n"
      "<dialog start=\"2\">...</dialog>\n"
      "<dialog start=\"3\">Goodbye</dialog>\n</root>\n";
  const auto lines = ReadSubtitleLines(std::string_view(xml).substr(3));
  CHECK(lines.size() == 3);
  if (lines.size() == 3) {
    CHECK(lines[0].loc_id == "STR#7" && lines[0].text == "Hello &amp; welcome");
    CHECK(lines[2].loc_id == "#2");
  }
  Archive archive;
  archive.files = {{u"Video\\Intro.xml", Bytes(xml)}};
  const Catalog catalog = ParseCatalog(Row("Video\\Intro.xml|STR#7|0", "Hello & welcome", "Ol\xC3\xA1 & <bem-vindo>") +
                                       Row("Video\\Intro.xml|#2|2", "Goodbye", "Tchau"));
  const auto built = BuildSubtitles(WriteArchive(archive), catalog);
  CHECK(built.has_value());
  if (!built) {
    return;
  }
  CHECK(built->stats.replaced == 2);
  const auto out = ReadArchive(built->bytes);
  CHECK(out.has_value());
  if (out) {
    const std::string text(out->files[0].second.begin(), out->files[0].second.end());
    CHECK(text ==
          "\xEF\xBB\xBF<root>\n"
          "<dialog start=\"1\"><!-- _locID_text=\"STR#7\" -->Ol\xC3\xA1 &amp; &lt;bem-vindo&gt;</dialog>\n"
          "<dialog start=\"2\">...</dialog>\n"
          "<dialog start=\"3\">Tchau</dialog>\n</root>\n");
  }
  CHECK(XmlUnescape(XmlEscape("a<b>&\"'")) == "a<b>&\"'");
  CHECK(TrimHeading("\xC2\xA0 Lead \t") == "Lead");
}

void TestStampNeedsTheKnownSpanishImage() {
  std::printf("the stamp image is taken from es-ES only when its bytes are the known ones\n");
  Archive english;
  english.files = {{std::u16string(kStampImages[0].name), Bytes("DECEASED")}};
  Archive spanish;
  spanish.files = {{std::u16string(kStampImages[0].name), Bytes("something else")}};
  const auto built = BuildScene(WriteArchive(english), Catalog{}, Catalog{}, WriteArchive(spanish));
  CHECK(built && built->stats.replaced == 0);
  CHECK(built && ReadArchive(built->bytes)->files[0].second == Bytes("DECEASED"));
  CHECK(Sha256Hex(Bytes("abc")) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

// Decodes UTF-8; false for malformed input.
bool CodePoints(std::string_view text, std::vector<char32_t>& out) {
  out.clear();
  for (size_t i = 0; i < text.size();) {
    const uint8_t c = uint8_t(text[i]);
    const size_t n = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0;
    if (n == 0 || i + n > text.size()) {
      return false;
    }
    char32_t cp = n == 1 ? c : n == 2 ? c & 0x1F : n == 3 ? c & 0x0F : c & 0x07;
    for (size_t k = 1; k < n; ++k) {
      if ((uint8_t(text[i + k]) & 0xC0) != 0x80) {
        return false;
      }
      cp = cp << 6 | (uint8_t(text[i + k]) & 0x3F);
    }
    out.push_back(cp);
    i += n;
  }
  return true;
}

// The game font's Latin characters: ASCII, Latin-1 letters and the punctuation the English text already uses. It has
// no ellipsis, bullet or middle dot, so a translation must not introduce them.
bool FontHasGlyph(char32_t cp) {
  if (cp == U'\n' || cp == U'\r' || (cp >= 0x20 && cp < 0x7F)) {
    return true;
  }
  if (cp == 0x2026 || cp == 0x2022 || cp == 0x00B7) {
    return false;
  }
  return (cp >= 0xA0 && cp <= 0xFF) || cp == 0x2013 || cp == 0x2014 || cp == 0x2018 || cp == 0x2019 ||
         cp == 0x201C || cp == 0x201D;
}

void TestEmbeddedCatalogs() {
  std::printf("every embedded catalog parses cleanly and uses only characters the font draws\n");
  const std::map<CatalogKind, size_t> expected = {
      {CatalogKind::kGameStrings, 1531}, {CatalogKind::kGameStringsDlc, 308}, {CatalogKind::kSubtitles, 1074},
      {CatalogKind::kScenes, 448},       {CatalogKind::kDlcScenes, 145},      {CatalogKind::kCredits, 166},
      {CatalogKind::kAchievements, 150}};
  CHECK(PortugueseCatalogDigest().size() == 64);
  for (const CatalogKind kind : kCatalogKinds) {
    const Catalog& catalog = PortugueseCatalog(kind);
    CHECK(catalog.errors.empty());
    for (const std::string& error : catalog.errors) {
      std::printf("  %s: %s\n", std::string(CatalogFileName(kind)).c_str(), error.c_str());
    }
    CHECK(catalog.rows.size() == expected.at(kind));
    std::vector<char32_t> cps;
    for (const auto& [key, row] : catalog.rows) {
      CHECK(row.source.size() == 16);
      if (row.keep_english) {
        continue;
      }
      CHECK(!row.text.empty());
      CHECK(CodePoints(row.text, cps));
      for (const char32_t cp : cps) {
        if (!FontHasGlyph(cp)) {
          std::printf("  no glyph U+%04X in %s\n", unsigned(cp), key.c_str());
          CHECK(false);
        }
      }
    }
  }
}

// printf conversions (in order), %NAME% fields and <X> button tokens, which a translation must keep.
std::vector<std::string> Tokens(std::string_view text) {
  std::vector<std::string> ordered;
  std::vector<std::string> named;
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '<') {
      size_t j = i + 1;
      while (j < text.size() && j - i <= 4 && text[j] >= 'A' && text[j] <= 'Z') {
        ++j;
      }
      if (j < text.size() && text[j] == '>' && j > i + 1 && j - i <= 4) {
        named.emplace_back(text.substr(i, j - i + 1));
        i = j;
      }
    } else if (text[i] == '%' && i + 1 < text.size()) {
      size_t j = i + 1;
      if (std::isalpha(uint8_t(text[j])) || text[j] == '_') {
        size_t k = j;
        while (k < text.size() && (std::isalnum(uint8_t(text[k])) || text[k] == '_')) {
          ++k;
        }
        if (k < text.size() && text[k] == '%' && k > j + 1) {
          named.emplace_back(text.substr(i, k - i + 1));
          i = k;
          continue;
        }
      }
      while (j < text.size() && std::string_view("0123456789$-+ #.").find(text[j]) != std::string_view::npos) {
        ++j;
      }
      if (j < text.size() && (std::isalpha(uint8_t(text[j])) || text[j] == '%')) {
        ordered.emplace_back(text.substr(i, j - i + 1));
        i = j;
      }
    }
  }
  std::sort(named.begin(), named.end());
  ordered.insert(ordered.end(), named.begin(), named.end());
  return ordered;
}

void TestOnlineWording() {
  std::printf("the Online wording covers every language, never says Live, and changes only the listed records\n");
  const char* languages[] = {"en-US", "de-DE", "es-ES", "es-LA", "fr-FR", "it-IT", "cs-CZ",
                             "sk-SK", "hu-HU", "pl-PL", "ja-JP", "ko-KR", "zh-TW"};
  const char* keys[] = {"IDS_XUIFE_LIVE_SIGNIN_FAILED",
                        "IDS_XUIFE_BANNED_MESSAGE",
                        "IDS_XUIFE_SIGNIN_CHANGED_INTO_LIVE",
                        "IDS_XUIFE_SIGNIN_CHANGED_OUT_OF_LIVE",
                        "IDS_XUIFE_NETWORK_ERROR_CONNECTION_TO_LIVE_FATAL",
                        "IDS_XUIFE_NETWORK_ERROR_CONNECTION_TO_LIVE_NON_FATAL",
                        "IDS_XUIFE_MATCHMAKING_QUIT_GAME_FIRST",
                        "IDS_XUIFE_SCREEN_MATCHMAKING_GAME_OPTIONS_LIVE",
                        "IDS_HELP_OPTIONS_LIVE",
                        "IDS_LIVE",
                        "hostCriteria.xus|hostPreferences.pageTitle.Text",
                        "matchCriteria2.xus|matchPreferences.pageTitle.Text",
                        "join-inviteSettingsPopUp.xus|join-inviteSettingsPopUp.JoinPlayerButton.Text",
                        "join-inviteSettingsPopUp.xus|join-inviteSettingsPopUp.invitePlayerButton.Text",
                        "liveSettingPopUp.xus|firstTimeLiveSettingsPopUp.pageTitle.Text",
                        "menuHud_3.xus|Menu.Menu.Tab1.liveSetup.Text",
                        "sessionOptions2.xus|sessionOptions.pageTitle.Text"};
  CHECK(!HasOnlineNames("pt-BR"));
  CHECK(!HasOnlineNames("xx-XX"));
  for (const char* language : languages) {
    CHECK(HasOnlineNames(language));
    for (const char* key : keys) {
      const auto text = OnlineText(language, key);
      CHECK(text.has_value());
      if (!text) {
        std::printf("  missing %s %s\n", language, key);
        continue;
      }
      CHECK(!text->empty());
      CHECK(text->find(u"Live") == std::u16string_view::npos && text->find(u"LIVE") == std::u16string_view::npos);
    }
  }
  CHECK(!OnlineText("en-US", "IDS_PLAY").has_value());

  // The string table: only the listed names change, in any order of the table.
  const std::vector<uint8_t> english = MakeStringTable({{"IDS_PLAY", u"Play"},
                                                        {"IDS_LIVE", u"Xbox LIVE"},
                                                        {"IDS_HELP_OPTIONS_LIVE", u"Choose Xbox LIVE preferences"},
                                                        {"IDS_SCORE", u"Score: %d"}});
  const auto strings = BuildOnlineStrings(english, "en-US");
  CHECK(strings.has_value());
  if (strings) {
    CHECK(strings->stats.replaced == 2);
    const auto table = ReadStringTable(strings->bytes);
    CHECK(table.has_value());
    if (table) {
      CHECK(table->strings[0] == u"Play" && table->strings[1] == u"Online" &&
            table->strings[2] == u"Choose online session preferences" && table->strings[3] == u"Score: %d");
    }
  }
  CHECK(!BuildOnlineStrings(Bytes("not a string table"), "en-US").has_value());

  // The scene archive: the listed pairs change, the others and every other file stay byte for byte.
  SceneStrings host;
  host.pairs = {{u"hostPreferences.pageTitle.Text", u"Xbox LIVE Match Preferences"}, {u"Other.Text", u"Keep"}};
  SceneStrings other;
  other.pairs = {{u"hostPreferences.pageTitle.Text", u"Same name, other file"}};
  Archive archive;
  archive.files = {{u"hostCriteria.xus", WriteSceneStrings(host)},
                   {u"unlisted.xus", WriteSceneStrings(other)},
                   {u"art.png", Bytes("PNG")}};
  const auto scenes = BuildOnlineScenes(WriteArchive(archive), "en-US");
  CHECK(scenes.has_value());
  if (scenes) {
    CHECK(scenes->stats.replaced == 1);
    const auto out = ReadArchive(scenes->bytes);
    CHECK(out && out->files.size() == 3);
    if (out && out->files.size() == 3) {
      const auto changed = ReadSceneStrings(out->files[0].second);
      CHECK(changed && changed->pairs[0].second == u"Online Match Preferences" && changed->pairs[1].second == u"Keep");
      CHECK(out->files[1].second == archive.files[1].second && out->files[2].second == Bytes("PNG"));
    }
  }
  CHECK(!BuildOnlineScenes(Bytes("XUIZ"), "en-US").has_value());

  // Free-For-All's neutral label, and the cache stamp.
  const Catalog& neutral = OnlineNeutralCatalog();
  const auto row = neutral.rows.find("menuHud_3.xus|Menu.Menu.Tab1.liveSetup.Text");
  CHECK(row != neutral.rows.end());
  if (row != neutral.rows.end()) {
    CHECK(row->second.text == "Online Settings" && row->second.source == Fingerprint("Xbox Live Settings"));
  }
  CHECK(OnlineNamesDigest().size() == 64 && OnlineNamesDigest() == OnlineNamesDigest());
}

void TestTokens() {
  std::printf("token extraction sees printf conversions, named fields and button glyphs\n");
  CHECK((Tokens("Press <A> for %d%% of %PLAYER% %1$s") ==
         std::vector<std::string>{"%d", "%%", "%1$s", "%PLAYER%", "<A>"}));
  CHECK(Tokens("100 %, sure <not a token> <A1>").empty());
}

fs::path RepoRoot() { return fs::path(CRACKDOWN_REPO_ROOT); }

std::optional<fs::path> FirstExisting(std::initializer_list<fs::path> paths) {
  for (const fs::path& path : paths) {
    std::error_code ec;
    if (fs::exists(path, ec)) {
      return path;
    }
  }
  return std::nullopt;
}

void CheckStringTableTokens(const std::vector<uint8_t>& english, const std::vector<uint8_t>& built) {
  const auto a = ReadStringTable(english);
  const auto b = ReadStringTable(built);
  CHECK(a && b && a->strings.size() == b->strings.size());
  if (!a || !b) {
    return;
  }
  CHECK(a->ids == b->ids && a->names == b->names && a->tail == b->tail);
  for (size_t i = 0; i < a->strings.size() && i < b->strings.size(); ++i) {
    const std::string en = Utf16ToUtf8(a->strings[i]);
    const std::string pt = Utf16ToUtf8(b->strings[i]);
    if (Tokens(en) != Tokens(pt)) {
      std::printf("  tokens differ in %s\n", a->names[i].c_str());
      CHECK(false);
    }
    // A label that had text never comes out blank: the menus draw exactly what the table holds.
    if (en.find_first_not_of(" \t\r\n") != std::string::npos &&
        pt.find_first_not_of(" \t\r\n") == std::string::npos) {
      std::printf("  %s became empty\n", a->names[i].c_str());
      CHECK(false);
    }
  }
}

// Free-For-All, when installed under build/user_data: every dlc_scenes row lands in its table under a key the pack's
// other languages also carry, and nothing but the en-US tables and the credits pages changes.
void TestRealFreeForAll() {
  const fs::path package = RepoRoot() / "build" / "user_data" / "0000000000000000" / "4D5307DC" / "00000002" /
                           "AA10729E62721B4EAF674486684E31CD9B94AC4F";
  const auto english = ReadBytes(package / "Local" / "en-US" / "XUIFrontEnd" / "Scene_CommonDLC.xzp");
  const auto french = ReadBytes(package / "Local" / "fr-FR" / "XUIFrontEnd" / "Scene_CommonDLC.xzp");
  const auto scenes = ReadBytes(package / "XUIFrontEnd" / "Scene_CommonDLC.xzp");
  if (!english || !french || !scenes) {
    std::printf("skip: Free-For-All is not installed under build/user_data\n");
    return;
  }
  std::printf("Free-For-All: the credits translate, the tables stay as shipped, and every scene row names a native key\n");
  CHECK(Sha256Hex(*scenes) == "66f67cd7b0803d67dd05d578babe0abbe143e1c4aab7355ed381980d7aa5d9bf");
  const auto built = BuildFreeForAllScene(*english, PortugueseCatalog(CatalogKind::kCredits));
  // 133 credits headings (one more than the base pages: PR) and the 599 music legal phrases.
  CHECK(built && built->stats.replaced == 133 + 599 && built->stats.kept == 5 && built->stats.stale == 0);
  const auto before = ReadArchive(*english);
  const auto after = built ? ReadArchive(built->bytes) : std::nullopt;
  const auto other = ReadArchive(*french);
  CHECK(before && after && other && before->files.size() == after->files.size());
  if (!before || !after || !other) {
    return;
  }
  for (size_t i = 0; i < before->files.size(); ++i) {
    CHECK(after->files[i].first == before->files[i].first);
    if (!Utf16ToUtf8(after->files[i].first).ends_with(".html")) {
      CHECK(after->files[i].second == before->files[i].second);
    }
  }
  size_t rows = 0;
  for (const auto& [key, row] : PortugueseCatalog(CatalogKind::kDlcScenes).rows) {
    const size_t bar = key.find('|');
    const std::u16string table = Utf8ToUtf16(key.substr(0, bar));
    const std::u16string name = Utf8ToUtf16(key.substr(bar + 1));
    bool known = false;
    for (const auto& [file, bytes] : other->files) {
      const auto strings = file == table ? ReadSceneStrings(bytes) : std::nullopt;
      known = known || (strings && std::any_of(strings->pairs.begin(), strings->pairs.end(),
                                               [&](const auto& pair) { return pair.first == name; }));
    }
    if (!known) {
      std::printf("  no native key %s\n", key.c_str());
    }
    CHECK(known);
    ++rows;
  }
  CHECK(rows == 145);
}

// The English the title shows for Free-For-All's menus is in the XUR scenes of the language-neutral archive, which no
// string table overrides for en-US: the translation has to be in those scenes. Each of their rows lands on its element,
// no element that had text loses it, and the unedited bytes are the pack's own.
void TestRealFreeForAllNeutralScenes() {
  const fs::path package = RepoRoot() / "build" / "user_data" / "0000000000000000" / "4D5307DC" / "00000002" /
                           "AA10729E62721B4EAF674486684E31CD9B94AC4F";
  const auto neutral = ReadBytes(package / "XUIFrontEnd" / "Scene_CommonDLC.xzp");
  if (!neutral) {
    std::printf("skip: Free-For-All is not installed under build/user_data\n");
    return;
  }
  std::printf("Free-For-All's neutral XUR scenes carry the Portuguese text the menus show\n");
  const auto built = BuildNeutralScene(*neutral, PortugueseCatalog(CatalogKind::kDlcScenes));
  CHECK(built && built->stats.replaced == 130 && built->stats.kept == 15 && built->stats.stale == 0 &&
        built->stats.untouched == 0);
  const auto before = ReadArchive(*neutral);
  const auto after = built ? ReadArchive(built->bytes) : std::nullopt;
  CHECK(before && after && before->files.size() == after->files.size() && built->bytes != *neutral);
  if (!before || !after) {
    return;
  }
  size_t scenes = 0;
  size_t translated = 0;
  for (size_t i = 0; i < before->files.size(); ++i) {
    const auto& [name, original] = before->files[i];
    const auto& edited = after->files[i].second;
    CHECK(name == after->files[i].first);
    if (Utf16ToUtf8(name).ends_with(".xur")) {
      ++scenes;
      const auto a = ReadXurElements(original);
      const auto b = ReadXurElements(edited);
      CHECK(!a.empty() && a.size() == b.size());
      CHECK(RewriteXurTexts(original, {}) == std::optional<std::vector<uint8_t>>(original));
      for (size_t k = 0; k < a.size() && k < b.size(); ++k) {
        CHECK(a[k].id == b[k].id);
        CHECK(a[k].text.empty() == b[k].text.empty());
        translated += a[k].text != b[k].text;
      }
    } else {
      CHECK(edited == original);
    }
  }
  CHECK(scenes == 18);
  CHECK(translated >= 100);

  const auto find = [&](std::u16string_view scene, std::string_view path) -> std::u16string {
    for (const auto& [name, bytes] : after->files) {
      if (name == scene) {
        const auto elements = ReadXurElements(bytes);
        const XurElement* element = FindXurElement(elements, path);
        return element ? element->text : u"<missing>";
      }
    }
    return u"<no scene>";
  };
  CHECK(find(u"menuHud_3.xur", "Menu.Menu.Tab2.campaign") == u"Campanha");
  CHECK(find(u"menuHud_3.xur", "Menu.Menu.Tab2.CheatMode") == u"Chaves da Cidade");
  CHECK(find(u"menuHud_3.xur", "Menu.XuiLabel_PauseButton") == u"Jogo Pausado");
  CHECK(find(u"AgencyGarageCategory.xur", "AgencyGarageCategory.pageTitle") == u"Garagem da Agência");
  CHECK(find(u"AgencyGarageCategory.xur", "AgencyGarageCategory.Agency Button") == u"Veículos da Agência");

  std::printf("  layout: %u scenes, %u buttons, %u tabs, %u panels\n", built->layout.scenes, built->layout.buttons,
              built->layout.tabs, built->layout.panels);
  CHECK(built->layout.tabs >= 2);
  const auto row = [&](std::string_view path) -> std::optional<XurElement> {
    for (const auto& [name, bytes] : after->files) {
      if (name == u"leaderboards.xur") {
        const auto elements = ReadXurElements(bytes);
        const XurElement* element = FindXurElement(elements, path);
        return element ? std::optional<XurElement>(*element) : std::nullopt;
      }
    }
    return std::nullopt;
  };
  const auto orbs = row("leaderboard.XuiNavButton3");
  const auto races = row("leaderboard.XuiNavButton4");
  CHECK(orbs && races && orbs->text == u"Coleta de Orbes" && races->text == u"Corridas de Rua");
  if (orbs && races) {
    CHECK(MeasureLabelWidth(orbs->text) <= races->x - orbs->x);
    CHECK(races->x + races->width <= 1280.0f);
  }
}

// Single-line labels whose English fits and whose Portuguese, after the layout pass, does not: what the pass leaves
// to the scene's own text sizing. Reported, not asserted: label point sizes live in the skin.
size_t ReportRemainingOverflow(const Archive& before, const Archive& after, const char* what) {
  size_t remaining = 0;
  for (size_t i = 0; i < before.files.size() && i < after.files.size(); ++i) {
    if (!Utf16ToUtf8(before.files[i].first).ends_with(".xur")) {
      continue;
    }
    const auto english = ReadXurElements(before.files[i].second);
    const auto portuguese = ReadXurElements(after.files[i].second);
    for (size_t k = 0; k < english.size() && k < portuguese.size(); ++k) {
      const XurElement& en = english[k];
      const XurElement& pt = portuguese[k];
      if (pt.width <= 0 || pt.height <= 0 || pt.height > 60 || pt.text.empty() || pt.text == en.text ||
          pt.text.find_first_of(u"\r\n") != std::u16string::npos || en.text.find_first_of(u"\r\n") != std::u16string::npos) {
        continue;
      }
      if (MeasureLabelWidth(en.text) <= en.width && MeasureLabelWidth(pt.text) > pt.width) {
        std::printf("    %s %s.%s %.0f < %.0f \"%s\"\n", what, Utf16ToUtf8(before.files[i].first).c_str(), pt.id.c_str(), pt.width,
                    MeasureLabelWidth(pt.text), Utf16ToUtf8(pt.text).c_str());
        ++remaining;
      }
    }
  }
  std::printf("  %s: %zu single-line labels still wider than their element\n", what, remaining);
  return remaining;
}

// Longer Portuguese labels widen the buttons and tabs they overflow, in the scene bytes only: element count, ids, texts
// and every other scene stay as built.
void TestRealMenuGeometry() {
  const fs::path game = RepoRoot() / "game" / "assets";
  const auto neutral = ReadBytes(game / "XUIFrontEnd" / "Scene.xzp");
  if (!neutral) {
    std::printf("skip: the neutral Scene.xzp is not under game/assets\n");
    return;
  }
  std::printf("the Portuguese menus are widened to their text and every scene still parses\n");
  const auto built = BuildNeutralScene(*neutral, PortugueseCatalog(CatalogKind::kScenes));
  CHECK(built.has_value());
  const auto before = ReadArchive(*neutral);
  const auto after = built ? ReadArchive(built->bytes) : std::nullopt;
  CHECK(before && after && before->files.size() == after->files.size());
  if (!before || !after) {
    return;
  }
  std::printf("  layout: %u scenes, %u buttons, %u tabs, %u panels\n", built->layout.scenes, built->layout.buttons,
              built->layout.tabs, built->layout.panels);
  CHECK(built->layout.scenes > 0 && built->layout.buttons > 0);
  ReportRemainingOverflow(*before, *after, "base scenes");
  size_t widened = 0;
  for (size_t i = 0; i < before->files.size(); ++i) {
    const auto& original = before->files[i].second;
    const auto& edited = after->files[i].second;
    if (!Utf16ToUtf8(before->files[i].first).ends_with(".xur")) {
      CHECK(original == edited);
      continue;
    }
    const auto a = ReadXurElements(original);
    const auto b = ReadXurElements(edited);
    CHECK(a.size() == b.size());
    for (size_t k = 0; k < a.size() && k < b.size(); ++k) {
      CHECK(a[k].id == b[k].id && a[k].class_name == b[k].class_name && a[k].height == b[k].height);
      CHECK(b[k].width >= a[k].width);
      const float right = b[k].x + b[k].width;
      CHECK(right <= 1280.0f || right <= a[k].x + a[k].width);
      widened += b[k].width > a[k].width;
    }
  }
  CHECK(widened > 0);

  const auto find = [&](const fs::path&, std::u16string_view scene, std::string_view path,
                        const Archive& archive) -> std::optional<XurElement> {
    for (const auto& [name, bytes] : archive.files) {
      if (name == scene) {
        const auto elements = ReadXurElements(bytes);
        const XurElement* element = FindXurElement(elements, path);
        return element ? std::optional<XurElement>(*element) : std::nullopt;
      }
    }
    return std::nullopt;
  };
  const auto live_before = find({}, u"menuHud_3.xur", "Menu.Menu.Tab1.liveSetup", *before);
  const auto live = find({}, u"menuHud_3.xur", "Menu.Menu.Tab1.liveSetup", *after);
  const auto pad_before = find({}, u"menuHud_3.xur", "Menu.Menu.Tab1.controllerSettings", *before);
  const auto pad = find({}, u"menuHud_3.xur", "Menu.Menu.Tab1.controllerSettings", *after);
  CHECK(live_before && live && pad_before && pad);
  if (live_before && live && pad_before && pad) {
    CHECK(live->text == u"Configurações Online");
    CHECK(live->width > live_before->width);
    CHECK(live->width == pad->width);
    CHECK(live->width >= MeasureLabelWidth(live->text));
    CHECK(live->x == live_before->x && live->y == live_before->y);
  }
}

// The multiplayer popup of the shipped game: the entries a player can reach, in the order Down walks them.
std::vector<std::string> WalkPopup(const std::vector<XurElement>& elements, std::string_view start, bool down) {
  const auto get = [&](std::string_view id) -> const XurElement* {
    for (const XurElement& e : elements) {
      if (e.id == id) {
        return &e;
      }
    }
    return nullptr;
  };
  std::vector<std::string> walk;
  const XurElement* at = get(start);
  for (size_t guard = 0; at && guard < 16; ++guard) {
    walk.push_back(at->id);
    at = get(down ? at->nav_down : at->nav_up);
    if (at && at->id == start) {
      break;
    }
  }
  return walk;
}

// Whether a name or a scene key belongs to System Link.
bool NamesSystemLink(std::string_view name) {
  std::string upper(name);
  std::transform(upper.begin(), upper.end(), upper.begin(), [](unsigned char c) { return char(std::toupper(c)); });
  return upper.find("SYSLINK") != std::string::npos || upper.find("SYSTEMLINK") != std::string::npos ||
         upper.find("SYSTEM_LINK") != std::string::npos;
}

std::map<std::string, std::u16string> SystemLinkTexts(std::span<const uint8_t> table) {
  std::map<std::string, std::u16string> out;
  const auto parsed = ReadStringTable(table);
  for (size_t i = 0; parsed && i < parsed->names.size() && i < parsed->strings.size(); ++i) {
    if (NamesSystemLink(parsed->names[i])) {
      out[parsed->names[i]] = parsed->strings[i];
    }
  }
  return out;
}

std::map<std::string, std::u16string> SystemLinkSceneTexts(std::span<const uint8_t> scene) {
  std::map<std::string, std::u16string> out;
  const auto archive = ReadArchive(scene);
  for (size_t i = 0; archive && i < archive->files.size(); ++i) {
    const auto& [name, bytes] = archive->files[i];
    const std::string file = Utf16ToUtf8(name);
    if (!file.ends_with(".xus")) {
      continue;
    }
    const auto strings = ReadSceneStrings(bytes);
    for (size_t k = 0; strings && k < strings->pairs.size(); ++k) {
      const std::string key = file + "|" + Utf16ToUtf8(strings->pairs[k].first);
      if (NamesSystemLink(key)) {
        out[key] = strings->pairs[k].second;
      }
    }
  }
  return out;
}

void TestSystemLinkMenuIsShipped() {
  const auto neutral = ReadBytes(RepoRoot() / "game" / "assets" / "XUIFrontEnd" / "Scene.xzp");
  if (!neutral) {
    std::printf("skip: the neutral Scene.xzp is not under game/assets\n");
    return;
  }
  std::printf("the Portuguese menus keep the shipped System Link entry, screens and navigation\n");
  const auto built = BuildNeutralScene(*neutral, PortugueseCatalog(CatalogKind::kScenes));
  const auto before = ReadArchive(*neutral);
  const auto after = built ? ReadArchive(built->bytes) : std::nullopt;
  CHECK(before && after && before->files.size() == after->files.size());
  size_t screens = 0;
  for (size_t i = 0; before && after && i < before->files.size(); ++i) {
    const std::string name = Utf16ToUtf8(before->files[i].first);
    if (name != "join-inviteSettingsPopUp.xur" && name != "SystemLinkHostJoin.xur" &&
        name != "matchSelectionSysLink.xur") {
      continue;
    }
    ++screens;
    const auto a = ReadXurElements(before->files[i].second);
    const auto b = ReadXurElements(after->files[i].second);
    CHECK(!a.empty() && a.size() == b.size());
    for (size_t k = 0; k < a.size() && k < b.size(); ++k) {
      CHECK(a[k].id == b[k].id && a[k].x == b[k].x && a[k].y == b[k].y && a[k].height == b[k].height);
      CHECK(a[k].nav_up == b[k].nav_up && a[k].nav_down == b[k].nav_down);
    }
    if (name == "join-inviteSettingsPopUp.xur") {
      CHECK(WalkPopup(b, "inviteFriendButton", true) ==
            (std::vector<std::string>{"inviteFriendButton", "joinFriendButton", "invitePlayerButton",
                                      "JoinPlayerButton", "host_joinSystemLink"}));
      CHECK(WalkPopup(b, "inviteFriendButton", false).size() == 5);
      for (const XurElement& e : b) {
        if (e.id == "host_joinSystemLink") {
          CHECK(e.y + e.height <= 720.0f);
        }
      }
    }
  }
  CHECK(screens == 3);

  std::printf("every language names System Link Local Network (LAN) and keeps the rest of its menus as shipped\n");
  const std::vector<std::string> visible = {
      "IDS_SYSTEM_LINK", "IDS_XUIFE_SCREEN_MATCHMAKING_GAME_OPTIONS_SYSTEM_LINK", "IDS_HELP_JOIN_INVITE_SYSLINK",
      "join-inviteSettingsPopUp.xus|join-inviteSettingsPopUp.host_joinSystemLink.Text",
      "SystemLinkHostJoin.xus|systemLinkHostJoin.pageTitle.Text",
      "Matchmaking\\Arena Game Options.xus|Matchmaking - Arena Game Options.Connection.ItemsText"};
  const auto expected = [](const std::string& language, const std::map<std::string, std::u16string>& shipped) {
    std::map<std::string, std::u16string> out = shipped;
    for (auto& [key, text] : out) {
      if (const auto lan = OnlineText(language, key)) text = std::u16string(*lan);
    }
    return out;
  };
  for (const std::string& key : visible) {
    const Catalog& catalog = PortugueseCatalog(key.starts_with("IDS_") ? CatalogKind::kGameStrings : CatalogKind::kScenes);
    const auto row = catalog.rows.find(key);
    CHECK(row != catalog.rows.end() && !row->second.keep_english &&
          (row->second.text.find("rede local") != std::string::npos ||
           row->second.text.find("REDE LOCAL") != std::string::npos ||
           row->second.text.find("Rede Local") != std::string::npos));
  }
  for (const char* language : {"cs-CZ", "de-DE", "en-US", "es-ES", "es-LA", "fr-FR", "hu-HU", "it-IT", "ja-JP", "ko-KR",
                               "pl-PL", "sk-SK", "zh-TW"}) {
    for (const std::string& key : visible) {
      const auto lan = OnlineText(language, key);
      const bool names_lan = !key.ends_with(".Text");  // the button and title name it in the language's own words
      CHECK(lan && (!names_lan || lan->find(u"LAN") != std::u16string_view::npos));
    }
    const fs::path local = RepoRoot() / "game" / "assets" / "Local" / language;
    const auto strings = ReadBytes(local / "GameStrings.str");
    const auto scene = ReadBytes(local / "XUIFrontEnd" / "Scene.xzp");
    CHECK(strings && scene);
    if (!strings || !scene) {
      continue;
    }
    const auto shipped_strings = SystemLinkTexts(*strings);
    const auto shipped_scenes = SystemLinkSceneTexts(*scene);
    CHECK(!shipped_strings.empty() && !shipped_scenes.empty());
    for (const auto& [key, text] : shipped_strings) {
      CHECK(!text.empty());
    }
    const auto built_strings = BuildOnlineStrings(*strings, language);
    const auto built_scene = BuildOnlineScenes(*scene, language);
    CHECK(built_strings && built_scene);
    CHECK(built_strings && SystemLinkTexts(built_strings->bytes) == expected(language, shipped_strings));
    CHECK(built_scene && SystemLinkSceneTexts(built_scene->bytes) == expected(language, shipped_scenes));
  }
}

// A record without a usable translation keeps its English text: a missing row, a stale one and an empty translation
// never blank the string the title looks up.
void TestStringFallbacks() {
  const fs::path strings_path = RepoRoot() / "game" / "assets" / "Local" / "en-US" / "GameStrings.str";
  const auto english_bytes = ReadBytes(strings_path);
  if (!english_bytes) {
    std::printf("skip: the English GameStrings.str is not under game/assets\n");
    return;
  }
  std::printf("a missing, stale or empty translation leaves the English string\n");
  const auto english = ReadStringTable(*english_bytes);
  CHECK(english.has_value());
  if (!english) {
    return;
  }
  const Catalog& shipped = PortugueseCatalog(CatalogKind::kGameStrings);
  size_t victim = english->names.size();
  for (size_t i = 0; i < english->names.size() && victim == english->names.size(); ++i) {
    const auto row = shipped.rows.find(english->names[i]);
    if (row != shipped.rows.end() && !row->second.keep_english && !english->strings[i].empty() &&
        std::any_of(english->strings[i].begin(), english->strings[i].end(), [](char16_t c) { return c < 0x80; })) {
      victim = i;
    }
  }
  CHECK(victim < english->names.size());
  if (victim == english->names.size()) {
    return;
  }
  const std::string name = english->names[victim];
  const auto served = [&](const Catalog& catalog, ApplyStats& stats) -> std::u16string {
    const auto built = BuildStringTable(*english_bytes, catalog);
    const auto table = built ? ReadStringTable(built->bytes) : std::nullopt;
    stats = built ? built->stats : ApplyStats{};
    return table && table->names.size() == english->names.size() ? table->strings[victim] : u"<broken>";
  };

  ApplyStats stats;
  Catalog missing = shipped;
  missing.rows.erase(name);
  CHECK(served(missing, stats) == english->strings[victim]);
  CHECK(stats.untouched >= 1);

  Catalog stale = shipped;
  stale.rows[name].source = "0000000000000000";
  CHECK(served(stale, stats) == english->strings[victim]);
  CHECK(stats.stale == 1);

  Catalog empty = shipped;
  empty.rows[name].text.clear();
  CHECK(served(empty, stats) == english->strings[victim]);

  CHECK(served(shipped, stats) != english->strings[victim]);
}

void TestRealGameFiles() {
  const fs::path local = RepoRoot() / "game" / "assets" / "Local";
  const auto strings = ReadBytes(local / "en-US" / "GameStrings.str");
  const auto subtitles = ReadBytes(local / "en-US" / "Subtitle.xzp");
  const auto scene = ReadBytes(local / "en-US" / "XUIFrontEnd" / "Scene.xzp");
  const auto spanish = ReadBytes(local / "es-ES" / "XUIFrontEnd" / "Scene.xzp");
  if (!strings || !subtitles || !scene || !spanish) {
    std::printf("skip: the English game files are not under game/assets\n");
    return;
  }
  std::printf("the player's English files: every row applies, none stale, every token kept\n");
  const auto built_strings = BuildStringTable(*strings, PortugueseCatalog(CatalogKind::kGameStrings));
  CHECK(built_strings && built_strings->stats.replaced == 1412 && built_strings->stats.kept == 119 &&
        built_strings->stats.stale == 0 && built_strings->stats.untouched == 0);
  if (built_strings) {
    CheckStringTableTokens(*strings, built_strings->bytes);
  }
  const auto built_subtitles = BuildSubtitles(*subtitles, PortugueseCatalog(CatalogKind::kSubtitles));
  CHECK(built_subtitles && built_subtitles->stats.replaced == 1054 && built_subtitles->stats.kept == 20 &&
        built_subtitles->stats.stale == 0 && built_subtitles->stats.untouched == 0);
  const auto built_scene = BuildScene(*scene, PortugueseCatalog(CatalogKind::kScenes),
                                      PortugueseCatalog(CatalogKind::kCredits), *spanish);
  // 399 scene strings, 132 credits headings (116 distinct; a heading repeats per team), the two stamp images and 599
  // legal phrases of the music credits.
  CHECK(built_scene && built_scene->stats.replaced == 399 + 132 + 2 + 599 && built_scene->stats.kept == 49 + 5 &&
        built_scene->stats.stale == 0 && built_scene->stats.untouched == 0);
  if (built_scene) {
    const auto english = ReadArchive(*scene);
    const auto out = ReadArchive(built_scene->bytes);
    CHECK(english && out && english->files.size() == out->files.size());
    for (size_t i = 0; english && out && i < english->files.size(); ++i) {
      CHECK(english->files[i].first == out->files[i].first);
      if (Utf16ToUtf8(english->files[i].first).ends_with(".xus")) {
        const auto before = ReadSceneStrings(english->files[i].second);
        const auto after = ReadSceneStrings(out->files[i].second);
        CHECK(before && after && before->pairs.size() == after->pairs.size());
        for (size_t k = 0; before && after && k < before->pairs.size() && k < after->pairs.size(); ++k) {
          CHECK(before->pairs[k].first == after->pairs[k].first);
          CHECK(before->pairs[k].second.empty() == after->pairs[k].second.empty());
        }
      }
    }
  }
  CHECK(BuildStringTable(*strings, Catalog{})->bytes == *strings);
  CHECK(BuildSubtitles(*subtitles, Catalog{})->bytes == *subtitles);
  CHECK(BuildScene(*scene, Catalog{}, Catalog{})->bytes == *scene);
  TestRealFreeForAll();
  TestRealFreeForAllNeutralScenes();

  const auto update = FirstExisting({RepoRoot() / "build" / "user_data" / "title_update" / "4D5307DC",
                                     RepoRoot() / "out" / "tu6" / "user_data" / "title_update" / "4D5307DC"});
  const auto dlc_strings =
      update ? ReadBytes(*update / "Local" / "en-US" / "GameStrings_DLC.str") : std::optional<std::vector<uint8_t>>();
  if (!dlc_strings) {
    std::printf("skip: no installed Title Update 6 strings\n");
    return;
  }
  const auto built_dlc = BuildStringTable(*dlc_strings, PortugueseCatalog(CatalogKind::kGameStringsDlc));
  CHECK(built_dlc && built_dlc->stats.replaced == 287 && built_dlc->stats.kept == 21 && built_dlc->stats.stale == 0 &&
        built_dlc->stats.untouched == 0);
  if (built_dlc) {
    CheckStringTableTokens(*dlc_strings, built_dlc->bytes);
  }
}

}  // namespace

int main() {
  TestFingerprintAndEscapes();
  TestParseCatalog();
  TestTranslate();
  TestStringTable();
  TestArchiveAndScenes();
  TestFreeForAllScene();
  TestCreditPhrases();
  TestSubtitles();
  TestStampNeedsTheKnownSpanishImage();
  TestEmbeddedCatalogs();
  TestOnlineWording();
  TestTokens();
  TestRealMenuGeometry();
  TestSystemLinkMenuIsShipped();
  TestStringFallbacks();
  TestRealGameFiles();
  return check::Finish("localization_tests");
}

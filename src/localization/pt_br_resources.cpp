#include "localization/pt_br_resources.h"

#include <algorithm>
#include <string_view>

#include "localization/text_formats.h"
#include "localization/xur_menu.h"
#include "localization/xur_text.h"
#include "sha256.h"

namespace crackdown::localization {
namespace {

constexpr std::u16string_view kMultiplayerPopup = u"join-inviteSettingsPopUp.xur";

bool HasLetter(std::string_view text) {
  for (const char c : text) {
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) {
      return true;
    }
  }
  return false;
}

bool EndsWith(std::u16string_view name, std::u16string_view suffix) {
  if (name.size() < suffix.size()) {
    return false;
  }
  for (size_t i = 0; i < suffix.size(); ++i) {
    char16_t c = name[name.size() - suffix.size() + i];
    if (c >= u'A' && c <= u'Z') {
      c = char16_t(c - u'A' + u'a');
    }
    if (c != suffix[i]) {
      return false;
    }
  }
  return true;
}

std::string TranslateSubtitleFile(std::string_view xml, const std::string& file, const Catalog& catalog,
                                  ApplyStats& stats) {
  std::string out;
  size_t copied = 0;
  const std::vector<SubtitleLine> lines = ReadSubtitleLines(xml);
  for (size_t n = 0; n < lines.size(); ++n) {
    const SubtitleLine& line = lines[n];
    const std::string english = XmlUnescape(line.text);
    if (!HasLetter(english)) {
      continue;
    }
    const std::string key = file + "|" + line.loc_id + "|" + std::to_string(n);
    if (const std::string* text = Translate(catalog, key, english, &stats)) {
      out.append(xml.substr(copied, line.text_begin - copied));
      out += XmlEscape(*text);
      copied = line.text_end;
    }
  }
  out.append(xml.substr(copied));
  return out;
}

// Non-ASCII bytes count as letters, so a phrase never matches against part of an accented word.
bool IsWordByte(char c) {
  const auto byte = uint8_t(c);
  return byte >= 0x80 || (byte >= 'A' && byte <= 'Z') || (byte >= 'a' && byte <= 'z');
}

struct CreditPhrase {
  std::string_view english;
  const std::string* text;
};

std::vector<CreditPhrase> CreditPhrases(const Catalog& catalog) {
  std::vector<CreditPhrase> phrases;
  for (const auto& [key, row] : catalog.rows) {
    if (!key.starts_with(kCreditPhrasePrefix) || row.keep_english) {
      continue;
    }
    const std::string_view english = std::string_view(key).substr(kCreditPhrasePrefix.size());
    if (!english.empty() && row.source == Fingerprint(english)) {
      phrases.push_back({english, &row.text});
    }
  }
  std::sort(phrases.begin(), phrases.end(), [](const CreditPhrase& a, const CreditPhrase& b) {
    return a.english.size() != b.english.size() ? a.english.size() > b.english.size() : a.english < b.english;
  });
  return phrases;
}

// The music paragraphs are free text: only whole catalog phrases change, so titles, artists and labels stay as written.
std::string TranslatePhrases(std::string_view html, const std::vector<CreditPhrase>& phrases, ApplyStats& stats) {
  std::string out;
  out.reserve(html.size());
  size_t i = 0;
  while (i < html.size()) {
    if (html[i] == '<') {
      const size_t close = html.find('>', i);
      const size_t end = close == std::string_view::npos ? html.size() : close + 1;
      out.append(html.substr(i, end - i));
      i = end;
      continue;
    }
    const CreditPhrase* match = nullptr;
    if (i == 0 || !IsWordByte(html[i - 1])) {
      for (const CreditPhrase& phrase : phrases) {
        const size_t end = i + phrase.english.size();
        if (html.substr(i).starts_with(phrase.english) && (end == html.size() || !IsWordByte(html[end]))) {
          match = &phrase;
          break;
        }
      }
    }
    if (match) {
      out += *match->text;
      i += match->english.size();
      ++stats.replaced;
    } else {
      out.push_back(html[i++]);
    }
  }
  return out;
}

std::string TranslateCredits(std::string_view html, const Catalog& catalog, ApplyStats& stats) {
  std::string out;
  size_t copied = 0;
  for (const CreditHeading& heading : ReadCreditHeadings(html)) {
    const std::string_view raw = html.substr(heading.begin, heading.end - heading.begin);
    const std::string_view trimmed = TrimHeading(raw);
    if (!HasLetter(trimmed)) {
      continue;
    }
    if (const std::string* text = Translate(catalog, trimmed, trimmed, &stats)) {
      const size_t lead = size_t(trimmed.data() - raw.data());
      out.append(html.substr(copied, heading.begin + lead - copied));
      out += *text;
      copied = heading.begin + lead + trimmed.size();
    }
  }
  out.append(html.substr(copied));
  return TranslatePhrases(out, CreditPhrases(catalog), stats);
}

std::vector<uint8_t> TranslateHtml(std::span<const uint8_t> bytes, const Catalog& credits, ApplyStats& stats) {
  std::string_view html(reinterpret_cast<const char*>(bytes.data()), bytes.size());
  const bool bom = html.starts_with("\xEF\xBB\xBF");
  if (bom) {
    html.remove_prefix(3);
  }
  const std::string translated = TranslateCredits(html, credits, stats);
  std::vector<uint8_t> out;
  if (bom) {
    out = {0xEF, 0xBB, 0xBF};
  }
  out.insert(out.end(), translated.begin(), translated.end());
  return out;
}

}  // namespace

std::string Sha256Hex(std::span<const uint8_t> bytes) {
  Sha256 hash;
  hash.Update(bytes.data(), bytes.size());
  const Sha256Digest digest = hash.Finish();
  static constexpr char kDigits[] = "0123456789abcdef";
  std::string hex;
  for (const uint8_t b : digest) {
    hex.push_back(kDigits[b >> 4]);
    hex.push_back(kDigits[b & 15]);
  }
  return hex;
}

std::optional<BuiltResource> BuildStringTable(std::span<const uint8_t> english, const Catalog& catalog) {
  std::optional<StringTable> table = ReadStringTable(english);
  if (!table) {
    return std::nullopt;
  }
  BuiltResource built;
  for (size_t i = 0; i < table->strings.size(); ++i) {
    const std::string source = Utf16ToUtf8(table->strings[i]);
    if (!HasLetter(source)) {
      continue;
    }
    if (const std::string* text = Translate(catalog, table->names[i], source, &built.stats); text && !text->empty()) {
      table->strings[i] = Utf8ToUtf16(*text);
    }
  }
  built.bytes = WriteStringTable(*table);
  return built;
}

std::optional<BuiltResource> BuildSubtitles(std::span<const uint8_t> english, const Catalog& catalog) {
  std::optional<Archive> archive = ReadArchive(english);
  if (!archive) {
    return std::nullopt;
  }
  BuiltResource built;
  for (auto& [name, bytes] : archive->files) {
    if (!EndsWith(name, u".xml")) {
      continue;
    }
    std::string_view xml(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    const bool bom = xml.starts_with("\xEF\xBB\xBF");
    if (bom) {
      xml.remove_prefix(3);
    }
    const std::string translated = TranslateSubtitleFile(xml, Utf16ToUtf8(name), catalog, built.stats);
    std::vector<uint8_t> out;
    if (bom) {
      out = {0xEF, 0xBB, 0xBF};
    }
    out.insert(out.end(), translated.begin(), translated.end());
    bytes = std::move(out);
  }
  built.bytes = WriteArchive(*archive);
  return built;
}

std::optional<BuiltResource> BuildScene(std::span<const uint8_t> english, const Catalog& scenes, const Catalog& credits,
                                        std::span<const uint8_t> spanish_scene) {
  std::optional<Archive> archive = ReadArchive(english);
  if (!archive) {
    return std::nullopt;
  }
  const std::optional<Archive> spanish = spanish_scene.empty() ? std::nullopt : ReadArchive(spanish_scene);
  BuiltResource built;
  for (auto& [name, bytes] : archive->files) {
    const std::string file = Utf16ToUtf8(name);
    if (EndsWith(name, u".xus")) {
      std::optional<SceneStrings> table = ReadSceneStrings(bytes);
      if (!table) {
        return std::nullopt;
      }
      for (auto& [key, value] : table->pairs) {
        const std::string key8 = Utf16ToUtf8(key);
        const std::string value8 = Utf16ToUtf8(value);
        if (!(key8.ends_with(".Text") || key8.ends_with(".ItemsText")) || !HasLetter(value8)) {
          continue;
        }
        if (const std::string* text = Translate(scenes, file + "|" + key8, value8, &built.stats)) {
          value = Utf8ToUtf16(*text);
        }
      }
      bytes = WriteSceneStrings(*table);
    } else if (EndsWith(name, u".html")) {
      bytes = TranslateHtml(bytes, credits, built.stats);
    } else if (spanish) {
      for (const StampImage& stamp : kStampImages) {
        if (name != stamp.name) {
          continue;
        }
        for (const auto& [spanish_name, spanish_bytes] : spanish->files) {
          if (spanish_name == stamp.name && Sha256Hex(spanish_bytes) == stamp.sha256) {
            bytes = spanish_bytes;
            ++built.stats.replaced;
          }
        }
      }
    }
  }
  built.bytes = WriteArchive(*archive);
  return built;
}

std::optional<BuiltResource> BuildFreeForAllScene(std::span<const uint8_t> english, const Catalog& credits) {
  std::optional<Archive> archive = ReadArchive(english);
  if (!archive) {
    return std::nullopt;
  }
  BuiltResource built;
  for (auto& [name, bytes] : archive->files) {
    if (EndsWith(name, u".xus")) {
      std::optional<SceneStrings> table = ReadSceneStrings(bytes);
      if (!table || !table->pairs.empty()) {
        return std::nullopt;
      }
    } else if (EndsWith(name, u".html")) {
      bytes = TranslateHtml(bytes, credits, built.stats);
    }
  }
  built.bytes = WriteArchive(*archive);
  return built;
}

std::optional<BuiltResource> BuildNeutralScene(std::span<const uint8_t> neutral, const Catalog& scenes) {
  std::optional<Archive> archive = ReadArchive(neutral);
  if (!archive) {
    return std::nullopt;
  }
  BuiltResource built;
  for (auto& [name, bytes] : archive->files) {
    if (!EndsWith(name, u".xur")) {
      continue;
    }
    if (name == kMultiplayerPopup) {
      if (auto trimmed = RemoveSystemLinkEntry(bytes)) {
        bytes = std::move(*trimmed);
      }
    }
    const std::string prefix = Utf16ToUtf8(name.substr(0, name.size() - 4)) + ".xus|";
    std::vector<XurElement> elements;
    std::vector<XurTextEdit> edits;
    for (const auto& [key, row] : scenes.rows) {
      if (!key.starts_with(prefix) || !key.ends_with(".Text")) {
        continue;
      }
      if (elements.empty()) {
        elements = ReadXurElements(bytes);
      }
      const std::string_view path = std::string_view(key).substr(prefix.size(), key.size() - prefix.size() - 5);
      const XurElement* element = FindXurElement(elements, path);
      if (!element || !element->text_offset) {
        ++built.stats.untouched;
        continue;
      }
      if (const std::string* text = Translate(scenes, key, Utf16ToUtf8(element->text), &built.stats)) {
        edits.push_back({element->text_offset, Utf8ToUtf16(*text)});
      }
    }
    if (edits.empty()) {
      continue;
    }
    std::optional<std::vector<uint8_t>> rewritten = RewriteXurTexts(bytes, edits);
    if (!rewritten) {
      return std::nullopt;
    }
    std::optional<std::vector<uint8_t>> fitted = FitXurLayout(*rewritten, built.layout);
    bytes = fitted ? std::move(*fitted) : std::move(*rewritten);
  }
  built.bytes = WriteArchive(*archive);
  return built;
}

std::optional<BuiltResource> BuildTrimmedNeutralScene(std::span<const uint8_t> neutral) {
  std::optional<Archive> archive = ReadArchive(neutral);
  if (!archive) {
    return std::nullopt;
  }
  BuiltResource built;
  for (auto& [name, bytes] : archive->files) {
    if (name != kMultiplayerPopup) {
      continue;
    }
    if (auto trimmed = RemoveSystemLinkEntry(bytes)) {
      bytes = std::move(*trimmed);
      ++built.stats.replaced;
    }
  }
  built.bytes = built.stats.replaced ? WriteArchive(*archive) : std::vector<uint8_t>(neutral.begin(), neutral.end());
  return built;
}

}  // namespace crackdown::localization

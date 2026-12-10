#include "localization/online_names.h"

#include <algorithm>
#include <iterator>
#include <string>
#include <vector>

#include "localization/text_catalog.h"
#include "localization/text_formats.h"
#include "sha256.h"

namespace crackdown::localization {
namespace {

struct Row {
  std::string_view language;
  std::string_view key;
  std::u16string_view text;
};

constexpr Row kRows[] = {
#include "localization/online_names_table.inc"
};

// The English label the Free-For-All pack's Settings tab ships in its scenes.
constexpr std::string_view kNeutralKey = "menuHud_3.xus|Menu.Menu.Tab1.liveSetup.Text";
constexpr std::string_view kNeutralEnglish = "Xbox Live Settings";
constexpr std::string_view kNeutralOnline = "Online Settings";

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

}  // namespace

bool HasOnlineNames(std::string_view language_key) {
  return std::any_of(std::begin(kRows), std::end(kRows), [&](const Row& row) { return row.language == language_key; });
}

std::optional<std::u16string_view> OnlineText(std::string_view language_key, std::string_view key) {
  for (const Row& row : kRows) {
    if (row.language == language_key && row.key == key) {
      return row.text;
    }
  }
  return std::nullopt;
}

std::optional<BuiltResource> BuildOnlineStrings(std::span<const uint8_t> table_bytes, std::string_view language_key) {
  std::optional<StringTable> table = ReadStringTable(table_bytes);
  if (!table) {
    return std::nullopt;
  }
  BuiltResource built;
  for (const Row& row : kRows) {
    if (row.language != language_key || !row.key.starts_with("IDS_")) {
      continue;
    }
    bool found = false;
    for (size_t i = 0; i < table->names.size(); ++i) {
      if (table->names[i] == row.key) {
        table->strings[i] = std::u16string(row.text);
        ++built.stats.replaced;
        found = true;
      }
    }
    if (!found) {
      ++built.stats.untouched;
    }
  }
  built.bytes = WriteStringTable(*table);
  return built;
}

std::optional<BuiltResource> BuildOnlineScenes(std::span<const uint8_t> archive_bytes, std::string_view language_key) {
  std::optional<Archive> archive = ReadArchive(archive_bytes);
  if (!archive) {
    return std::nullopt;
  }
  BuiltResource built;
  for (auto& [name, bytes] : archive->files) {
    if (!EndsWith(name, u".xus")) {
      continue;
    }
    std::optional<SceneStrings> strings = ReadSceneStrings(bytes);
    if (!strings) {
      return std::nullopt;
    }
    const std::string file = Utf16ToUtf8(name);
    bool changed = false;
    for (auto& [key, value] : strings->pairs) {
      const std::string qualified = file + "|" + Utf16ToUtf8(key);
      for (const Row& row : kRows) {
        if (row.language == language_key && row.key == qualified) {
          value = std::u16string(row.text);
          ++built.stats.replaced;
          changed = true;
          break;
        }
      }
    }
    if (changed) {
      bytes = WriteSceneStrings(*strings);
    }
  }
  built.bytes = WriteArchive(*archive);
  return built;
}

std::string OnlineNamesDigest() {
  Sha256 hash;
  for (const Row& row : kRows) {
    hash.Update(row.language.data(), row.language.size());
    hash.Update(row.key.data(), row.key.size());
    hash.Update(reinterpret_cast<const char*>(row.text.data()), row.text.size() * sizeof(char16_t));
  }
  hash.Update(kNeutralOnline.data(), kNeutralOnline.size());
  const Sha256Digest digest = hash.Finish();
  static constexpr char kDigits[] = "0123456789abcdef";
  std::string hex;
  for (const uint8_t b : digest) {
    hex.push_back(kDigits[b >> 4]);
    hex.push_back(kDigits[b & 15]);
  }
  return hex;
}

const Catalog& OnlineNeutralCatalog() {
  static const Catalog catalog = [] {
    Catalog built;
    built.rows[std::string(kNeutralKey)] = {Fingerprint(kNeutralEnglish), std::string(kNeutralOnline), false};
    return built;
  }();
  return catalog;
}

}  // namespace crackdown::localization

#include "localization/text_catalog.h"

#include <algorithm>

#include "sha256.h"

namespace crackdown {
extern const EmbeddedFile kPtBrCatalogFiles[];
}  // namespace crackdown

namespace crackdown::localization {
namespace {

std::string Hex(const uint8_t* bytes, size_t count) {
  static constexpr char kDigits[] = "0123456789abcdef";
  std::string out;
  out.reserve(count * 2);
  for (size_t i = 0; i < count; ++i) {
    out.push_back(kDigits[bytes[i] >> 4]);
    out.push_back(kDigits[bytes[i] & 15]);
  }
  return out;
}

const EmbeddedFile* FindFile(const EmbeddedFile* files, std::string_view name) {
  for (const EmbeddedFile* file = files; file && file->name; ++file) {
    if (name == file->name) {
      return file;
    }
  }
  return nullptr;
}

}  // namespace

ApplyStats& ApplyStats::operator+=(const ApplyStats& other) {
  replaced += other.replaced;
  kept += other.kept;
  stale += other.stale;
  untouched += other.untouched;
  return *this;
}

std::string_view CatalogFileName(CatalogKind kind) {
  switch (kind) {
    case CatalogKind::kGameStrings:
      return "game_strings.tsv";
    case CatalogKind::kGameStringsDlc:
      return "game_strings_dlc.tsv";
    case CatalogKind::kSubtitles:
      return "subtitles.tsv";
    case CatalogKind::kScenes:
      return "scenes.tsv";
    case CatalogKind::kDlcScenes:
      return "dlc_scenes.tsv";
    case CatalogKind::kCredits:
      return "credits.tsv";
    case CatalogKind::kAchievements:
      return "achievements.tsv";
  }
  return {};
}

std::string Fingerprint(std::string_view utf8) {
  Sha256 hash;
  hash.Update(utf8.data(), utf8.size());
  const Sha256Digest digest = hash.Finish();
  return Hex(digest.data(), 8);
}

bool DecodeText(std::string_view escaped, std::string& out) {
  out.clear();
  for (size_t i = 0; i < escaped.size(); ++i) {
    if (escaped[i] != '\\') {
      out.push_back(escaped[i]);
      continue;
    }
    if (++i >= escaped.size()) {
      return false;
    }
    switch (escaped[i]) {
      case '\\':
        out.push_back('\\');
        break;
      case 'n':
        out.push_back('\n');
        break;
      case 'r':
        out.push_back('\r');
        break;
      case 't':
        out.push_back('\t');
        break;
      case 's':
        out.push_back(' ');
        break;
      default:
        return false;
    }
  }
  return true;
}

Catalog ParseCatalog(std::string_view tsv) {
  Catalog catalog;
  size_t start = 0;
  uint32_t number = 0;
  while (start < tsv.size()) {
    size_t end = tsv.find('\n', start);
    if (end == std::string_view::npos) {
      end = tsv.size();
    }
    std::string_view line = tsv.substr(start, end - start);
    start = end + 1;
    ++number;
    if (!line.empty() && line.back() == '\r') {
      line.remove_suffix(1);
    }
    if (line.empty() || line.front() == '#') {
      continue;
    }
    const size_t first = line.find('\t');
    const size_t second = first == std::string_view::npos ? first : line.find('\t', first + 1);
    if (second == std::string_view::npos || line.find('\t', second + 1) != std::string_view::npos) {
      catalog.errors.push_back("line " + std::to_string(number) + ": expected key, source and text");
      continue;
    }
    const std::string_view key = line.substr(0, first);
    const std::string_view source = line.substr(first + 1, second - first - 1);
    const std::string_view text = line.substr(second + 1);
    CatalogRow row;
    row.source = std::string(source);
    if (text == "=") {
      row.keep_english = true;
    } else if (!DecodeText(text, row.text)) {
      catalog.errors.push_back("line " + std::to_string(number) + ": bad escape");
      continue;
    }
    const bool hex = source.size() == 16 && std::all_of(source.begin(), source.end(), [](char c) {
                       return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
                     });
    if (key.empty() || !hex || (!row.keep_english && row.text.empty())) {
      catalog.errors.push_back("line " + std::to_string(number) + ": empty key, text or malformed source");
      continue;
    }
    if (!catalog.rows.emplace(std::string(key), std::move(row)).second) {
      catalog.errors.push_back("line " + std::to_string(number) + ": duplicate key " + std::string(key));
    }
  }
  return catalog;
}

const std::string* Translate(const Catalog& catalog, std::string_view key, std::string_view english,
                             ApplyStats* stats) {
  ApplyStats ignored;
  ApplyStats& out = stats ? *stats : ignored;
  const auto found = catalog.rows.find(std::string(key));
  if (found == catalog.rows.end()) {
    ++out.untouched;
    return nullptr;
  }
  if (found->second.source != Fingerprint(english)) {
    ++out.stale;
    return nullptr;
  }
  if (found->second.keep_english) {
    ++out.kept;
    return nullptr;
  }
  ++out.replaced;
  return &found->second.text;
}

Catalog LoadCatalog(CatalogKind kind, const EmbeddedFile* files) {
  const EmbeddedFile* file = FindFile(files, CatalogFileName(kind));
  if (!file) {
    Catalog missing;
    missing.errors.push_back(std::string(CatalogFileName(kind)) + " is not embedded");
    return missing;
  }
  return ParseCatalog(std::string_view(reinterpret_cast<const char*>(file->data), file->size));
}

const Catalog& PortugueseCatalog(CatalogKind kind) {
  static const Catalog catalogs[] = {
      LoadCatalog(CatalogKind::kGameStrings, kPtBrCatalogFiles),
      LoadCatalog(CatalogKind::kGameStringsDlc, kPtBrCatalogFiles),
      LoadCatalog(CatalogKind::kSubtitles, kPtBrCatalogFiles),
      LoadCatalog(CatalogKind::kScenes, kPtBrCatalogFiles),
      LoadCatalog(CatalogKind::kDlcScenes, kPtBrCatalogFiles),
      LoadCatalog(CatalogKind::kCredits, kPtBrCatalogFiles),
      LoadCatalog(CatalogKind::kAchievements, kPtBrCatalogFiles),
  };
  return catalogs[static_cast<size_t>(kind)];
}

std::string PortugueseCatalogDigest() {
  Sha256 hash;
  for (const EmbeddedFile* file = kPtBrCatalogFiles; file->name; ++file) {
    hash.Update(file->name, std::char_traits<char>::length(file->name) + 1);
    hash.Update(file->data, file->size);
  }
  const Sha256Digest digest = hash.Finish();
  return Hex(digest.data(), digest.size());
}

std::u16string Utf8ToUtf16(std::string_view utf8) {
  std::u16string out;
  out.reserve(utf8.size());
  for (size_t i = 0; i < utf8.size();) {
    const uint8_t c = uint8_t(utf8[i]);
    const size_t length = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : 4;
    uint32_t code = length == 1 ? c : c & (0xFF >> (length + 1));
    for (size_t k = 1; k < length && i + k < utf8.size(); ++k) {
      code = (code << 6) | (uint8_t(utf8[i + k]) & 0x3F);
    }
    i += length;
    if (code >= 0x10000) {
      code -= 0x10000;
      out.push_back(char16_t(0xD800 + (code >> 10)));
      out.push_back(char16_t(0xDC00 + (code & 0x3FF)));
    } else {
      out.push_back(char16_t(code));
    }
  }
  return out;
}

std::string Utf16ToUtf8(std::u16string_view utf16) {
  std::string out;
  out.reserve(utf16.size());
  for (size_t i = 0; i < utf16.size(); ++i) {
    uint32_t code = utf16[i];
    if (code >= 0xD800 && code < 0xDC00 && i + 1 < utf16.size()) {
      code = 0x10000 + ((code - 0xD800) << 10) + (uint32_t(utf16[++i]) - 0xDC00);
    }
    if (code < 0x80) {
      out.push_back(char(code));
    } else if (code < 0x800) {
      out.push_back(char(0xC0 | (code >> 6)));
      out.push_back(char(0x80 | (code & 0x3F)));
    } else if (code < 0x10000) {
      out.push_back(char(0xE0 | (code >> 12)));
      out.push_back(char(0x80 | ((code >> 6) & 0x3F)));
      out.push_back(char(0x80 | (code & 0x3F)));
    } else {
      out.push_back(char(0xF0 | (code >> 18)));
      out.push_back(char(0x80 | ((code >> 12) & 0x3F)));
      out.push_back(char(0x80 | ((code >> 6) & 0x3F)));
      out.push_back(char(0x80 | (code & 0x3F)));
    }
  }
  return out;
}

}  // namespace crackdown::localization

#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "embedded_file.h"

namespace crackdown::localization {

// One catalog per kind of record, as localization/pt-BR/<kind>.tsv names them.
enum class CatalogKind : uint8_t {
  kGameStrings,
  kGameStringsDlc,
  kSubtitles,
  kScenes,
  kDlcScenes,
  kCredits,
  kAchievements,
};
inline constexpr CatalogKind kCatalogKinds[] = {CatalogKind::kGameStrings, CatalogKind::kGameStringsDlc,
                                                CatalogKind::kSubtitles,   CatalogKind::kScenes,
                                                CatalogKind::kDlcScenes,   CatalogKind::kCredits,
                                                CatalogKind::kAchievements};
std::string_view CatalogFileName(CatalogKind kind);

// A row of `key<TAB>source<TAB>text`: source is the first 16 hex digits of the SHA-256 of the English record (UTF-8),
// text the translation; `=` keeps the English on purpose.
// Credits rows keyed `phrase|<English>` translate that phrase wherever it stands as whole words in a credits paragraph.
inline constexpr std::string_view kCreditPhrasePrefix = "phrase|";

struct CatalogRow {
  std::string source;
  std::string text;
  bool keep_english = false;
};

struct Catalog {
  std::unordered_map<std::string, CatalogRow> rows;
  std::vector<std::string> errors;
};

// What applying a catalog to one resource did. A stale row's English changed since it was translated, so the English
// stays.
struct ApplyStats {
  uint32_t replaced = 0;
  uint32_t kept = 0;
  uint32_t stale = 0;
  uint32_t untouched = 0;

  ApplyStats& operator+=(const ApplyStats& other);
};

std::string Fingerprint(std::string_view utf8);

// Decodes `\n`, `\r`, `\t`, `\s` (a space, used for trailing ones) and `\\`. False on any other escape.
bool DecodeText(std::string_view escaped, std::string& out);

// Comment lines start with '#'; blank lines are ignored. A malformed line becomes an error and is skipped.
Catalog ParseCatalog(std::string_view tsv);

// The translation of `key` when its row matches `english`; null for no row, a stale row or a row keeping the English.
const std::string* Translate(const Catalog& catalog, std::string_view key, std::string_view english,
                             ApplyStats* stats);

// The embedded Brazilian Portuguese catalogs, parsed once. `files` defaults to the build's embedded table.
const Catalog& PortugueseCatalog(CatalogKind kind);
Catalog LoadCatalog(CatalogKind kind, const EmbeddedFile* files);
// A hash of every embedded catalog, for cache stamps.
std::string PortugueseCatalogDigest();

std::u16string Utf8ToUtf16(std::string_view utf8);
std::string Utf16ToUtf8(std::u16string_view utf16);

}  // namespace crackdown::localization

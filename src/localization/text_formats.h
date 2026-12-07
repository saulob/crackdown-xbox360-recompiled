#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Crackdown's localized text containers. Every reader checks its bounds and returns nothing for data it does not
// fully understand; every writer reproduces an unchanged input byte for byte.
namespace crackdown::localization {

// GameStrings.str and GameStrings_DLC.str (LSB2, little-endian): a 0x24-byte header, the string section (size, count,
// count entries of u16 id and u32 offset in UTF-16 units, an 0xFFFF sentinel holding the unit total, the UTF-16LE pool
// and one more NUL), then the IDS_ name section and a comment section, which the game never changes in size.
struct StringTable {
  std::vector<uint8_t> header;
  std::vector<uint16_t> ids;
  std::vector<std::u16string> strings;
  std::vector<std::string> names;
  std::vector<uint8_t> tail;
};
std::optional<StringTable> ReadStringTable(std::span<const uint8_t> data);
std::vector<uint8_t> WriteStringTable(const StringTable& table);

// XZP (XUIZ, big-endian): a table of (size, offset, UTF-16BE name) and the file data.
struct Archive {
  uint32_t version = 1;
  std::vector<std::pair<std::u16string, std::vector<uint8_t>>> files;
};
std::optional<Archive> ReadArchive(std::span<const uint8_t> data);
std::vector<uint8_t> WriteArchive(const Archive& archive);

// XUS (XUIS, big-endian): pairs of length-prefixed UTF-16BE value and key.
struct SceneStrings {
  uint16_t version = 1;
  std::vector<std::pair<std::u16string, std::u16string>> pairs;  // (key, value)
};
std::optional<SceneStrings> ReadSceneStrings(std::span<const uint8_t> data);
std::vector<uint8_t> WriteSceneStrings(const SceneStrings& table);

// A subtitle file's <dialog> lines: the identity is the _locID_text comment ("#n" without one) and the position.
struct SubtitleLine {
  std::string loc_id;
  std::string text;      // as written in the XML
  size_t text_begin = 0;  // byte range of `text` in the file
  size_t text_end = 0;
};
std::vector<SubtitleLine> ReadSubtitleLines(std::string_view xml);

// Credits HTML role headings: the text of <b>...</b> and <u>...</u>.
struct CreditHeading {
  size_t begin = 0;
  size_t end = 0;
};
std::vector<CreditHeading> ReadCreditHeadings(std::string_view html);

std::string XmlUnescape(std::string_view text);
std::string XmlEscape(std::string_view text);
// ASCII whitespace and U+00A0 trimmed from both ends, as the catalog keys credit headings.
std::string_view TrimHeading(std::string_view text);

}  // namespace crackdown::localization

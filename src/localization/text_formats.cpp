#include "localization/text_formats.h"

#include <algorithm>
#include <cctype>

namespace crackdown::localization {
namespace {

class Reader {
 public:
  explicit Reader(std::span<const uint8_t> data) : data_(data) {}

  bool Has(size_t offset, size_t count) const { return offset <= data_.size() && count <= data_.size() - offset; }
  uint16_t Le16(size_t at) const { return uint16_t(data_[at] | data_[at + 1] << 8); }
  uint32_t Le32(size_t at) const { return uint32_t(Le16(at)) | uint32_t(Le16(at + 2)) << 16; }
  uint16_t Be16(size_t at) const { return uint16_t(data_[at] << 8 | data_[at + 1]); }
  uint32_t Be32(size_t at) const { return uint32_t(Be16(at)) << 16 | Be16(at + 2); }
  std::span<const uint8_t> Bytes(size_t at, size_t count) const { return data_.subspan(at, count); }

 private:
  std::span<const uint8_t> data_;
};

void PutLe16(std::vector<uint8_t>& out, uint16_t v) {
  out.push_back(uint8_t(v));
  out.push_back(uint8_t(v >> 8));
}
void PutLe32(std::vector<uint8_t>& out, uint32_t v) {
  PutLe16(out, uint16_t(v));
  PutLe16(out, uint16_t(v >> 16));
}
void PutBe16(std::vector<uint8_t>& out, uint16_t v) {
  out.push_back(uint8_t(v >> 8));
  out.push_back(uint8_t(v));
}
void PutBe32(std::vector<uint8_t>& out, uint32_t v) {
  PutBe16(out, uint16_t(v >> 16));
  PutBe16(out, uint16_t(v));
}
void SetLe32(std::vector<uint8_t>& out, size_t at, uint32_t v) {
  for (int i = 0; i < 4; ++i) {
    out[at + size_t(i)] = uint8_t(v >> (8 * i));
  }
}

std::u16string ReadUtf16Be(const Reader& r, size_t at, size_t units) {
  std::u16string text(units, u'\0');
  for (size_t i = 0; i < units; ++i) {
    text[i] = char16_t(r.Be16(at + i * 2));
  }
  return text;
}

void PutUtf16Be(std::vector<uint8_t>& out, std::u16string_view text) {
  for (const char16_t c : text) {
    PutBe16(out, uint16_t(c));
  }
}

constexpr size_t kStringSection = 0x24;

}  // namespace

std::optional<StringTable> ReadStringTable(std::span<const uint8_t> data) {
  const Reader r(data);
  if (!r.Has(0, kStringSection + 8) || !std::equal(data.begin(), data.begin() + 4, "LSB2")) {
    return std::nullopt;
  }
  const uint32_t section_a = r.Le32(0x14);
  const uint32_t section_b = r.Le32(0x18);
  const uint32_t section_c = r.Le32(0x1C);
  if (section_a != kStringSection || section_c < section_b || section_c > data.size()) {
    return std::nullopt;
  }
  const uint32_t size = r.Le32(section_a);
  const uint32_t count = r.Le32(section_a + 4);
  const size_t entries = section_a + 8;
  if (uint64_t(section_a) + size != section_b || count > 0xFFFF || !r.Has(entries, (size_t(count) + 1) * 6)) {
    return std::nullopt;
  }
  const size_t pool = entries + (size_t(count) + 1) * 6;
  const uint32_t total = r.Le32(entries + count * 6 + 2);
  if (r.Le16(entries + count * 6) != 0xFFFF || pool > section_b || (section_b - pool) != size_t(total) * 2 + 2 ||
      r.Le16(section_b - 2) != 0) {
    return std::nullopt;
  }
  StringTable table;
  table.header.assign(data.begin(), data.begin() + kStringSection);
  for (uint32_t i = 0; i < count; ++i) {
    table.ids.push_back(r.Le16(entries + i * 6));
    const uint32_t offset = r.Le32(entries + i * 6 + 2);
    if (offset >= total) {
      return std::nullopt;
    }
    std::u16string text;
    for (size_t unit = offset; unit < total && r.Le16(pool + unit * 2) != 0; ++unit) {
      text.push_back(char16_t(r.Le16(pool + unit * 2)));
    }
    table.strings.push_back(std::move(text));
  }
  if (!r.Has(section_b, 8) || r.Le32(section_b + 4) != count || !r.Has(section_b + 8, size_t(count) * 8)) {
    return std::nullopt;
  }
  const size_t names = section_b + 8 + size_t(count) * 8;
  for (uint32_t i = 0; i < count; ++i) {
    const size_t at = names + r.Le32(section_b + 8 + i * 8 + 4);
    std::string name;
    size_t p = at;
    while (p < section_c && data[p] != 0) {
      name.push_back(char(data[p++]));
    }
    if (p >= section_c) {
      return std::nullopt;
    }
    table.names.push_back(std::move(name));
  }
  table.tail.assign(data.begin() + section_b, data.end());
  return table;
}

std::vector<uint8_t> WriteStringTable(const StringTable& table) {
  std::vector<uint8_t> pool;
  std::vector<uint8_t> entries;
  for (size_t i = 0; i < table.strings.size(); ++i) {
    PutLe16(entries, table.ids[i]);
    PutLe32(entries, uint32_t(pool.size() / 2));
    for (const char16_t c : table.strings[i]) {
      PutLe16(pool, uint16_t(c));
    }
    PutLe16(pool, 0);
  }
  PutLe16(entries, 0xFFFF);
  PutLe32(entries, uint32_t(pool.size() / 2));
  PutLe16(pool, 0);
  std::vector<uint8_t> out = table.header;
  PutLe32(out, uint32_t(8 + entries.size() + pool.size()));
  PutLe32(out, uint32_t(table.ids.size()));
  out.insert(out.end(), entries.begin(), entries.end());
  out.insert(out.end(), pool.begin(), pool.end());
  const uint32_t old_b = uint32_t(table.header[0x18] | table.header[0x19] << 8 | table.header[0x1A] << 16 |
                                  uint32_t(table.header[0x1B]) << 24);
  const uint32_t old_c = uint32_t(table.header[0x1C] | table.header[0x1D] << 8 | table.header[0x1E] << 16 |
                                  uint32_t(table.header[0x1F]) << 24);
  const uint32_t new_b = uint32_t(out.size());
  SetLe32(out, 0x18, new_b);
  SetLe32(out, 0x1C, old_c - old_b + new_b);
  out.insert(out.end(), table.tail.begin(), table.tail.end());
  return out;
}

std::optional<Archive> ReadArchive(std::span<const uint8_t> data) {
  const Reader r(data);
  if (!r.Has(0, 0x16) || !std::equal(data.begin(), data.begin() + 4, "XUIZ")) {
    return std::nullopt;
  }
  Archive archive;
  archive.version = r.Be32(4);
  const uint32_t table_size = r.Be32(16);
  const uint16_t count = r.Be16(20);
  const size_t base = 0x16 + size_t(table_size);
  if (base > data.size()) {
    return std::nullopt;
  }
  size_t p = 0x16;
  for (uint16_t i = 0; i < count; ++i) {
    if (!r.Has(p, 9) || p + 9 > base) {
      return std::nullopt;
    }
    const uint32_t size = r.Be32(p);
    const uint32_t offset = r.Be32(p + 4);
    const size_t length = data[p + 8];
    p += 9;
    if (p + length * 2 > base || !r.Has(base + size_t(offset), size)) {
      return std::nullopt;
    }
    std::u16string name = ReadUtf16Be(r, p, length);
    p += length * 2;
    const auto bytes = r.Bytes(base + offset, size);
    archive.files.emplace_back(std::move(name), std::vector<uint8_t>(bytes.begin(), bytes.end()));
  }
  return archive;
}

std::vector<uint8_t> WriteArchive(const Archive& archive) {
  std::vector<uint8_t> table;
  uint32_t offset = 0;
  for (const auto& [name, bytes] : archive.files) {
    PutBe32(table, uint32_t(bytes.size()));
    PutBe32(table, offset);
    table.push_back(uint8_t(name.size()));
    PutUtf16Be(table, name);
    offset += uint32_t(bytes.size());
  }
  std::vector<uint8_t> out = {'X', 'U', 'I', 'Z'};
  PutBe32(out, archive.version);
  PutBe32(out, uint32_t(0x16 + table.size() + offset));
  PutBe32(out, 0);
  PutBe32(out, uint32_t(table.size()));
  PutBe16(out, uint16_t(archive.files.size()));
  out.insert(out.end(), table.begin(), table.end());
  for (const auto& file : archive.files) {
    out.insert(out.end(), file.second.begin(), file.second.end());
  }
  return out;
}

std::optional<SceneStrings> ReadSceneStrings(std::span<const uint8_t> data) {
  const Reader r(data);
  if (!r.Has(0, 12) || !std::equal(data.begin(), data.begin() + 4, "XUIS")) {
    return std::nullopt;
  }
  SceneStrings table;
  table.version = r.Be16(4);
  const uint16_t count = r.Be16(10);
  size_t p = 12;
  for (uint16_t i = 0; i < count; ++i) {
    std::u16string values[2];
    for (std::u16string& value : values) {
      if (!r.Has(p, 2) || !r.Has(p + 2, size_t(r.Be16(p)) * 2)) {
        return std::nullopt;
      }
      value = ReadUtf16Be(r, p + 2, r.Be16(p));
      p += 2 + value.size() * 2;
    }
    table.pairs.emplace_back(std::move(values[1]), std::move(values[0]));
  }
  return table;
}

std::vector<uint8_t> WriteSceneStrings(const SceneStrings& table) {
  std::vector<uint8_t> body;
  for (const auto& [key, value] : table.pairs) {
    for (const std::u16string* text : {&value, &key}) {
      PutBe16(body, uint16_t(text->size()));
      PutUtf16Be(body, *text);
    }
  }
  std::vector<uint8_t> out = {'X', 'U', 'I', 'S'};
  PutBe16(out, table.version);
  PutBe32(out, uint32_t(12 + body.size()));
  PutBe16(out, uint16_t(table.pairs.size()));
  out.insert(out.end(), body.begin(), body.end());
  return out;
}

std::vector<SubtitleLine> ReadSubtitleLines(std::string_view xml) {
  std::vector<SubtitleLine> lines;
  constexpr std::string_view kOpen = "<dialog";
  constexpr std::string_view kClose = "</dialog>";
  constexpr std::string_view kLocId = "_locID_text=\"";
  size_t p = 0;
  while ((p = xml.find(kOpen, p)) != std::string_view::npos) {
    const size_t after = p + kOpen.size();
    const bool word = after < xml.size() && (std::isalnum(uint8_t(xml[after])) || xml[after] == '_');
    const size_t tag_end = xml.find('>', after);
    if (word || tag_end == std::string_view::npos) {
      p = after;
      continue;
    }
    size_t text_begin = tag_end + 1;
    std::string_view comment;
    if (xml.substr(text_begin).starts_with("<!--")) {
      const size_t comment_end = xml.find("-->", text_begin + 4);
      if (comment_end != std::string_view::npos) {
        comment = xml.substr(text_begin, comment_end + 3 - text_begin);
        text_begin = comment_end + 3;
      }
    }
    const size_t text_end = xml.find(kClose, text_begin);
    if (text_end == std::string_view::npos) {
      break;
    }
    SubtitleLine line;
    if (const size_t id = comment.find(kLocId); id != std::string_view::npos) {
      const size_t id_end = comment.find('"', id + kLocId.size());
      line.loc_id = std::string(comment.substr(id + kLocId.size(), id_end - id - kLocId.size()));
    } else {
      line.loc_id = "#" + std::to_string(lines.size());
    }
    line.text = std::string(xml.substr(text_begin, text_end - text_begin));
    line.text_begin = text_begin;
    line.text_end = text_end;
    lines.push_back(std::move(line));
    p = text_end + kClose.size();
  }
  return lines;
}

std::vector<CreditHeading> ReadCreditHeadings(std::string_view html) {
  std::vector<CreditHeading> headings;
  for (size_t p = 0; (p = html.find('<', p)) != std::string_view::npos;) {
    const std::string_view at = html.substr(p);
    if (!at.starts_with("<b>") && !at.starts_with("<u>")) {
      ++p;
      continue;
    }
    const size_t begin = p + 3;
    const size_t end = html.find('<', begin);
    if (end == std::string_view::npos) {
      break;
    }
    const std::string_view closing = html.substr(end);
    if (end > begin && (closing.starts_with("</b>") || closing.starts_with("</u>"))) {
      headings.push_back({begin, end});
    }
    p = end;
  }
  return headings;
}

std::string XmlUnescape(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  constexpr std::pair<std::string_view, char> kEntities[] = {
      {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'}, {"&apos;", '\''}, {"&amp;", '&'}};
  for (size_t i = 0; i < text.size();) {
    bool matched = false;
    if (text[i] == '&') {
      for (const auto& [entity, c] : kEntities) {
        if (text.substr(i).starts_with(entity)) {
          out.push_back(c);
          i += entity.size();
          matched = true;
          break;
        }
      }
    }
    if (!matched) {
      out.push_back(text[i++]);
    }
  }
  return out;
}

std::string XmlEscape(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  for (const char c : text) {
    switch (c) {
      case '&':
        out += "&amp;";
        break;
      case '<':
        out += "&lt;";
        break;
      case '>':
        out += "&gt;";
        break;
      default:
        out.push_back(c);
    }
  }
  return out;
}

std::string_view TrimHeading(std::string_view text) {
  const auto space_at_front = [&]() -> size_t {
    if (text.empty()) return 0;
    if (text.front() == ' ' || (text.front() >= '\t' && text.front() <= '\r')) return 1;
    return text.starts_with("\xC2\xA0") ? 2 : 0;
  };
  const auto space_at_back = [&]() -> size_t {
    if (text.empty()) return 0;
    if (text.back() == ' ' || (text.back() >= '\t' && text.back() <= '\r')) return 1;
    return text.ends_with("\xC2\xA0") ? 2 : 0;
  };
  for (size_t n; (n = space_at_front()) != 0;) {
    text.remove_prefix(n);
  }
  for (size_t n; (n = space_at_back()) != 0;) {
    text.remove_suffix(n);
  }
  return text;
}

}  // namespace crackdown::localization

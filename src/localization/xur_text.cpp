#include "localization/xur_text.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>

namespace crackdown::localization {
namespace {

constexpr int kNone = -1;

// Byte size of each property bit in the blocks of an element, a control and a text element.
constexpr std::array<int, 15> kElementSizes = {2, 4, 4, 4, 4, 4, 4, 4, 4, 1, 4, 1, 1, 4, 1};
constexpr std::array<int, 10> kControlSizes = {2, 2, 1, 1, 2, 2, 2, 2, 2, 2};
constexpr std::array<int, 7> kTextSizes = {2, 4, 4, 4, 2, 4, 4};

template <size_t N>
int SizeOf(const std::array<int, N>& sizes, unsigned bit) {
  return bit < N ? sizes[bit] : kNone;
}

constexpr std::string_view kNonControl[] = {"XuiText",          "XuiImage",         "XuiFigure",      "XuiCanvas",
                                            "XuiVisual",        "XuiGroup",         "XuiSound",       "XuiSoundXAudio",
                                            "XuiVideo",         "XuiTextPresenter", "XuiImagePresenter", "XuiNineGrid",
                                            "XuiHtmlPresenter"};

uint16_t Be16(std::span<const uint8_t> d, size_t p) { return uint16_t(d[p] << 8 | d[p + 1]); }
uint32_t Be32(std::span<const uint8_t> d, size_t p) {
  return uint32_t(d[p]) << 24 | uint32_t(d[p + 1]) << 16 | uint32_t(d[p + 2]) << 8 | d[p + 3];
}
void PutBe16(std::vector<uint8_t>& d, size_t p, uint16_t v) {
  d[p] = uint8_t(v >> 8);
  d[p + 1] = uint8_t(v);
}
void PutBe32(std::vector<uint8_t>& d, size_t p, uint32_t v) {
  d[p] = uint8_t(v >> 24);
  d[p + 1] = uint8_t(v >> 16);
  d[p + 2] = uint8_t(v >> 8);
  d[p + 3] = uint8_t(v);
}

struct Section {
  std::array<char, 4> tag{};
  uint32_t offset = 0;
  uint32_t size = 0;
  size_t entry = 0;  // where its table row starts
};

struct Layout {
  std::vector<Section> sections;
  size_t header_end = 0;
};

std::optional<Layout> ReadLayout(std::span<const uint8_t> xur) {
  if (xur.size() < 0x14 || std::memcmp(xur.data(), "XUIB", 4) != 0) {
    return std::nullopt;
  }
  const uint16_t count = Be16(xur, 0x12);
  const size_t table = 0x14 + ((Be32(xur, 8) & 1) ? 0x28 : 0);
  Layout layout;
  layout.header_end = table + size_t(count) * 12;
  if (layout.header_end > xur.size()) {
    return std::nullopt;
  }
  for (uint16_t i = 0; i < count; ++i) {
    const size_t at = table + size_t(i) * 12;
    Section s;
    std::memcpy(s.tag.data(), xur.data() + at, 4);
    s.offset = Be32(xur, at + 4);
    s.size = Be32(xur, at + 8);
    s.entry = at;
    if (size_t(s.offset) + s.size > xur.size()) {
      return std::nullopt;
    }
    layout.sections.push_back(s);
  }
  return layout;
}

const Section* Find(const Layout& layout, const char (&tag)[5]) {
  for (const Section& s : layout.sections) {
    if (std::memcmp(s.tag.data(), tag, 4) == 0) {
      return &s;
    }
  }
  return nullptr;
}

std::optional<std::vector<std::u16string>> ReadStrings(std::span<const uint8_t> xur, const Section& strn) {
  std::vector<std::u16string> strings(1);
  size_t p = strn.offset;
  const size_t end = size_t(strn.offset) + strn.size;
  while (p < end) {
    if (p + 2 > end) {
      return std::nullopt;
    }
    const size_t length = Be16(xur, p);
    if (p + 2 + length * 2 > end) {
      return std::nullopt;
    }
    std::u16string text(length, u'\0');
    for (size_t i = 0; i < length; ++i) {
      text[i] = char16_t(Be16(xur, p + 2 + i * 2));
    }
    strings.push_back(std::move(text));
    p += 2 + length * 2;
  }
  return strings;
}

struct Value {
  size_t offset = 0;
  int size = 0;
};

struct Block {
  size_t end = 0;
  unsigned count = 0;
  std::array<std::optional<Value>, 64> values;
};

template <size_t N>
std::optional<Block> ReadBlock(std::span<const uint8_t> d, size_t p, const std::array<int, N>& sizes) {
  if (p >= d.size()) {
    return std::nullopt;
  }
  const uint8_t head = d[p];
  Block block;
  if (head == 0) {
    block.end = p + 1;
    return block;
  }
  const size_t n = head & 7;
  const unsigned count = unsigned(head >> 3) + 1;
  if (p + 1 + n > d.size()) {
    return std::nullopt;
  }
  uint64_t mask = 0;
  for (size_t i = 0; i < n; ++i) {
    mask = mask << 8 | d[p + 1 + i];
  }
  if (unsigned(std::popcount(mask)) != count) {
    return std::nullopt;
  }
  p += 1 + n;
  for (unsigned bit = 0; bit < n * 8; ++bit) {
    if (!(mask >> bit & 1)) {
      continue;
    }
    const int size = SizeOf(sizes, bit);
    if (size == kNone || p + size_t(size) > d.size()) {
      return std::nullopt;
    }
    block.values[bit] = Value{p, size};
    p += size_t(size);
  }
  block.end = p;
  block.count = count;
  return block;
}

bool IsNonControl(std::string_view name) {
  return name.starts_with("XuiText") || std::find(std::begin(kNonControl), std::end(kNonControl), name) != std::end(kNonControl);
}

std::string ToAscii(const std::u16string& s) {
  std::string out;
  for (const char16_t c : s) {
    out.push_back(c < 0x80 ? char(c) : '?');
  }
  return out;
}

}  // namespace

float BeFloat(std::span<const uint8_t> d, size_t p) { return std::bit_cast<float>(Be32(d, p)); }

std::vector<XurElement> ReadXurElements(std::span<const uint8_t> xur) {
  std::vector<XurElement> out;
  const auto layout = ReadLayout(xur);
  if (!layout) {
    return out;
  }
  const Section* vect = Find(*layout, "VECT");
  const Section* strn = Find(*layout, "STRN");
  const Section* data_section = Find(*layout, "DATA");
  if (!strn || !data_section) {
    return out;
  }
  const auto strings = ReadStrings(xur, *strn);
  if (!strings) {
    return out;
  }
  const std::span<const uint8_t> data = xur.subspan(data_section->offset, data_section->size);
  for (size_t p = 0; p + 8 < data.size(); ++p) {
    const size_t cls = Be16(data, p);
    if (cls == 0 || cls >= strings->size() || !(data[p + 2] & 1) || data[p + 2] > 7) {
      continue;
    }
    const size_t total = Be16(data, p + 3);
    if (total == 0 || total >= 64) {
      continue;
    }
    const auto element = ReadBlock(data, p + 5, kElementSizes);
    if (!element || !element->values[0]) {
      continue;
    }
    const size_t ident = Be16(data, element->values[0]->offset);
    if (ident == 0 || ident >= strings->size()) {
      continue;
    }
    const std::string name = ToAscii((*strings)[cls]);
    XurElement item;
    item.id = ToAscii((*strings)[ident]);
    item.id_index = uint16_t(ident);
    item.class_name = name;
    if (const auto& width = element->values[1]) {
      item.width_offset = uint32_t(data_section->offset + width->offset);
      item.width = BeFloat(data, width->offset);
    }
    if (const auto& height = element->values[2]) {
      item.height_offset = uint32_t(data_section->offset + height->offset);
      item.height = BeFloat(data, height->offset);
    }
    if (const auto& position = element->values[3]; position && vect) {
      const size_t index = Be32(data, position->offset);
      if ((index + 1) * 12 <= vect->size) {
        item.position_offset = uint32_t(data_section->offset + position->offset);
        item.x = BeFloat(xur, vect->offset + index * 12);
        item.y = BeFloat(xur, vect->offset + index * 12 + 4);
      }
    }
    if (element->count < total) {
      const bool text_class = IsNonControl(name);
      const std::optional<Block> props = text_class ? ReadBlock(data, element->end, kTextSizes)
                                                    : ReadBlock(data, element->end, kControlSizes);
      const unsigned bit = text_class ? 0 : 8;
      if (props && props->values[bit]) {
        const size_t index = Be16(data, props->values[bit]->offset);
        if (index < strings->size()) {
          item.text = (*strings)[index];
          item.text_offset = uint32_t(data_section->offset + props->values[bit]->offset);
        }
      }
      if (props && !text_class) {
        const auto read_target = [&](unsigned target_bit, std::string& id, uint32_t& offset) {
          if (const auto& value = props->values[target_bit]) {
            const size_t index = Be16(data, value->offset);
            if (index != 0 && index < strings->size()) {
              id = ToAscii((*strings)[index]);
              offset = uint32_t(data_section->offset + value->offset);
            }
          }
        };
        read_target(6, item.nav_up, item.nav_up_offset);
        read_target(7, item.nav_down, item.nav_down_offset);
      }
    }
    out.push_back(std::move(item));
  }
  return out;
}

namespace {

const XurElement* FindInOrder(const std::vector<XurElement>& elements, const std::vector<std::string_view>& parts) {
  size_t i = 0;
  const XurElement* found = nullptr;
  for (const std::string_view part : parts) {
    while (i < elements.size() && elements[i].id != part) {
      ++i;
    }
    if (i == elements.size()) {
      return nullptr;
    }
    found = &elements[i++];
  }
  return found;
}

}  // namespace

const XurElement* FindXurElement(const std::vector<XurElement>& elements, std::string_view path) {
  std::vector<std::string_view> parts;
  size_t begin = 0;
  while (begin <= path.size()) {
    size_t end = path.find('.', begin);
    if (end == std::string_view::npos) {
      end = path.size();
    }
    parts.push_back(path.substr(begin, end - begin));
    begin = end + 1;
  }
  if (const XurElement* found = FindInOrder(elements, parts)) {
    return found;
  }
  // The key of an element nested in a group the scene never named carries the group's class (`XuiGroup`) in place of an id.
  std::vector<std::string_view> named;
  for (size_t k = 0; k < parts.size(); ++k) {
    if (k == 0 || k + 1 == parts.size() || !parts[k].starts_with("Xui")) {
      named.push_back(parts[k]);
    }
  }
  return named.size() == parts.size() ? nullptr : FindInOrder(elements, named);
}

namespace {

// The sections by file offset; empty unless they tile the file after the header exactly.
std::vector<Section> OrderedSections(const Layout& layout, size_t file_size) {
  std::vector<Section> order = layout.sections;
  std::sort(order.begin(), order.end(), [](const Section& a, const Section& b) { return a.offset < b.offset; });
  size_t next = layout.header_end;
  for (const Section& s : order) {
    if (s.offset != next) {
      return {};
    }
    next += s.size;
  }
  return next == file_size ? order : std::vector<Section>{};
}

struct Replacement {
  uint32_t section_offset;
  std::vector<uint8_t> bytes;
};

std::vector<uint8_t> Reassemble(const std::vector<uint8_t>& body, const Layout& layout,
                                const std::vector<Section>& order, std::vector<Replacement> replacements) {
  std::vector<uint8_t> out(body.begin(), body.begin() + layout.header_end);
  for (const Section& s : order) {
    const size_t offset = out.size();
    const auto replaced = std::find_if(replacements.begin(), replacements.end(),
                                       [&](const Replacement& r) { return r.section_offset == s.offset; });
    if (replaced != replacements.end()) {
      out.insert(out.end(), replaced->bytes.begin(), replaced->bytes.end());
      PutBe32(out, s.entry + 4, uint32_t(offset));
      PutBe32(out, s.entry + 8, uint32_t(replaced->bytes.size()));
    } else {
      out.insert(out.end(), body.begin() + s.offset, body.begin() + s.offset + s.size);
      PutBe32(out, s.entry + 4, uint32_t(offset));
    }
  }
  // Large shipped scenes carry their size modulo 65536 here (skin_default.xur does), so the field is not a limit.
  PutBe16(out, 0x10, uint16_t(out.size() & 0xFFFF));
  return out;
}

}  // namespace

std::optional<std::vector<uint8_t>> RewriteXurTexts(std::span<const uint8_t> xur, const std::vector<XurTextEdit>& edits) {
  const auto layout = ReadLayout(xur);
  if (!layout) {
    return std::nullopt;
  }
  const Section* strn = Find(*layout, "STRN");
  const auto strings = strn ? ReadStrings(xur, *strn) : std::nullopt;
  if (!strings) {
    return std::nullopt;
  }
  const std::vector<Section> order = OrderedSections(*layout, xur.size());
  if (order.empty()) {
    return std::nullopt;
  }
  std::vector<uint8_t> body(xur.begin(), xur.end());
  std::vector<std::u16string> added;
  const size_t base_count = strings->size();
  for (const XurTextEdit& edit : edits) {
    if (edit.text_offset + 2 > body.size() || edit.text.size() > 0xFFFF ||
        edit.text.find(u'\0') != std::u16string::npos) {
      return std::nullopt;
    }
    size_t index = 0;
    for (size_t i = 0; i < added.size() && !index; ++i) {
      index = added[i] == edit.text ? base_count + i : 0;
    }
    if (!index) {
      added.push_back(edit.text);
      index = base_count + added.size() - 1;
    }
    if (index > 0xFFFF) {
      return std::nullopt;
    }
    PutBe16(body, edit.text_offset, uint16_t(index));
  }

  std::vector<uint8_t> strn_bytes(body.begin() + strn->offset, body.begin() + strn->offset + strn->size);
  for (const std::u16string& text : added) {
    strn_bytes.push_back(uint8_t(text.size() >> 8));
    strn_bytes.push_back(uint8_t(text.size()));
    for (const char16_t c : text) {
      strn_bytes.push_back(uint8_t(c >> 8));
      strn_bytes.push_back(uint8_t(c));
    }
  }
  return Reassemble(body, *layout, order, {{strn->offset, std::move(strn_bytes)}});
}

std::optional<std::vector<uint8_t>> RewriteXurGeometry(std::span<const uint8_t> xur,
                                                       const std::vector<XurGeometryEdit>& edits) {
  const auto layout = ReadLayout(xur);
  if (!layout) {
    return std::nullopt;
  }
  const std::vector<Section> order = OrderedSections(*layout, xur.size());
  const Section* vect = Find(*layout, "VECT");
  if (order.empty() || !vect) {
    return std::nullopt;
  }
  std::vector<uint8_t> body(xur.begin(), xur.end());
  std::vector<uint8_t> vect_bytes(body.begin() + vect->offset, body.begin() + vect->offset + vect->size);
  const size_t base_count = vect_bytes.size() / 12;
  std::vector<std::pair<float, float>> added;
  for (const XurGeometryEdit& edit : edits) {
    if (edit.width_offset) {
      if (size_t(edit.width_offset) + 4 > body.size()) {
        return std::nullopt;
      }
      PutBe32(body, edit.width_offset, std::bit_cast<uint32_t>(edit.width));
    }
    if (edit.position_offset) {
      if (size_t(edit.position_offset) + 4 > body.size()) {
        return std::nullopt;
      }
      const size_t old_index = Be32(body, edit.position_offset);
      if ((old_index + 1) * 12 > vect_bytes.size()) {
        return std::nullopt;
      }
      size_t index = base_count;
      const auto wanted = std::make_pair(edit.x, edit.y);
      const auto found = std::find(added.begin(), added.end(), wanted);
      if (found == added.end()) {
        added.push_back(wanted);
        index += added.size() - 1;
        const uint32_t depth = Be32(vect_bytes, old_index * 12 + 8);
        for (const uint32_t bits : {std::bit_cast<uint32_t>(edit.x), std::bit_cast<uint32_t>(edit.y), depth}) {
          for (int shift = 24; shift >= 0; shift -= 8) {
            vect_bytes.push_back(uint8_t(bits >> shift));
          }
        }
      } else {
        index += size_t(found - added.begin());
      }
      PutBe32(body, edit.position_offset, uint32_t(index));
    }
  }
  return Reassemble(body, *layout, order, {{vect->offset, std::move(vect_bytes)}});
}

}  // namespace crackdown::localization

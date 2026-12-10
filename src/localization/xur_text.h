#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// XUR scenes (XUIB, big-endian): the English text of an element lives in the scene's string section, so a scene that
// has no string table for a language is translated by pointing its elements at new strings.
namespace crackdown::localization {

struct XurElement {
  std::string id;
  std::string class_name;
  std::u16string text;
  // File offset of the 16-bit string index holding `text`; zero for an element without text.
  uint32_t text_offset = 0;
  // File offsets of the Width and Height floats and of the Position vector index; zero when the scene omits them.
  uint32_t width_offset = 0;
  uint32_t height_offset = 0;
  uint32_t position_offset = 0;
  float width = 0;
  float height = 0;
  float x = 0;
  float y = 0;
  // Navigation targets (ids of the controls Up and Down move to) and the file offsets of their 16-bit string indexes;
  // empty and zero for an element without them. `id_index` is the string index of `id`.
  uint16_t id_index = 0;
  std::string nav_up;
  std::string nav_down;
  uint32_t nav_up_offset = 0;
  uint32_t nav_down_offset = 0;
};

// Every element of the scene in document order. Empty for data that is not a XUR scene.
std::vector<XurElement> ReadXurElements(std::span<const uint8_t> xur);

// The element a dotted key path (`A.B.C`, without the trailing property name) names: each id is matched in document
// order after the previous one. Null when a part is missing.
const XurElement* FindXurElement(const std::vector<XurElement>& elements, std::string_view path);

struct XurTextEdit {
  uint32_t text_offset = 0;
  std::u16string text;
};

// The scene with each edited element reading its new text. Strings are appended to the string section and the
// sections that follow it move, so unedited elements keep their bytes. Nothing when the layout is not understood.
std::optional<std::vector<uint8_t>> RewriteXurTexts(std::span<const uint8_t> xur, const std::vector<XurTextEdit>& edits);

// A new size and position for an element, addressed by the offsets ReadXurElements returned. A zero offset leaves that
// property alone.
struct XurGeometryEdit {
  uint32_t width_offset = 0;
  float width = 0;
  uint32_t position_offset = 0;
  float x = 0;
  float y = 0;
};

// Width is written in place. A moved element points at a vector appended to the scene's VECT section (vectors can be
// shared by elements and by animations, so existing ones are never changed). Nothing when the layout is not understood.
std::optional<std::vector<uint8_t>> RewriteXurGeometry(std::span<const uint8_t> xur,
                                                       const std::vector<XurGeometryEdit>& edits);

}  // namespace crackdown::localization

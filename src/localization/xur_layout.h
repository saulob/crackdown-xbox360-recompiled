#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace crackdown::localization {

// What FitXurLayout widened; the counts add up across scenes.
struct XurLayoutStats {
  uint32_t scenes = 0;
  uint32_t buttons = 0;
  uint32_t tabs = 0;
  uint32_t labels = 0;
  uint32_t panels = 0;

  XurLayoutStats& operator+=(const XurLayoutStats& other);
  bool Changed() const { return scenes != 0; }
};

// Pixel width of the widest line of `text` in the XUI label font at the size the menu buttons use.
float MeasureLabelWidth(std::u16string_view text);

// For a scene whose labels were replaced with longer text: widens single-line buttons to their text (buttons that share a
// menu keep one width), moves the tabs after a widened tab, widens the panel that matched the old button width and
// widens labels. A scene with nothing to widen comes back byte for byte; nothing when the scene is not understood.
std::optional<std::vector<uint8_t>> FitXurLayout(std::span<const uint8_t> xur, XurLayoutStats& stats);

}  // namespace crackdown::localization

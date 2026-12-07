#include "localization/xur_layout.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <tuple>

#include "localization/label_font_metrics.h"
#include "localization/xur_text.h"

namespace crackdown::localization {
namespace {

constexpr float kLabelPixels = 24.0f;
constexpr float kButtonPadding = 88.0f;
constexpr float kTabPadding = 16.0f;
constexpr float kViewportWidth = 1280.0f;
constexpr float kSingleLineHeight = 60.0f;
constexpr float kPanelSlack = 60.0f;
constexpr float kLabelPadding = 8.0f;

bool IsButton(const XurElement& e) { return e.class_name == "XuiNavButton" || e.class_name == "XuiButton"; }

bool IsPanel(const XurElement& e) {
  return e.class_name == "XuiScene" || e.class_name == "XuiTabScene" || e.class_name == "XuiImage" ||
         e.class_name == "XuiFigure";
}

bool IsLabel(const XurElement& e) { return e.class_name == "XuiLabel" || e.class_name == "XuiText"; }

bool Measurable(const XurElement& e) {
  return (IsButton(e) || IsLabel(e)) && e.width_offset && e.position_offset && !e.text.empty() && e.height > 0 &&
         e.height <= kSingleLineHeight && e.text.find_first_not_of(u"\r\n ") != std::u16string::npos;
}

float Advance(char16_t c) {
  if (c >= kLabelFontFirst && size_t(c - kLabelFontFirst) < std::size(kLabelFontAdvance)) {
    return kLabelFontAdvance[c - kLabelFontFirst];
  }
  for (const LabelFontExtra& extra : kLabelFontExtra) {
    if (extra.code == c) {
      return extra.advance;
    }
  }
  return kLabelFontUnits * 0.6f;
}

struct Fit {
  XurGeometryEdit edit;
  float new_width = 0;
  float new_x = 0;
};

}  // namespace

XurLayoutStats& XurLayoutStats::operator+=(const XurLayoutStats& other) {
  scenes += other.scenes;
  buttons += other.buttons;
  tabs += other.tabs;
  labels += other.labels;
  panels += other.panels;
  return *this;
}

float MeasureLabelWidth(std::u16string_view text) {
  float widest = 0;
  float line = 0;
  for (const char16_t c : text) {
    if (c == u'\r' || c == u'\n') {
      widest = std::max(widest, line);
      line = 0;
    } else {
      line += Advance(c);
    }
  }
  return std::max(widest, line) * kLabelPixels / kLabelFontUnits;
}

std::optional<std::vector<uint8_t>> FitXurLayout(std::span<const uint8_t> xur, XurLayoutStats& stats) {
  const std::vector<XurElement> elements = ReadXurElements(xur);
  if (elements.empty()) {
    return std::nullopt;
  }
  std::vector<float> width(elements.size());
  std::vector<float> x(elements.size());
  std::vector<char> done(elements.size(), 0);
  for (size_t i = 0; i < elements.size(); ++i) {
    width[i] = elements[i].width;
    x[i] = elements[i].x;
  }
  XurLayoutStats found;

  // Tabs: a run of buttons on one line whose neighbours overlap. A tab may use the distance to the next one.
  for (size_t begin = 0; begin < elements.size();) {
    size_t end = begin;
    while (end < elements.size() && Measurable(elements[end]) && elements[end].class_name == "XuiNavButton" &&
           elements[end].y == elements[begin].y && (end == begin || elements[end].x > elements[end - 1].x)) {
      ++end;
    }
    if (end - begin < 3) {
      begin = std::max(end, begin + 1);
      continue;
    }
    std::vector<float> grow(end - begin, 0.0f);
    for (size_t i = begin; i < end; ++i) {
      const float spacing = i + 1 < end ? elements[i + 1].x - elements[i].x : elements[i].width;
      const float capacity = std::min(spacing, elements[i].width);
      grow[i - begin] = std::max(0.0f, std::ceil(MeasureLabelWidth(elements[i].text) + kTabPadding - capacity));
    }
    const float right = elements[end - 1].x + elements[end - 1].width;
    float total = 0;
    for (const float g : grow) {
      total += g;
    }
    if (total > 0 && right + total > kViewportWidth) {
      const float room = std::max(0.0f, kViewportWidth - right);
      for (float& g : grow) {
        g = std::floor(g * room / total);
      }
    }
    float shift = 0;
    for (size_t i = begin; i < end; ++i) {
      const float g = grow[i - begin];
      x[i] = elements[i].x + shift;
      width[i] = elements[i].width + g;
      shift += g;
      done[i] = 1;
      if (g > 0) {
        ++found.tabs;
      }
    }
    begin = end;
  }

  // Menus: buttons of one class and width are one group that gets the width its longest label needs.
  std::map<std::tuple<std::string_view, float>, std::vector<size_t>> groups;
  for (size_t i = 0; i < elements.size(); ++i) {
    if (!done[i] && Measurable(elements[i]) && IsButton(elements[i]) && elements[i].position_offset) {
      groups[{elements[i].class_name, elements[i].width}].push_back(i);
    }
  }
  std::set<size_t> panels;
  for (const auto& [key, members] : groups) {
    float target = std::get<1>(key);
    for (const size_t i : members) {
      target = std::max(target, std::ceil(MeasureLabelWidth(elements[i].text) + kButtonPadding));
    }
    const float old_width = std::get<1>(key);
    if (target <= old_width) {
      continue;
    }
    float reach = target;
    for (const size_t i : members) {
      reach = std::min(reach, std::max(old_width, kViewportWidth - elements[i].x));
    }
    if (reach <= old_width) {
      continue;
    }
    for (const size_t i : members) {
      width[i] = reach;
      ++found.buttons;
    }
    const size_t first = members.front();
    for (size_t p = first; p-- > 0;) {
      const XurElement& panel = elements[p];
      if (IsPanel(panel) && !done[p] && panel.width_offset && panel.width >= old_width - 2 &&
          panel.width <= old_width + kPanelSlack) {
        if (panels.insert(p).second) {
          width[p] = panel.width + (reach - old_width);
          ++found.panels;
        }
        break;
      }
    }
  }

  for (size_t i = 0; i < elements.size(); ++i) {
    const XurElement& label = elements[i];
    if (!done[i] && IsLabel(label) && label.width_offset && label.width > 0 && label.height > 0 &&
        label.height <= kSingleLineHeight && !label.text.empty()) {
      const float need = std::ceil(MeasureLabelWidth(label.text) + kLabelPadding);
      if (need > label.width && label.x + need <= kViewportWidth) {
        width[i] = need;
        ++found.labels;
      }
    }
  }

  std::vector<XurGeometryEdit> edits;
  for (size_t i = 0; i < elements.size(); ++i) {
    XurGeometryEdit edit;
    if (width[i] != elements[i].width) {
      edit.width_offset = elements[i].width_offset;
      edit.width = width[i];
    }
    if (x[i] != elements[i].x) {
      edit.position_offset = elements[i].position_offset;
      edit.x = x[i];
      edit.y = elements[i].y;
    }
    if (edit.width_offset || edit.position_offset) {
      edits.push_back(edit);
    }
  }
  if (edits.empty()) {
    return std::vector<uint8_t>(xur.begin(), xur.end());
  }
  std::optional<std::vector<uint8_t>> out = RewriteXurGeometry(xur, edits);
  if (!out) {
    return std::nullopt;
  }
  found.scenes = 1;
  stats += found;
  return out;
}

}  // namespace crackdown::localization

#pragma once

#include <array>
#include <set>
#include <string>
#include <string_view>

namespace crackdown {

// ReXGlue v0.13 ignores these flat names. Each one has a setting that means the same, so a file that still names one is
// rewritten to it. The other retired names have no such setting and stay in the file, where the registry ignores them.
struct RetiredSettingName {
  std::string_view legacy;
  std::string_view name;
};

inline constexpr std::array<RetiredSettingName, 10> kRetiredSettingNames = {{
    {"user_data_root", "app.user_root"},
    {"cache_root", "app.cache_root"},
    {"game_data_root", "title.game_root"},
    {"update_data_root", "title.update_root"},
    {"metadata_root", "title.metadata_root"},
    {"user_language", "kernel.user_language"},
    {"user_country", "kernel.user_country"},
    {"license_mask", "kernel.license_mask"},
    {"headless", "kernel.headless"},
    {"hid_mappings_file", "hid.sdl.mappings_file"},
}};

inline std::string_view RetiredSettingTarget(std::string_view key) {
  for (const RetiredSettingName& entry : kRetiredSettingNames) {
    if (entry.legacy == key) {
      return entry.name;
    }
  }
  return {};
}

// Renames the retired keys of the top-level `name = value` lines. When the file already sets the new name, that line
// wins and the retired one is dropped. Lines under a [table] header, comments and every other byte stay as they are, so
// a second run changes nothing.
inline std::string MigrateRetiredSettingNames(const std::string& text) {
  struct Key {
    std::string_view name;
    size_t begin = 0;
    size_t end = 0;
  };
  // The key of a `name = value` line, empty for comments, headers and other lines.
  const auto key_of = [](std::string_view line) {
    size_t begin = 0;
    while (begin < line.size() && (line[begin] == ' ' || line[begin] == '\t')) {
      ++begin;
    }
    const size_t eq = line.find('=', begin);
    if (begin == line.size() || line[begin] == '#' || line[begin] == '[' || eq == std::string_view::npos) {
      return Key{};
    }
    size_t end = eq;
    while (end > begin && (line[end - 1] == ' ' || line[end - 1] == '\t')) {
      --end;
    }
    return Key{line.substr(begin, end - begin), begin, end};
  };
  const auto is_header = [](std::string_view line) {
    const size_t first = line.find_first_not_of(" \t");
    return first != std::string_view::npos && line[first] == '[';
  };
  // Calls visit(line, key) for each line, with an empty key once a [table] header starts.
  const auto for_each_line = [&](auto&& visit) {
    bool top_level = true;
    for (size_t start = 0; start < text.size();) {
      const size_t end = text.find('\n', start);
      const size_t next = end == std::string::npos ? text.size() : end + 1;
      const std::string_view line(text.data() + start, next - start);
      start = next;
      top_level = top_level && !is_header(line);
      visit(line, top_level ? key_of(line) : Key{});
    }
  };

  bool any_retired = false;
  std::set<std::string, std::less<>> set_names;
  for_each_line([&](std::string_view, const Key& key) {
    if (!RetiredSettingTarget(key.name).empty()) {
      any_retired = true;
    } else if (!key.name.empty()) {
      set_names.emplace(key.name);
    }
  });
  if (!any_retired) {
    return text;
  }

  std::string migrated;
  migrated.reserve(text.size());
  for_each_line([&](std::string_view line, const Key& key) {
    const std::string_view target = RetiredSettingTarget(key.name);
    if (target.empty()) {
      migrated.append(line);
      return;
    }
    if (!set_names.emplace(target).second) {
      return;
    }
    migrated.append(line.substr(0, key.begin));
    migrated.append(target);
    migrated.append(line.substr(key.end));
  });
  return migrated;
}

}  // namespace crackdown

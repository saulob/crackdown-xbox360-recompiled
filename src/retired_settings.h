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

// The launcher once had its own language; the game language setting now decides it. The old line is dropped so it can
// never compete with that setting: crackdown_launcher_language or crackdown.launcher_language at the top level, or
// launcher_language inside a [crackdown] table.
inline std::string DropRetiredLauncherLanguage(const std::string& text) {
  const auto trimmed = [](std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) {
      s.remove_prefix(1);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) {
      s.remove_suffix(1);
    }
    return s;
  };
  std::string out;
  out.reserve(text.size());
  std::string_view table;
  for (size_t start = 0; start < text.size();) {
    const size_t end = text.find('\n', start);
    const size_t next = end == std::string::npos ? text.size() : end + 1;
    const std::string_view line(text.data() + start, next - start);
    start = next;
    const std::string_view content = trimmed(line);
    if (content.starts_with('[')) {
      table = trimmed(content.substr(1, content.find(']') == std::string_view::npos ? 0 : content.find(']') - 1));
    } else if (const size_t eq = content.find('='); eq != std::string_view::npos && !content.starts_with('#')) {
      const std::string_view key = trimmed(content.substr(0, eq));
      const bool retired = table.empty() ? key == "crackdown_launcher_language" || key == "crackdown.launcher_language"
                                         : table == "crackdown" && key == "launcher_language";
      if (retired) {
        continue;
      }
    }
    out.append(line);
  }
  return out;
}

}  // namespace crackdown

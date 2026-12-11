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

// Renames top-level keys that `target` maps to another name; an existing new name wins and the old line is dropped.
// Everything else stays byte for byte.
template <typename Target>
std::string RenameTopLevelSettings(const std::string& text, Target&& target_of) {
  const auto target_for = [&](std::string_view key) -> std::string {
    std::string target = key.empty() ? std::string() : std::string(target_of(key));
    return target == key ? std::string() : target;
  };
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
    if (!target_for(key.name).empty()) {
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
    const std::string target = target_for(key.name);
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

inline std::string MigrateRetiredSettingNames(const std::string& text) {
  return RenameTopLevelSettings(text, RetiredSettingTarget);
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

// Settings nothing reads any more; only these exact top-level names are dropped.
inline constexpr std::array<std::string_view, 6> kDeadSettingNames = {
    "crackdown_upscaler", "crackdown_upscale_quality", "present_fsr_quality_mode", "gpu_plugin", "present_effect",
    "log_max_files",
};

inline std::string DropDeadSettingNames(const std::string& text) {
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
  bool top_level = true;
  for (size_t start = 0; start < text.size();) {
    const size_t end = text.find('\n', start);
    const size_t next = end == std::string::npos ? text.size() : end + 1;
    const std::string_view line(text.data() + start, next - start);
    start = next;
    const std::string_view content = trimmed(line);
    if (content.starts_with('[')) {
      top_level = false;
    } else if (top_level && !content.starts_with('#')) {
      const size_t eq = content.find('=');
      if (eq != std::string_view::npos) {
        const std::string_view key = trimmed(content.substr(0, eq));
        bool dead = false;
        for (const std::string_view name : kDeadSettingNames) {
          dead = dead || key == name;
        }
        if (dead) {
          continue;
        }
      }
    }
    out.append(line);
  }
  return out;
}

// Drops dead settings and renames stored names through `stored_name`; a rename that would make the file invalid TOML
// (a flat `crackdown.x` beside a [crackdown] table) is not applied.
template <typename StoredName, typename IsValid>
std::string MigrateStoredSettingNames(const std::string& text, StoredName&& stored_name, IsValid&& is_valid) {
  const std::string pruned = DropDeadSettingNames(text);
  const std::string renamed = RenameTopLevelSettings(pruned, stored_name);
  const bool was_valid = is_valid(text);
  for (const std::string* candidate : {&renamed, &pruned}) {
    if (!was_valid || is_valid(*candidate)) {
      return *candidate;
    }
  }
  return text;
}

}  // namespace crackdown

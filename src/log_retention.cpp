#include "log_retention.h"
#include "hang_report.h"

#include "log_path.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <map>
#include <string>
#include <system_error>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace crackdown {
namespace {

constexpr std::string_view kLogPrefix = "crackdown_";
constexpr std::string_view kDiscardSuffix = ".discard";

bool IsDigits(std::string_view s) {
  if (s.empty() || s.size() > 9) {
    return false;
  }
  for (const char c : s) {
    if (c < '0' || c > '9') {
      return false;
    }
  }
  return true;
}

bool IsSessionIdCore(std::string_view s) {
  // Legacy numeric: "001", "1234"
  if (IsDigits(s)) {
    return true;
  }
  // Modern collision-safe session ID: YYYYMMDD-HHMMSS-p<pid>-<hex>[_N]
  if (s.size() < 20 || s.size() > 64) {
    return false;
  }
  for (const char c : s) {
    const unsigned char uc = static_cast<unsigned char>(c);
    if (!std::isalnum(uc) && c != '-' && c != '_') {
      return false;
    }
  }
  return s.find("-p") != std::string_view::npos;
}

std::string_view StripRotatedIndex(std::string_view stem) {
  // spdlog rotating_file_sink names rotated files "<stem>.<N>.log"
  const size_t dot = stem.rfind('.');
  if (dot != std::string_view::npos && IsDigits(stem.substr(dot + 1))) {
    return stem.substr(0, dot);
  }
  return stem;
}

std::string_view StripDumpAttemptSuffix(std::string_view stem) {
  // Multiple dump attempts use "<stem>_2.dmp"
  const size_t underscore = stem.rfind('_');
  if (underscore != std::string_view::npos && underscore > kLogPrefix.size() &&
      IsDigits(stem.substr(underscore + 1))) {
    const std::string_view candidate = stem.substr(0, underscore);
    if (candidate.size() > kLogPrefix.size() && IsSessionIdCore(candidate.substr(kLogPrefix.size()))) {
      return candidate;
    }
  }
  return stem;
}

bool IsReparseOrSymlink(const std::filesystem::path& path) {
  std::error_code ec;
  const std::filesystem::file_status st = std::filesystem::symlink_status(path, ec);
  if (ec || std::filesystem::is_symlink(st)) {
    return true;
  }
#if defined(_WIN32)
  const DWORD attrs = GetFileAttributesW(path.c_str());
  if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
    WIN32_FIND_DATAW data{};
    HANDLE find = FindFirstFileW(path.c_str(), &data);
    if (find != INVALID_HANDLE_VALUE) {
      FindClose(find);
      return data.dwReserved0 == IO_REPARSE_TAG_SYMLINK ||
             data.dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT;
    }
    return true;
  }
#endif
  return false;
}

std::string PathUtf8(const std::filesystem::path& path) {
  const auto u8 = path.u8string();
  return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

bool ContainsForbiddenSegment(const std::filesystem::path& path) {
  for (const auto& part : path) {
    const std::string name = PathUtf8(part);
    if (name == "." || name == ".." || name == ".git" || name == ".claude") {
      return true;
    }
  }
  return false;
}

bool FileContainsCrashMarker(const std::filesystem::path& file) {
  std::ifstream in(file, std::ios::binary);
  if (!in) {
    return false;
  }
  constexpr size_t kWindowTail = 32;
  std::string window;
  char buffer[4096];
  while (in) {
    in.read(buffer, sizeof(buffer));
    const auto got = static_cast<size_t>(in.gcount());
    if (got == 0) {
      break;
    }
    window.append(buffer, got);
    if (window.find("CRASH REPORT") != std::string::npos ||
        window.find("GPU DEVICE LOST") != std::string::npos ||
        window.find("STARTUP FAILURE") != std::string::npos ||
        window.find(kHangReportBegin) != std::string::npos) {
      return true;
    }
    if (window.size() > kWindowTail) {
      window.erase(0, window.size() - kWindowTail);
    }
  }
  return false;
}

struct SessionGroup {
  std::string stem;
  std::vector<std::filesystem::path> log_files;
  std::vector<std::filesystem::path> dump_files;
  std::filesystem::file_time_type newest_time{};
  bool is_crash = false;
  bool is_active = false;
};

}  // namespace

bool IsOwnedSessionLogName(std::string_view filename) {
  if (!filename.starts_with(kLogPrefix) || !filename.ends_with(".log")) {
    return false;
  }
  const std::string_view without_ext = filename.substr(0, filename.size() - 4);
  const std::string_view base = StripRotatedIndex(without_ext);
  if (base.size() <= kLogPrefix.size()) {
    return false;
  }
  return IsSessionIdCore(base.substr(kLogPrefix.size()));
}

bool IsOwnedSessionDumpName(std::string_view filename) {
  if (!filename.starts_with(kLogPrefix) || !filename.ends_with(".dmp")) {
    return false;
  }
  const std::string_view without_ext = filename.substr(0, filename.size() - 4);
  const std::string_view base = StripDumpAttemptSuffix(without_ext);
  if (base.size() <= kLogPrefix.size()) {
    return false;
  }
  return IsSessionIdCore(base.substr(kLogPrefix.size()));
}

bool IsOwnedDiscardMarkerName(std::string_view filename) {
  if (!filename.ends_with(kDiscardSuffix)) {
    return false;
  }
  return IsOwnedSessionLogName(filename.substr(0, filename.size() - kDiscardSuffix.size()));
}

std::string SessionStemFromArtifact(std::string_view filename) {
  if (IsOwnedDiscardMarkerName(filename)) {
    filename = filename.substr(0, filename.size() - kDiscardSuffix.size());
  }
  if (IsOwnedSessionLogName(filename)) {
    const std::string_view without_ext = filename.substr(0, filename.size() - 4);
    return std::string(StripRotatedIndex(without_ext));
  }
  if (IsOwnedSessionDumpName(filename)) {
    const std::string_view without_ext = filename.substr(0, filename.size() - 4);
    return std::string(StripDumpAttemptSuffix(without_ext));
  }
  return {};
}

bool ValidateRetentionDirectory(const std::filesystem::path& logs_dir) {
  if (logs_dir.empty() || !logs_dir.is_absolute()) {
    return false;
  }
  if (ContainsForbiddenSegment(logs_dir)) {
    return false;
  }
  if (logs_dir == logs_dir.root_path()) {
    return false;
  }
  std::error_code ec;
  if (!std::filesystem::exists(logs_dir, ec) || ec) {
    return false;
  }
  if (IsReparseOrSymlink(logs_dir)) {
    return false;
  }
  if (!std::filesystem::is_directory(logs_dir, ec) || ec) {
    return false;
  }
  // Never run cleanup on a repository root.
  if (std::filesystem::exists(logs_dir / ".git", ec) ||
      std::filesystem::exists(logs_dir / ".claude", ec)) {
    return false;
  }
  return true;
}

RetentionResult EnforceLogRetention(const std::filesystem::path& logs_dir,
                                    const std::filesystem::path& active_log,
                                    const RetentionPolicy& policy) {
  RetentionResult result{};
  if (!ValidateRetentionDirectory(logs_dir)) {
    result.rejected_unsafe_dir = true;
    return result;
  }

  // Require strict canonical path resolution before any destructive operation.
  std::error_code ec;
  const std::filesystem::path canonical_dir = std::filesystem::canonical(logs_dir, ec);
  if (ec || canonical_dir.empty()) {
    result.rejected_unsafe_dir = true;
    return result;
  }

  std::string active_stem;
  if (!active_log.empty()) {
    active_stem = SessionStemFromArtifact(PathUtf8(active_log.filename()));
  }
  const unsigned first_number = FirstAllocatedLogNumber(canonical_dir, "crackdown");
  const auto managed = [first_number](std::string_view stem) {
    return first_number && stem.starts_with(kLogPrefix) &&
           NumberedLogSequence(stem.substr(kLogPrefix.size())) >= first_number;
  };

  auto safe_remove = [&](const std::filesystem::path& target) {
    if (IsReparseOrSymlink(target)) {
      ++result.skipped_unrelated;
      return false;
    }
    std::error_code parent_ec;
    const std::filesystem::path parent = std::filesystem::canonical(target.parent_path(), parent_ec);
    if (parent_ec || parent != canonical_dir) {
      ++result.skipped_unrelated;
      return false;
    }
    std::error_code rm_ec;
    const bool removed = std::filesystem::remove(target, rm_ec);
    if (rm_ec || !removed) {
      ++result.failed_removals;
      return false;
    }
    ++result.removed_files;
    return true;
  };

  std::map<std::string, SessionGroup> groups;
  std::vector<std::filesystem::path> discard_markers;

  for (std::filesystem::directory_iterator it(canonical_dir, ec), end; !ec && it != end; it.increment(ec)) {
    const std::filesystem::path entry_path = it->path();
    if (IsReparseOrSymlink(entry_path)) {
      ++result.skipped_unrelated;
      continue;
    }
    std::error_code status_ec;
    if (!std::filesystem::is_regular_file(entry_path, status_ec) || status_ec) {
      ++result.skipped_unrelated;
      continue;
    }
    const std::string name = PathUtf8(entry_path.filename());
    const std::string stem = SessionStemFromArtifact(name);
    if (!managed(stem)) {
      ++result.skipped_unrelated;
      continue;
    }
    if (IsOwnedDiscardMarkerName(name)) {
      discard_markers.push_back(entry_path);
      continue;
    }
    SessionGroup& group = groups[stem];
    group.stem = stem;
    if (!active_stem.empty() && stem == active_stem) {
      group.is_active = true;
    }
    std::error_code time_ec;
    const auto mtime = std::filesystem::last_write_time(entry_path, time_ec);
    if (!time_ec && ((group.log_files.empty() && group.dump_files.empty()) || mtime > group.newest_time)) {
      group.newest_time = mtime;
    }
    if (IsOwnedSessionDumpName(name)) {
      group.dump_files.push_back(entry_path);
      group.is_crash = true;
    } else if (IsOwnedSessionLogName(name)) {
      group.log_files.push_back(entry_path);
    }
  }

  // First process .discard markers for non-active, non-crash logs without paired dumps.
  for (const std::filesystem::path& marker : discard_markers) {
    const std::string stem = SessionStemFromArtifact(PathUtf8(marker.filename()));
    if (!active_stem.empty() && stem == active_stem) {
      continue;
    }
    auto it = groups.find(stem);
    if (it != groups.end()) {
      bool has_crash = !it->second.dump_files.empty();
      if (!has_crash) {
        for (const auto& log_file : it->second.log_files) {
          if (FileContainsCrashMarker(log_file)) {
            has_crash = true;
            break;
          }
        }
      }
      if (!has_crash) {
        bool all_removed = true;
        for (const auto& log_file : it->second.log_files) {
          if (!safe_remove(log_file)) {
            all_removed = false;
          }
        }
        if (all_removed) {
          groups.erase(it);
        }
      }
    }
    safe_remove(marker);
  }

  std::vector<SessionGroup*> normal_sessions;
  std::vector<SessionGroup*> crash_sessions;

  for (auto& [stem, group] : groups) {
    if (!group.is_crash) {
      for (const auto& log_file : group.log_files) {
        if (FileContainsCrashMarker(log_file)) {
          group.is_crash = true;
          break;
        }
      }
    }
    if (group.is_active) {
      if (group.is_crash) {
        ++result.kept_crash;
      } else {
        ++result.kept_normal;
      }
      continue;
    }
    if (!group.is_crash && std::all_of(group.log_files.begin(), group.log_files.end(),
                                       [](const auto& file) {
                                         std::error_code size_error;
                                         return std::filesystem::file_size(file, size_error) == 0;
                                       })) {
      continue;
    }
    if (group.is_crash) {
      crash_sessions.push_back(&group);
    } else {
      normal_sessions.push_back(&group);
    }
  }

  auto newest_first = [](const SessionGroup* a, const SessionGroup* b) {
    if (a->newest_time != b->newest_time) {
      return a->newest_time > b->newest_time;
    }
    return a->stem > b->stem;
  };
  std::sort(normal_sessions.begin(), normal_sessions.end(), newest_first);
  std::sort(crash_sessions.begin(), crash_sessions.end(), newest_first);

  auto prune = [&](std::vector<SessionGroup*>& list, size_t limit, size_t& kept_counter) {
    for (size_t i = 0; i < list.size(); ++i) {
      if (kept_counter < limit) {
        ++kept_counter;
        continue;
      }
      // Remove paired dumps and logs together so a dump is never orphaned.
      bool dump_failed = false;
      for (const auto& dump : list[i]->dump_files) {
        if (!safe_remove(dump)) {
          dump_failed = true;
        }
      }
      if (!dump_failed) {
        for (const auto& log_file : list[i]->log_files) {
          safe_remove(log_file);
        }
      }
    }
  };

  prune(normal_sessions, policy.max_normal_logs, result.kept_normal);
  prune(crash_sessions, policy.max_crash_sessions, result.kept_crash);

  return result;
}

}  // namespace crackdown

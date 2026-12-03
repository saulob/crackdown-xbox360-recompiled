#pragma once

#include <cstdint>
#include <ctime>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace crackdown {

struct BugReportFacts {
  std::string port_version;
  std::string build_config;
  std::string game_build;
  std::string platform;
  std::string libraries;
};

enum class LogRole { kCurrentLauncher, kCurrentGameplay, kLastGameplay, kGameplay, kLauncher };
inline constexpr size_t kMostBugReportLogs = 5;

struct BugReportLogEntry {
  std::filesystem::path path;
  std::string name;
  uint64_t bytes = 0;
  std::time_t written = 0;
  LogRole role = LogRole::kLauncher;
  bool crashed = false;
  bool diagnostic = false;
};

// Strips local filesystem prefixes, Windows/Linux user home folders, and user-supplied roots.
std::string SanitizeBugReportText(std::string_view input,
                                  const std::vector<std::filesystem::path>& local_roots = {});

// Lists session and crash logs in `logs_dir`, newest first.
std::vector<BugReportLogEntry> DiscoverBugReportLogs(const std::filesystem::path& logs_dir, const std::filesystem::path& active = {}, size_t limit = kMostBugReportLogs);

size_t DefaultBugReportLog(const std::vector<BugReportLogEntry>& logs);
const char* LogRoleText(LogRole role);
std::string LogDateText(std::time_t written);
std::string LogSizeText(uintmax_t bytes);

// Reads up to `max_bytes` from the tail of `log_path` and sanitizes it.
std::string ReadSanitizedLogTail(const std::filesystem::path& log_path,
                                 const std::vector<std::filesystem::path>& local_roots,
                                 size_t max_bytes = 8192);

// The most recent complete build-diagnostic block in `log_path`, sanitized. Unlike the tail reader
// this is not limited to the last few KB, so a large diagnostic is never truncated. Empty when the
// log has no complete diagnostic block.
std::string ReadLatestDiagnosticBlock(const std::filesystem::path& log_path,
                                      const std::vector<std::filesystem::path>& local_roots);

// The newest complete hang report blocks in `log_path`, sanitized. A block is never shortened; the oldest are dropped
// whole to fit `max_bytes`. Empty when the log has none.
std::string ReadHangReportBlocks(const std::filesystem::path& log_path,
                                 const std::vector<std::filesystem::path>& local_roots, size_t max_blocks = 3,
                                 size_t max_bytes = 48 * 1024);

// Builds a sanitized Markdown bug report suitable for pasting into GitHub Issues.
std::string FormatBugReportMarkdown(const BugReportFacts& facts, std::string_view log_name,
                                    std::string_view sanitized_excerpt);

}  // namespace crackdown

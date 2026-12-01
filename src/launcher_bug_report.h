#pragma once

#include <cstdint>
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

struct BugReportLogEntry {
  std::filesystem::path path;
  std::string name;
  uint64_t bytes = 0;
};

// Strips local filesystem prefixes, Windows/Linux user home folders, and user-supplied roots.
std::string SanitizeBugReportText(std::string_view input,
                                  const std::vector<std::filesystem::path>& local_roots = {});

// Lists session and crash logs in `logs_dir`, newest first.
std::vector<BugReportLogEntry> DiscoverBugReportLogs(const std::filesystem::path& logs_dir, size_t limit = 16);

// Reads up to `max_bytes` from the tail of `log_path` and sanitizes it.
std::string ReadSanitizedLogTail(const std::filesystem::path& log_path,
                                 const std::vector<std::filesystem::path>& local_roots,
                                 size_t max_bytes = 8192);

// The most recent complete build-diagnostic block in `log_path`, sanitized. Unlike the tail reader
// this is not limited to the last few KB, so a large diagnostic is never truncated. Empty when the
// log has no complete diagnostic block.
std::string ReadLatestDiagnosticBlock(const std::filesystem::path& log_path,
                                      const std::vector<std::filesystem::path>& local_roots);

// Builds a sanitized Markdown bug report suitable for pasting into GitHub Issues.
std::string FormatBugReportMarkdown(const BugReportFacts& facts, std::string_view log_name,
                                    std::string_view sanitized_excerpt);

}  // namespace crackdown

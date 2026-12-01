#include "launcher_bug_report.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>

#include "build_diagnostics.h"

namespace crackdown {
namespace {

namespace fs = std::filesystem;

void ReplaceAllCaseInsensitive(std::string& text, std::string_view needle, std::string_view replacement) {
  if (needle.empty()) {
    return;
  }
  auto lower = [](unsigned char c) { return static_cast<char>(std::tolower(c)); };
  std::string low_needle(needle.size(), '\0');
  std::transform(needle.begin(), needle.end(), low_needle.begin(), lower);

  size_t pos = 0;
  while (pos < text.size()) {
    size_t match = std::string::npos;
    for (size_t i = pos; i + low_needle.size() <= text.size(); ++i) {
      bool ok = true;
      for (size_t j = 0; j < low_needle.size(); ++j) {
        if (lower(static_cast<unsigned char>(text[i + j])) != low_needle[j]) {
          ok = false;
          break;
        }
      }
      if (ok) {
        match = i;
        break;
      }
    }
    if (match == std::string::npos) {
      break;
    }
    text.replace(match, low_needle.size(), replacement);
    pos = match + replacement.size();
  }
}

void RedactUserSegment(std::string& text, std::string_view marker, std::string_view replacement) {
  size_t pos = 0;
  while ((pos = text.find(marker, pos)) != std::string::npos) {
    const size_t start = pos + marker.size();
    size_t end = start;
    while (end < text.size() && text[end] != '\\' && text[end] != '/' && text[end] != ' ' &&
           text[end] != '\r' && text[end] != '\n' && text[end] != '"' && text[end] != '\'') {
      ++end;
    }
    if (end > start) {
      text.replace(pos, end - pos, replacement);
      pos += replacement.size();
    } else {
      pos = start;
    }
  }
}

}  // namespace

std::string SanitizeBugReportText(std::string_view input,
                                  const std::vector<std::filesystem::path>& local_roots) {
  std::string out(input);
  for (const std::filesystem::path& root : local_roots) {
    if (root.empty()) {
      continue;
    }
    const std::string native = root.string();
    const std::string generic = root.generic_string();
    if (!native.empty()) {
      ReplaceAllCaseInsensitive(out, native, "<local-path>");
    }
    if (!generic.empty() && generic != native) {
      ReplaceAllCaseInsensitive(out, generic, "<local-path>");
    }
  }
  RedactUserSegment(out, ":\\Users\\", ":\\Users\\<user>");
  RedactUserSegment(out, ":/Users/", ":/Users/<user>");
  RedactUserSegment(out, "/home/", "/home/<user>");
  return out;
}

std::vector<BugReportLogEntry> DiscoverBugReportLogs(const std::filesystem::path& logs_dir, size_t limit) {
  std::vector<BugReportLogEntry> entries;
  std::error_code ec;
  if (logs_dir.empty() || !std::filesystem::is_directory(logs_dir, ec)) {
    return entries;
  }
  struct TimedEntry {
    BugReportLogEntry entry;
    std::filesystem::file_time_type mtime;
  };
  std::vector<TimedEntry> timed;
  for (const auto& item : std::filesystem::directory_iterator(logs_dir, ec)) {
    if (ec || !item.is_regular_file(ec)) {
      continue;
    }
    const std::string ext = item.path().extension().string();
    if (ext != ".log" && ext != ".txt") {
      continue;
    }
    const uint64_t bytes = item.file_size(ec);
    const auto mtime = item.last_write_time(ec);
    timed.push_back({{item.path(), item.path().filename().string(), bytes}, mtime});
  }
  std::sort(timed.begin(), timed.end(), [](const TimedEntry& a, const TimedEntry& b) {
    if (a.mtime != b.mtime) {
      return a.mtime > b.mtime;
    }
    return a.entry.name > b.entry.name;
  });
  if (timed.size() > limit) {
    timed.resize(limit);
  }
  entries.reserve(timed.size());
  for (TimedEntry& t : timed) {
    entries.push_back(std::move(t.entry));
  }
  return entries;
}

std::string ReadSanitizedLogTail(const std::filesystem::path& log_path,
                                 const std::vector<std::filesystem::path>& local_roots,
                                 size_t max_bytes) {
  std::ifstream in(log_path, std::ios::binary | std::ios::ate);
  if (!in) {
    return {};
  }
  const std::streamoff total = in.tellg();
  if (total <= 0) {
    return {};
  }
  const size_t to_read = static_cast<size_t>(std::min<std::streamoff>(total, static_cast<std::streamoff>(max_bytes)));
  in.seekg(total - static_cast<std::streamoff>(to_read), std::ios::beg);
  std::string raw(to_read, '\0');
  in.read(raw.data(), static_cast<std::streamsize>(to_read));
  raw.resize(static_cast<size_t>(in.gcount()));
  return SanitizeBugReportText(raw, local_roots);
}

std::string ReadLatestDiagnosticBlock(const std::filesystem::path& log_path,
                                      const std::vector<std::filesystem::path>& local_roots) {
  std::error_code ec;
  const uintmax_t size = fs::file_size(log_path, ec);
  if (ec || size == 0) {
    return {};
  }
  // Bounded read; a diagnostic block is well under 16 KB, so a 2 MB cap is ample and never truncates it.
  constexpr uintmax_t kMaxRead = 2u << 20;
  std::ifstream in(log_path, std::ios::binary);
  if (!in) {
    return {};
  }
  std::string text;
  if (size <= kMaxRead) {
    text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  } else {
    in.seekg(0, std::ios::end);
    const std::streamoff tail = std::streamoff(size - kMaxRead);
    in.seekg(tail, std::ios::beg);
    text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  }
  const std::string block = ExtractLatestDiagnosticBlock(text);
  if (block.empty()) {
    return {};
  }
  return SanitizeBugReportText(block, local_roots);
}

std::string FormatBugReportMarkdown(const BugReportFacts& facts, std::string_view log_name,
                                    std::string_view sanitized_excerpt) {
  std::string md;
  md += "## Environment\n";
  md += "- **Port version:** " + facts.port_version + " (" + facts.build_config + ")\n";
  md += "- **Game:** " + facts.game_build + "\n";
  md += "- **Platform:** " + facts.platform + "\n";
  md += "- **Libraries:** " + facts.libraries + "\n";
  if (!log_name.empty()) {
    md += "- **Selected log:** `" + std::string(log_name) + "`\n";
  }
  md += "\n## Problem Description\n";
  md += "_Describe what happened and how to reproduce it._\n";
  if (!sanitized_excerpt.empty()) {
    md += "\n## Sanitized Log Excerpt\n```text\n";
    md += sanitized_excerpt;
    if (md.back() != '\n') {
      md += '\n';
    }
    md += "```\n";
  }
  return md;
}

}  // namespace crackdown

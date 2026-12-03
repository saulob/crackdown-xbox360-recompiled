#include "launcher_bug_report.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <chrono>
#include <fstream>
#include <iterator>
#include <map>

#include "build_diagnostics.h"
#include "hang_report.h"
#include "log_retention.h"
#include "launcher_bug_report_client.h"

namespace crackdown {
namespace {

namespace fs = std::filesystem;

bool HoldsGameplayMarker(const fs::path& file) {
  constexpr std::string_view marks[] = {
      "Gameplay: guest main thread starting", "Runtime: guest thread", "Execution complete"};
  std::ifstream in(file, std::ios::binary);
  char buffer[16384];
  std::string chunk;
  while (in.read(buffer, sizeof(buffer)) || in.gcount() > 0) {
    chunk.append(buffer, static_cast<size_t>(in.gcount()));
    if (std::any_of(std::begin(marks), std::end(marks), [&](auto mark) {
          return chunk.find(mark) != std::string::npos;
        })) {
      return true;
    }
    if (chunk.size() > 64) chunk.erase(0, chunk.size() - 64);
  }
  return false;
}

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

std::vector<BugReportLogEntry> DiscoverBugReportLogs(const fs::path& logs_dir,
                                                     const fs::path& active, size_t limit) {
  struct Candidate {
    BugReportLogEntry log;
    fs::file_time_type written;
    bool running;
  };
  std::vector<Candidate> candidates;
  if (logs_dir.empty() || !limit) return {};
  std::error_code ec;
  for (fs::directory_iterator it(logs_dir, ec), end; !ec && it != end; it.increment(ec)) {
    std::error_code entry;
    const auto& path = it->path();
    const auto filename_u8 = path.filename().u8string();
    std::string name(reinterpret_cast<const char*>(filename_u8.data()), filename_u8.size());
    if (!IsOwnedSessionLogName(name) || it->symlink_status(entry).type() != fs::file_type::regular) continue;
    const bool running = !active.empty() && (path == active || fs::equivalent(path, active, entry));
    const auto bytes = fs::file_size(path, entry);
    if (entry || (!bytes && !running)) continue;
    const auto written = fs::last_write_time(path, entry);
    if (entry) continue;
    const auto date = std::chrono::system_clock::now() +
        std::chrono::duration_cast<std::chrono::system_clock::duration>(written - fs::file_time_type::clock::now());
    candidates.push_back({{path, std::move(name), bytes, std::chrono::system_clock::to_time_t(date)}, written, running});
  }
  std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
    if (a.running != b.running) return a.running;
    return a.written != b.written ? a.written > b.written : a.log.name > b.log.name;
  });

  std::map<std::string, bool> gameplay_sessions;
  for (const Candidate& candidate : candidates) {
    auto& played = gameplay_sessions[SessionStemFromArtifact(candidate.log.name)];
    played = played || HoldsGameplayMarker(candidate.log.path);
  }

  const auto latest = std::find_if(candidates.begin(), candidates.end(), [&](const Candidate& candidate) {
    return gameplay_sessions.at(SessionStemFromArtifact(candidate.log.name));
  });
  const fs::path latest_gameplay = latest == candidates.end() ? fs::path{} : latest->log.path;
  if (candidates.size() > limit) {
    if (latest != candidates.end() && limit > 1 && static_cast<size_t>(latest - candidates.begin()) >= limit) {
      candidates[limit - 1] = std::move(*latest);
    }
    candidates.resize(limit);
  }
  std::vector<BugReportLogEntry> logs;
  for (Candidate& candidate : candidates) {
    auto& log = candidate.log;
    constexpr size_t kSampleBytes = 128 * 1024;
    std::ifstream in(log.path, std::ios::binary);
    std::string head(kSampleBytes, '\0');
    in.read(head.data(), static_cast<std::streamsize>(head.size()));
    head.resize(static_cast<size_t>(in.gcount()));
    std::string tail = ReadSanitizedLogTail(log.path, {}, kSampleBytes);
    const auto has = [&](std::string_view mark) {
      return head.find(mark) != std::string::npos || tail.find(mark) != std::string::npos;
    };
    log.diagnostic = has(kDiagnosticBegin);
    for (int attempt = 1; attempt <= 3; ++attempt) {
      const auto dump = CrashDumpPathForLog(log.path, attempt);
      std::error_code dump_error;
      log.crashed |= fs::symlink_status(dump, dump_error).type() == fs::file_type::regular;
    }
    log.crashed |= has("[GUEST_FAULT]") || has("Exception code:") || has("CRASH REPORT") ||
                   has("GPU DEVICE LOST") || has("STARTUP FAILURE") || has(kHangReportBegin);
    const bool gameplay = gameplay_sessions.at(SessionStemFromArtifact(log.name));
    if (candidate.running) {
      log.role = gameplay ? LogRole::kCurrentGameplay : LogRole::kCurrentLauncher;
    } else if (gameplay) {
      log.role = log.path == latest_gameplay ? LogRole::kLastGameplay : LogRole::kGameplay;
    }
    logs.push_back(std::move(log));
  }
  return logs;
}

size_t DefaultBugReportLog(const std::vector<BugReportLogEntry>& logs) {
  const auto gameplay = std::find_if(logs.begin(), logs.end(), [](const auto& log) {
    return log.role == LogRole::kLastGameplay || log.role == LogRole::kCurrentGameplay;
  });
  if (gameplay != logs.end()) return static_cast<size_t>(gameplay - logs.begin());
  const auto diagnosed = std::find_if(logs.begin(), logs.end(), [](const auto& log) {
    return log.diagnostic;
  });
  if (diagnosed != logs.end()) return static_cast<size_t>(diagnosed - logs.begin());
  const auto earlier = std::find_if(logs.begin(), logs.end(), [](const auto& log) {
    return log.role != LogRole::kCurrentLauncher;
  });
  return earlier == logs.end() ? 0 : static_cast<size_t>(earlier - logs.begin());
}

const char* LogRoleText(LogRole role) {
  switch (role) {
    case LogRole::kCurrentLauncher: return "Current launcher session";
    case LogRole::kCurrentGameplay: return "Current session \xC2\xB7 Launcher + gameplay";
    case LogRole::kLastGameplay: return "Last gameplay";
    case LogRole::kGameplay: return "Gameplay session";
    case LogRole::kLauncher: return "Launcher only";
  }
  return "";
}

constexpr const char* kMonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

std::string LogDateText(std::time_t written) {
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &written);
#else
    localtime_r(&written, &local);
#endif
    char text[40];
    std::snprintf(text, sizeof(text), "%s %d, %04d %02d:%02d", kMonths[std::clamp(local.tm_mon, 0, 11)], local.tm_mday,
                  local.tm_year + 1900, local.tm_hour, local.tm_min);
    return text;
}

std::string LogSizeText(uintmax_t bytes) {
    constexpr uintmax_t kKilobyte = 1024, kMegabyte = kKilobyte * 1024;
    char text[32];
    if (bytes < kMegabyte) {
        std::snprintf(text, sizeof(text), "%llu KB", static_cast<unsigned long long>(std::max<uintmax_t>(1, (bytes + kKilobyte / 2) / kKilobyte)));
    } else {
        std::snprintf(text, sizeof(text), "%.1f MB", double(bytes) / double(kMegabyte));
    }
    return text;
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

std::string ReadHangReportBlocks(const std::filesystem::path& log_path,
                                 const std::vector<std::filesystem::path>& local_roots, size_t max_blocks,
                                 size_t max_bytes) {
  std::error_code ec;
  const uintmax_t size = fs::file_size(log_path, ec);
  if (ec || size == 0) {
    return {};
  }
  constexpr uintmax_t kMaxRead = 16u << 20;
  std::ifstream in(log_path, std::ios::binary);
  if (!in) {
    return {};
  }
  if (size > kMaxRead) {
    in.seekg(std::streamoff(size - kMaxRead), std::ios::beg);
  }
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  const std::string blocks = ExtractHangBlocks(text, max_blocks, max_bytes);
  return blocks.empty() ? std::string() : SanitizeBugReportText(blocks, local_roots);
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

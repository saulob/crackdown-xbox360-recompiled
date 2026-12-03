#include "hang_report.h"

#include <fstream>

namespace crackdown {
namespace {

void Line(std::string& out, std::string_view text) {
  out += text;
  out += '\n';
}

void Field(std::string& out, std::string_view name, std::string_view value) {
  out += name;
  out += ": ";
  out += value;
  out += '\n';
}

}  // namespace

std::string FormatHangReport(const HangReport& report) {
  std::string out;
  Line(out, kHangReportBegin);
  Field(out, "Time", report.timestamp);
  Field(out, "Reason", report.reason);
  Field(out, "Session ID", report.session_id);
  Field(out, "Runtime fingerprint", report.runtime_fingerprint);
  Field(out, "Startup phase", report.startup_phase);
  Field(out, "Last transition", report.last_transition);
  Field(out, "Uptime ms", std::to_string(report.uptime_ms));
  Field(out, "Guest frames", std::to_string(report.guest_frames));
  for (const std::string& entry : report.state) {
    Field(out, "State", entry);
  }
  for (const std::string& file : report.dump_files) {
    Field(out, "Dump", file);
  }
  Field(out, "Threads", std::to_string(report.threads.size()));
  for (const HangThreadReport& thread : report.threads) {
    out += "Thread " + std::to_string(thread.id);
    if (!thread.name.empty()) {
      out += " \"" + thread.name + "\"";
    }
    out += '\n';
    for (size_t i = 0; i < thread.frames.size(); ++i) {
      out += "  " + std::to_string(i) + "  " + thread.frames[i] + '\n';
    }
    if (thread.truncated) {
      Line(out, "  (stack truncated)");
    }
  }
  Field(out, "Outcome", report.outcome);
  Line(out, kHangReportEnd);
  return out;
}

std::string ExtractHangBlocks(std::string_view log_text, size_t max_blocks, size_t max_bytes) {
  std::vector<std::string_view> blocks;
  size_t from = 0;
  while (true) {
    const size_t begin = log_text.find(kHangReportBegin, from);
    if (begin == std::string_view::npos) {
      break;
    }
    const size_t end = log_text.find(kHangReportEnd, begin + sizeof(kHangReportBegin) - 1);
    if (end == std::string_view::npos) {
      break;
    }
    const size_t stop = end + sizeof(kHangReportEnd) - 1;
    blocks.push_back(log_text.substr(begin, stop - begin));
    from = stop;
  }
  size_t first = blocks.size() > max_blocks ? blocks.size() - max_blocks : 0;
  const auto size_from = [&](size_t from_block) {
    size_t total = 0;
    for (size_t i = from_block; i < blocks.size(); ++i) {
      total += blocks[i].size() + 1;
    }
    return total;
  };
  while (first + 1 < blocks.size() && size_from(first) > max_bytes) {
    ++first;
  }
  std::string out;
  for (size_t i = first; i < blocks.size(); ++i) {
    out += blocks[i];
    out += '\n';
  }
  return out;
}

bool AppendToLogFile(const std::filesystem::path& file, std::string_view text) {
  if (file.empty() || text.empty()) {
    return false;
  }
  std::ofstream out(file, std::ios::out | std::ios::app | std::ios::binary);
  if (!out) {
    return false;
  }
  out.write(text.data(), static_cast<std::streamsize>(text.size()));
  out.flush();
  return out.good();
}

}  // namespace crackdown

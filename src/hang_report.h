#pragma once

#include <cstdint>
#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace crackdown {

inline constexpr char kHangReportBegin[] = "=== BEGIN HANG REPORT ===";
inline constexpr char kHangReportEnd[] = "=== END HANG REPORT ===";

struct HangThreadReport {
  uint32_t id = 0;
  std::string name;
  std::vector<std::string> frames;
  bool truncated = false;
};

struct HangReport {
  std::string timestamp;
  std::string reason;
  uint64_t guest_frames = 0;
  uint64_t uptime_ms = 0;
  std::string session_id;
  std::string runtime_fingerprint;
  std::string startup_phase;
  std::string last_transition;
  std::vector<std::string> state;
  std::vector<HangThreadReport> threads;
  std::vector<std::string> dump_files;
  std::string outcome;
};

// One delimited block, every line complete and newline terminated, so a block that reached the log is never partial.
std::string FormatHangReport(const HangReport& report);

// The newest complete hang report blocks of `log_text`, oldest first, markers included. At most `max_blocks` are kept and
// the oldest are dropped whole until the text fits `max_bytes`; the newest block is always kept.
std::string ExtractHangBlocks(std::string_view log_text, size_t max_blocks, size_t max_bytes = SIZE_MAX);

// Appends `text` to the file and flushes it. Does not use the logging subsystem, so it works while the logger or the UI
// thread is blocked.
bool AppendToLogFile(const std::filesystem::path& file, std::string_view text);

// Decides when the title has produced no frame for `stall_ms`. A minimized or background window may legitimately stop
// the title, so an inactive poll restarts the wait. One report per stall, at most `max_reports` per run.
class FrameStallDetector {
 public:
  FrameStallDetector(uint64_t stall_ms, int max_reports) : stall_ms_(stall_ms), max_reports_(max_reports) {}

  bool Poll(uint64_t frames, bool window_active, uint64_t now_ms) {
    if (!started_ || frames != last_frames_ || !window_active) {
      started_ = true;
      last_frames_ = frames;
      changed_ms_ = now_ms;
      stalled_ = false;
      return false;
    }
    if (frames == 0 || stalled_ || exhausted() || now_ms - changed_ms_ < stall_ms_) {
      return false;
    }
    stalled_ = true;
    ++reports_;
    return true;
  }

  uint64_t unchanged_ms(uint64_t now_ms) const { return now_ms - changed_ms_; }
  bool exhausted() const { return reports_ >= max_reports_; }

 private:
  uint64_t stall_ms_;
  int max_reports_;
  bool started_ = false;
  uint64_t last_frames_ = 0;
  uint64_t changed_ms_ = 0;
  bool stalled_ = false;
  int reports_ = 0;
};

}  // namespace crackdown

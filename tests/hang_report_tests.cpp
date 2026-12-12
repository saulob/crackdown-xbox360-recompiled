// Hang reports are appended to the session log as delimited blocks that stay whole and survive extraction.

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "check.h"
#include "hang_report.h"

namespace {

int g_failures = 0;

void Expect(bool cond, const char* expr, int line) {
  if (!cond) {
    std::printf("  FAIL line %d: %s\n", line, expr);
    std::fflush(stdout);
    ++g_failures;
  }
}

#define EXPECT(expr) Expect(static_cast<bool>(expr), #expr, __LINE__)

bool Has(const std::string& text, const std::string& needle) {
  return text.find(needle) != std::string::npos;
}

crackdown::HangReport Sample(const std::string& reason, int threads, int frames_per_thread) {
  crackdown::HangReport report;
  report.timestamp = "2026-12-03 10:00:00";
  report.reason = reason;
  report.guest_frames = 4242;
  report.session_id = "abc";
  report.runtime_fingerprint = "B6B881BF19F9";
  report.state = {"window_answers=false"};
  report.dump_files = {"crackdown_007.dmp"};
  report.outcome = "no recovery attempted";
  for (int t = 0; t < threads; ++t) {
    crackdown::HangThreadReport thread;
    thread.id = 100 + t;
    thread.name = "worker" + std::to_string(t);
    for (int f = 0; f < frames_per_thread; ++f) {
      thread.frames.push_back("00007FF600001000 crackdown!Fn" + std::to_string(f) + "+0x10");
    }
    report.threads.push_back(std::move(thread));
  }
  return report;
}

std::string ReadAll(const std::filesystem::path& file) {
  std::ifstream in(file, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

void TestFormatCarriesEveryField() {
  const std::string text = crackdown::FormatHangReport(Sample("window stopped", 2, 3));
  EXPECT(text.rfind(crackdown::kHangReportBegin, 0) == 0);
  EXPECT(Has(text, "Reason: window stopped"));
  EXPECT(Has(text, "Guest frames: 4242"));
  EXPECT(Has(text, "Runtime fingerprint: B6B881BF19F9"));
  EXPECT(Has(text, "Dump: crackdown_007.dmp"));
  EXPECT(Has(text, "Thread 101 \"worker1\""));
  EXPECT(Has(text, "crackdown!Fn2+0x10"));
  EXPECT(Has(text, "Outcome: no recovery attempted"));
  EXPECT(text.back() == '\n');
  EXPECT(text.size() >= std::string(crackdown::kHangReportEnd).size() &&
         text.compare(text.size() - std::string(crackdown::kHangReportEnd).size() - 1,
                      std::string(crackdown::kHangReportEnd).size(), crackdown::kHangReportEnd) == 0);
}

void TestExtractKeepsLastCompleteBlocksOnly() {
  std::string log = "log line\n";
  for (int i = 1; i <= 4; ++i) {
    log += crackdown::FormatHangReport(Sample("reason" + std::to_string(i), 1, 1));
    log += "between\n";
  }
  log += std::string(crackdown::kHangReportBegin) + "\nReason: cut off\n";
  const std::string out = crackdown::ExtractHangBlocks(log, 2);
  EXPECT(!Has(out, "reason1"));
  EXPECT(!Has(out, "reason2"));
  EXPECT(Has(out, "reason3"));
  EXPECT(Has(out, "reason4"));
  EXPECT(!Has(out, "cut off"));
  EXPECT(!Has(out, "between"));
  EXPECT(crackdown::ExtractHangBlocks("nothing here\n", 3).empty());
}

void TestExtractDropsOldestWholeBlocksToFitTheBudget() {
  std::string log;
  for (int i = 1; i <= 3; ++i) {
    log += crackdown::FormatHangReport(Sample("reason" + std::to_string(i), 10, 10));
  }
  const size_t one = crackdown::FormatHangReport(Sample("reason1", 10, 10)).size();
  const std::string fits_two = crackdown::ExtractHangBlocks(log, 3, 2 * one + 4);
  EXPECT(!Has(fits_two, "reason1"));
  EXPECT(Has(fits_two, "reason2") && Has(fits_two, "reason3"));
  const std::string tiny = crackdown::ExtractHangBlocks(log, 3, 10);
  EXPECT(Has(tiny, "reason3") && !Has(tiny, "reason2"));
  EXPECT(Has(tiny, crackdown::kHangReportEnd));
}

void TestAppendIsFlushedAndLargeStacksAreWhole() {
  check::TempDir temp;
  const std::filesystem::path log = temp.path() / "crackdown_007.log";
  {
    std::ofstream out(log, std::ios::binary);
    out << "existing line\n";
  }
  const crackdown::HangReport big = Sample("big", 80, 48);
  EXPECT(crackdown::AppendToLogFile(log, crackdown::FormatHangReport(big)));
  // Another writer holds the file open while the report is appended: the logger being busy must not matter.
  std::ofstream holder(log, std::ios::binary | std::ios::app);
  EXPECT(crackdown::AppendToLogFile(log, crackdown::FormatHangReport(Sample("second", 1, 1))));
  holder.close();

  const std::string text = ReadAll(log);
  EXPECT(text.rfind("existing line\n", 0) == 0);
  const std::string blocks = crackdown::ExtractHangBlocks(text, 5);
  EXPECT(Has(blocks, "Reason: big"));
  EXPECT(Has(blocks, "Reason: second"));
  EXPECT(Has(blocks, "Thread 179 \"worker79\""));
  EXPECT(Has(blocks, "crackdown!Fn47+0x10"));
  EXPECT(!Has(blocks, "(stack truncated)"));

  EXPECT(!crackdown::AppendToLogFile({}, "x"));
  EXPECT(!crackdown::AppendToLogFile(temp.path() / "absent_dir" / "x.log", "x"));
}

void TestTruncatedStackIsMarked() {
  crackdown::HangReport report = Sample("t", 1, 1);
  report.threads[0].truncated = true;
  EXPECT(Has(crackdown::FormatHangReport(report), "(stack truncated)"));
}

void TestFrameStallReportsOncePerStall() {
  crackdown::FrameStallDetector d(10000, 3);
  EXPECT(!d.Poll(0, true, 0));
  EXPECT(!d.Poll(0, true, 20000));  // the title has not produced a frame yet: the launcher, not a hang
  EXPECT(!d.Poll(5, true, 21000));
  EXPECT(!d.Poll(5, true, 30999));
  EXPECT(d.Poll(5, true, 31000));
  EXPECT(d.unchanged_ms(31000) == 10000);
  EXPECT(!d.Poll(5, true, 60000));  // the same stall is reported once
  EXPECT(!d.Poll(6, true, 61000));
  EXPECT(d.Poll(6, true, 71000));
}

void TestFrameStallIgnoresInactiveWindowAndCapsReports() {
  crackdown::FrameStallDetector d(10000, 2);
  EXPECT(!d.Poll(1, true, 0));
  EXPECT(!d.Poll(1, false, 9000));  // minimized or in the background restarts the wait
  EXPECT(!d.Poll(1, true, 15000));
  EXPECT(d.Poll(1, true, 19000));
  EXPECT(!d.Poll(2, true, 20000));
  EXPECT(d.Poll(2, true, 30000));
  EXPECT(d.exhausted());
  EXPECT(!d.Poll(3, true, 31000));
  EXPECT(!d.Poll(3, true, 90000));
}

}  // namespace

int main() {
  TestFormatCarriesEveryField();
  TestExtractKeepsLastCompleteBlocksOnly();
  TestExtractDropsOldestWholeBlocksToFitTheBudget();
  TestAppendIsFlushedAndLargeStacksAreWhole();
  TestTruncatedStackIsMarked();
  TestFrameStallReportsOncePerStall();
  TestFrameStallIgnoresInactiveWindowAndCapsReports();
  if (g_failures != 0) {
    std::printf("hang_report_tests: %d failure(s)\n", g_failures);
    return 1;
  }
  std::printf("hang_report_tests: all checks passed\n");
  return 0;
}

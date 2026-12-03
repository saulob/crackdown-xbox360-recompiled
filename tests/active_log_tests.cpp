// Crash reporting must target the log of the current run, never the newest log in the folder:
// ActiveLogFile is the session log the app attached, and it is empty before attach and after detach.
// Run: crackdown_active_log_tests

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include <rex/logging/logger.h>

#include "active_log.h"
#include "log_filter.h"

namespace {

int g_failures = 0;
int g_checks = 0;

#define CHECK(cond)                                                 \
  do {                                                              \
    ++g_checks;                                                     \
    if (!(cond)) {                                                  \
      ++g_failures;                                                 \
      std::printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
    }                                                               \
  } while (0)

void Touch(const std::filesystem::path& file) {
  std::ofstream(file, std::ios::binary | std::ios::app);
}

std::string ReadText(const std::filesystem::path& file) {
  std::ifstream in(file, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

}  // namespace

int main() {
  std::error_code ec;
  const std::filesystem::path dir =
      std::filesystem::temp_directory_path(ec) / "crackdown_active_log_tests";
  std::filesystem::remove_all(dir, ec);
  std::filesystem::create_directories(dir, ec);

  Touch(dir / "crackdown_active_log_test_001.log");
  Touch(dir / "crackdown_active_log_test_002.log");

  std::printf("no active log before a session log is attached\n");
  CHECK(crackdown::ActiveLogFile().empty());

  std::printf("active log is the run's own file, not the newest existing one\n");
  const std::filesystem::path active = dir / "crackdown_active_log_test_003.log";
  CHECK(crackdown::AttachSessionLog(active));
  const std::filesystem::path detected = crackdown::ActiveLogFile();
  std::printf("  active log: %s\n", detected.string().c_str());
  CHECK(detected == active);
  CHECK(detected != dir / "crackdown_active_log_test_002.log");
  CHECK(std::filesystem::exists(active));

  std::printf("a second attach is refused and keeps the first file\n");
  CHECK(!crackdown::AttachSessionLog(dir / "other.log"));
  CHECK(crackdown::ActiveLogFile() == active);

  std::printf("lines reach the attached file\n");
  REXLOG_INFO("active log probe line");
  REX_LOGGER().Flush();
  CHECK(ReadText(active).find("active log probe line") != std::string::npos);

  std::printf("detaching clears the active log and closes the file\n");
  crackdown::DetachSessionLog();
  CHECK(crackdown::ActiveLogFile().empty());
  REXLOG_INFO("after detach line");
  REX_LOGGER().Flush();
  CHECK(ReadText(active).find("after detach line") == std::string::npos);
  CHECK(std::filesystem::remove(active, ec));

  std::filesystem::remove_all(dir, ec);
  std::printf("%d checks, %d failures\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}

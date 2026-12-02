// The logs folder follows the active log, falls back to <user data>/logs for an AppImage, and is
// created before its first use. Run: crackdown_log_path_tests

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

#include "check.h"

#include "log_path.h"

int main() {
  check::TempDir temp;
  const std::filesystem::path base = temp.path();
  std::error_code ec;

  CHECK(crackdown::CreateSessionLogFile(base, "crackdown", nullptr) == base / "crackdown_001.log");
  CHECK(crackdown::CreateSessionLogFile(base, "crackdown", nullptr) == base / "crackdown_002.log");
  check::WriteText(base / "crackdown_023.log", "existing log");
  check::WriteText(base / "crackdown_20261201-145218-p61828-ff54.log", "existing timestamped log");
  CHECK(crackdown::CreateSessionLogFile(base, "crackdown", nullptr) == base / "crackdown_024.log");
  check::WriteText(base / "crackdown_030_2.dmp", "orphaned dump");
  const auto last = crackdown::CreateSessionLogFile(base, "crackdown", nullptr);
  CHECK(last == base / "crackdown_031.log");
  CHECK(std::filesystem::remove(base / "crackdown_031.log", ec));
  CHECK(crackdown::CreateSessionLogFile(base, "crackdown", nullptr) == base / "crackdown_032.log");
  CHECK(check::ReadText(base / "crackdown_023.log") == "existing log");
  CHECK(check::ReadText(base / "crackdown_20261201-145218-p61828-ff54.log") == "existing timestamped log");
  CHECK(crackdown::FirstAllocatedLogNumber(base, "crackdown") == 1);

  std::printf("numbering continues cleanly beyond 999\n");
  const std::filesystem::path over999 = base / "over999";
  std::filesystem::create_directories(over999, ec);
  check::WriteText(over999 / "crackdown_999.log", "999");
  CHECK(crackdown::CreateSessionLogFile(over999, "crackdown", nullptr) == over999 / "crackdown_1000.log");
  CHECK(crackdown::CreateSessionLogFile(over999, "crackdown", nullptr) == over999 / "crackdown_1001.log");

  std::printf("concurrent allocation never collides or overwrites\n");
  const std::filesystem::path concurrent = base / "concurrent";
  std::filesystem::create_directories(concurrent, ec);
  std::mutex mu;
  std::set<std::filesystem::path> allocated;
  std::vector<std::thread> workers;
  for (int t = 0; t < 4; ++t) {
    workers.emplace_back([&] {
      for (int k = 0; k < 4; ++k) {
        std::string sid;
        const auto path = crackdown::CreateSessionLogFile(concurrent, "crackdown", &sid);
        std::lock_guard<std::mutex> lock(mu);
        CHECK(!path.empty());
        CHECK(!sid.empty());
        CHECK(allocated.insert(path).second);
      }
    });
  }
  for (auto& w : workers) w.join();
  CHECK(allocated.size() == 16);

  std::printf("Windows Unicode folder and sibling filenames are handled safely\n");
  const std::filesystem::path unicode_dir = base / std::filesystem::path(u8"usu\u00e1rio_a\u00e7\u00e3o_logs");
  std::filesystem::create_directories(unicode_dir, ec);
  check::WriteText(unicode_dir / std::filesystem::path(u8"notas_a\u00e7\u00e3o.txt"), "keep");
  CHECK(crackdown::CreateSessionLogFile(unicode_dir, "crackdown", nullptr) == unicode_dir / "crackdown_001.log");

  std::printf("the active log's folder wins\n");
  const std::filesystem::path active = base / "active" / "crackdown_001.log";
  std::filesystem::create_directories(active.parent_path(), ec);
  CHECK(crackdown::LogsFolder(base / "port", base / "user", active, true) == active.parent_path());
  CHECK(!std::filesystem::exists(base / "port" / "logs", ec));

  std::printf("without an active log the port folder holds the logs\n");
  CHECK(crackdown::LogsFolder(base / "port2", base / "user2", {}, false) == base / "port2" / "logs");

  std::printf("an AppImage's first launch creates the logs folder\n");
  const std::filesystem::path created = crackdown::LogsFolder(base / "port3", base / "user3", {}, true);
  CHECK(created == base / "port3" / "logs");
  CHECK(std::filesystem::is_directory(created, ec));

  std::printf("an AppImage falls back to user data when the port folder cannot hold logs\n");
  std::filesystem::create_directories(base / "port4", ec);
  std::ofstream(base / "port4" / "logs") << "not a directory";
  CHECK(crackdown::LogsFolder(base / "port4", base / "user4", {}, true) == base / "user4" / "logs");

  return check::Finish("log_path_tests");
}

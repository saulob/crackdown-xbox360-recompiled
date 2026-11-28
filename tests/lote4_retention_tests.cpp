// Dedicated Part B retention tests: exercises real canonical-path log retention, rotation,
// paired .log/.dmp pruning, .discard cleanup, active-session protection, and unrelated-file
// protection inside an isolated temporary directory. Exits with kBlockedExitCode (78) if the
// host environment blocks std::filesystem::canonical() on the temporary directory.

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include "check.h"
#include "log_retention.h"
#include "test_isolation.h"

namespace {

bool SafeWriteFixture(const crackdown::test_isolation::IsolatedTempDir& iso,
                      const std::filesystem::path& rel, const std::string& content, int age_minutes) {
  const std::filesystem::path p = iso.ChildPath(rel);
  if (p.empty()) {
    return false;
  }
  std::ofstream out(p, std::ios::binary | std::ios::trunc);
  if (!out) {
    return false;
  }
  out.write(content.data(), static_cast<std::streamsize>(content.size()));
  out.close();
  std::error_code ec;
  const auto ts = std::filesystem::file_time_type::clock::now() - std::chrono::minutes(age_minutes);
  std::filesystem::last_write_time(p, ts, ec);
  return true;
}

}  // namespace

int main() {
  using namespace crackdown::test_isolation;
  const std::filesystem::path repo_root = RepoRootFromSrcDir();
  IsolatedTempDir iso = IsolatedTempDir::Create("crackdown_lote4_retention", repo_root,
                                                /*require_canonical=*/true);
  if (!iso.ok()) {
    if (iso.canonical_failed()) {
      std::printf("BLOCKED: canonical path validation unavailable in this environment (%s)\n",
                  iso.error().c_str());
      return kBlockedExitCode;
    }
    std::printf("FAIL: could not create isolated temp directory: %s\n", iso.error().c_str());
    return 1;
  }

  const std::filesystem::path logs = iso.ChildPath("logs");
  CHECK(!logs.empty());
  std::error_code ec;
  std::filesystem::create_directories(logs, ec);
  CHECK(!ec && std::filesystem::is_directory(logs, ec));

  // 4 normal sessions (limit 2 -> keep active + 1 newest, remove 2 oldest including rotated .1.log).
  CHECK(SafeWriteFixture(iso, "logs/crackdown_20261127-200004-p100-0004.log", "active session\n", 1));
  CHECK(SafeWriteFixture(iso, "logs/crackdown_20261127-200003-p100-0003.log", "normal 3\n", 10));
  CHECK(SafeWriteFixture(iso, "logs/crackdown_20261127-200002-p100-0002.log", "normal 2\n", 20));
  CHECK(SafeWriteFixture(iso, "logs/crackdown_20261127-200002-p100-0002.1.log", "normal 2 rotated\n", 20));
  CHECK(SafeWriteFixture(iso, "logs/crackdown_001.log", "legacy normal 1\n", 30));

  // 3 crash sessions with paired dumps (limit 2 -> keep 2 newest, remove oldest log + dump together).
  CHECK(SafeWriteFixture(iso, "logs/crackdown_20261127-190003-p200-c003.log", "CRASH REPORT\n", 5));
  CHECK(SafeWriteFixture(iso, "logs/crackdown_20261127-190003-p200-c003.dmp", "MDMP0000000000000000000000000000", 5));
  CHECK(SafeWriteFixture(iso, "logs/crackdown_20261127-190002-p200-c002.log", "GPU DEVICE LOST\n", 15));
  CHECK(SafeWriteFixture(iso, "logs/crackdown_20261127-190002-p200-c002.dmp", "MDMP0000000000000000000000000000", 15));
  CHECK(SafeWriteFixture(iso, "logs/crackdown_20261127-190001-p200-c001.log", "CRASH REPORT\n", 40));
  CHECK(SafeWriteFixture(iso, "logs/crackdown_20261127-190001-p200-c001.dmp", "MDMP0000000000000000000000000000", 40));

  // Discard marker for a normal minimal log -> must remove both log and marker.
  CHECK(SafeWriteFixture(iso, "logs/crackdown_20261127-180000-p300-d001.log", "minimal normal\n", 2));
  CHECK(SafeWriteFixture(iso, "logs/crackdown_20261127-180000-p300-d001.log.discard", "", 2));

  // Unrelated files and manually exported bug report -> must never be removed.
  CHECK(SafeWriteFixture(iso, "logs/bug_report_manual.zip", "user export", 99));
  CHECK(SafeWriteFixture(iso, "logs/notes.txt", "do not delete", 99));

  const std::filesystem::path active = logs / "crackdown_20261127-200004-p100-0004.log";
  crackdown::RetentionPolicy policy{};
  policy.max_normal_logs = 2;
  policy.max_crash_sessions = 2;

  const auto res = crackdown::EnforceLogRetention(logs, active, policy);
  CHECK(!res.rejected_unsafe_dir);
  CHECK(res.kept_normal == 2);
  CHECK(res.kept_crash == 2);
  CHECK(res.skipped_unrelated >= 2);
  CHECK(res.removed_files == 7);

  // Active and newest normal kept; oldest normal + rotated + legacy + discarded removed.
  CHECK(std::filesystem::exists(active));
  CHECK(std::filesystem::exists(logs / "crackdown_20261127-200003-p100-0003.log"));
  CHECK(!std::filesystem::exists(logs / "crackdown_20261127-200002-p100-0002.log"));
  CHECK(!std::filesystem::exists(logs / "crackdown_20261127-200002-p100-0002.1.log"));
  CHECK(!std::filesystem::exists(logs / "crackdown_001.log"));
  CHECK(!std::filesystem::exists(logs / "crackdown_20261127-180000-p300-d001.log"));
  CHECK(!std::filesystem::exists(logs / "crackdown_20261127-180000-p300-d001.log.discard"));

  // 2 newest crash sessions kept with paired dumps; oldest crash log + dump removed together.
  CHECK(std::filesystem::exists(logs / "crackdown_20261127-190003-p200-c003.log"));
  CHECK(std::filesystem::exists(logs / "crackdown_20261127-190003-p200-c003.dmp"));
  CHECK(std::filesystem::exists(logs / "crackdown_20261127-190002-p200-c002.log"));
  CHECK(std::filesystem::exists(logs / "crackdown_20261127-190002-p200-c002.dmp"));
  CHECK(!std::filesystem::exists(logs / "crackdown_20261127-190001-p200-c001.log"));
  CHECK(!std::filesystem::exists(logs / "crackdown_20261127-190001-p200-c001.dmp"));

  // Unrelated files untouched.
  CHECK(std::filesystem::exists(logs / "bug_report_manual.zip"));
  CHECK(std::filesystem::exists(logs / "notes.txt"));

  CHECK(iso.SafeCleanup(repo_root));
  return check::Finish("lote4_retention_tests");
}

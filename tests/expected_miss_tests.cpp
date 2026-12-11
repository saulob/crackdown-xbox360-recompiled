#include <cstdint>
#include <string>

#include <rex/filesystem/expected_miss.h>

#include "check.h"

using rex::filesystem::Access;
using rex::kernel::X_STATUS_ACCESS_DENIED;
using rex::kernel::X_STATUS_INVALID_PARAMETER;
using rex::kernel::X_STATUS_NO_SUCH_FILE;
using rex::kernel::X_STATUS_OBJECT_NAME_COLLISION;
using rex::kernel::X_STATUS_OBJECT_NAME_INVALID;
using rex::kernel::X_STATUS_OBJECT_NAME_NOT_FOUND;
using rex::kernel::X_STATUS_OBJECT_PATH_NOT_FOUND;
using rex::kernel::X_STATUS_SUCCESS;
using rex::kernel::X_STATUS_UNSUCCESSFUL;
using rex::filesystem::IsDeviceRelativeGuestPath;
using rex::filesystem::IsExpectedDirectoryCollision;
using rex::filesystem::IsExpectedOpenMiss;
using rex::filesystem::RepeatedFailureFilter;
using Verdict = RepeatedFailureFilter::Verdict;

namespace {

constexpr uint32_t Bits(Access access) { return static_cast<uint32_t>(access); }
constexpr uint32_t kRead = Bits(Access::kReadAccess) | Bits(Access::kReadData);

void TestReadProbeMissesAreExpected() {
  CHECK(IsExpectedOpenMiss(true, kRead, X_STATUS_NO_SUCH_FILE));
  CHECK(IsExpectedOpenMiss(true, kRead, X_STATUS_OBJECT_NAME_NOT_FOUND));
  CHECK(IsExpectedOpenMiss(true, kRead, X_STATUS_OBJECT_PATH_NOT_FOUND));
  CHECK(IsExpectedOpenMiss(true, 0, X_STATUS_NO_SUCH_FILE));
}

void TestDirectoryCollisions() {
  CHECK(IsExpectedDirectoryCollision(true, X_STATUS_OBJECT_NAME_COLLISION));
  CHECK(!IsExpectedDirectoryCollision(false, X_STATUS_OBJECT_NAME_COLLISION));
  CHECK(!IsExpectedDirectoryCollision(true, X_STATUS_ACCESS_DENIED));
  CHECK(!IsExpectedDirectoryCollision(true, X_STATUS_SUCCESS));
}

void TestRealFailuresStayVisible() {
  CHECK(!IsExpectedOpenMiss(true, kRead, X_STATUS_ACCESS_DENIED));
  CHECK(!IsExpectedOpenMiss(true, kRead, X_STATUS_OBJECT_NAME_INVALID));
  CHECK(!IsExpectedOpenMiss(true, kRead, X_STATUS_INVALID_PARAMETER));
  CHECK(!IsExpectedOpenMiss(true, kRead, X_STATUS_OBJECT_NAME_COLLISION));
  CHECK(!IsExpectedOpenMiss(true, kRead, X_STATUS_UNSUCCESSFUL));
  CHECK(!IsExpectedOpenMiss(true, kRead, X_STATUS_SUCCESS));
}

void TestWritesAndCreatesStayVisible() {
  for (const uint32_t write : {Bits(Access::kWriteAccess), Bits(Access::kAllAccess), Bits(Access::kWriteData),
                               Bits(Access::kAppendData)}) {
    CHECK(!IsExpectedOpenMiss(true, kRead | write, X_STATUS_NO_SUCH_FILE));
  }
  CHECK(!IsExpectedOpenMiss(false, kRead, X_STATUS_NO_SUCH_FILE));
  CHECK(!IsExpectedOpenMiss(false, kRead, X_STATUS_OBJECT_NAME_NOT_FOUND));
  CHECK(!IsExpectedOpenMiss(false, kRead, X_STATUS_OBJECT_PATH_NOT_FOUND));
  for (const uint32_t write : {Bits(Access::kWriteAccess), Bits(Access::kAppendData)}) {
    CHECK(!IsExpectedOpenMiss(true, kRead | write, X_STATUS_OBJECT_PATH_NOT_FOUND));
  }
}

void TestDeviceRelativePaths() {
  CHECK(IsDeviceRelativeGuestPath(""));
  CHECK(IsDeviceRelativeGuestPath("state"));
  CHECK(IsDeviceRelativeGuestPath("state\\fsm\\idle.lua"));
  CHECK(IsDeviceRelativeGuestPath("LogFiles\\"));
  CHECK(!IsDeviceRelativeGuestPath("game:\\default.xex"));
  CHECK(!IsDeviceRelativeGuestPath("cache:\\xuifrontend\\en-US\\scene.xzp"));
  CHECK(!IsDeviceRelativeGuestPath("cache:"));
  CHECK(!IsDeviceRelativeGuestPath("D:\\media"));
  CHECK(!IsDeviceRelativeGuestPath("\\Device\\Harddisk0\\Partition1"));
}

void TestRepeatedFailuresAreBoundedAndDistinctOnesStayVisible() {
  RepeatedFailureFilter filter;
  const std::string spew = "LogFiles/Spew_0001.txt";
  CHECK(filter.Check("NtCreateFile", X_STATUS_OBJECT_PATH_NOT_FOUND, spew) == Verdict::kLog);
  for (uint32_t repeat = 1; repeat < 256; ++repeat) {
    CHECK(filter.Check("NtCreateFile", X_STATUS_OBJECT_PATH_NOT_FOUND, spew) == Verdict::kSkip);
  }
  CHECK(filter.repeats() == 255);
  CHECK(filter.Check("NtCreateFile", X_STATUS_OBJECT_PATH_NOT_FOUND, spew) == Verdict::kSummary);
  CHECK(filter.repeats() == 256);

  // Another path, another status and another operation are each a different failure after the flood.
  CHECK(filter.Check("NtCreateFile", X_STATUS_OBJECT_PATH_NOT_FOUND, "LogFiles/RunNum.txt") == Verdict::kLog);
  CHECK(filter.Check("NtCreateFile", X_STATUS_ACCESS_DENIED, spew) == Verdict::kLog);
  CHECK(filter.Check("NtReadFile", X_STATUS_ACCESS_DENIED, "save0:/Crackdown.sav") == Verdict::kLog);
  CHECK(filter.Check("NtCreateFile", X_STATUS_OBJECT_PATH_NOT_FOUND, spew) == Verdict::kSkip);

  // Summaries come only at powers of two, so the repeats of one failure cost a handful of lines.
  uint32_t summaries = 0;
  for (uint32_t repeat = 0; repeat < 20000; ++repeat) {
    summaries += filter.Check("NtCreateFile", X_STATUS_OBJECT_PATH_NOT_FOUND, spew) == Verdict::kSummary;
  }
  CHECK(summaries >= 5 && summaries <= 8);
}

void TestNewFailureTypesAlwaysLogOnce() {
  RepeatedFailureFilter filter;
  uint32_t logged = 0;
  for (uint32_t path = 0; path < 20000; ++path) {
    logged += filter.Check("NtReadFile", X_STATUS_NO_SUCH_FILE, "path" + std::to_string(path)) == Verdict::kLog;
  }
  // The table is finite, so a flood of distinct paths cannot log without limit...
  CHECK(logged <= 4096);
  // ...and a status or operation never seen before is still reported.
  CHECK(filter.Check("NtWriteFile", X_STATUS_ACCESS_DENIED, "path1") == Verdict::kLog);
  CHECK(filter.Check("NtReadFile", X_STATUS_UNSUCCESSFUL, "path1") == Verdict::kLog);
}

}  // namespace

int main() {
  TestReadProbeMissesAreExpected();
  TestDirectoryCollisions();
  TestRealFailuresStayVisible();
  TestWritesAndCreatesStayVisible();
  TestDeviceRelativePaths();
  TestRepeatedFailuresAreBoundedAndDistinctOnesStayVisible();
  TestNewFailureTypesAlwaysLogOnce();
  return check::Finish("expected_miss_tests");
}

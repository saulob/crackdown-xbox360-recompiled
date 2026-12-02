#pragma once

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

#include "test_isolation.h"

namespace check {

inline int& Failures() {
  static int failures = 0;
  return failures;
}

inline int Finish(const char* suite) {
  if (Failures()) {
    std::printf("%s: %d check(s) failed\n", suite, Failures());
    return 1;
  }
  std::printf("%s: all checks passed\n", suite);
  return 0;
}

class TempDir {
 public:
  TempDir() : temp_(crackdown::test_isolation::IsolatedTempDir::Create(
                  "crackdown-test", crackdown::test_isolation::RepoRootFromSrcDir())) {
    if (!temp_.ok()) {
      std::fprintf(stderr, "BLOCKED: %s\n", temp_.error().c_str());
      std::exit(crackdown::test_isolation::kBlockedExitCode);
    }
  }
  ~TempDir() {
    if (!temp_.SafeCleanup()) {
      std::fprintf(stderr, "BLOCKED: unsafe or incomplete cleanup of %s\n", temp_.path().string().c_str());
      std::exit(crackdown::test_isolation::kBlockedExitCode);
    }
  }
  TempDir(const TempDir&) = delete;
  TempDir& operator=(const TempDir&) = delete;
  const std::filesystem::path& path() const { return temp_.path(); }

 private:
  crackdown::test_isolation::IsolatedTempDir temp_;
};

inline void WriteText(const std::filesystem::path& file, std::string_view text) {
  std::filesystem::create_directories(file.parent_path());
  std::ofstream out(file, std::ios::binary | std::ios::trunc);
  out.write(text.data(), std::streamsize(text.size()));
}

inline std::string ReadText(const std::filesystem::path& file) {
  std::ifstream in(file, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

}  // namespace check

#define CHECK(condition)                                                                   \
  do {                                                                                     \
    if (!(condition)) {                                                                    \
      std::printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #condition);            \
      ++check::Failures();                                                                 \
    }                                                                                      \
  } while (0)

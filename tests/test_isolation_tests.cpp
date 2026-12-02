#include "check.h"

int main() {
  namespace fs = std::filesystem;
  using namespace crackdown::test_isolation;
  const auto repo = RepoRootFromSrcDir();
  auto temp = IsolatedTempDir::Create("crackdown_cleanup_probe");
  if (!temp.ok()) {
    std::fprintf(stderr, "BLOCKED: %s\n", temp.error().c_str());
    return kBlockedExitCode;
  }

  const auto original_spelling = fs::temp_directory_path() / temp.path().filename();
  std::printf("Temporary path before canonicalization: %s\n", original_spelling.string().c_str());
  std::printf("Verified temporary path: %s\n", temp.path().string().c_str());
  CHECK(temp.path() == fs::canonical(temp.path()));
  CHECK(!IsSameOrChildPath(temp.path(), repo));
  CHECK(!IsSameOrChildPath(repo, temp.path()));
  CHECK(temp.ChildPath(".").empty());
  CHECK(temp.ChildPath("../outside").empty());
  CHECK(temp.ChildPath(".git/fixture").empty());
  CHECK(temp.ChildPath(".claude/fixture").empty());
  CHECK(temp.ChildPath(repo).empty());
  CHECK(!IsolatedTempDir::Create("probe", repo, repo).ok());

  const auto file = temp.ChildPath("nested/fixture.txt");
  check::WriteText(file, "synthetic");
  CHECK(check::ReadText(file) == "synthetic");
  const auto scratch = temp.path();
  CHECK(temp.SafeCleanup());
  CHECK(!fs::exists(scratch));
  return check::Finish("test_isolation");
}

#include "check.h"
#include "launcher.h"

using namespace crackdown;

namespace {

void TestRelaunchArgumentsSkipTheLauncher() {
  CHECK(!ArgumentsSkipLauncher({}));
  CHECK(!ArgumentsSkipLauncher({"crackdown.exe"}));
  CHECK(ArgumentsSkipLauncher({"crackdown.exe", "--crackdown_skip_launcher=true", "--crackdown_launcher_handoff=true"}));
  CHECK(ArgumentsSkipLauncher({"crackdown.exe", "--crackdown.skip_launcher=true"}));
  CHECK(ArgumentsSkipLauncher({"crackdown.exe", "--user_data_root=x", "--crackdown_skip_launcher=true"}));
  CHECK(!ArgumentsSkipLauncher({"crackdown.exe", "--crackdown_skip_launcher=false"}));
  CHECK(!ArgumentsSkipLauncher({"crackdown.exe", "--crackdown_skip_launcher"}));
  CHECK(!ArgumentsSkipLauncher({"crackdown.exe", "--crackdown_skip_launcher_extra=true"}));
  CHECK(!ArgumentsSkipLauncher({"crackdown.exe", "--crackdown_launcher_handoff=true"}));
}

void TestRelaunchedProcessStartsTheGame() {
  const bool skip_once = ArgumentsSkipLauncher({"crackdown.exe", "--crackdown_skip_launcher=true"});
  CHECK(!LauncherWanted(true, skip_once, false, true));
  CHECK(!LauncherWanted(true, skip_once, true, true));
  CHECK(LauncherWanted(true, false, false, true));
  CHECK(LauncherWanted(false, skip_once, false, true));
}

}  // namespace

int main() {
  TestRelaunchArgumentsSkipTheLauncher();
  TestRelaunchedProcessStartsTheGame();
  return check::Finish("launcher_handoff_tests");
}

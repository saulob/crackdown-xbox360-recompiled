// Shutdown lifecycle: a host window close hard-exits without subsystem teardown, while a normal guest exit
// keeps the graceful OnShutdown path. The window calls themselves need the running game, so the decision is
// read from the source.

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "check.h"

namespace {

std::string ReadSource(const char* name) {
  std::ifstream in(std::string(CRACKDOWN_SRC_DIR) + "/" + name, std::ios::binary);
  std::ostringstream text;
  text << in.rdbuf();
  std::string source = text.str();
  for (size_t at = 0; (at = source.find("\r\n", at)) != std::string::npos;) {
    source.erase(at, 1);
  }
  return source;
}

std::string FunctionBody(const std::string& source, const char* declaration) {
  const size_t start = source.find(declaration);
  if (start == std::string::npos) {
    return {};
  }
  const size_t end = source.find("\n  }\n", start);
  return source.substr(start, end == std::string::npos ? std::string::npos : end - start);
}

bool Has(const std::string& text, const char* needle) {
  return text.find(needle) != std::string::npos;
}

void TestWindowCloseRunsNormalShutdown() {
  std::printf("window close and in-game quit request the normal shutdown, not a process exit\n");
  const std::string app = ReadSource("crackdown_app.h");
  const std::string events = FunctionBody(app, "void OnUIEvent(");
  CHECK(Has(events, "case Type::kClosing:"));
  CHECK(Has(events, "BeginShutdown();"));
  CHECK(!Has(events, "_Exit"));
  const std::string quit = FunctionBody(app, "void RequestHardExitFromUIThread(");
  CHECK(Has(quit, "BeginShutdown();"));
  CHECK(!Has(quit, "_Exit"));
  const std::string begin = FunctionBody(app, "void BeginShutdown(");
  CHECK(Has(begin, "rex::app::RequestShutdown(0);"));
  CHECK(!Has(begin.substr(0, begin.find("std::thread")), "_Exit"));
  CHECK(!Has(begin, "TerminateTitle"));
  CHECK(!Has(begin, "StopTitleThreads"));
}

void TestOrderlyExitKeepsTeardown() {
  std::printf("shutdown detaches the window host before the session log and crash reports\n");
  const std::string app = ReadSource("crackdown_app.h");
  const std::string shutdown = FunctionBody(app, "void OnShutdown() override");
  CHECK(!Has(shutdown, "TerminateTitle"));
  CHECK(!Has(shutdown, "_Exit"));
  CHECK(Has(shutdown, "DetachWindowHost();"));
  CHECK(Has(shutdown, "crackdown::mouse_look::Uninstall();"));
  CHECK(shutdown.find("mouse_look::Uninstall();") < shutdown.find("DetachWindowHost();"));

  const std::string release = FunctionBody(app, "void OnRelease() override");
  const size_t finalize = release.find("crackdown::FinalizeSessionLog();");
  const size_t crash = release.find("crackdown::ShutdownCrashReports();");
  CHECK(finalize != std::string::npos);
  CHECK(crash != std::string::npos);
  CHECK(finalize < crash);
  CHECK(Has(release, "TitleApp::OnRelease();"));
}

void TestInputCallbackDetachesFirst() {
  std::printf("the input-activity callback is cleared before the cursor and input block are released\n");
  const std::string host = ReadSource("window_host.cpp");
  const std::string detach = FunctionBody(host, "void Detach()");
  const size_t callback = detach.find("rex::hid::SetInputActivityCallback(nullptr);");
  const size_t inactive = detach.find("active_.store(false");
  const size_t restore = detach.find("RestoreCursor();");
  const size_t release = detach.find("ReleaseInputBlock();");
  CHECK(callback != std::string::npos);
  CHECK(inactive != std::string::npos);
  CHECK(restore != std::string::npos);
  CHECK(release != std::string::npos);
  CHECK(callback < inactive);
  CHECK(callback < restore);
  CHECK(restore < release);

  const size_t closing = host.find("case Type::kClosing:");
  CHECK(closing != std::string::npos);
  const std::string closing_body = host.substr(closing, host.find("break;", closing) - closing);
  CHECK(Has(closing_body, "rex::hid::SetInputActivityCallback(nullptr);"));
  CHECK(Has(closing_body, "active_.store(false"));
  CHECK(Has(closing_body, "RestoreCursor();"));
}

void TestEmergencyFallbackRetained() {
  std::printf("a shutdown that stalls still ends the process after the bounded watchdog\n");
  const std::string app = ReadSource("crackdown_app.h");
  CHECK(Has(app, "static constexpr std::chrono::seconds kShutdownWatchdog{15};"));
  const std::string begin = FunctionBody(app, "void BeginShutdown(");
  const size_t thread = begin.find("std::thread(");
  const size_t exit = begin.find("std::_Exit(1);");
  const size_t request = begin.find("rex::app::RequestShutdown(0);");
  CHECK(thread != std::string::npos);
  CHECK(exit != std::string::npos);
  CHECK(request != std::string::npos);
  CHECK(thread < exit);
  CHECK(exit < request);
  CHECK(Has(begin, "shutdown_started_.exchange(true)"));
  CHECK(Has(begin, "crackdown::FinalizeSessionLog();"));
}

void TestRelaunchHandsOffTheSessionLog() {
  std::printf("a relaunch hands the session log to the replacement process\n");
  const std::string session = ReadSource("session_log.cpp");
  const size_t handed_off = session.find("g_handed_off.load(");
  const size_t detailed = session.find("DetailedLoggingEnabled()");
  CHECK(handed_off != std::string::npos);
  CHECK(detailed != std::string::npos);
  CHECK(handed_off < detailed);  // a successful handoff wins over the Detailed setting
  CHECK(Has(session, "CRACKDOWN_SESSION_LOG"));
  CHECK(Has(session, "CRACKDOWN_SESSION_PARENT"));
  CHECK(Has(session, "SetEnvironmentVariableW(kSessionLogVariable, path.c_str());"));
  CHECK(Has(session, "WaitForPreviousProcess(parent);"));

  const std::string app = ReadSource("crackdown_app.h");
  const std::string configure = FunctionBody(app, "rex::Result<void> OnConfigure(");
  const size_t inherit = configure.find("crackdown::TakeInheritedSessionLog()");
  const size_t user_data = configure.find("ChooseUserData(");
  CHECK(inherit != std::string::npos);
  CHECK(user_data != std::string::npos);
  CHECK(inherit < user_data);
  CHECK(Has(configure, "inherited_log_ = *inherited;"));
  CHECK(Has(FunctionBody(app, "void AttachLog("), "std::filesystem::path file = inherited_log_;"));

  const std::string platform = ReadSource("platform.cpp");
  const size_t begin = platform.rfind("BeginSessionLogHandoff();");
  const size_t spawn = platform.find("posix_spawn(");
  CHECK(begin != std::string::npos);
  CHECK(spawn != std::string::npos);
  CHECK(begin < spawn);
}

}  // namespace

int main() {
  TestWindowCloseRunsNormalShutdown();
  TestOrderlyExitKeepsTeardown();
  TestInputCallbackDetachesFirst();
  TestEmergencyFallbackRetained();
  TestRelaunchHandsOffTheSessionLog();
  return check::Finish("lifecycle_tests");
}

#include "decoded_image_probe.h"

#include <cstdlib>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <limits.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace crackdown {
namespace {

namespace fs = std::filesystem;

#if defined(_WIN32)
std::wstring Widen(const std::string& text) {
  if (text.empty()) {
    return {};
  }
  const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0);
  std::wstring out(size_t(size), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), out.data(), size);
  return out;
}

std::string QuoteArg(const fs::path& arg) {
  const std::wstring wide = arg.wstring();
  std::string quoted = "\"";
  for (wchar_t ch : wide) {
    if (ch == L'"' || ch == L'\\') {
      quoted.push_back('\\');
    }
    const int len = WideCharToMultiByte(CP_UTF8, 0, &ch, 1, nullptr, 0, nullptr, nullptr);
    if (len > 0) {
      const size_t count = size_t(len);
      std::vector<char> buf(count);
      WideCharToMultiByte(CP_UTF8, 0, &ch, 1, buf.data(), len, nullptr, nullptr);
      quoted.append(buf.data(), count);
    }
  }
  quoted.push_back('"');
  return quoted;
}
#endif

}  // namespace

fs::path FindDecoderExecutable() {
#if defined(_MSC_VER)
  char* override_buffer = nullptr;
  size_t override_size = 0;
  const bool have_override = _dupenv_s(&override_buffer, &override_size, "CRACKDOWN_DUMP_IMAGE") == 0 &&
                             override_buffer != nullptr && override_buffer[0] != '\0';
  const fs::path override_path = have_override ? fs::path(override_buffer) : fs::path();
  std::free(override_buffer);
  if (have_override) {
    return override_path;
  }
#else
  const char* override = std::getenv("CRACKDOWN_DUMP_IMAGE");
  if (override != nullptr && override[0] != '\0') {
    return fs::path(override);
  }
#endif
  std::vector<fs::path> candidates;
#if defined(_WIN32)
  wchar_t buffer[MAX_PATH] = {};
  const DWORD len = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
  if (len > 0 && len < MAX_PATH) {
    const fs::path self(buffer);
    candidates.push_back(self.parent_path() / "crackdown_dump_image.exe");
    candidates.push_back(self.parent_path() / "build-release" / "crackdown_dump_image.exe");
    candidates.push_back(self.parent_path() / "build" / "crackdown_dump_image.exe");
  }
#else
  char buffer[PATH_MAX] = {};
  const ssize_t len = readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
  if (len > 0) {
    buffer[len] = '\0';
    const fs::path self(buffer);
    candidates.push_back(self.parent_path() / "crackdown_dump_image");
  }
#endif
  for (const fs::path& candidate : candidates) {
    std::error_code ec;
    if (fs::is_regular_file(candidate, ec) && !ec) {
      return candidate;
    }
  }
  return {};
}

DecodeProbeResult DecodeXexForDiagnostics(const fs::path& game_root, const std::string& xex_name,
                                          const fs::path& update_root, const fs::path& temp_dir) {
  DecodeProbeResult result;
  const fs::path decoder = FindDecoderExecutable();
  if (decoder.empty()) {
    result.error = "standalone decoder (crackdown_dump_image) not found";
    return result;
  }
  std::error_code ec;
  if (!fs::is_directory(temp_dir, ec)) {
    result.error = "temporary directory is not available";
    return result;
  }
  const fs::path out_path = temp_dir / ("decoded-" + xex_name + ".bin");
  fs::remove(out_path, ec);

#if defined(_WIN32)
  std::string command = QuoteArg(decoder) + " " + QuoteArg(game_root) + " " + QuoteArg(xex_name) + " " +
                        QuoteArg(out_path);
  if (!update_root.empty()) {
    command += " " + QuoteArg(update_root);
  }
  std::wstring wcommand = Widen(command);
  std::vector<wchar_t> mutable_command(wcommand.begin(), wcommand.end());
  mutable_command.push_back(L'\0');

  STARTUPINFOW info{};
  info.cb = sizeof(info);
  PROCESS_INFORMATION proc{};
  const BOOL started = CreateProcessW(nullptr, mutable_command.data(), nullptr, nullptr, FALSE,
                                      CREATE_NO_WINDOW, nullptr, nullptr, &info, &proc);
  if (!started) {
    result.error = "decoder could not be started";
    return result;
  }
  const DWORD wait = WaitForSingleObject(proc.hProcess, 180000);
  bool timed_out = false;
  if (wait == WAIT_TIMEOUT) {
    timed_out = true;
    TerminateProcess(proc.hProcess, 1);
    WaitForSingleObject(proc.hProcess, 5000);
  }
  DWORD code = 0;
  GetExitCodeProcess(proc.hProcess, &code);
  CloseHandle(proc.hThread);
  CloseHandle(proc.hProcess);
  if (timed_out) {
    fs::remove(out_path, ec);
    result.error = "decoder timed out";
    return result;
  }
  if (code != 0 || !fs::is_regular_file(out_path, ec) || ec) {
    fs::remove(out_path, ec);
    result.error = "decoder failed (exit " + std::to_string(code) + ")";
    return result;
  }
#else
  std::vector<std::string> args = {decoder.string(), game_root.string(), xex_name, out_path.string()};
  if (!update_root.empty()) {
    args.push_back(update_root.string());
  }
  const pid_t pid = fork();
  if (pid < 0) {
    result.error = "decoder could not be started";
    return result;
  }
  if (pid == 0) {
    std::vector<char*> argv;
    argv.reserve(args.size() + 1);
    for (std::string& a : args) {
      argv.push_back(a.data());
    }
    argv.push_back(nullptr);
    execv(args[0].c_str(), argv.data());
    _exit(127);
  }
  int wstatus = 0;
  pid_t done = 0;
  for (int ms = 0; ms < 180000; ms += 50) {
    done = waitpid(pid, &wstatus, WNOHANG);
    if (done != 0) {
      break;
    }
    usleep(50000);
  }
  if (done == 0) {
    kill(pid, SIGKILL);
    while (waitpid(pid, &wstatus, 0) < 0 && errno == EINTR) {}
    fs::remove(out_path, ec);
    result.error = "decoder timed out";
    return result;
  }
  const int code = WIFEXITED(wstatus) ? WEXITSTATUS(wstatus) : -1;
  if (code != 0 || !fs::is_regular_file(out_path, ec) || ec) {
    fs::remove(out_path, ec);
    result.error = "decoder failed (exit " + std::to_string(code) + ")";
    return result;
  }
#endif

  result.ok = true;
  result.decoded_path = out_path;
  return result;
}

}  // namespace crackdown

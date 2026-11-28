#include "log_path.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <random>
#include <string>
#include <system_error>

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
#include <fcntl.h>
#include <unistd.h>
#endif

namespace crackdown {
namespace {

std::atomic<uint32_t> g_session_counter{0};

unsigned long CurrentPid() {
#if defined(_WIN32)
  return static_cast<unsigned long>(GetCurrentProcessId());
#else
  return static_cast<unsigned long>(getpid());
#endif
}

uint16_t NextNonce() {
  static thread_local std::mt19937 rng([] {
    std::random_device rd;
    const auto now = static_cast<uint64_t>(
        std::chrono::high_resolution_clock::now().time_since_epoch().count());
    return std::mt19937(static_cast<uint32_t>(rd() ^ now ^ (CurrentPid() << 16)));
  }());
  const uint32_t seq = g_session_counter.fetch_add(1, std::memory_order_relaxed);
  return static_cast<uint16_t>((rng() ^ (seq * 2654435761u)) & 0xFFFFu);
}

bool TryCreateExclusiveFile(const std::filesystem::path& path) {
#if defined(_WIN32)
  HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                         nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    return false;
  }
  CloseHandle(h);
  return true;
#else
  const int fd = open(path.c_str(), O_CREAT | O_EXCL | O_WRONLY, 0644);
  if (fd < 0) {
    return false;
  }
  close(fd);
  return true;
#endif
}

}  // namespace

std::string GenerateSessionId() {
  const std::time_t now = std::time(nullptr);
  std::tm local_tm{};
#if defined(_WIN32)
  localtime_s(&local_tm, &now);
#else
  localtime_r(&now, &local_tm);
#endif
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%04d%02d%02d-%02d%02d%02d-p%lu-%04x",
                local_tm.tm_year + 1900, local_tm.tm_mon + 1, local_tm.tm_mday,
                local_tm.tm_hour, local_tm.tm_min, local_tm.tm_sec, CurrentPid(),
                static_cast<unsigned>(NextNonce()));
  return buf;
}

std::filesystem::path CreateSessionLogFile(const std::filesystem::path& folder, std::string_view name,
                                           std::string* out_session_id) {
  std::error_code ec;
  std::filesystem::create_directories(folder, ec);
  if (!std::filesystem::is_directory(folder, ec)) {
    return {};
  }
  const std::string base_id = GenerateSessionId();
  const std::string prefix = std::string(name) + "_";
  for (int attempt = 0; attempt < 64; ++attempt) {
    const std::string id = attempt == 0 ? base_id : (base_id + "_" + std::to_string(attempt + 1));
    const std::filesystem::path candidate = folder / (prefix + id + ".log");
    if (TryCreateExclusiveFile(candidate)) {
      if (out_session_id) {
        *out_session_id = id;
      }
      return candidate;
    }
  }
  return {};
}

std::filesystem::path LogsFolder(const std::filesystem::path& port_folder,
                                 const std::filesystem::path& user_data_root,
                                 const std::filesystem::path& active_log, bool appimage) {
  if (!active_log.empty()) {
    std::error_code ec;
    const std::filesystem::path absolute = std::filesystem::absolute(active_log, ec);
    return (ec ? active_log : absolute).parent_path();
  }
  const std::filesystem::path portable = port_folder / "logs";
  if (!appimage) {
    return portable;
  }
  std::error_code ec;
  std::filesystem::create_directories(portable, ec);
  if (std::filesystem::is_directory(portable, ec)) {
    return portable;
  }
  return user_data_root / "logs";
}

}  // namespace crackdown

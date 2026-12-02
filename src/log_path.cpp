#include "log_path.h"

#include <algorithm>
#include <atomic>
#include <charconv>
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
#include <io.h>
#include <share.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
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

enum class Reservation { kCreated, kExists, kFailed };

Reservation TryCreateExclusiveFile(const std::filesystem::path& path) {
#if defined(_WIN32)
  HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                         nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    return GetLastError() == ERROR_FILE_EXISTS ? Reservation::kExists : Reservation::kFailed;
  }
  CloseHandle(h);
  return Reservation::kCreated;
#else
  const int fd = open(path.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0666);
  if (fd < 0) {
    return errno == EEXIST ? Reservation::kExists : Reservation::kFailed;
  }
  close(fd);
  return Reservation::kCreated;
#endif
}

std::string PathUtf8(const std::filesystem::path& path) {
  const auto u8 = path.u8string();
  return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

std::filesystem::path SequencePath(const std::filesystem::path& folder, std::string_view name) {
  return folder / ("." + std::string(name) + "-log-sequence");
}

struct Sequence {
  explicit Sequence(const std::filesystem::path& path) {
#if defined(_WIN32)
    file = _wfsopen(path.c_str(), L"a+b", _SH_DENYNO);
    if (file) {
      OVERLAPPED offset{};
      locked = LockFileEx(reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(file))),
                          LOCKFILE_EXCLUSIVE_LOCK, 0, 1, 0, &offset) != 0;
    }
#else
    file = std::fopen(path.c_str(), "a+b");
    if (file) {
      int result;
      do {
        result = flock(fileno(file), LOCK_EX);
      } while (result != 0 && errno == EINTR);
      locked = result == 0;
    }
#endif
  }

  ~Sequence() {
    if (file) std::fclose(file);
  }

  FILE* file = nullptr;
  bool locked = false;
};

unsigned ReadSequence(FILE* file, unsigned* first = nullptr) {
  std::rewind(file);
  unsigned last = 0;
  char line[32];
  while (std::fgets(line, sizeof(line), file)) {
    const std::string_view record(line);
    if (!record.ends_with('\n')) break;
    const unsigned number = NumberedLogSequence(record.substr(0, record.size() - 1));
    if (first && !*first) *first = number;
    last = std::max(last, number);
  }
  return last;
}

}  // namespace

unsigned NumberedLogSequence(std::string_view digits) {
  if (digits.empty() || digits.size() > 9) return 0;
  unsigned number = 0;
  const auto result = std::from_chars(digits.data(), digits.data() + digits.size(), number);
  return result.ec == std::errc{} && result.ptr == digits.data() + digits.size() ? number : 0;
}

unsigned FirstAllocatedLogNumber(const std::filesystem::path& folder, std::string_view name) {
  const auto path = SequencePath(folder, name);
  std::error_code ec;
  if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(path, ec))) return 0;
  Sequence sequence(path);
  unsigned first = 0;
  if (sequence.locked) ReadSequence(sequence.file, &first);
  return first;
}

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
  Sequence sequence(SequencePath(folder, name));
  if (!sequence.locked) return {};

  const std::string prefix = std::string(name) + "_";
  unsigned last = ReadSequence(sequence.file);
  for (std::filesystem::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
    const std::string file = PathUtf8(it->path().filename());
    if (!file.starts_with(prefix) || (!file.ends_with(".log") && !file.ends_with(".dmp") &&
                                     !file.ends_with(".log.discard"))) {
      continue;
    }
    const std::string_view suffix = std::string_view(file).substr(prefix.size());
    last = std::max(last, NumberedLogSequence(suffix.substr(0, suffix.find_first_of("._"))));
  }
  if (ec) return {};

  for (unsigned number = last + 1, tries = 0; tries < 1000 && number < 1'000'000'000; ++number, ++tries) {
    char suffix[16];
    std::snprintf(suffix, sizeof(suffix), "%03u.log", number);
    const auto candidate = folder / (prefix + suffix);
    const Reservation reservation = TryCreateExclusiveFile(candidate);
    if (reservation == Reservation::kExists) continue;
    if (reservation == Reservation::kFailed) return {};
    // Keep the high-water mark even when a minimal session discards its log.
    if (std::fseek(sequence.file, 0, SEEK_END) != 0 ||
        std::fprintf(sequence.file, "\n%u\n", number) < 0 || std::fflush(sequence.file) != 0) {
      return {};
    }
    if (out_session_id) *out_session_id = GenerateSessionId();
    return candidate;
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

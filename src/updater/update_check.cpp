#include "updater/update_check.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <system_error>
#include <thread>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <errno.h>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace trg::update {
namespace {

constexpr const char* kCacheMagic = "crackdown-release-check 1";
constexpr long long kMaxCacheBytes = 4ll << 20;
constexpr long long kMaxPackageSize = 1ll << 30;
constexpr long long kRateLimitCooldown = 60;
constexpr long long kServerCooldown = 30;
constexpr long long kConnectionCooldown = 10;
// Longer than one check can take, so a waiting instance normally reuses the holder's answer.
constexpr int kLockWaitMs = 35000;

struct Cache {
  std::string etag;
  std::string body;
  long long checked_at = 0;
  long long blocked_until = 0;
  CheckFailure blocked_by = CheckFailure::kNone;
};

class FileLock {
 public:
  FileLock(const std::filesystem::path& path, const std::function<bool()>& cancelled) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(kLockWaitMs);
    while (!TryLock(path)) {
      if (!busy_ || (cancelled && cancelled()) || std::chrono::steady_clock::now() >= deadline) {
        return;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
  }
  ~FileLock() {
#if defined(_WIN32)
    if (handle_ != INVALID_HANDLE_VALUE) {
      CloseHandle(handle_);
    }
#else
    if (fd_ >= 0) {
      close(fd_);
    }
#endif
  }
  FileLock(const FileLock&) = delete;
  FileLock& operator=(const FileLock&) = delete;

  bool held() const {
#if defined(_WIN32)
    return handle_ != INVALID_HANDLE_VALUE;
#else
    return fd_ >= 0;
#endif
  }

 private:
  bool TryLock(const std::filesystem::path& path) {
#if defined(_WIN32)
    handle_ = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    busy_ = handle_ == INVALID_HANDLE_VALUE && GetLastError() == ERROR_SHARING_VIOLATION;
    return handle_ != INVALID_HANDLE_VALUE;
#else
    const int fd = open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0) {
      busy_ = false;
      return false;
    }
    if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
      busy_ = errno == EWOULDBLOCK || errno == EINTR;
      close(fd);
      return false;
    }
    fd_ = fd;
    return true;
#endif
  }

  bool busy_ = false;
#if defined(_WIN32)
  HANDLE handle_ = INVALID_HANDLE_VALUE;
#else
  int fd_ = -1;
#endif
};

long long Number(std::string_view text) {
  const std::string copy(text);
  char* end = nullptr;
  const long long value = std::strtoll(copy.c_str(), &end, 10);
  return end == copy.c_str() || value < 0 ? -1 : value;
}

Cache LoadCache(const std::filesystem::path& path, const std::string& url) {
  std::error_code ec;
  const auto size = std::filesystem::file_size(path, ec);
  if (ec || size > std::uintmax_t(kMaxCacheBytes)) {
    return {};
  }
  std::ifstream file(path, std::ios::binary);
  std::string magic, cached_url, etag, checked_at, blocked_until, blocked_by;
  if (!std::getline(file, magic) || magic != kCacheMagic || !std::getline(file, cached_url) || cached_url != url ||
      !std::getline(file, etag) || !std::getline(file, checked_at) || !std::getline(file, blocked_until) ||
      !std::getline(file, blocked_by)) {
    return {};
  }
  std::ostringstream body;
  body << file.rdbuf();
  Cache cache;
  cache.etag = etag;
  cache.body = body.str();
  cache.checked_at = Number(checked_at);
  cache.blocked_until = Number(blocked_until);
  const long long failure = Number(blocked_by);
  if (failure > 0 && failure < static_cast<long long>(CheckFailure::kCancelled)) {
    cache.blocked_by = static_cast<CheckFailure>(failure);
  }
  return cache;
}

void SaveCache(const std::filesystem::path& path, const std::string& url, const Cache& cache) {
  std::filesystem::path temporary = path;
  temporary += ".tmp";
  {
    std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
    file << kCacheMagic << '\n'
         << url << '\n'
         << cache.etag << '\n'
         << cache.checked_at << '\n'
         << cache.blocked_until << '\n'
         << static_cast<int>(cache.blocked_by) << '\n'
         << cache.body;
    if (!file.flush()) {
      return;
    }
  }
  std::error_code ec;
  std::filesystem::rename(temporary, path, ec);
}

struct Verdict {
  CheckFailure failure = CheckFailure::kNone;
  long long cooldown = 0;
  bool shared = false;
};

Verdict Classify(const ReleaseResponse& response, long long now) {
  const long long retry_after = Number(HeaderValue(response.headers, "retry-after"));
  const bool exhausted = HeaderValue(response.headers, "x-ratelimit-remaining") == "0";
  if (response.status == 429 || (response.status == 403 && (exhausted || retry_after >= 0))) {
    long long wait = retry_after;
    if (wait < 0 && exhausted) {
      wait = Number(HeaderValue(response.headers, "x-ratelimit-reset")) - now;
    }
    return {CheckFailure::kRateLimited, std::max(wait, kRateLimitCooldown), true};
  }
  if (response.status == 403) {
    return {CheckFailure::kForbidden, kRateLimitCooldown, true};
  }
  if (response.status >= 500 || response.status == 408) {
    return {CheckFailure::kServer, std::max(retry_after, kServerCooldown), true};
  }
  if (response.timed_out) {
    return {CheckFailure::kTimeout, kConnectionCooldown, false};
  }
  if (response.status == 0 || response.status == 200) {
    return {CheckFailure::kOffline, kConnectionCooldown, false};
  }
  return {CheckFailure::kHttp, kServerCooldown, false};
}

std::string Describe(const ReleaseResponse& response) {
  std::string text = "status=" + std::to_string(response.status);
  for (const char* name : {"x-ratelimit-limit", "x-ratelimit-remaining", "x-ratelimit-used", "x-ratelimit-reset",
                           "retry-after", "x-github-request-id"}) {
    const std::string value = HeaderValue(response.headers, name);
    if (!value.empty()) {
      text += std::string(" ") + name + "=" + value.substr(0, 64);
    }
  }
  if (!response.error.empty()) {
    text += " reason=\"" + response.error.substr(0, 160) + "\"";
  }
  return text;
}

void Fail(UpdateCheckResult& result, CheckFailure failure, std::string error = {}) {
  result.failure = failure;
  result.error = error.empty() ? CheckFailureMessage(failure) : std::move(error);
}

bool Evaluate(const UpdateCheckRequest& request, const std::string& json, UpdateCheckResult& result) {
  std::string error;
  result.release = ParseRelease(json, &error);
  if (!result.release) {
    Fail(result, CheckFailure::kInvalidResponse);
    result.diagnostic += " parse=\"" + error.substr(0, 160) + "\"";
    return false;
  }
  const Release& release = *result.release;
  if (!IsInstallableRelease(release) || SemanticVersion::Compare(release.version, request.current) <= 0) {
    return true;
  }
  const std::string name = request.asset_name ? request.asset_name(release.version) : std::string();
  if (name.empty()) {
    Fail(result, CheckFailure::kInvalidResponse, "The updater has no package name for this build.");
    return true;
  }
  const ReleaseAsset* asset = FindAsset(release, name);
  if (!asset) {
    Fail(result, CheckFailure::kInvalidResponse, "The latest release has no package for this system yet.");
    result.diagnostic += " missing=" + name;
    return true;
  }
  if (!UrlAllowed(asset->download_url, request.allowed_hosts, request.download_url_prefix)) {
    Fail(result, CheckFailure::kInvalidResponse, "The update package address is not secure.");
    return true;
  }
  if (asset->size == 0 || asset->size > std::uint64_t(kMaxPackageSize)) {
    Fail(result, CheckFailure::kInvalidResponse, "The update package has an invalid size.");
    return true;
  }
  const std::string checksum_name =
      request.checksum_asset_name ? request.checksum_asset_name(release.version) : std::string();
  if (const ReleaseAsset* checksum = checksum_name.empty() ? nullptr : FindAsset(release, checksum_name)) {
    if (!UrlAllowed(checksum->download_url, request.allowed_hosts, request.download_url_prefix)) {
      Fail(result, CheckFailure::kInvalidResponse, "The checksum address is not secure.");
      return true;
    }
    result.checksum_asset = *checksum;
  }
  result.asset = *asset;
  result.available = true;
  return true;
}

// An update already known from an older answer is still worth offering; "no update" from one is not.
UpdateCheckResult Unanswered(const UpdateCheckRequest& request, const Cache& cache, UpdateCheckResult failed) {
  if (!cache.body.empty()) {
    UpdateCheckResult stale;
    if (Evaluate(request, cache.body, stale) && stale.available) {
      stale.requested = failed.requested;
      stale.diagnostic = failed.diagnostic + " (using the saved release)";
      return stale;
    }
  }
  return failed;
}

}  // namespace

long long UnixSeconds() {
  return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

std::string HeaderValue(std::string_view headers, std::string_view name) {
  std::string value;
  while (!headers.empty()) {
    const size_t end = headers.find('\n');
    std::string_view line = headers.substr(0, end);
    headers.remove_prefix(end == std::string_view::npos ? headers.size() : end + 1);
    if (line.size() <= name.size() || line[name.size()] != ':' ||
        !AsciiEqualsNoCase(line.substr(0, name.size()), name)) {
      continue;
    }
    line.remove_prefix(name.size() + 1);
    const size_t first = line.find_first_not_of(" \t\r");
    const size_t last = line.find_last_not_of(" \t\r");
    // The last match wins: a proxy's own headers come first.
    value = first == std::string_view::npos ? std::string() : std::string(line.substr(first, last - first + 1));
  }
  return value;
}

const char* CheckFailureMessage(CheckFailure failure) {
  switch (failure) {
    case CheckFailure::kNone:
      return "";
    case CheckFailure::kRateLimited:
      return "GitHub is temporarily limiting update checks from this network. You can keep playing.";
    case CheckFailure::kForbidden:
      return "GitHub refused the update check (HTTP 403). You can keep playing.";
    case CheckFailure::kOffline:
      return "Could not reach GitHub. Check your internet connection. Offline and LAN play still work.";
    case CheckFailure::kTimeout:
      return "GitHub took too long to answer. Try again later.";
    case CheckFailure::kServer:
      return "GitHub is temporarily unavailable. Try again later.";
    case CheckFailure::kHttp:
      return "The update check failed. Try again later.";
    case CheckFailure::kInvalidResponse:
      return "GitHub sent an update answer the launcher could not read.";
    case CheckFailure::kCancelled:
      return "The update check was cancelled.";
  }
  return "";
}

UpdateCheckResult CheckForUpdate(const UpdateCheckRequest& request, const ReleaseTransport& transport) {
  UpdateCheckResult result;
  std::filesystem::path cache_path;
  std::optional<FileLock> lock;
  if (request.cache_dir.is_absolute()) {
    std::error_code ec;
    std::filesystem::create_directories(request.cache_dir, ec);
    if (!ec) {
      cache_path = request.cache_dir / "release-check.txt";
      lock.emplace(request.cache_dir / "release-check.lock", request.cancelled);
    }
  }
  if (request.cancelled && request.cancelled()) {
    Fail(result, CheckFailure::kCancelled);
    return result;
  }

  Cache cache = cache_path.empty() ? Cache() : LoadCache(cache_path, request.releases_url);
  const long long now = request.now ? request.now() : UnixSeconds();

  if (!cache.body.empty() && cache.checked_at <= now && now - cache.checked_at < kReleaseCacheSeconds &&
      cache.blocked_by == CheckFailure::kNone) {
    result.diagnostic = "source=cache age=" + std::to_string(now - cache.checked_at);
    if (Evaluate(request, cache.body, result) && result.error.empty()) {
      return result;
    }
    result = {};
    cache = {};
  }
  if (cache.blocked_by != CheckFailure::kNone && cache.blocked_until > now &&
      cache.blocked_until - now <= kMaxCooldownSeconds) {
    Fail(result, cache.blocked_by);
    result.retry_at = cache.blocked_until;
    result.diagnostic = "source=cache cooldown=" + std::to_string(cache.blocked_until - now);
    return Unanswered(request, cache, std::move(result));
  }

  const ReleaseResponse response = transport(cache.body.empty() ? std::string() : cache.etag);
  result.requested = true;
  result.diagnostic = "source=network " + Describe(response);
  const bool writable = !cache_path.empty() && lock && lock->held();
  if (request.cancelled && request.cancelled()) {
    Fail(result, CheckFailure::kCancelled);
    return result;
  }

  const bool unchanged = response.status == 304 && !cache.body.empty();
  if (unchanged || (response.status == 200 && response.error.empty())) {
    const std::string body = unchanged ? cache.body : response.body;
    if (!Evaluate(request, body, result)) {
      result.retry_at = now + kServerCooldown;
      return Unanswered(request, cache, std::move(result));
    }
    // A release whose files are still being uploaded must not be remembered.
    if (!result.error.empty()) {
      result.retry_at = now + kServerCooldown;
      return result;
    }
    if (writable) {
      const std::string etag = HeaderValue(response.headers, "etag");
      cache = {etag.empty() && unchanged ? cache.etag : etag, body, now, 0, CheckFailure::kNone};
      SaveCache(cache_path, request.releases_url, cache);
    }
    return result;
  }

  const Verdict verdict = Classify(response, now);
  const long long retry_at = now + std::min(verdict.cooldown, kMaxCooldownSeconds);
  const bool no_curl = response.status == 0 && response.error.rfind("curl is needed", 0) == 0;
  Fail(result, verdict.failure, no_curl ? response.error : std::string());
  result.retry_at = retry_at;
  if (writable && verdict.shared) {
    cache.blocked_until = retry_at;
    cache.blocked_by = verdict.failure;
    SaveCache(cache_path, request.releases_url, cache);
  }
  return Unanswered(request, cache, std::move(result));
}

}  // namespace trg::update

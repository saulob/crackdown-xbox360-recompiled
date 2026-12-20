// Release check tests: GitHub answers, rate limits, the shared cache and concurrent instances. No network.

#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include "updater/update_check.h"

using namespace trg::update;

namespace {

int g_failures = 0;
int g_checks = 0;

#define CHECK(cond)                                                 \
  do {                                                              \
    ++g_checks;                                                     \
    if (!(cond)) {                                                  \
      ++g_failures;                                                 \
      std::printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
    }                                                               \
  } while (0)

constexpr long long kNow = 1800000000;
const std::string kUrl = "https://api.github.com/repos/saulob/crackdown-xbox360-recompiled/releases/latest";
const std::string kPrefix = "https://github.com/saulob/crackdown-xbox360-recompiled/releases/download/";

class TempDir {
 public:
  TempDir() {
    static int count = 0;
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    path = std::filesystem::temp_directory_path() /
           ("crackdown-update-check-tests-" + std::to_string(now) + "-" + std::to_string(++count));
    std::error_code ec;
    owned_ = std::filesystem::create_directory(path, ec);
  }
  ~TempDir() {
    std::error_code ec;
    if (owned_) {
      std::filesystem::remove_all(path, ec);
    }
  }
  std::filesystem::path path;

 private:
  bool owned_ = false;
};

std::string ReleaseJson(const std::string& version) {
  const std::string name = "Crackdown-v" + version + "-windows-x64";
  const std::string base = kPrefix + "v" + version + "/" + name;
  return "{\"tag_name\":\"v" + version + "\",\"assets\":[{\"name\":\"" + name + ".zip\",\"browser_download_url\":\"" +
         base + ".zip\",\"size\":100},{\"name\":\"" + name + ".sha256\",\"browser_download_url\":\"" + base +
         ".sha256\",\"size\":80}]}";
}

ReleaseResponse Ok(const std::string& version, const std::string& etag = "\"a\"") {
  return {200, "HTTP/2 200\r\nETag: " + etag + "\r\nx-ratelimit-remaining: 59\r\n", ReleaseJson(version), false, {}};
}

ReleaseResponse Status(int status, const std::string& headers = {}) {
  return {status, headers, {}, false, "The server answered " + std::to_string(status) + "."};
}

ReleaseResponse Unreachable() { return {0, {}, {}, false, "Could not reach the server."}; }

struct Server {
  ReleaseResponse next = Ok("2.0.0");
  std::atomic<int> requests{0};
  std::string etag;
  int delay_ms = 0;

  ReleaseTransport transport() {
    return [this](const std::string& sent) {
      ++requests;
      if (delay_ms) {
        std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms));
      }
      etag = sent;
      return next;
    };
  }
};

struct Instance {
  explicit Instance(const std::filesystem::path& cache_dir, const std::string& current = "1.0.0") {
    request.releases_url = kUrl;
    request.current = *ParseVersion(current);
    request.cache_dir = cache_dir;
    request.asset_name = [](const SemanticVersion& v) { return "Crackdown-v" + v.CoreString() + "-windows-x64.zip"; };
    request.checksum_asset_name = [](const SemanticVersion& v) {
      return "Crackdown-v" + v.CoreString() + "-windows-x64.sha256";
    };
    request.allowed_hosts = GitHubReleaseHosts();
    request.download_url_prefix = kPrefix;
    request.now = [this] { return now; };
  }
  UpdateCheckResult Check(Server& server) { return CheckForUpdate(request, server.transport()); }

  long long now = kNow;
  UpdateCheckRequest request;
};

bool UpToDate(const UpdateCheckResult& result) {
  return result.error.empty() && result.failure == CheckFailure::kNone && !result.available && result.release;
}

void TestVerdictsAndCache() {
  std::printf("verdicts and cache\n");
  TempDir dir;
  Server server;
  Instance first(dir.path);
  UpdateCheckResult result = first.Check(server);
  CHECK(result.available && result.requested && result.error.empty());
  CHECK(result.asset && result.asset->name == "Crackdown-v2.0.0-windows-x64.zip");
  CHECK(result.checksum_asset.has_value());

  Instance second(dir.path);
  second.now = kNow + kReleaseCacheSeconds - 1;
  result = second.Check(server);
  CHECK(result.available && !result.requested && server.requests == 1);

  Instance updated(dir.path, "2.0.0");
  CHECK(UpToDate(updated.Check(server)) && server.requests == 1);

  Instance expired(dir.path, "2.0.0");
  expired.now = kNow + kReleaseCacheSeconds;
  server.next = Status(304, "HTTP/2 304\r\n");
  result = expired.Check(server);
  CHECK(UpToDate(result) && result.requested && server.requests == 2 && server.etag == "\"a\"");
  CHECK(UpToDate(expired.Check(server)) && server.requests == 2);

  expired.now += kReleaseCacheSeconds;
  server.next = Ok("3.0.0", "\"b\"");
  result = expired.Check(server);
  CHECK(result.available && result.release->tag == "v3.0.0" && server.requests == 3);

  Instance other_url(dir.path);
  other_url.request.releases_url = kUrl + "?other";
  other_url.Check(server);
  CHECK(server.requests == 4 && server.etag.empty());
}

void TestRateLimits() {
  std::printf("rate limits\n");
  TempDir dir;
  Server server;
  server.next = Status(403, "HTTP/2 403\r\nX-RateLimit-Limit: 60\r\nX-RateLimit-Remaining: 0\r\nX-RateLimit-Reset: " +
                                std::to_string(kNow + 900) + "\r\n");
  Instance first(dir.path);
  UpdateCheckResult result = first.Check(server);
  CHECK(result.failure == CheckFailure::kRateLimited && !result.available && !result.release);
  CHECK(result.retry_at == kNow + 900);
  CHECK(result.diagnostic.find("status=403") != std::string::npos);
  CHECK(result.diagnostic.find("x-ratelimit-remaining=0") != std::string::npos);

  for (int click = 0; click < 20; ++click) {
    Instance other(dir.path);
    other.now = kNow + 100 + click;
    result = other.Check(server);
    CHECK(result.failure == CheckFailure::kRateLimited && result.retry_at == kNow + 900 && !result.requested);
  }
  CHECK(server.requests == 1);

  server.next = Ok("2.0.0");
  first.now = kNow + 900;
  result = first.Check(server);
  CHECK(result.available && server.requests == 2);

  const struct {
    int status;
    const char* headers;
    CheckFailure failure;
    long long wait;
  } cases[] = {
      {429, "Retry-After: 120\r\n", CheckFailure::kRateLimited, 120},
      {429, "", CheckFailure::kRateLimited, 60},
      {403, "retry-after: 75\r\n", CheckFailure::kRateLimited, 75},
      {403, "x-ratelimit-remaining: 0\r\nx-ratelimit-reset: 1\r\n", CheckFailure::kRateLimited, 60},
      {429, "Retry-After: 999999\r\n", CheckFailure::kRateLimited, kMaxCooldownSeconds},
      {403, "x-ratelimit-remaining: 42\r\n", CheckFailure::kForbidden, 60},
      {500, "", CheckFailure::kServer, 30},
      {503, "Retry-After: 90\r\n", CheckFailure::kServer, 90},
      {404, "", CheckFailure::kHttp, 30},
  };
  for (const auto& item : cases) {
    TempDir case_dir;
    Server limited;
    limited.next = Status(item.status, item.headers);
    Instance instance(case_dir.path);
    result = instance.Check(limited);
    CHECK(result.failure == item.failure);
    CHECK(result.retry_at == kNow + item.wait);
    CHECK(result.error == CheckFailureMessage(item.failure));
    CHECK(!UpToDate(result));
  }
}

void TestConnectionFailures() {
  std::printf("connection failures\n");
  TempDir dir;
  Server server;
  server.next = Unreachable();
  Instance instance(dir.path);
  UpdateCheckResult result = instance.Check(server);
  CHECK(result.failure == CheckFailure::kOffline && !UpToDate(result) && result.retry_at == kNow + 10);

  server.next = {0, {}, {}, true, "Timed out."};
  CHECK(instance.Check(server).failure == CheckFailure::kTimeout);
  server.next = {200, {}, ReleaseJson("2.0.0"), false, "The download was interrupted."};
  CHECK(instance.Check(server).failure == CheckFailure::kOffline);

  server.next = {200, {}, "<html>captive portal</html>", false, {}};
  result = instance.Check(server);
  CHECK(result.failure == CheckFailure::kInvalidResponse && !UpToDate(result));

  server.next = Ok("2.0.0");
  result = instance.Check(server);
  CHECK(result.available && server.requests == 5);
}

void TestIncompleteRelease() {
  std::printf("release without its files\n");
  TempDir dir;
  Server server;
  server.next = {200, "ETag: \"a\"\r\n", "{\"tag_name\":\"v2.0.0\",\"assets\":[]}", false, {}};
  Instance instance(dir.path);
  UpdateCheckResult result = instance.Check(server);
  CHECK(result.failure == CheckFailure::kInvalidResponse && !result.available && !UpToDate(result));
  CHECK(result.retry_at > kNow && result.diagnostic.find("Crackdown-v2.0.0-windows-x64.zip") != std::string::npos);
  CHECK(!std::filesystem::exists(dir.path / "release-check.txt"));
  server.next = Ok("2.0.0");
  result = instance.Check(server);
  CHECK(result.available && result.error.empty() && server.requests == 2 && server.etag.empty());
}

void TestMissingCurl() {
  std::printf("missing curl\n");
  TempDir dir;
  Server server;
  server.next = {0, {}, {}, false, "curl is needed to download. Install it with your package manager."};
  Instance instance(dir.path);
  const UpdateCheckResult result = instance.Check(server);
  CHECK(result.failure == CheckFailure::kOffline && result.error == server.next.error);
}

void TestUnusableLock() {
  std::printf("unusable lock\n");
  TempDir dir;
  std::filesystem::create_directory(dir.path / "release-check.lock");
  Server server;
  Instance instance(dir.path);
  const auto begin = std::chrono::steady_clock::now();
  CHECK(instance.Check(server).available);
  CHECK(std::chrono::steady_clock::now() - begin < std::chrono::seconds(10));
}

void TestSavedRelease() {
  std::printf("saved release during a failure\n");
  {
    TempDir dir;
    Server server;
    Instance instance(dir.path);
    instance.Check(server);
    instance.now = kNow + kReleaseCacheSeconds;
    server.next = Status(429, "Retry-After: 120\r\n");
    UpdateCheckResult result = instance.Check(server);
    CHECK(result.available && result.error.empty() && server.requests == 2);
    result = instance.Check(server);
    CHECK(result.available && server.requests == 2);
  }
  {
    TempDir dir;
    Server server;
    server.next = Ok("1.0.0");
    Instance instance(dir.path);
    CHECK(UpToDate(instance.Check(server)));
    instance.now = kNow + kReleaseCacheSeconds;
    server.next = Unreachable();
    const UpdateCheckResult result = instance.Check(server);
    CHECK(result.failure == CheckFailure::kOffline && !UpToDate(result));
  }
}

void TestConcurrentInstances() {
  std::printf("concurrent instances\n");
  for (const bool limited : {false, true}) {
    TempDir dir;
    Server server;
    server.delay_ms = 150;
    if (limited) {
      server.next = Status(429, "Retry-After: 120\r\n");
    }
    std::vector<UpdateCheckResult> results(4);
    std::vector<std::thread> threads;
    for (size_t i = 0; i < results.size(); ++i) {
      threads.emplace_back([&, i] {
        Instance instance(dir.path);
        results[i] = instance.Check(server);
      });
    }
    for (std::thread& thread : threads) {
      thread.join();
    }
    CHECK(server.requests == 1);
    for (const UpdateCheckResult& result : results) {
      CHECK(limited ? result.failure == CheckFailure::kRateLimited : result.available);
    }
  }
}

void TestCacheSafety() {
  std::printf("cache safety\n");
  {
    Server server;
    server.next = Unreachable();
    Instance instance({});
    CHECK(instance.Check(server).failure == CheckFailure::kOffline);
    Instance relative("relative-update-cache");
    relative.Check(server);
    CHECK(!std::filesystem::exists("relative-update-cache"));
  }
  TempDir dir;
  std::ofstream(dir.path / "release-check.txt") << "not a cache";
  Server server;
  Instance instance(dir.path);
  CHECK(instance.Check(server).available && server.requests == 1);

  instance.now = kNow - 10 * kMaxCooldownSeconds;
  server.next = Status(429, "Retry-After: 120\r\n");
  instance.Check(server);
  CHECK(server.requests == 2);
  instance.now = kNow - 20 * kMaxCooldownSeconds;
  instance.Check(server);
  CHECK(server.requests == 3);

  Server unused;
  Instance cancelled(dir.path);
  cancelled.request.cancelled = [] { return true; };
  CHECK(cancelled.Check(unused).failure == CheckFailure::kCancelled && unused.requests == 0);
}

void TestHeaders() {
  std::printf("headers\n");
  const std::string headers = "HTTP/1.1 200 Connection established\r\nETag: proxy\r\n\r\nHTTP/2 403\r\netag:  W/\"x\" \r\n"
                              "curl: (22) error\nDCPHTTP 403 \n";
  CHECK(HeaderValue(headers, "ETag") == "W/\"x\"");
  CHECK(HeaderValue(headers, "retry-after").empty());
  CHECK(HeaderValue({}, "etag").empty());
}

}  // namespace

int main() {
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  TestVerdictsAndCache();
  TestRateLimits();
  TestConnectionFailures();
  TestIncompleteRelease();
  TestMissingCurl();
  TestUnusableLock();
  TestSavedRelease();
  TestConcurrentInstances();
  TestCacheSafety();
  TestHeaders();
  std::printf("%d checks, %d failures\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}

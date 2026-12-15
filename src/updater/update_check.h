#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "updater/github_release.h"
#include "updater/url_policy.h"
#include "updater/version.h"

namespace trg::update {

inline constexpr long long kReleaseCacheSeconds = 60 * 60;
inline constexpr long long kMaxCooldownSeconds = 60 * 60;

enum class CheckFailure { kNone, kRateLimited, kForbidden, kOffline, kTimeout, kServer, kHttp, kInvalidResponse, kCancelled };

struct ReleaseResponse {
  int status = 0;
  // Raw response header lines; curl diagnostics may be mixed in.
  std::string headers;
  std::string body;
  bool timed_out = false;
  std::string error;
};

using ReleaseTransport = std::function<ReleaseResponse(const std::string& etag)>;

struct UpdateCheckRequest {
  std::string releases_url;
  SemanticVersion current;
  // Shared by every instance of this user; empty disables caching.
  std::filesystem::path cache_dir;
  std::function<std::string(const SemanticVersion&)> asset_name;
  std::function<std::string(const SemanticVersion&)> checksum_asset_name;
  std::vector<std::string> allowed_hosts;
  std::string download_url_prefix;
  std::function<long long()> now;
  std::function<bool()> cancelled;
};

// Either a release verdict (failure == kNone and error empty) or the reason there is none.
struct UpdateCheckResult {
  std::optional<Release> release;
  std::optional<ReleaseAsset> asset;
  std::optional<ReleaseAsset> checksum_asset;
  bool available = false;
  bool requested = false;
  CheckFailure failure = CheckFailure::kNone;
  std::string error;
  std::string diagnostic;
  // Unix seconds before which another check must not be made.
  long long retry_at = 0;
};

long long UnixSeconds();
std::string HeaderValue(std::string_view headers, std::string_view name);
const char* CheckFailureMessage(CheckFailure failure);
UpdateCheckResult CheckForUpdate(const UpdateCheckRequest& request, const ReleaseTransport& transport);

}  // namespace trg::update

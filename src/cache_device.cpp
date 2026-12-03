#include "cache_device.h"

#include <string>
#include <string_view>
#include <system_error>

#include <rex/logging/log_category.h>

namespace {

constexpr std::string_view kCacheMountPath = "\\Device\\cache0";
constexpr std::string_view kTitleFolder = "4D5307DC";

}  // namespace

bool MountCacheDevice(rex::filesystem::IFileSystem& file_system, const std::filesystem::path& user_data_root) {
  const auto host_path = user_data_root / kTitleFolder / "cache";
  std::error_code ec;
  std::filesystem::create_directories(host_path, ec);
  if (ec) {
    REXLOG_ERROR("Cache device: cannot create {}: {}", host_path.string(), ec.message());
    return false;
  }

  const rex::filesystem::MountEntry entry{std::string(kCacheMountPath), rex::filesystem::ProviderType::kHostDirectory,
                                          host_path, rex::filesystem::MountFlags::kWritable, {}};
  if (auto mounted = file_system.Mount(entry); !mounted) {
    REXLOG_ERROR("Cache device: failed to mount {} at {}: {}", kCacheMountPath, host_path.string(),
                 mounted.error().message);
    return false;
  }

  REXLOG_INFO("Cache device: mounted {} at {}", kCacheMountPath, host_path.string());
  return true;
}

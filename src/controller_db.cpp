#include "controller_db.h"

#include <mutex>

#include <SDL3/SDL.h>

#include <rex/logging/log_category.h>
#include <rex/string/text.h>

#include "privacy.h"
#include "setting_access.h"

namespace crackdown {
namespace {

std::mutex g_db_mutex;
std::filesystem::path g_user_data_root;
std::filesystem::path g_port_folder;
std::filesystem::path g_loaded_path;

}  // namespace

void SetControllerDbSearchRoots(const std::filesystem::path& user_data_root,
                                const std::filesystem::path& port_folder) {
  std::lock_guard lock(g_db_mutex);
  g_user_data_root = user_data_root;
  g_port_folder = port_folder;
  g_loaded_path.clear();
}

std::optional<std::filesystem::path> ConfigureHidMappingsFile(const std::filesystem::path& user_data_root,
                                                              const std::filesystem::path& port_folder) {
  SetControllerDbSearchRoots(user_data_root, port_folder);
  const auto candidates = ResolveControllerDbCandidates(user_data_root, port_folder);
  const auto chosen = FindFirstExistingControllerDb(candidates);
  if (chosen) {
    const std::string utf8 = rex::string::PathToUTF8(*chosen);
    SetSettingText("hid.sdl.mappings_file", utf8);
    REXLOG_INFO("Controller database: using {}", RedactSensitivePath(utf8));
    return chosen;
  }
  SetSettingText("hid.sdl.mappings_file", "");
  return std::nullopt;
}

ControllerDbLoadResult LoadUserControllerDatabaseIntoSdl(const std::filesystem::path& user_data_root,
                                                         const std::filesystem::path& port_folder) {
  ControllerDbLoadResult result;
  const auto candidates = ResolveControllerDbCandidates(user_data_root, port_folder);
  const auto chosen = FindFirstExistingControllerDb(candidates);
  if (!chosen) {
    return result;
  }
  result.attempted = true;
  result.path = *chosen;
  const std::string utf8 = rex::string::PathToUTF8(*chosen);
  const int added = SDL_AddGamepadMappingsFromFile(utf8.c_str());
  if (added < 0) {
    result.succeeded = false;
    result.error = SDL_GetError();
    REXLOG_WARN("Controller database: failed to load {}: {}", RedactSensitivePath(utf8), result.error);
    return result;
  }
  result.succeeded = true;
  result.mappings_added = added;
  REXLOG_INFO("Controller database: loaded {} mapping(s) from {}", added, RedactSensitivePath(utf8));
  return result;
}

void LoadConfiguredControllerDatabaseIntoSdlOnce() {
  std::filesystem::path user_root;
  std::filesystem::path port_root;
  {
    std::lock_guard lock(g_db_mutex);
    user_root = g_user_data_root;
    port_root = g_port_folder;
  }
  const auto candidates = ResolveControllerDbCandidates(user_root, port_root);
  const auto chosen = FindFirstExistingControllerDb(candidates);
  if (!chosen) {
    return;
  }
  {
    std::lock_guard lock(g_db_mutex);
    if (g_loaded_path == *chosen) {
      return;
    }
    g_loaded_path = *chosen;
  }
  LoadUserControllerDatabaseIntoSdl(user_root, port_root);
}

void LogUnmappedSdlJoysticks(UnmappedJoystickTracker& tracker) {
  int count = 0;
  SDL_JoystickID* ids = SDL_GetJoysticks(&count);
  std::vector<uint32_t> present;
  if (ids && count > 0) {
    present.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
      present.push_back(static_cast<uint32_t>(ids[i]));
    }
  }
  tracker.ForgetAbsent(present.data(), present.size());
  for (int i = 0; ids && i < count; ++i) {
    const SDL_JoystickID id = ids[i];
    if (SDL_IsGamepad(id) || !tracker.FirstSight(static_cast<uint32_t>(id))) {
      continue;
    }
    char guid[33] = "";
    SDL_GUIDToString(SDL_GetJoystickGUIDForID(id), guid, static_cast<int>(sizeof(guid)));
    const char* name = SDL_GetJoystickNameForID(id);
    const uint16_t vendor = SDL_GetJoystickVendorForID(id);
    const uint16_t product = SDL_GetJoystickProductForID(id);
    REXLOG_INFO("{}", FormatUnmappedJoystickDiagnostic(name ? name : "", guid, vendor, product,
                                                       static_cast<uint32_t>(id)));
  }
  SDL_free(ids);
}

}  // namespace crackdown

#include "settings.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <optional>
#include <utility>
#include <vector>

#include <toml++/toml.hpp>

#include <rex/logging/log_category.h>

#include "trg/settings.h"

#include "aspect_ratio.h"
#include "cheat_online_lock.h"
#include "cheats.h"
#include "controller_glyphs.h"
#include "field_of_view.h"
#include "frame_timing.h"
#include "free_aim_rules.h"
#include "graphics_adapters.h"
#include "internal_render_scale.h"
#include "keybinds.h"
#include "language_setting.h"
#include "mouse_look.h"
#include "multisampling.h"
#include "online_setting.h"
#include "platform.h"
#include "player_name.h"
#include "presentation_setting.h"
#include "renderer_setting.h"
#include "retired_settings.h"
#include "settings_file.h"
#include "stored_settings.h"
#include "window_size.h"

namespace crackdown {

CrackdownSettings& Settings() {
  static CrackdownSettings settings;
  return settings;
}

namespace {

const std::vector<std::string> kGameSettingKeys = [] {
  std::vector<std::string> keys = {
      "crackdown_launcher",
      "crackdown_skip_intro",
      free_aim::kSetting,
      kGettingBusySetting,
      "crackdown_frame_rate",
      "crackdown_show_fps",
      "crackdown_show_render_resolution",
      "crackdown_show_frame_counter",
      "fullscreen",
      "window_width",
      "window_height",
      "monitor",
      "crackdown_graphics_adapter",
      "crackdown_aspect_ratio",
      fov::kSetting,
      kLanguageSetting,
      kLocalPlayerNameKey,
      kLetterboxSetting,
      "resolution_scale",
      "internal_render_scale",
      "swap_post_effect",
      kMultisamplingSetting,
      "crackdown_detailed_logging",
      "anisotropic_override",
      "mnk_mode",
      "mnk_sensitivity",
      "crackdown_sharp_hud_text",
      "crackdown_button_prompts",
      "cheat_infinite_health",
      "cheat_movement_speed",
      "cheat_jump_height",
      "cheat_no_fall_damage",
      "cheat_infinite_ammo",
      "cheat_infinite_grenades",
      "cheat_infinite_vehicle_health",
      "cheat_vehicle_speed",
      "cheat_agility_orbs_on_map",
      "cheat_hidden_orbs_on_map",
      kOnlineEnabledSetting,
      kOnlineNameSetting,
      kOnlineLobbySetting,
      kOnlinePingSetting,
      kOnlineConnectionTestSetting,
  };
  for (std::string_view key : kVsyncOffSettings) {
    keys.emplace_back(key);
  }
  for (const KeyboardAction& action : kKeyboardActions) {
    keys.emplace_back(action.key);
  }
  keys.emplace_back(kPcDrivingSetting);
  for (const KeyboardAction& action : kGameplayActions) {
    keys.emplace_back(action.key);
  }
  for (const KeyboardAction& action : kDrivingActions) {
    keys.emplace_back(action.key);
  }
  return keys;
}();

const std::vector<std::string> kWindowKeys = [] {
  std::vector<std::string> keys = {
      "window_width",
      "window_height",
      "monitor",
      "crackdown_graphics_adapter",
  };
  for (std::string_view key : kVsyncOffSettings) {
    keys.emplace_back(key);
  }
  return keys;
}();

// Cheats are read while the game runs, so changing one never needs a new process.
bool IsCheatKey(std::string_view key) { return key.substr(0, 6) == "cheat_"; }

// Settings the running session reads itself, so changing one never needs a new process.
bool IsLiveKey(std::string_view key) {
  return IsCheatKey(key) || key == "crackdown_detailed_logging" || key == kButtonPromptsSetting ||
         key == kLocalPlayerNameKey || key == fov::kSetting || key == kPcDrivingSetting ||
         key.starts_with("crackdown_keybind_") || key.starts_with("crackdown_online_");
}

constexpr const char* kPlayerWindowKeys[] = {kFullscreenKey, "window_width", "window_height", "monitor"};

// The player's window settings from before the launcher borrowed the window for itself.
std::map<std::string, std::string, std::less<>> g_player_window;

std::atomic<int> g_active_canvas_width{1280};
std::atomic<bool> g_active_original_picture{true};

// A registered binding holding no text is one the player cleared; the launcher keeps it apart from a missing one.
std::string CapturedText(const std::string& key) {
  std::string text = PlayerSettingText(key);
  if (text.empty() && IsBindingKey(key) && FindSetting(key)) {
    return kUnboundBinding;
  }
  return text;
}

bool IsWindowKey(std::string_view key) {
  return std::find(kWindowKeys.begin(), kWindowKeys.end(), key) != kWindowKeys.end();
}

// Monitor 0 (Default) is the primary display, as monitor 1 is.
std::string WindowValue(std::string_view key, const std::string& value) {
  if (key == "monitor") {
    return std::to_string(std::max(1, std::atoi(value.c_str())));
  }
  return value;
}

std::string ClampedSensitivity(const std::string& value) {
  const double parsed = std::atof(value.c_str());
  return std::to_string(
      std::clamp(parsed > 0.0 ? parsed : 1.0, mouse_look::kMinSensitivity, mouse_look::kMaxSensitivity));
}

std::string TomlValue(std::string_view key, const std::string& value) {
  const rex::SettingBase* info = FindSetting(key);
  if (!info || (info->GetType() != rex::SettingType::kString && info->GetType() != rex::SettingType::kPath)) {
    return value;
  }
  return TomlString(value);
}

std::optional<std::string> ConfigValue(const toml::table& table, std::string_view key) {
  const toml::node* node = table.get(key);
  if (!node) {
    return std::nullopt;
  }
  if (auto v = node->value_exact<bool>()) {
    return *v ? "true" : "false";
  }
  if (auto v = node->value_exact<int64_t>()) {
    return std::to_string(*v);
  }
  if (auto v = node->value_exact<double>()) {
    return std::to_string(*v);
  }
  return node->value_exact<std::string>();
}

trg::TextFileSettings OpenPlayerFile(const std::filesystem::path& path) {
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  if (!std::filesystem::exists(path, ec)) {
    std::ofstream(path) << "# Crackdown player settings, written by the launcher.\n"
                           "# Loaded after crackdown.toml. Remove a line to use the shipped value.\n";
  }
  return trg::TextFileSettings(Utf8(path));
}

void LogSettingsCheck(const std::filesystem::path& path, const SettingsFileResult& result) {
  switch (result.state) {
    case SettingsFileState::kRepaired:
      REXLOG_WARN("Removed {} invalid line(s) from {}; the original is kept as {}", result.dropped.size(), Utf8(path),
                  Utf8(result.backup));
      for (const std::string& line : result.dropped) {
        REXLOG_WARN("  {}", line);
      }
      break;
    case SettingsFileState::kQuarantined:
      REXLOG_ERROR("{} could not be repaired and was moved to {}; the default settings apply", Utf8(path),
                   Utf8(result.backup));
      break;
    case SettingsFileState::kUnreadable:
      REXLOG_ERROR("Cannot use {}: {}", Utf8(path), result.detail);
      break;
    case SettingsFileState::kMissing:
    case SettingsFileState::kValid:
      break;
  }
}

// The registry refuses the whole file at the first value a setting rejects. The player's other lines still apply, one by
// one, and the refused ones are reported.
void ApplyPlayerSettingsFile(const std::filesystem::path& path) {
  rex::SettingsRegistry& registry = rex::GetSettingsRegistry();
  if (registry.Load(path, rex::SettingLayer::kFile)) {
    return;
  }
  toml::table table;
  try {
    table = toml::parse_file(Utf8(path));
  } catch (const toml::parse_error& error) {
    REXLOG_ERROR("Cannot read {}: {}", Utf8(path), error.what());
    return;
  }
  // A dotted key such as kernel.user_language parses as nested tables.
  const auto apply = [&registry](const auto& self, const toml::table& level, const std::string& prefix) -> void {
    for (const auto& [key, node] : level) {
      const std::string name = prefix.empty() ? std::string(key.str()) : prefix + "." + std::string(key.str());
      if (const toml::table* child = node.as_table()) {
        self(self, *child, name);
        continue;
      }
      const std::optional<std::string> text = ConfigValue(level, key.str());
      if (!text) {
        continue;
      }
      if (!registry.SetText(rex::SettingLayer::kFile, name, *text)) {
        REXLOG_WARN("Player setting {} = {} was refused and is ignored", name, *text);
      }
    }
  };
  apply(apply, table, {});
}

}  // namespace

void MigrateRendererSetting(const std::filesystem::path& file) {
  if (MigratePlayerSettings(file, [](const std::string& text) { return DropUnusableRendererSetting(text); })) {
    REXLOG_WARN("{} named a renderer this build cannot use; the line was removed and the original kept as a .bak",
                Utf8(file));
  }
}

void MigrateRetiredSettings(const std::filesystem::path& file) {
  if (MigratePlayerSettings(file, MigrateRetiredSettingNames)) {
    REXLOG_INFO("{} used setting names ReXGlue retired; they now use the current names and the original is kept as a "
                ".bak",
                Utf8(file));
  }
}

void MigrateStoredSettings(const std::filesystem::path& file) {
  const auto migrate = [](const std::string& text) {
    return MigrateStoredSettingNames(text, StoredSettingName, IsValidToml);
  };
  if (MigratePlayerSettings(file, migrate)) {
    REXLOG_INFO("{} now stores the current setting names and no longer holds settings nothing reads; the original is "
                "kept as a .bak",
                Utf8(file));
  }
}

namespace {

// An old file can hold cheats that are on with Online Play on. They are written Off once, so turning Online Play off
// later does not bring them back.
void KeepSavedCheatsOffOnline(const std::filesystem::path& path) {
  if (!Settings().online_enabled.Get()) {
    return;
  }
  std::error_code ec;
  if (!std::filesystem::is_regular_file(path, ec)) {
    return;
  }
  trg::TextFileSettings file(Utf8(path));
  StoredSettingsView stored(file);
  if (!cheats::TurnOffSavedCheats(stored)) {
    return;
  }
  if (file.Save()) {
    ApplyPlayerSettingsFile(path);
    REXLOG_INFO("Player settings: Online Play is on, so the saved cheats were turned Off");
  } else {
    REXLOG_ERROR("Cannot turn the saved cheats Off in {}", Utf8(path));
  }
}

}  // namespace

void LoadPlayerSettings(const std::filesystem::path& path) {
  if (MigratePlayerSettings(path, MigrateLegacyMsaaSetting)) {
    REXLOG_INFO("Player settings: the Multisampling choice moved to {}", kMultisamplingSetting);
  }
  MigrateRendererSetting(path);
  MigrateRetiredSettings(path);
  if (MigratePlayerSettings(path, DropRetiredLauncherLanguage)) {
    REXLOG_INFO("Player settings: the launcher now follows {}; the old launcher language line was removed",
                kLanguageSetting);
  }
  MigrateStoredSettings(path);
  const SettingsFileResult result = CheckPlayerSettings(path);
  LogSettingsCheck(path, result);
  if (result.state == SettingsFileState::kRepaired || result.state == SettingsFileState::kValid) {
    ApplyPlayerSettingsFile(path);
    REXLOG_INFO("Player settings: {}", Utf8(path));
    MigrateWindowSizeSetting(path);
  }
  SetButtonPromptPreference(ParseButtonPromptPreference(Settings().button_prompts.Get()));
  KeepSavedCheatsOffOnline(path);
  SyncSavedCheats();
}

void SyncSavedCheats() {
  using cheats::Cheat;
  // The lock reads the effective Online Play value, so a command-line or environment override locks cheats as well.
  const bool online = Settings().online_enabled.Get();
  cheats::SetOnlineLocked(online);
  const auto saved = [online](auto value) { return online ? 0 : int(value); };
  cheats::SetSavedValue(Cheat::InfiniteHealth, saved(Settings().cheat_infinite_health.Get()));
  cheats::SetSavedValue(Cheat::MovementSpeed, saved(Settings().cheat_movement_speed.Get()));
  cheats::SetSavedValue(Cheat::JumpHeight, saved(Settings().cheat_jump_height.Get()));
  cheats::SetSavedValue(Cheat::NoFallDamage, saved(Settings().cheat_no_fall_damage.Get()));
  cheats::SetSavedValue(Cheat::InfiniteAmmo, saved(Settings().cheat_infinite_ammo.Get()));
  cheats::SetSavedValue(Cheat::InfiniteGrenades, saved(Settings().cheat_infinite_grenades.Get()));
  cheats::SetSavedValue(Cheat::InfiniteVehicleHealth, saved(Settings().cheat_infinite_vehicle_health.Get()));
  cheats::SetSavedValue(Cheat::VehicleSpeed, saved(Settings().cheat_vehicle_speed.Get()));
  cheats::SetSavedValue(Cheat::AgilityOrbsOnMap, saved(Settings().cheat_agility_orbs_on_map.Get()));
  cheats::SetSavedValue(Cheat::HiddenOrbsOnMap, saved(Settings().cheat_hidden_orbs_on_map.Get()));
}

// Needs the player's monitor setting, so it runs once the file is loaded. Before SDL starts, only Windows reports the
// display's scaling; elsewhere the factor is 1 and the numbers stay what the window system took them as.
void MigrateWindowSizeSetting(const std::filesystem::path& path) {
  const MonitorInfo display = MonitorForSetting(SettingInt("monitor", 0));
  const double scale = display.width > 0 ? double(ValidDpiScale(display.scale)) : 1.0;
  const int width = SettingInt("window_width", 0);
  const int height = SettingInt("window_height", 0);
  if (!MigratePlayerSettings(path, [scale](const std::string& text) { return MigrateWindowSizeUnits(text, scale); })) {
    return;
  }
  ApplyPlayerSettingsFile(path);
  REXLOG_INFO("Player settings: Window size is now physical pixels ({}x{} at {}% scaling is {}x{}); the original "
              "file is kept as a .bak",
              width, height, int(std::lround(scale * 100.0)), SettingInt("window_width", 0),
              SettingInt("window_height", 0));
}

void RememberPlayerWindow() {
  for (const char* key : kPlayerWindowKeys) {
    g_player_window[key] = SettingText(key);
  }
}

std::string PlayerSettingText(std::string_view key) {
  const auto found = g_player_window.find(key);
  return found == g_player_window.end() ? SettingText(key) : found->second;
}

int ActiveCanvasWidth() {
  return g_active_canvas_width.load(std::memory_order_relaxed);
}

std::optional<double> ActiveCameraAspect() {
  if (g_active_original_picture.load(std::memory_order_relaxed)) {
    return std::nullopt;
  }
  return double(ActiveCanvasWidth()) / kCanvasHeight;
}

UiFit ActiveUiFit() {
  const std::optional<double> aspect = ActiveCameraAspect();
  return aspect ? UiFitFor(*aspect) : UiFit{};
}

WindowPlacement SavedLauncherPlacement() {
  struct Cvars {
    int GetInt(const char* key, int) const { return std::atoi(SettingText(key).c_str()); }
    bool GetBool(const char* key, bool) const { return SettingText(key) == "true"; }
  };
  return ReadPlacement(Cvars{});
}

bool SavedLauncherFullscreen() {
  return Settings().launcher_fullscreen.Get();
}

void FitWindowToDisplay() {
  const int width = std::atoi(SettingText("window_width").c_str());
  const int height = std::atoi(SettingText("window_height").c_str());
  if (width <= 0 || height <= 0) {
    return;
  }
  const MonitorInfo display = MonitorForSetting(std::atoi(SettingText("monitor").c_str()));
  if (display.work_width <= 0 || display.work_height <= 0) {
    return;
  }
  const auto [fit_width, fit_height] =
      FitClientToWorkArea({width, height}, PhysicalWorkArea(display), WindowFrameSize(display));
  if (fit_width == width && fit_height == height) {
    return;
  }
  REXLOG_INFO("Window reduced from {}x{} to {}x{} to fit the display", width, height, fit_width, fit_height);
  SetSettingText("window_width", std::to_string(fit_width));
  SetSettingText("window_height", std::to_string(fit_height));
}

void GameSettings::Capture(const std::filesystem::path& player_file, const std::filesystem::path& shipped_config) {
  player_file_ = player_file;
  shipped_config_ = shipped_config;
  saved_.clear();
  unregistered_.clear();
  for (const std::string& key : kGameSettingKeys) {
    saved_[key] = CapturedText(key);
    if (key == "crackdown_frame_rate") {
      saved_[key] = std::to_string(ParseFrameRate(saved_[key]));
    }
    if (!FindSetting(key)) {
      unregistered_.insert(key);
    }
  }
  pending_ = saved_;
}

void GameSettings::CaptureLateRegistered() {
  for (auto it = unregistered_.begin(); it != unregistered_.end();) {
    const std::string& key = *it;
    if (!FindSetting(key)) {
      ++it;
      continue;
    }
    if (pending_[key].empty()) {
      saved_[key] = pending_[key] = CapturedText(key);
    }
    it = unregistered_.erase(it);
  }
}

std::string GameSettings::Get(std::string_view key, std::string_view def) const {
  const auto it = pending_.find(std::string(key));
  return it == pending_.end() || it->second.empty() ? std::string(def) : it->second;
}

void GameSettings::Set(std::string_view key, std::string value) {
  pending_[std::string(key)] = std::move(value);
}

bool GameSettings::Save() {
  std::vector<std::pair<std::string, std::string>> changes;
  bool window_size = false;
  for (const auto& [key, value] : pending_) {
    const auto saved = saved_.find(key);
    if (saved == saved_.end() || saved->second != value) {
      changes.emplace_back(key, value);
      window_size |= key == "window_width" || key == "window_height";
    }
  }
  if (changes.empty()) {
    return true;
  }
  for (const auto& [key, value] : changes) {
    if (!FindSetting(key)) {
      REXLOG_ERROR("Cannot save {}: the setting is not registered", key);
      return false;
    }
  }

  trg::TextFileSettings file = OpenPlayerFile(player_file_);
  StoredSettingsView stored(file);
  for (const auto& [key, value] : changes) {
    stored.Set(key, TomlValue(key, value));
  }
  if (window_size) {
    stored.Set(kWindowSizeUnitsKey, TomlValue(kWindowSizeUnitsKey, kPhysicalWindowUnits));
  }
  if (!file.Save()) {
    REXLOG_ERROR("Cannot write player settings to {}", Utf8(player_file_));
    return false;
  }
  saved_ = pending_;
  return true;
}

bool GameSettings::SaveNow(const SettingValues& values) {
  trg::TextFileSettings file = OpenPlayerFile(player_file_);
  StoredSettingsView stored(file);
  for (const auto& [key, value] : values) {
    stored.Set(key, TomlValue(key, value));
  }
  if (!file.Save()) {
    REXLOG_ERROR("Cannot write player settings to {}", Utf8(player_file_));
    return false;
  }
  return true;
}

bool GameSettings::SaveNow(std::string_view key, std::string value) {
  const std::string name(key);
  if (!SaveNow(SettingValues{{name, value}})) {
    return false;
  }
  saved_[name] = pending_[name] = std::move(value);
  return true;
}

void GameSettings::ResetToDefaults() {
  toml::table shipped;
  try {
    shipped = toml::parse_file(Utf8(shipped_config_));
  } catch (const toml::parse_error& e) {
    REXLOG_WARN("Cannot read {}: {}", Utf8(shipped_config_), e.what());
  }
  for (const std::string& key : kGameSettingKeys) {
    const rex::SettingBase* info = FindSetting(key);
    pending_[key] = ConfigValue(shipped, key).value_or(info ? info->GetDefaultText() : std::string());
  }
}

void GameSettings::Apply() const {
  for (const auto& [key, value] : pending_) {
    if (IsWindowKey(key) || key == kFullscreenKey || SettingText(key) == value) {
      continue;
    }
    SetSettingText(key, key == "mnk_sensitivity" ? ClampedSensitivity(value) : value);
  }
  const auto fullscreen = pending_.find(kFullscreenKey);
  ApplyAspectRatio(rex::SettingLayer::kRuntime,
                   fullscreen == pending_.end() ? std::nullopt : std::optional<bool>(fullscreen->second == "true"));
  ApplyFieldOfView();
  ApplyInternalRenderPath();
  ApplyResolutionScale();
  ApplyMultisampling();
  SetSettingText("kernel.user_language", std::to_string(LanguageFor(Settings().language.Get()).xbox_language));
  SetSettingText("kernel.user_country", std::to_string(kDefaultXboxCountry));
  SetButtonPromptPreference(ParseButtonPromptPreference(Settings().button_prompts.Get()));
  mouse_look::Configure();
  SyncSavedCheats();
}

void GameSettings::ApplyDisplayMode() const {
  const auto pending = pending_.find(kFullscreenKey);
  if (pending == pending_.end() || SettingText(kFullscreenKey) == pending->second) {
    return;
  }
  SetSettingText(kFullscreenKey, pending->second);
}

void ApplyMultisampling(rex::SettingLayer layer) {
  const Multisampling mode = ParseMultisampling(Settings().msaa_mode.Get());
  SetSettingText("native_2x_msaa", Native2xMsaaFor(mode) ? "true" : "false", layer);
  if (!SetSettingText("single_sample_surfaces", SingleSampleSurfacesFor(mode) ? "true" : "false", layer)) {
    return;
  }
  REXLOG_INFO("Multisampling: requested {}, host samples for 2x/4x guest surfaces {}/{}, guest EDRAM layout kept",
              MultisamplingText(mode), HostSampleCount(mode, 2, true), HostSampleCount(mode, 4, true));
}

// The shipped config pins the video mode, so the window size never sets it and stays the player's.
void ApplyAspectRatio(rex::SettingLayer layer, std::optional<bool> fullscreen) {
  const AspectRatio aspect = ParseAspectRatio(Settings().aspect_ratio.Get());
  WindowSize shape;
  if (aspect == AspectRatio::kAuto) {
    const MonitorInfo display = MonitorForSetting(std::atoi(PlayerSettingText("monitor").c_str()));
    shape = AutoAspectShape(fullscreen.value_or(PlayerSettingText(kFullscreenKey) == "true"),
                            {display.width, display.height},
                            {std::atoi(PlayerSettingText("window_width").c_str()),
                             std::atoi(PlayerSettingText("window_height").c_str())});
  }
  g_active_canvas_width.store(CanvasWidth(aspect, shape), std::memory_order_relaxed);
  g_active_original_picture.store(IsOriginalPicture(aspect, shape), std::memory_order_relaxed);
  const UiFit fit = ActiveUiFit();
  REXLOG_INFO("Display: render aspect {:.4f} ({}x{} canvas); HUD frame {}x{} and XUI frame {}x{} fitted to 16:9 by "
              "x{:.4f} y{:.4f}{}",
              double(ActiveCanvasWidth()) / kCanvasHeight, ActiveCanvasWidth(), kCanvasHeight, int(kUiFrameWidth),
              int(kUiFrameHeight), int(kUiFrameWidth), int(kUiFrameHeight), fit.x, fit.y,
              fit.Active() ? "" : " (none)");
  const std::optional<WindowSize> picture = PinnedVideoMode(aspect, shape);
  if (!picture) {
    return;
  }
  SetSettingText("video_mode_width", std::to_string(picture->width), layer);
  SetSettingText("video_mode_height", std::to_string(picture->height), layer);
  if (aspect == AspectRatio::kAuto) {
    REXLOG_INFO("Aspect ratio: auto, {}x{} display shape ({}x{})", shape.width, shape.height, picture->width,
                picture->height);
  } else {
    REXLOG_INFO("Aspect ratio: {} ({}x{})", InfoFor(aspect).key, picture->width, picture->height);
  }
}

void ApplyResolutionScale(rex::SettingLayer layer) {
  const std::string scale = std::to_string(std::max(1, int(Settings().resolution_scale.Get())));
  if (SetSettingText("gpu.resolution_scale_x", scale, layer) && SetSettingText("gpu.resolution_scale_y", scale, layer)) {
    REXLOG_INFO("Render resolution: draw resolution scale {}x{} (gpu.resolution_scale_x/_y)", scale, scale);
  }
}

void ApplyInternalRenderPath(rex::SettingLayer layer) {
  const int scale = std::atoi(SettingText("internal_render_scale").c_str());
  const bool single_sample = SingleSampleSurfacesFor(ParseMultisampling(Settings().msaa_mode.Get()));
  if (UsesVulkan()) {
    const std::optional<std::string_view> path =
        RequiredVulkanRenderTargetPath(scale, SettingText("render_target_path_vulkan"), single_sample);
    if (path && SetSettingText("render_target_path_vulkan", *path, layer)) {
      REXLOG_INFO("Host render targets: Vulkan fbo path (internal render {}%, multisampling off: {})", scale,
                  single_sample);
    }
    return;
  }
  const std::optional<std::string_view> path =
      RequiredRenderTargetPath(scale, SettingText("render_target_path_d3d12"), single_sample);
  if (path && SetSettingText("render_target_path_d3d12", *path, layer)) {
    REXLOG_INFO("Host render targets: D3D12 rtv path (internal render {}%, multisampling off: {})", scale,
                single_sample);
  }
}

void ApplyGraphicsAdapter(rex::SettingLayer layer) {
  const std::string setting = Settings().graphics_adapter.Get();
#if !defined(_WIN32)
  if (!ParseGraphicsAdapter(setting)) {
    for (const char* name : {"DRI_PRIME", "MESA_VK_DEVICE_SELECT", "VK_LOADER_DEVICE_SELECT",
                             "__NV_PRIME_RENDER_OFFLOAD"}) {
      const char* value = std::getenv(name);
      if (value && *value) {
        REXLOG_INFO("Graphics card: deferring to environment selection ({})", name);
        return;
      }
    }
  }
#endif
  const std::vector<GraphicsAdapter> adapters = ListGraphicsAdapters();
  const std::optional<int> index = ResolveGraphicsAdapter(setting, adapters);
  if (!index) {
#if defined(_WIN32)
    REXLOG_WARN("No usable Direct3D 12 graphics card found");
#else
    REXLOG_WARN("No usable Vulkan graphics card found");
#endif
    return;
  }
  const auto chosen = std::find_if(adapters.begin(), adapters.end(),
                                   [&](const GraphicsAdapter& adapter) { return adapter.index == *index; });
  if (ParseGraphicsAdapter(setting) && ParseGraphicsAdapter(setting) != index) {
    REXLOG_WARN("Configured graphics card {} is unavailable; using fallback {} (adapter {})", setting, chosen->name,
                *index);
  } else {
    REXLOG_INFO("Graphics card: {} (adapter {})", chosen->name, *index);
  }
#if defined(_WIN32)
  SetSettingText("d3d12_adapter", std::to_string(*index), layer);
#else
  SetSettingText("vulkan_device", std::to_string(*index), layer);
#endif
}

void GameSettings::MarkWindowCreated() {
  window_created_.clear();
  for (const std::string& key : kWindowKeys) {
    window_created_[key] = PlayerSettingText(key);
  }
}

bool GameSettings::WindowChanged() const {
  for (const std::string& key : kWindowKeys) {
    const auto created = window_created_.find(key);
    const std::string created_value = created == window_created_.end() ? std::string() : created->second;
    if (WindowValue(key, Get(key)) != WindowValue(key, created_value)) {
      return true;
    }
  }
  return false;
}

void GameSettings::MarkRuntimeBuilt() { runtime_built_ = pending_; }

bool GameSettings::RuntimeChanged() const {
  const auto value_of = [](const std::map<std::string, std::string>& values, const std::string& key) {
    const auto found = values.find(key);
    return found == values.end() ? std::string() : found->second;
  };
  for (const std::string& key : kGameSettingKeys) {
    if (key != kFullscreenKey && !IsLiveKey(key) && value_of(pending_, key) != value_of(runtime_built_, key)) {
      return true;
    }
  }
  return false;
}

}  // namespace crackdown

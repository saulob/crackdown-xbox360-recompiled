#include "setting_access.h"

#include <algorithm>
#include <array>
#include <cstdlib>

#include <rex/result.h>

namespace crackdown {
namespace {

constexpr auto kAliases = std::to_array<SettingAlias>({
    // The port's own settings.
    {"crackdown_launcher", "crackdown.launcher"},
    {"crackdown_skip_launcher", "crackdown.skip_launcher"},
    {"crackdown_skip_intro", "crackdown.skip_intro"},
    {"crackdown_free_aim", "crackdown.free_aim"},
    {"crackdown_pc_driving", "crackdown.pc_driving"},
    {"crackdown_keybind_next_weapon", "crackdown.keybind_next_weapon"},
    {"crackdown_keybind_drive_accelerate", "crackdown.keybind_drive_accelerate"},
    {"crackdown_keybind_drive_reverse", "crackdown.keybind_drive_reverse"},
    {"crackdown_keybind_drive_left", "crackdown.keybind_drive_left"},
    {"crackdown_keybind_drive_right", "crackdown.keybind_drive_right"},
    {"crackdown_getting_busy_enabled", "crackdown.getting_busy_enabled"},
    {"crackdown_frame_rate", "crackdown.frame_rate"},
    {"crackdown_show_fps", "crackdown.show_fps"},
    {"crackdown_show_render_resolution", "crackdown.show_render_resolution"},
    {"crackdown_show_frame_counter", "crackdown.show_frame_counter"},
    {"crackdown_msaa_mode", "crackdown.msaa_mode"},
    {"crackdown_detailed_logging", "crackdown.detailed_logging"},
    {"log_max_file_size_mb", "crackdown.log_max_file_size_mb"},
    {"crackdown_graphics_adapter", "crackdown.graphics_adapter"},
    {"crackdown_aspect_ratio", "crackdown.aspect_ratio"},
    {"crackdown_language", "crackdown.language"},
    {"crackdown_launcher_x", "crackdown.launcher_x"},
    {"crackdown_launcher_y", "crackdown.launcher_y"},
    {"crackdown_launcher_width", "crackdown.launcher_width"},
    {"crackdown_launcher_height", "crackdown.launcher_height"},
    {"crackdown_launcher_maximized", "crackdown.launcher_maximized"},
    {"crackdown_launcher_fullscreen", "crackdown.launcher_fullscreen"},
    {"crackdown_window_size_units", "crackdown.window_size_units"},
    {"crackdown_launcher_handoff", "crackdown.launcher_handoff"},
    {"crackdown_relaunch_attempt", "crackdown.relaunch_attempt"},
    {"crackdown_button_prompts", "crackdown.button_prompts"},
    {"crackdown_debug_frame_dips", "crackdown.debug_frame_dips"},
    {"native_audio_mixer_priority", "crackdown.native_audio_mixer_priority"},
    {"resolution_scale", "crackdown.resolution_scale"},
    {"cheat_infinite_health", "crackdown.cheat_infinite_health"},
    {"cheat_movement_speed", "crackdown.cheat_movement_speed"},
    {"cheat_jump_height", "crackdown.cheat_jump_height"},
    {"cheat_no_fall_damage", "crackdown.cheat_no_fall_damage"},
    {"cheat_infinite_ammo", "crackdown.cheat_infinite_ammo"},
    {"cheat_infinite_grenades", "crackdown.cheat_infinite_grenades"},
    {"cheat_infinite_vehicle_health", "crackdown.cheat_infinite_vehicle_health"},
    {"cheat_vehicle_speed", "crackdown.cheat_vehicle_speed"},
    {"cheat_agility_orbs_on_map", "crackdown.cheat_agility_orbs_on_map"},
    {"cheat_hidden_orbs_on_map", "crackdown.cheat_hidden_orbs_on_map"},
    {"crackdown_online_enabled", "crackdown.online_enabled"},
    {"crackdown_online_name", "crackdown.online_name"},
    {"crackdown_online_lobby_visible", "crackdown.online_lobby_visible"},
    {"crackdown_online_ping_display", "crackdown.online_ping_display"},
    {"crackdown_online_connection_test", "crackdown.online_connection_test"},

    // Logging and players. The path, language and mappings names ReXGlue retired are rewritten in the stored files
    // (retired_settings.h), so they are not registered here.
    {"log_file", "log.file_name"},
    {"xex_patch", "runtime.xex_patch"},
    {"local_player_1_name", "kernel.local_player_1_name"},
    {"local_player_2_name", "kernel.local_player_2_name"},
    {"local_player_3_name", "kernel.local_player_3_name"},
    {"local_player_4_name", "kernel.local_player_4_name"},

    // Window, video mode and presentation.
    {"fullscreen", "ui.fullscreen"},
    {"window_width", "ui.window_width"},
    {"window_height", "ui.window_height"},
    {"monitor", "ui.monitor"},
    {"video_mode_width", "ui.video_mode_width"},
    {"video_mode_height", "ui.video_mode_height"},
    {"vsync", "gpu.vsync"},
    {"anisotropic_override", "gpu.anisotropic_override"},
    {"present_letterbox", "gpu.xenos.present_letterbox"},
    {"swap_post_effect", "gpu.xenos.swap_post_effect"},
    {"native_2x_msaa", "gpu.xenos.native_2x_msaa"},
    {"single_sample_surfaces", "gpu.xenos.single_sample_surfaces"},
    {"internal_render_scale", "gpu.xenos.internal_render_scale"},
    {"readback_resolve", "gpu.xenos.readback_resolve"},
    {"readback_resolve_max_bytes", "gpu.xenos.readback_resolve_max_bytes"},

    // Graphics backends.
    {"gpu", "gpu.driver"},
    {"d3d12_adapter", "gpu.d3d12.adapter"},
    {"vulkan_device", "gpu.vulkan.device"},
    {"render_target_path_d3d12", "gpu.d3d12.render_target_path"},
    {"render_target_path_vulkan", "gpu.vulkan.render_target_path"},
    {"d3d12_pipeline_creation_threads", "gpu.d3d12.pipeline_creation_threads"},
    {"vulkan_pipeline_creation_threads", "gpu.vulkan.pipeline_creation_threads"},
    {"d3d12_allow_variable_refresh_rate_and_tearing", "gpu.d3d12.allow_tearing"},
    {"vulkan_allow_present_mode_immediate", "gpu.vulkan.allow_present_mode_immediate"},
    {"vulkan_allow_present_mode_mailbox", "gpu.vulkan.allow_present_mode_mailbox"},
    {"vulkan_allow_present_mode_fifo_relaxed", "gpu.vulkan.allow_present_mode_fifo_relaxed"},

    // Audio and input.
    {"apu", "apu.driver"},
    {"apu_max_queued_frames", "apu.max_queued_frames"},
    {"mnk_mode", "hid.mnk_mode"},
    {"mnk_mouse", "hid.mnk_mouse"},
    {"mnk_mouse_stick", "hid.mnk_mouse_stick"},
    {"mnk_sensitivity", "hid.mnk_sensitivity"},

    // Removed by v0.12: gpu.driver picks the one Xenos driver, the old post effect list held only bilinear scaling, and
    // session logs are separate files kept by the retention policy. Old files that still name them load and ignore them.
    {"gpu_plugin", ""},
    {"present_effect", ""},
    {"log_max_files", ""},
});

bool IsKeybind(std::string_view key) { return key.starts_with("keybind_"); }

std::string KeybindName(std::string_view key) { return "hid." + std::string(key); }

}  // namespace

std::span<const SettingAlias> SettingAliases() { return kAliases; }

std::string_view CanonicalSettingName(std::string_view key) {
  const auto found = std::ranges::find(kAliases, key, &SettingAlias::legacy);
  return found == kAliases.end() ? key : found->name;
}

void RegisterSettingAliases(rex::SettingsRegistry& registry) {
  for (const SettingAlias& alias : kAliases) {
    registry.AddAlias(alias.legacy, alias.name);
  }
}

rex::SettingBase* FindSetting(std::string_view key) {
  std::string keybind;
  std::string_view name = CanonicalSettingName(key);
  if (name == key && IsKeybind(key)) {
    keybind = KeybindName(key);
    name = keybind;
  }
  if (name.empty()) {
    return nullptr;
  }
  const auto found = rex::GetSettingsRegistry().Find(name);
  return found ? *found : nullptr;
}

std::string SettingText(std::string_view key) {
  const rex::SettingBase* setting = FindSetting(key);
  return setting ? setting->GetText() : std::string();
}

bool SettingBool(std::string_view key) { return SettingText(key) == "true"; }

int SettingInt(std::string_view key, int fallback) {
  const std::string text = SettingText(key);
  return text.empty() ? fallback : std::atoi(text.c_str());
}

bool SetSettingText(std::string_view key, std::string_view text, rex::SettingLayer layer) {
  rex::SettingBase* setting = FindSetting(key);
  return setting && setting->SetText(layer, text).has_value();
}

bool ResetSetting(std::string_view key) {
  rex::SettingBase* setting = FindSetting(key);
  return setting && setting->Reset().has_value();
}

}  // namespace crackdown

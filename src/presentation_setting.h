#pragma once

#include <array>
#include <span>
#include <string_view>

namespace crackdown {

// The launcher's Letterbox / Stretch choice, stored as the ReXGlue cvar present_letterbox.
inline constexpr char kLetterboxSetting[] = "present_letterbox";
inline constexpr char kPresentationLabel[] = "Presentation";
inline constexpr char kPresentationHelp[] =
    "Controls how the rendered image fits a window or display with a different aspect ratio.";

// Segment 0 is Letterbox and segment 1 is Stretch.
constexpr int LetterboxSegment(bool letterbox) {
  return letterbox ? 0 : 1;
}

constexpr bool LetterboxFromSegment(int segment) {
  return segment == 0;
}

inline constexpr std::array<std::string_view, 1> kWindowsVsyncOffSettings = {
    "d3d12_allow_variable_refresh_rate_and_tearing",
};

inline constexpr std::array<std::string_view, 3> kLinuxVsyncOffSettings = {
    "vulkan_allow_present_mode_immediate",
    "vulkan_allow_present_mode_mailbox",
    "vulkan_allow_present_mode_fifo_relaxed",
};

#if defined(_WIN32)
inline constexpr std::span<const std::string_view> kVsyncOffSettings = kWindowsVsyncOffSettings;
#else
inline constexpr std::span<const std::string_view> kVsyncOffSettings = kLinuxVsyncOffSettings;
#endif

constexpr std::span<const std::string_view> VsyncOffSettingsForPlatform(bool is_windows) {
  return is_windows ? std::span<const std::string_view>(kWindowsVsyncOffSettings)
                    : std::span<const std::string_view>(kLinuxVsyncOffSettings);
}

enum class VulkanPresentMode { kImmediate, kMailbox, kFifoRelaxed, kFifo };

// Mirrors ReXGlue VulkanPresenter present mode priority with guaranteed FIFO fallback.
constexpr VulkanPresentMode SelectVulkanPresentMode(bool allow_immediate, bool allow_mailbox, bool allow_fifo_relaxed,
                                                    bool supports_immediate, bool supports_mailbox,
                                                    bool supports_fifo_relaxed) {
  if (allow_immediate && supports_immediate) {
    return VulkanPresentMode::kImmediate;
  }
  if (allow_mailbox && supports_mailbox) {
    return VulkanPresentMode::kMailbox;
  }
  if (allow_fifo_relaxed && supports_fifo_relaxed) {
    return VulkanPresentMode::kFifoRelaxed;
  }
  return VulkanPresentMode::kFifo;
}

}  // namespace crackdown

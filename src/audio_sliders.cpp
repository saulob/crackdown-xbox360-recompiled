// The audio screen's music and voice sliders: after the title sets each slider's range and position, the session log
// gets the stored volume and the range the slider holds, a bounded number of times.
#include <atomic>
#include <cmath>
#include <cstdint>
#include <limits>

#include <rex/logging/log_category.h>
#include <rex/ppc/hook.h>

#include "guest_hooks.h"
#include "guest_layout.h"
#include "guest_memory.h"

namespace {

// The screen's slider objects, and the range the slider keeps; the same in both builds.
constexpr uint32_t kMusicSlider = 136;
constexpr uint32_t kVoiceSlider = 140;
constexpr uint32_t kRangeMin = 96;
constexpr uint32_t kRangeMax = 100;
constexpr int kMaxLines = 8;

std::atomic<int> g_lines{0};

void LogSlider(uint8_t* base, const char* name, uint32_t screen, uint32_t slider_field, uint32_t volume_offset) {
  if (g_lines.fetch_add(1, std::memory_order_relaxed) >= kMaxLines) {
    return;
  }
  namespace guest = crackdown::guest;
  const uint32_t options = guest::Load32(base, crackdown::Layout().options_object);
  float volume = std::numeric_limits<float>::quiet_NaN();
  if (guest::Plausible(options)) {
    volume = guest::LoadFloat(base, options + volume_offset);
  }
  const uint32_t slider = guest::Plausible(screen) ? guest::Load32(base, screen + slider_field) : 0;
  int32_t min = 0;
  int32_t max = 0;
  if (guest::Plausible(slider)) {
    min = int32_t(guest::Load32(base, slider + kRangeMin));
    max = int32_t(guest::Load32(base, slider + kRangeMax));
  }
  const double position = std::isfinite(volume) ? double(max - min) * volume : 0.0;
  REXLOG_INFO("Audio screen: {} slider volume {:.3f}, range {}..{}, position {:.0f}{}", name, volume, min, max, position,
              slider ? "" : " (no slider object)");
}

}  // namespace

void crackdown::hooks::MusicSliderShown(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const uint32_t screen = ctx.r3.u32;
  original(ctx, base);
  LogSlider(base, "music", screen, kMusicSlider, Layout().options_music_volume);
}

void crackdown::hooks::VoiceSliderShown(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const uint32_t screen = ctx.r3.u32;
  original(ctx, base);
  LogSlider(base, "voice", screen, kVoiceSlider, Layout().options_voice_volume);
}

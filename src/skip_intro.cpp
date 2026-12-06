#include "skip_intro.h"

#include <atomic>
#include <bit>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

#include <rex/ppc/hook.h>
#include <rex/logging/log_category.h>

#include "guest_hooks.h"
#include "guest_image.h"
#include "guest_layout.h"
#include "guest_memory.h"
#include "settings.h"
#include "splash_backdrop.h"

namespace {

constexpr uint32_t kGuestLowAddress = 0x10000;
constexpr uint32_t kGuestHighAddress = 0xFFFF0000;
constexpr uint32_t kMovieNameLimit = 128;
// Singleton byte read by the video player: zero selects the disabled-video branch, which finishes the video at once.
constexpr uint32_t kVideosEnabledOffset = 152;
// The per-frame callback receives the sequence object's address plus this offset.
constexpr uint32_t kSequenceObjectOffset = 136;
constexpr uint32_t kSequenceStateStartPrompt = 10;
constexpr uint32_t kSplashFirstState = 6;
constexpr uint32_t kSplashLastState = 8;

std::atomic<bool> g_start_reached{false};

bool IsGuestAddress(uint32_t addr) {
  return addr >= kGuestLowAddress && addr < kGuestHighAddress;
}

uint32_t ReadBE32(uint8_t* base, uint32_t addr) {
  uint32_t value = 0;
  std::memcpy(&value, rex::memory::GuestPtr<const uint8_t*>(base, addr), sizeof(value));
  return std::byteswap(value);
}

uint16_t ReadBE16(uint8_t* base, uint32_t addr) {
  uint16_t value = 0;
  std::memcpy(&value, rex::memory::GuestPtr<const uint8_t*>(base, addr), sizeof(value));
  return std::byteswap(value);
}

uint8_t ReadByte(uint8_t* base, uint32_t addr) {
  return *rex::memory::GuestPtr<const uint8_t*>(base, addr);
}

void WriteByte(uint8_t* base, uint32_t addr, uint8_t value) {
  *rex::memory::GuestPtr<uint8_t*>(base, addr) = value;
}

// Name of a guest string object: length at +20 in UTF-16 units, data pointer at +4.
std::string MovieNameLower(uint8_t* base, uint32_t name_object) {
  if (!IsGuestAddress(name_object)) return {};
  const uint32_t data = ReadBE32(base, name_object + 4);
  const uint32_t length = ReadBE32(base, name_object + 20);
  if (!IsGuestAddress(data) || length == 0 || length > kMovieNameLimit) return {};
  std::string name;
  for (uint32_t i = 0; i < length; ++i) {
    const uint16_t unit = ReadBE16(base, data + 2 * i);
    name += unit < 0x80 ? static_cast<char>(std::tolower(unit)) : '?';
  }
  return name;
}

bool IsPreTitleMovie(uint8_t* base, uint32_t name_object) {
  const std::string name = MovieNameLower(base, name_object);
  for (std::string_view movie : {"msgs.bik", "rtw_logo.bik", "crackdownhd.bik", "maingameintro.bik"}) {
    if (std::string_view(name).ends_with(movie)) return true;
  }
  return false;
}

}  // namespace

void InstallSkipIntro() {
  REXLOG_INFO("Skip intro: {}", crackdown::Settings().skip_intro.Get() ? "on" : "off");
}

// Codegen hook before the XUI binary loader reads the scene data at r29.
void crackdown_xur_splash_backdrop(PPCRegister& data) {
  uint8_t* base = crackdown::guest::Membase();
  if (base && crackdown::guest::Plausible(data.u32) &&
      crackdown::BlackenSplashBackdrop(rex::memory::GuestPtr<uint8_t*>(base, data.u32))) {
    REXLOG_INFO("Startup: the Splash scene white backdrop is drawn black");
  }
}

// The engine logo movies: index 0 and 1.
void crackdown::hooks::EngineMovie(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  if (crackdown::Settings().skip_intro.Get() && ctx.r3.u32 <= 1) {
    return;
  }
  original(ctx, base);
}

void crackdown::hooks::PlayVideo(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  if (!crackdown::Settings().skip_intro.Get() || !IsPreTitleMovie(base, ctx.r4.u32)) {
    original(ctx, base);
    return;
  }
  const uint64_t r3 = ctx.r3.u64, r4 = ctx.r4.u64, r5 = ctx.r5.u64, r6 = ctx.r6.u64, r7 = ctx.r7.u64;
  const uint64_t lr = ctx.lr;
  crackdown::SelectedGuest().calls->movie_singleton(ctx, base);
  const uint32_t singleton = ctx.r3.u32;
  ctx.r3.u64 = r3;
  ctx.r4.u64 = r4;
  ctx.r5.u64 = r5;
  ctx.r6.u64 = r6;
  ctx.r7.u64 = r7;
  ctx.lr = lr;

  if (!IsGuestAddress(singleton)) {
    original(ctx, base);
    return;
  }
  const uint8_t enabled = ReadByte(base, singleton + kVideosEnabledOffset);
  WriteByte(base, singleton + kVideosEnabledOffset, 0);
  original(ctx, base);
  WriteByte(base, singleton + kVideosEnabledOffset, enabled);
}

// The sequence's per-frame callback; its timer completion advances the sequence one step.
void crackdown::hooks::SequenceFrame(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  if (!crackdown::Settings().skip_intro.Get() || g_start_reached.load()) {
    original(ctx, base);
    return;
  }
  const uint32_t frame_object = ctx.r3.u32;
  const uint32_t state = ReadBE32(base, frame_object + crackdown::Layout().sequence_state);
  if (state == kSequenceStateStartPrompt && ReadByte(base, crackdown::Layout().presentation_flag) == 0) {
    g_start_reached.store(true);
  }
  const bool done = ReadByte(base, frame_object + 24) != 0;
  if (done || state < kSplashFirstState || state > kSplashLastState) {
    original(ctx, base);
    return;
  }
  ctx.r3.u64 = frame_object - kSequenceObjectOffset;
  crackdown::SelectedGuest().calls->sequence_advance(ctx, base);
}

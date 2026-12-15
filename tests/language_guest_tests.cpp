#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <set>

#include "be_bytes.h"
#include "check.h"
#include "guest/guest_world.h"
#include "guest_layout.h"
#include "language_setting.h"

using namespace crackdown;
using namespace guest_test;

namespace {

uint8_t* g_base = nullptr;
bool g_locale_file_exists = true;
uint32_t g_last_checked_language = 0xFFFFFFFFu;

uint32_t Load32(uint32_t address) { return LoadBE32(g_base + address, 0); }
void Store32(uint32_t address, uint32_t value) { StoreBE32(g_base + address, 0, value); }

void ResetGuest(uint32_t mount_count = 1) {
  std::memset(g_base + kHeap, 0, 0x10000);
  std::memset(g_base + kImage, 0, kImageBytes);
  if constexpr (kMountCountGlobal != 0) {
    Store32(kMountCountGlobal, mount_count);
  }
  Store32(kLanguageGlobal, 0xDEADBEEFu);
  g_locale_file_exists = true;
  g_last_checked_language = 0xFFFFFFFFu;
}

uint32_t RunProductionApplyLanguage(uint32_t caller_lr, uint32_t guest_index, const GameLanguage& active) {
  const GuestLayout& layout = kTitleUpdate6 ? kLayoutTitleUpdate6 : kLayoutBase;
  const GuestLanguageOverride decision =
      ResolveGuestLanguageOverride(caller_lr, layout.console_language_return, guest_index, active);
  PPCContext ctx = Registers(decision.effective_index);
  ctx.lr = caller_lr;
  apply_language(ctx, g_base);
  return Load32(kLanguageGlobal);
}

uint32_t RunLegacyApplyLanguage(uint32_t caller_lr, uint32_t guest_index, const GameLanguage& active) {
  const GuestLayout& layout = kTitleUpdate6 ? kLayoutTitleUpdate6 : kLayoutBase;
  PPCContext ctx = Registers(guest_index);
  ctx.lr = caller_lr;
  if (uint32_t(ctx.lr) == layout.console_language_return) {
    ctx.r3.u64 = active.title_index;
  }
  apply_language(ctx, g_base);
  return Load32(kLanguageGlobal);
}

void TestNegativeControlLanguageIniBypass() {
  const GameLanguage& english = LanguageFor("en-US");
  for (const uint32_t asian_index : {9u, 10u, 11u}) {
    ResetGuest();
    const uint32_t legacy_result = RunLegacyApplyLanguage(kLanguageIniReturn, asian_index, english);
    CHECK(legacy_result == asian_index);

    ResetGuest();
    const uint32_t fixed_result = RunProductionApplyLanguage(kLanguageIniReturn, asian_index, english);
    CHECK(fixed_result == english.title_index);
    CHECK(fixed_result == 0u);
  }
}

void TestEnglishOverridesAsianConsoleAndIniInputs() {
  const GameLanguage& english = LanguageFor("en-US");
  for (const uint32_t caller_lr : {kConsoleLanguageReturn, kLanguageIniReturn}) {
    for (const uint32_t guest_index : {0u, 1u, 9u, 10u, 11u}) {
      ResetGuest();
      CHECK(RunProductionApplyLanguage(caller_lr, guest_index, english) == 0u);
    }
  }
}

void TestAllOfferedLanguagesThroughRecompiledApplyLanguage() {
  for (const GameLanguage& language : kGameLanguages) {
    for (const uint32_t caller_lr : {kConsoleLanguageReturn, kLanguageIniReturn}) {
      ResetGuest();
      const uint32_t stored = RunProductionApplyLanguage(caller_lr, 9u, language);
      CHECK(stored == language.title_index);
      CHECK(g_last_checked_language == language.title_index);
    }
  }
}

void TestMissingLocaleResourcesFallBackToEnglishInGuest() {
  for (const char* key : {"ja-JP", "ko-KR", "zh-TW", "fr-FR", "de-DE"}) {
    ResetGuest();
    g_locale_file_exists = false;
    const uint32_t stored = RunProductionApplyLanguage(kConsoleLanguageReturn, 9u, LanguageFor(key));
    CHECK(stored == 0u);
  }
}

void TestGuestLocaleFolderLookupMapsDistinctIndices() {
  std::set<uint32_t> addresses;
  for (uint32_t idx = 0; idx < 12; ++idx) {
    ResetGuest();
    Store32(kLanguageGlobal, idx);
    PPCContext ctx = Registers(0);
    get_locale_name(ctx, g_base);
    CHECK(ctx.r3.u32 >= 0x82000000u);
    CHECK(addresses.insert(ctx.r3.u32).second);
  }
}

}  // namespace

void GuestIndirectCall(PPCContext&, u8*, u32) { std::abort(); }
[[noreturn]] void GuestUnexpected(const char*) { std::abort(); }

extern "C" void build_local_path(PPCContext& ctx, u8* base) {
  g_last_checked_language = LoadBE32(base + kLanguageGlobal, 0);
  const uint32_t out = ctx.r3.u32;
  StoreBE32(base + out + 24, 0, 7u);
  StoreBE32(base + out + 20, 0, 1u);
  base[out + 4] = 'x';
  base[out + 5] = '\0';
}

extern "C" void file_exists(PPCContext& ctx, u8*) { ctx.r3.u64 = g_locale_file_exists ? 1u : 0u; }

#ifdef string_destroy
extern "C" void string_destroy(PPCContext&, u8*) {}
#endif
#ifdef free_a
extern "C" void free_a(PPCContext&, u8*) {}
#endif
#ifdef free_b
extern "C" void free_b(PPCContext&, u8*) {}
#endif

int main() {
  g_base = ReserveGuestMemory();
  CHECK(g_base != nullptr);
  if (!g_base) {
    return check::Finish("language_guest_tests");
  }
  TestNegativeControlLanguageIniBypass();
  TestEnglishOverridesAsianConsoleAndIniInputs();
  TestAllOfferedLanguagesThroughRecompiledApplyLanguage();
  TestMissingLocaleResourcesFallBackToEnglishInGuest();
  TestGuestLocaleFolderLookupMapsDistinctIndices();
  return check::Finish(kTitleUpdate6 ? "language_guest_tu6_tests" : "language_guest_base_tests");
}

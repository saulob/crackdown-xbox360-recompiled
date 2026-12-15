#include "title_language.h"

#include <atomic>
#include <mutex>

#include <rex/kernel/title_runtime.h>
#include <rex/ppc/hook.h>
#include <rex/logging/log_category.h>
#include <rex/ui/achievement_toast_text.h>

#include "game_files.h"
#include "guest_hooks.h"
#include "guest_layout.h"
#include "launcher_achievements_loader.h"
#include "launcher_l10n.h"
#include "localization/localization_overlay.h"
#include "setting_access.h"
#include "settings.h"

namespace {

struct Selection {
  crackdown::LanguageChoice choice;
  bool selected = false;
  std::string line;
};

std::mutex g_mutex;
Selection g_selection;

Selection Current() {
  const std::lock_guard<std::mutex> lock(g_mutex);
  return g_selection;
}

void TranslateRuntimeAchievements() {
  rex::ui::SetAchievementToastHeading("Conquista Desbloqueada");
  rex::kernel::TitleRuntime* runtime = REX_RUNTIME();
  if (!runtime) {
    return;
  }
  const auto result = crackdown::TranslateAchievementCatalog(runtime->GetAchievementManager());
  if (result.failed) {
    REXLOG_WARN("Portuguese achievements: the runtime refused the translated catalog; they stay in English");
  } else {
    REXLOG_INFO("Portuguese achievements: {} of {} translated in the runtime catalog", result.translated,
                result.total);
  }
}

}  // namespace

const crackdown::GameLanguage& crackdown::SelectGameLanguage(const std::filesystem::path& game_root) {
  const LanguageChoice choice = ChooseLanguage(Settings().language.Get(), [&](std::string_view key) {
    return MissingLanguageFile(game_root, key);
  });
  SetActiveLanguage(choice.effective->key);
  const std::lock_guard<std::mutex> lock(g_mutex);
  g_selection = {choice, true, DescribeLanguageChoice(choice)};
  return *g_selection.choice.effective;
}

const crackdown::GameLanguage& crackdown::ApplyRuntimeLanguage(const std::filesystem::path& game_root,
                                                               rex::SettingLayer layer) {
  const GameLanguage& language = SelectGameLanguage(game_root);
  (void)SetSettingText("kernel.user_language", std::to_string(language.xbox_language), layer);
  (void)SetSettingText("kernel.user_country", std::to_string(kDefaultXboxCountry), layer);
  return language;
}

const crackdown::GameLanguage& crackdown::ActiveGameLanguage() {
  const Selection selection = Current();
  return selection.selected ? *selection.choice.effective : LanguageFor(Settings().language.Get());
}

crackdown::LanguageChoice crackdown::ActiveLanguageChoice() {
  const Selection selection = Current();
  if (selection.selected) {
    return selection.choice;
  }
  return ChooseLanguage(Settings().language.Get(), [](std::string_view) { return std::string(); });
}

std::string crackdown::DescribeActiveLanguage() {
  return Current().line;
}

std::vector<std::string> crackdown::AvailableGameLanguages(const std::filesystem::path& game_root) {
  std::vector<std::string> available;
  for (const GameLanguage& language : kGameLanguages) {
    if (MissingLanguageFile(game_root, language.local_folder).empty()) {
      available.emplace_back(language.key);
    }
  }
  return available;
}

void crackdown::LogLocalizationDiagnostics(const std::filesystem::path& game_root, uint32_t title_id, uint32_t media_id,
                                           std::string_view edition) {
  LocalizationDiagnostics diag;
  diag.title_id = title_id;
  diag.media_id = media_id;
  diag.edition = std::string(edition);
  diag.choice = ActiveLanguageChoice();
  const GameLanguage& effective = *diag.choice.effective;
  diag.user_language = uint32_t(SettingInt("kernel.user_language", int(effective.xbox_language)));
  diag.user_country = uint32_t(SettingInt("kernel.user_country", int(kDefaultXboxCountry)));
  diag.available = AvailableGameLanguages(game_root);
  for (const std::string& line : FormatLocalizationDiagnostics(diag)) {
    REXLOG_INFO("{}", line);
  }
}

void crackdown::hooks::ApplyLanguage(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const GameLanguage& active = crackdown::ActiveGameLanguage();
  const GuestLanguageOverride decision = ResolveGuestLanguageOverride(
      uint32_t(ctx.lr), crackdown::Layout().console_language_return, ctx.r3.u32, active);
  ctx.r3.u64 = decision.effective_index;

  static std::atomic<bool> logged{false};
  if (!logged.exchange(true)) {
    const std::string line = crackdown::DescribeActiveLanguage();
    REXLOG_INFO("Language: {}", line.empty() ? std::string(active.key) : line);
  }
  if (decision.overridden) {
    REXLOG_INFO("Localization: guest ApplyLanguage caller=0x{:08X} guest_index={} -> effective_index={} ({})",
                decision.caller_lr, decision.guest_index, decision.effective_index,
                decision.from_console_path ? "console" : "language.ini");
  }
  static std::once_flag achievements;
  if (crackdown::PortugueseBrazilSelected()) {
    std::call_once(achievements, [] { TranslateRuntimeAchievements(); });
  }
  original(ctx, base);
}

// The DLC check (DLCValidate) reads a mounted pack's Digest2.txt and every file it lists; Free-For-All's translated
// files must be in place by then.
void crackdown::hooks::DlcDigestCheck(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  crackdown::localization::RouteFreeForAllText();
  original(ctx, base);
}

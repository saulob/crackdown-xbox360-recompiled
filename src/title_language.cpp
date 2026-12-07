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
#include "settings.h"

namespace {

struct Selection {
  const crackdown::GameLanguage* effective = nullptr;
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
  g_selection = {choice.effective, DescribeLanguageChoice(choice)};
  return *g_selection.effective;
}

const crackdown::GameLanguage& crackdown::ActiveGameLanguage() {
  const Selection selection = Current();
  return selection.effective ? *selection.effective : LanguageFor(Settings().language.Get());
}

std::string crackdown::DescribeActiveLanguage() {
  return Current().line;
}

// Applies the language the console reports when D:\language.ini is absent; other callers keep the original call.
void crackdown::hooks::ApplyLanguage(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  if (uint32_t(ctx.lr) == crackdown::Layout().console_language_return) {
    static std::atomic<bool> logged{false};
    ctx.r3.u64 = crackdown::ActiveGameLanguage().title_index;
    if (!logged.exchange(true)) {
      const std::string line = crackdown::DescribeActiveLanguage();
      REXLOG_INFO("Language: {}", line.empty() ? std::string(crackdown::ActiveGameLanguage().key) : line);
    }
    // The runtime loads the catalog in English at launch; the title first asks for its language after that.
    static std::once_flag achievements;
    if (crackdown::PortugueseBrazilSelected()) {
      std::call_once(achievements, [] { TranslateRuntimeAchievements(); });
    }
  }
  original(ctx, base);
}

// The DLC check (DLCValidate) reads a mounted pack's Digest2.txt and every file it lists; Free-For-All's translated
// files must be in place by then.
void crackdown::hooks::DlcDigestCheck(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  crackdown::localization::RouteFreeForAllText();
  original(ctx, base);
}

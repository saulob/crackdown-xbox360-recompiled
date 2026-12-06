#include "title_language.h"

#include <atomic>
#include <mutex>

#include <rex/ppc/hook.h>
#include <rex/logging/log_category.h>

#include "game_files.h"
#include "guest_hooks.h"
#include "guest_layout.h"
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

}  // namespace

const crackdown::GameLanguage& crackdown::SelectGameLanguage(const std::filesystem::path& game_root) {
  const LanguageChoice choice = ChooseLanguage(Settings().language.Get(), [&](std::string_view key) {
    return MissingLanguageFile(game_root, key);
  });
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
  }
  original(ctx, base);
}

#include "launcher_achievements_loader.h"

#include <utility>

#include <rex/cvar.h>
#include <rex/kernel/init.h>
#include <rex/logging.h>
#include <rex/runtime.h>
#include <rex/system/achievement_manager.h>
#include <rex/system/kernel_state.h>
#include <rex/system/util/xdbf_utils.h>
#include <rex/system/xcontent.h>
#include <rex/ui/immediate_drawer.h>
#include <rex/ui/overlay/achievement_icon_cache.h>

namespace crackdown {
namespace {

namespace fs = std::filesystem;

struct ScopedCvarValue {
  std::string name;
  std::string previous;

  ScopedCvarValue(std::string flag_name, std::string value)
      : name(std::move(flag_name)), previous(rex::cvar::GetFlagByName(name)) {
    rex::cvar::SetFlagByName(name, value);
  }
  ~ScopedCvarValue() { rex::cvar::SetFlagByName(name, previous); }
};

std::filesystem::path FindDefaultXex(const std::filesystem::path& game_dir) {
  std::error_code ec;
  for (const char* name : {"default.xex", "Default.xex"}) {
    const fs::path candidate = game_dir / name;
    if (fs::is_regular_file(candidate, ec) && !ec) {
      return candidate;
    }
  }
  return {};
}

std::vector<AchievementEntry> ExtractFromXdbf(const rex::system::util::XdbfGameData& db,
                                              const rex::system::AchievementManager* unlocks,
                                              uint32_t requested_language, uint32_t* resolved_language_out,
                                              int* icons_available_out) {
  const auto req_lang = static_cast<rex::system::XLanguage>(requested_language);
  const rex::system::XLanguage lang = db.GetExistingLanguage(req_lang);
  if (resolved_language_out) {
    *resolved_language_out = static_cast<uint32_t>(lang);
  }
  int icons_available = 0;
  std::vector<AchievementEntry> entries;
  for (const auto& raw : db.GetAchievements()) {
    if (raw.id == 0) {
      continue;
    }
    rex::system::AchievementInfo info;
    info.id = raw.id;
    info.label = db.GetStringTableEntry(lang, raw.label_id);
    info.description = db.GetStringTableEntry(lang, raw.description_id);
    info.unachieved_description = db.GetStringTableEntry(lang, raw.unachieved_id);
    info.image_id = raw.image_id;
    info.gamerscore = raw.gamerscore;
    info.flags = raw.flags;
    if (raw.image_id != 0 &&
        db.GetEntry(rex::system::util::XdbfSection::kImage, raw.image_id).buffer != nullptr) {
      ++icons_available;
    }
    const bool unlocked = unlocks ? unlocks->IsUnlocked(info.id) : false;
    entries.push_back({std::move(info), unlocked});
  }
  if (icons_available_out) {
    *icons_available_out = icons_available;
  }
  return entries;
}

}  // namespace

struct LauncherAchievementsLoader::TempRuntime {
  rex::Runtime runtime;
  std::unique_ptr<rex::ui::AchievementIconCache> icons;

  TempRuntime(const fs::path& game_dir, const fs::path& user_dir, const fs::path& update_dir)
      : runtime(game_dir, user_dir, update_dir) {}

  // Icon textures reference the drawer and runtime XDBF; release them before Runtime::~Runtime().
  ~TempRuntime() { icons.reset(); }
};

LauncherAchievementsLoader::LauncherAchievementsLoader(rex::Runtime* external_runtime,
                                                       rex::system::AchievementManager* external_manager,
                                                       rex::ui::ImmediateDrawer* immediate_drawer)
    : external_runtime_(external_runtime),
      external_manager_(external_manager),
      immediate_drawer_(immediate_drawer) {
  if (external_runtime_ && immediate_drawer_) {
    live_icons_ = std::make_unique<rex::ui::AchievementIconCache>(immediate_drawer_, external_runtime_);
  }
}

LauncherAchievementsLoader::~LauncherAchievementsLoader() { Reset(); }

void LauncherAchievementsLoader::Invalidate(const char* reason) {
  dirty_ = true;
  REXLOG_INFO("Launcher achievements: cache invalidated ({})", reason ? reason : "unspecified");
}

void LauncherAchievementsLoader::Reset() {
  live_icons_.reset();
  temp_.reset();
  dirty_ = true;
  has_request_ = false;
}

rex::ui::AchievementIconCache* LauncherAchievementsLoader::icons() const {
  if (live_icons_) {
    return live_icons_.get();
  }
  return temp_ ? temp_->icons.get() : nullptr;
}

bool LauncherAchievementsLoader::owns_temporary_runtime() const { return temp_ != nullptr; }

void LauncherAchievementsLoader::EnsureLoaded(const AchievementLoadRequest& request) {
  if (!dirty_ && has_request_ && request == last_request_) {
    return;
  }
  last_request_ = request;
  has_request_ = true;
  dirty_ = false;
  ++refresh_count_;

  diag_ = {};
  diag_.variant = request.use_tu6 ? "TU6" : "Base";
  diag_.requested_language = request.xbox_language;

  if (!request.game_ready) {
    temp_.reset();
    entries_.clear();
    state_ = AchievementCatalogState::kGameNotInstalled;
    diag_.source = "none";
    return;
  }

  if (external_runtime_ && external_runtime_->kernel_state()) {
    LoadFromLiveRuntime(request);
  } else {
    LoadFromTemporaryRuntime(request);
  }
}

void LauncherAchievementsLoader::LoadFromLiveRuntime(const AchievementLoadRequest& request) {
  diag_.source = "live_runtime_xdbf";
  rex::system::KernelState* ks = external_runtime_->kernel_state();
  const rex::system::util::XdbfGameData db = ks->title_xdbf();
  if (!db.is_valid()) {
    diag_.failure_reason = "XDBF container missing or invalid in loaded XEX";
    REXLOG_WARN("Launcher achievements: XDBF validation failed (source={}, variant={}): {}", diag_.source,
                diag_.variant, diag_.failure_reason);
    if (entries_.empty()) {
      state_ = AchievementCatalogState::kMetadataInvalid;
    }
    return;
  }

  auto loaded = ExtractFromXdbf(db, external_manager_, request.xbox_language, &diag_.resolved_language,
                                &diag_.icons_available);
  if (loaded.empty()) {
    diag_.failure_reason = "XDBF contains no valid achievement records";
    REXLOG_WARN("Launcher achievements: {} (source={}, variant={})", diag_.failure_reason, diag_.source,
                diag_.variant);
    if (entries_.empty()) {
      state_ = AchievementCatalogState::kMetadataInvalid;
    }
    return;
  }

  entries_ = std::move(loaded);
  const AchievementTotals totals = TotalAchievements(entries_);
  diag_.definitions_loaded = totals.total;
  diag_.gamerscore_total = totals.gamerscore_total;
  state_ = AchievementCatalogState::kReady;
  REXLOG_INFO("Launcher achievements: loaded {} definitions ({}G, {} icons, lang {}->{}, variant={}, source={})",
              diag_.definitions_loaded, diag_.gamerscore_total, diag_.icons_available, diag_.requested_language,
              diag_.resolved_language, diag_.variant, diag_.source);
}

void LauncherAchievementsLoader::LoadFromTemporaryRuntime(const AchievementLoadRequest& request) {
  diag_.source = "temporary_tool_runtime";

  const fs::path xex_path = FindDefaultXex(request.game_dir);
  if (xex_path.empty()) {
    temp_.reset();
    diag_.failure_reason = "default.xex not found in installed game directory";
    REXLOG_WARN("Launcher achievements: metadata unavailable ({})", diag_.failure_reason);
    if (entries_.empty()) {
      state_ = AchievementCatalogState::kMetadataUnavailable;
    }
    return;
  }

  // Destroy any previous temporary runtime before creating a new one (Runtime::instance_ is a singleton).
  temp_.reset();

  std::error_code ec;
  const fs::path abs_game = fs::absolute(request.game_dir, ec);
  const fs::path abs_user = request.user_dir.empty() ? fs::path() : fs::absolute(request.user_dir, ec);
  fs::path abs_update;
  std::string xex_patch_value;
  if (request.use_tu6 && !request.update_dir.empty()) {
    const fs::path patch_file = request.update_dir / "Default.xexp";
    if (fs::is_regular_file(patch_file, ec) && !ec) {
      abs_update = fs::absolute(request.update_dir, ec);
      xex_patch_value = "update:\\Default.xexp";
    }
  }

  ScopedCvarValue lang_guard("user_language", std::to_string(request.xbox_language));
  ScopedCvarValue patch_guard("xex_patch", xex_patch_value);

  auto temp = std::make_unique<TempRuntime>(abs_game, abs_user, abs_update);
  rex::RuntimeConfig config;
  config.kernel_init = rex::kernel::InitializeKernel;
  config.tool_mode = true;
  if (XFAILED(temp->runtime.Setup(std::move(config)))) {
    diag_.failure_reason = "temporary runtime setup failed";
    REXLOG_WARN("Launcher achievements: {} (variant={})", diag_.failure_reason, diag_.variant);
    if (entries_.empty()) {
      state_ = AchievementCatalogState::kMetadataUnavailable;
    }
    return;
  }

  if (XFAILED(temp->runtime.LoadXexImage("game:\\default.xex"))) {
    diag_.failure_reason = "failed to load default.xex image";
    REXLOG_WARN("Launcher achievements: {} (variant={})", diag_.failure_reason, diag_.variant);
    if (entries_.empty()) {
      state_ = AchievementCatalogState::kMetadataUnavailable;
    }
    return;
  }

  rex::system::KernelState* ks = temp->runtime.kernel_state();
  const rex::system::util::XdbfGameData db = ks ? ks->title_xdbf() : rex::system::util::XdbfGameData(nullptr, 0);
  if (!db.is_valid()) {
    diag_.failure_reason = "XDBF container missing or invalid in default.xex";
    REXLOG_WARN("Launcher achievements: XDBF validation failed (source={}, variant={}): {}", diag_.source,
                diag_.variant, diag_.failure_reason);
    if (entries_.empty()) {
      state_ = AchievementCatalogState::kMetadataInvalid;
    }
    return;
  }

  auto loaded = ExtractFromXdbf(db, &ks->achievements(), request.xbox_language, &diag_.resolved_language,
                                &diag_.icons_available);
  if (loaded.empty()) {
    diag_.failure_reason = "XDBF contains no valid achievement records";
    REXLOG_WARN("Launcher achievements: {} (source={}, variant={})", diag_.failure_reason, diag_.source,
                diag_.variant);
    if (entries_.empty()) {
      state_ = AchievementCatalogState::kMetadataInvalid;
    }
    return;
  }

  if (immediate_drawer_) {
    temp->icons = std::make_unique<rex::ui::AchievementIconCache>(immediate_drawer_, &temp->runtime);
  }
  temp_ = std::move(temp);
  entries_ = std::move(loaded);
  const AchievementTotals totals = TotalAchievements(entries_);
  diag_.definitions_loaded = totals.total;
  diag_.gamerscore_total = totals.gamerscore_total;
  state_ = AchievementCatalogState::kReady;
  REXLOG_INFO("Launcher achievements: loaded {} definitions ({}G, {} icons, lang {}->{}, variant={}, source={})",
              diag_.definitions_loaded, diag_.gamerscore_total, diag_.icons_available, diag_.requested_language,
              diag_.resolved_language, diag_.variant, diag_.source);
}

}  // namespace crackdown

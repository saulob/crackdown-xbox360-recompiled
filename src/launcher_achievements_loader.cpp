#include "launcher_achievements_loader.h"

#include "launcher_l10n.h"
#include "localization/text_catalog.h"

#include <algorithm>
#include <cctype>
#include <format>
#include <fstream>
#include <functional>
#include <utility>

#include <toml++/toml.hpp>

#include <rex/filesystem/file_system_factory.h>
#include <rex/kernel/title_runtime.h>
#include <rex/kernel/types/content.h>
#include <rex/result.h>
#include <rex/logging/log_category.h>
#include <rex/module.h>
#include <rex/xam/achievement_manager.h>

namespace crackdown {
namespace {

namespace fs = std::filesystem;

fs::path FindDefaultXex(const fs::path& game_dir) {
  std::error_code ec;
  for (const char* name : {"default.xex", "Default.xex"}) {
    const fs::path candidate = game_dir / name;
    if (fs::is_regular_file(candidate, ec) && !ec) {
      return candidate;
    }
  }
  return {};
}

std::string Lower(std::string text) {
  std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return char(std::tolower(c)); });
  return text;
}

// Finds a child of `dir` by name ignoring case, so a Linux user directory written as "Achievements" still resolves.
fs::path FindChildNoCase(const fs::path& dir, const std::string& name) {
  std::error_code ec;
  const fs::path exact = dir / name;
  if (fs::exists(exact, ec)) {
    return exact;
  }
  const std::string wanted = Lower(name);
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    if (Lower(it->path().filename().string()) == wanted) {
      return it->path();
    }
  }
  return {};
}

// <user_dir>/achievements/<TITLEID>.toml: [unlocked.<id>] tables or an id array, as the SDK reads them. Missing or
// unreadable means nothing unlocked.
std::unordered_set<uint32_t> ReadUnlockedIds(const fs::path& user_dir, uint32_t title_id) {
  std::unordered_set<uint32_t> ids;
  if (user_dir.empty()) {
    return ids;
  }
  const fs::path dir = FindChildNoCase(user_dir, "achievements");
  if (dir.empty()) {
    return ids;
  }
  const fs::path file = FindChildNoCase(dir, std::format("{:08X}.toml", title_id));
  if (file.empty()) {
    return ids;
  }
  toml::table parsed;
  try {
    parsed = toml::parse_file(file.string());
  } catch (const std::exception&) {
    REXLOG_WARN("Launcher achievements: unlock file unreadable: {}", file.string());
    return ids;
  }
  if (const toml::table* unlocked = parsed["unlocked"].as_table()) {
    for (const auto& [key, value] : *unlocked) {
      (void)value;
      try {
        if (const uint32_t id = static_cast<uint32_t>(std::stoul(std::string(key.str())))) {
          ids.insert(id);
        }
      } catch (...) {
      }
    }
  } else if (const toml::array* list = parsed["unlocked"].as_array()) {
    for (const toml::node& node : *list) {
      if (const auto id = node.value<int64_t>(); id && *id > 0 && *id <= UINT32_MAX) {
        ids.insert(static_cast<uint32_t>(*id));
      }
    }
  }
  return ids;
}

struct StaticXdbf {
  rex::filesystem::XEXTitleXDBF title;
  std::string failure;
};

StaticXdbf ReadXdbfFromXex(const fs::path& xex_path) {
  StaticXdbf out;
  auto* factory = REX_INTERFACE(rex::filesystem::IFileSystemFactory);
  if (!factory) {
    out.failure = "file system factory unavailable";
    return out;
  }
  std::vector<uint8_t> file;
  {
    std::ifstream stream(xex_path, std::ios::binary | std::ios::ate);
    if (!stream) {
      out.failure = "default.xex could not be opened";
      return out;
    }
    file.resize(size_t(stream.tellg()));
    stream.seekg(0);
    stream.read(reinterpret_cast<char*>(file.data()), std::streamsize(file.size()));
  }
  auto opened = factory->OpenXEXTitleXDBF(std::span<const uint8_t>(file));
  if (!opened) {
    out.failure = opened.error().category == rex::ErrorCategory::kNotFound ? "default.xex has no title resource"
                                                                           : "default.xex header is invalid";
    return out;
  }
  out.title = std::move(*opened);
  if (!out.title.xdbf || !out.title.xdbf->IsValid()) {
    out.title.xdbf.reset();
    out.failure = "XDBF container missing or invalid in default.xex";
  }
  return out;
}

}  // namespace

void TranslateAchievement(rex::Achievement& info) {
  const localization::Catalog& catalog = localization::PortugueseCatalog(localization::CatalogKind::kAchievements);
  const std::string id = std::to_string(info.id);
  for (auto [field, text] : {std::pair{"|label", &info.label}, std::pair{"|description", &info.description},
                             std::pair{"|unachieved", &info.unachieved_description}}) {
    if (const std::string* translated = localization::Translate(catalog, id + field, *text, nullptr)) {
      *text = *translated;
    }
  }
}

AchievementCatalogTranslation TranslateAchievementCatalog(rex::xam::IAchievementManager& manager) {
  AchievementCatalogTranslation result;
  std::vector<rex::Achievement> catalog = manager.ListAchievements();
  result.total = int(catalog.size());
  for (rex::Achievement& info : catalog) {
    const rex::Achievement english = info;
    TranslateAchievement(info);
    if (info.label != english.label || info.description != english.description ||
        info.unachieved_description != english.unachieved_description) {
      ++result.translated;
    }
  }
  if (result.translated > 0 && !manager.RegisterAchievements(catalog)) {
    result.translated = 0;
    result.failed = true;
  }
  return result;
}

std::vector<AchievementEntry> ReadAchievementEntries(const rex::filesystem::IXDBFTitleData& xdbf,
                                                     uint32_t requested_language,
                                                     const std::function<bool(uint32_t)>& unlocked,
                                                     AchievementIconCache* icons, uint32_t* resolved_language,
                                                     int* icons_available) {
  const rex::kernel::XLanguage lang =
      xdbf.GetSupportedLanguage(rex::kernel::ToXLanguage(requested_language));
  if (resolved_language) {
    *resolved_language = static_cast<uint32_t>(lang);
  }
  int available = 0;
  std::vector<AchievementEntry> entries;
  for (const auto& raw : xdbf.GetAchievements()) {
    if (uint16_t(raw.id) == 0) {
      continue;
    }
    rex::Achievement info;
    info.id = uint16_t(raw.id);
    info.label = xdbf.GetStringTableEntry(lang, uint16_t(raw.label_id));
    info.description = xdbf.GetStringTableEntry(lang, uint16_t(raw.description_id));
    info.unachieved_description = xdbf.GetStringTableEntry(lang, uint16_t(raw.unachieved_id));
    if (PortugueseBrazilSelected() && lang == rex::kernel::XLanguage::kEnglish) {
      TranslateAchievement(info);
    }
    info.image_id = uint32_t(raw.image_id);
    info.gamerscore = uint16_t(raw.gamerscore);
    info.flags = uint32_t(raw.flags);
    if (info.image_id != 0) {
      if (icons) {
        available += icons->AddFromXdbf(xdbf, info.image_id);
      } else if (xdbf.GetEntry(rex::filesystem::XDBFSection::kImage, info.image_id)) {
        ++available;
      }
    }
    const bool is_unlocked = unlocked ? unlocked(info.id) : false;
    info.unlocked = is_unlocked;
    entries.push_back({std::move(info), is_unlocked});
  }
  if (icons_available) {
    *icons_available = available;
  }
  return entries;
}

LauncherAchievementsLoader::LauncherAchievementsLoader(rex::kernel::TitleRuntime* live_runtime)
    : live_runtime_(live_runtime) {}

LauncherAchievementsLoader::~LauncherAchievementsLoader() { Reset(); }

void LauncherAchievementsLoader::Invalidate(const char* reason) {
  dirty_ = true;
  REXLOG_INFO("Launcher achievements: cache invalidated ({})", reason ? reason : "unspecified");
}

void LauncherAchievementsLoader::Reset() {
  icons_.Clear();
  dirty_ = true;
  has_request_ = false;
}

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
    entries_.clear();
    icons_.Clear();
    state_ = AchievementCatalogState::kGameNotInstalled;
    diag_.source = "none";
    return;
  }

  if (live_runtime_) {
    LoadFromLiveRuntime(request);
  } else {
    LoadFromGameFiles(request);
  }
}

bool LauncherAchievementsLoader::Publish(std::vector<AchievementEntry> loaded) {
  if (loaded.empty()) {
    diag_.failure_reason = "XDBF contains no valid achievement records";
    REXLOG_WARN("Launcher achievements: {} (source={}, variant={})", diag_.failure_reason, diag_.source,
                diag_.variant);
    if (entries_.empty()) {
      state_ = AchievementCatalogState::kMetadataInvalid;
    }
    return false;
  }
  entries_ = std::move(loaded);
  const AchievementTotals totals = TotalAchievements(entries_);
  diag_.definitions_loaded = totals.total;
  diag_.gamerscore_total = totals.gamerscore_total;
  state_ = AchievementCatalogState::kReady;
  REXLOG_INFO("Launcher achievements: loaded {} definitions ({}G, {} icons, lang {}->{}, variant={}, source={})",
              diag_.definitions_loaded, diag_.gamerscore_total, diag_.icons_available, diag_.requested_language,
              diag_.resolved_language, diag_.variant, diag_.source);
  return true;
}

void LauncherAchievementsLoader::LoadFromLiveRuntime(const AchievementLoadRequest& request) {
  diag_.source = "live_runtime_xdbf";
  const auto db = live_runtime_->GetTitleXDBF();
  if (!db || !db->IsValid()) {
    diag_.failure_reason = "XDBF container missing or invalid in loaded XEX";
    REXLOG_WARN("Launcher achievements: XDBF validation failed (source={}, variant={}): {}", diag_.source,
                diag_.variant, diag_.failure_reason);
    if (entries_.empty()) {
      state_ = AchievementCatalogState::kMetadataInvalid;
    }
    return;
  }
  rex::xam::IAchievementManager& manager = live_runtime_->GetAchievementManager();
  icons_.Clear();
  Publish(ReadAchievementEntries(
      *db, request.xbox_language, [&manager](uint32_t id) { return manager.IsUnlocked(id); }, &icons_,
      &diag_.resolved_language, &diag_.icons_available));
}

void LauncherAchievementsLoader::LoadFromGameFiles(const AchievementLoadRequest& request) {
  diag_.source = "default_xex_xdbf";
  const fs::path xex_path = FindDefaultXex(request.game_dir);
  if (xex_path.empty()) {
    diag_.failure_reason = "default.xex not found in installed game directory";
    REXLOG_WARN("Launcher achievements: metadata unavailable ({})", diag_.failure_reason);
    if (entries_.empty()) {
      state_ = AchievementCatalogState::kMetadataUnavailable;
    }
    return;
  }
  StaticXdbf xdbf = ReadXdbfFromXex(xex_path);
  if (!xdbf.title.xdbf) {
    diag_.failure_reason = xdbf.failure;
    REXLOG_WARN("Launcher achievements: {} (variant={})", diag_.failure_reason, diag_.variant);
    if (entries_.empty()) {
      state_ = xdbf.failure.find("XDBF") != std::string::npos ? AchievementCatalogState::kMetadataInvalid
                                                              : AchievementCatalogState::kMetadataUnavailable;
    }
    return;
  }
  const std::unordered_set<uint32_t> unlocked = ReadUnlockedIds(request.user_dir, xdbf.title.title_id);
  icons_.Clear();
  Publish(ReadAchievementEntries(
      *xdbf.title.xdbf, request.xbox_language, [&unlocked](uint32_t id) { return unlocked.count(id) != 0; }, &icons_,
      &diag_.resolved_language, &diag_.icons_available));
}

}  // namespace crackdown

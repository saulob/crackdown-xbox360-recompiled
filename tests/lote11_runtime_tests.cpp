// Headless runtime-linked tests for Lote 11 (real ReXGlue XDBF reader, AchievementManager, UserProfile).
// Uses isolated temporary directories only; never touches real user_data or opens windows.

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <rex/app/app.h>
#include <rex/cli.h>
#include <rex/filesystem/file_system_factory.h>
#include <rex/init.h>
#include <rex/filesystem/xdbf.h>
#include <rex/kernel/types/content.h>
#include <rex/logging/logger.h>
#include <rex/xam/achievement_manager.h>
#include <rex/xam/user_display_name.h>
#include <rex/xam/user_profile.h>

#include "launcher_achievements_loader.h"
#include "setting_access.h"
#include "xam/achievement_manager.h"
#include "test_isolation.h"

namespace fs = std::filesystem;

namespace {

int g_failures = 0;

rex::filesystem::IFileSystemFactory* g_files = nullptr;

void Expect(bool cond, const char* expr, int line) {
  if (!cond) {
    std::printf("  FAIL line %d: %s\n", line, expr);
    std::fflush(stdout);
    ++g_failures;
  }
}

#define EXPECT(expr) Expect(static_cast<bool>(expr), #expr, __LINE__)

void AppendBE16(std::vector<uint8_t>& buf, uint16_t v) {
  buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
  buf.push_back(static_cast<uint8_t>(v & 0xFF));
}

void AppendBE32(std::vector<uint8_t>& buf, uint32_t v) {
  buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
  buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
  buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
  buf.push_back(static_cast<uint8_t>(v & 0xFF));
}

void AppendBE64(std::vector<uint8_t>& buf, uint64_t v) {
  AppendBE32(buf, static_cast<uint32_t>(v >> 32));
  AppendBE32(buf, static_cast<uint32_t>(v & 0xFFFFFFFFu));
}

struct SyntheticEntry {
  uint16_t section;
  uint64_t id;
  std::vector<uint8_t> data;
};

std::vector<uint8_t> BuildXstr(const std::vector<std::pair<uint16_t, std::string>>& strings) {
  std::vector<uint8_t> out;
  AppendBE32(out, 0x58535452u);  // "XSTR"
  AppendBE32(out, 1);            // version
  AppendBE32(out, 0);            // size placeholder
  AppendBE16(out, static_cast<uint16_t>(strings.size()));
  for (const auto& [id, text] : strings) {
    AppendBE16(out, id);
    AppendBE16(out, static_cast<uint16_t>(text.size()));
    out.insert(out.end(), text.begin(), text.end());
  }
  return out;
}

std::vector<uint8_t> BuildXach(uint16_t id, uint16_t label_id, uint16_t desc_id, uint16_t unach_id,
                               uint32_t image_id, uint16_t gamerscore, uint32_t flags) {
  std::vector<uint8_t> out;
  AppendBE32(out, 0x58414348u);  // "XACH"
  AppendBE32(out, 1);            // version
  AppendBE32(out, 0);            // size placeholder
  AppendBE16(out, 1);            // count
  AppendBE16(out, id);
  AppendBE16(out, label_id);
  AppendBE16(out, desc_id);
  AppendBE16(out, unach_id);
  AppendBE32(out, image_id);
  AppendBE16(out, gamerscore);
  AppendBE16(out, 0);
  AppendBE32(out, flags);
  AppendBE32(out, 0);
  AppendBE32(out, 0);
  AppendBE32(out, 0);
  AppendBE32(out, 0);
  return out;
}

std::vector<uint8_t> BuildXstc(uint32_t default_lang) {
  std::vector<uint8_t> out;
  AppendBE32(out, 0x58535443u);  // "XSTC"
  AppendBE32(out, 1);
  AppendBE32(out, 4);
  AppendBE32(out, default_lang);
  return out;
}

std::vector<uint8_t> BuildXdbf(const std::vector<SyntheticEntry>& entries) {
  std::vector<uint8_t> out;
  AppendBE32(out, 0x58444246u);  // "XDBF"
  AppendBE32(out, 0x00010000u);  // version
  AppendBE32(out, static_cast<uint32_t>(entries.size()));
  AppendBE32(out, static_cast<uint32_t>(entries.size()));
  AppendBE32(out, 0);  // free_count
  AppendBE32(out, 0);  // free_used

  uint32_t offset = 0;
  for (const auto& e : entries) {
    AppendBE16(out, e.section);
    AppendBE64(out, e.id);
    AppendBE32(out, offset);
    AppendBE32(out, static_cast<uint32_t>(e.data.size()));
    offset += static_cast<uint32_t>(e.data.size());
  }
  for (const auto& e : entries) {
    out.insert(out.end(), e.data.begin(), e.data.end());
  }
  return out;
}

void TestXdbfValidAndMalformed() {
  using rex::filesystem::XDBFSection;
  using rex::kernel::XLanguage;

  std::vector<SyntheticEntry> entries;
  entries.push_back({static_cast<uint16_t>(XDBFSection::kMetadata), 0x58535443u, BuildXstc(1)});
  entries.push_back({static_cast<uint16_t>(XDBFSection::kStringTable), 1,
                     BuildXstr({{0x8000, "Synthetic Title"}, {1, "First"}, {2, "Earned"}, {3, "Locked"}})});
  entries.push_back({static_cast<uint16_t>(XDBFSection::kStringTable), 4,
                     BuildXstr({{0x8000, "Titre Synthetique"}, {1, "Premier"}, {2, "Gagne"}, {3, "Bloque"}})});
  entries.push_back({static_cast<uint16_t>(XDBFSection::kMetadata), 0x58414348u,
                     BuildXach(7, 1, 2, 3, 42, 25, 0x9)});
  entries.push_back({static_cast<uint16_t>(XDBFSection::kImage), 42, {0x89, 0x50, 0x4E, 0x47}});

  const auto valid_buf = BuildXdbf(entries);
  auto db_owner = g_files->OpenXDBF(valid_buf.data(), valid_buf.size());
  const auto& db = *db_owner;
  EXPECT(db.IsValid());
  EXPECT(db.GetDefaultLanguage() == XLanguage::kEnglish);
  EXPECT(db.GetSupportedLanguage(XLanguage::kFrench) == XLanguage::kFrench);
  EXPECT(db.GetSupportedLanguage(XLanguage::kJapanese) == XLanguage::kEnglish);
  EXPECT(db.GetTitle(XLanguage::kEnglish) == "Synthetic Title");
  EXPECT(db.GetTitle(XLanguage::kFrench) == "Titre Synthetique");

  const auto achs = db.GetAchievements();
  EXPECT(achs.size() == 1);
  if (achs.size() == 1) {
    EXPECT(achs[0].id == 7);
    EXPECT(achs[0].gamerscore == 25);
    EXPECT(achs[0].image_id == 42);
    EXPECT(db.GetStringTableEntry(XLanguage::kFrench, achs[0].label_id) == "Premier");
  }
  const auto icon = db.GetEntry(XDBFSection::kImage, 42);
  EXPECT(icon.buffer != nullptr && icon.size == 4);

  // Malformed: null, truncated, overflow entry_count, out-of-bounds offset.
  EXPECT(!g_files->OpenXDBF(nullptr, 0)->IsValid());
  EXPECT(!g_files->OpenXDBF(valid_buf.data(), 8)->IsValid());

  std::vector<uint8_t> overflow_buf(24, 0);
  overflow_buf[0] = 'X';
  overflow_buf[1] = 'D';
  overflow_buf[2] = 'B';
  overflow_buf[3] = 'F';
  overflow_buf[8] = 0xFF;
  overflow_buf[9] = 0xFF;
  overflow_buf[10] = 0xFF;
  overflow_buf[11] = 0xFF;
  EXPECT(!g_files->OpenXDBF(overflow_buf.data(), overflow_buf.size())->IsValid());

  auto oob_buf = valid_buf;
  // Corrupt first entry's offset (header=24, section=2, id=8 -> offset at byte 34) to 0x7FFFFFFF.
  oob_buf[34] = 0x7F;
  oob_buf[35] = 0xFF;
  auto oob_db = g_files->OpenXDBF(oob_buf.data(), oob_buf.size());
  EXPECT(oob_db->IsValid());
  EXPECT(oob_db->GetEntry(XDBFSection::kMetadata, 0x58535443u).buffer == nullptr);
}

void TestAchievementManagerPersistenceAndNotifications() {
  auto iso = crackdown::test_isolation::IsolatedTempDir::Create("lote11_ach_rt", fs::path(CRACKDOWN_REPO_ROOT));
  EXPECT(iso.ok());
  const fs::path save_file = iso.path() / "achievements" / "4D5307DC.toml";

  rex::xam::AchievementManager mgr;
  rex::Achievement info;
  info.id = 1;
  info.label = "Agency Agent";
  info.description = "Complete mission";
  info.gamerscore = 20;
  info.flags = 0x9;
  EXPECT(mgr.RegisterAchievement(info));
  mgr.SetUnlockSavePath(save_file);

  std::atomic<int> notifications{0};
  const auto notification_guard =
      mgr.RegisterNotificationCallback([&](const rex::xam::AchievementEvent&) { ++notifications; });

  EXPECT(mgr.UnlockAchievement(999, rex::xam::AchievementNotification::kShow) ==
         rex::xam::AchievementUnlockResult::kUnknownAchievement);
  EXPECT(notifications.load() == 0);

  EXPECT(mgr.UnlockAchievement(1, rex::xam::AchievementNotification::kShow) ==
         rex::xam::AchievementUnlockResult::kUnlocked);
  EXPECT(notifications.load() == 1);
  const uint64_t first_time = mgr.GetUnlockTime(1).value_or(0);
  EXPECT(first_time != 0);
  EXPECT(fs::exists(save_file));
  EXPECT(!fs::exists(fs::path(save_file.string() + ".tmp")));

  // Duplicate unlock suppresses notification and preserves timestamp.
  EXPECT(mgr.UnlockAchievement(1, rex::xam::AchievementNotification::kShow) ==
         rex::xam::AchievementUnlockResult::kAlreadyUnlocked);
  EXPECT(notifications.load() == 1);
  EXPECT(mgr.GetUnlockTime(1).value_or(0) == first_time);

  // Reload in a fresh manager: restores unlock + timestamp with zero notifications.
  rex::xam::AchievementManager reloaded;
  std::atomic<int> reload_notifications{0};
  const auto reload_guard =
      reloaded.RegisterNotificationCallback([&](const rex::xam::AchievementEvent&) { ++reload_notifications; });
  EXPECT(reloaded.RegisterAchievement(info));
  reloaded.SetUnlockSavePath(save_file);
  reloaded.LoadUnlockState();
  EXPECT(reloaded.IsUnlocked(1));
  EXPECT(reloaded.GetUnlockTime(1).value_or(0) == first_time);
  EXPECT(reload_notifications.load() == 0);

  // Malformed key alongside valid key does not discard valid unlock.
  {
    std::ofstream out(save_file, std::ios::binary | std::ios::app);
    out << "[unlocked.not_a_number]\nfiletime = 123\n";
  }
  rex::xam::AchievementManager resilient;
  resilient.SetUnlockSavePath(save_file);
  resilient.LoadUnlockState();
  EXPECT(resilient.IsUnlocked(1));
  EXPECT(resilient.GetUnlockTime(1).value_or(0) == first_time);
  EXPECT(iso.SafeCleanup(fs::path(CRACKDOWN_REPO_ROOT)));
}

void TestAchievementCatalogTranslatedInPlace() {
  rex::xam::AchievementManager mgr;
  rex::Achievement known;
  known.id = 10;
  known.label = "Agency Explosives Expert";
  known.description = "Bomb your way to a 4-star Explosives rating";
  known.unachieved_description = known.description;
  known.gamerscore = 20;
  rex::Achievement unknown;
  unknown.id = 999;
  unknown.label = "Not in the catalog";
  EXPECT(mgr.RegisterAchievement(known));
  EXPECT(mgr.RegisterAchievement(unknown));
  EXPECT(mgr.UnlockAchievement(10) == rex::xam::AchievementUnlockResult::kUnlocked);

  const auto first = crackdown::TranslateAchievementCatalog(mgr);
  EXPECT(first.total == 2 && first.translated == 1 && !first.failed);
  const auto listed = mgr.ListAchievements();
  EXPECT(listed.size() == 2 && listed[0].id == 10 && listed[1].id == 999);
  EXPECT(listed[0].label == "Perito em Explosivos");
  EXPECT(listed[0].description == "Exploda tudo até alcançar 4 estrelas em Explosivos");
  EXPECT(listed[0].unachieved_description == listed[0].description);
  EXPECT(listed[0].gamerscore == 20);
  EXPECT(listed[1].label == "Not in the catalog");
  EXPECT(mgr.IsUnlocked(10) && !mgr.IsUnlocked(999));

  // Translated text no longer matches an English record, so a second pass changes nothing.
  const auto second = crackdown::TranslateAchievementCatalog(mgr);
  EXPECT(second.translated == 0 && !second.failed);
  EXPECT(mgr.ListAchievements()[0].label == "Perito em Explosivos");
}

void TestUserProfileLocalDisplayName() {
  rex::xam::UserProfile profile;
  EXPECT(profile.GetXUID() == 0xB13EBABEBABEBABEULL);
  EXPECT(profile.GetProfileID() == "User");
  EXPECT(profile.GetSigninState() == 1);

  std::string name;
  crackdown::SetSettingText("local_player_1_name", "");
  EXPECT(profile.GetDisplayName(0, &name));
  EXPECT(name == "User");
  EXPECT(!profile.GetDisplayName(1, &name));
  EXPECT(!profile.GetDisplayName(4, &name));

  crackdown::SetSettingText("local_player_1_name", "  Agent42  ");
  EXPECT(profile.GetDisplayName(0, &name));
  EXPECT(name == "Agent42");
  EXPECT(profile.GetProfileID() == "User");

  crackdown::SetSettingText("local_player_1_name", "");
}

void TestLauncherAchievementsLoaderLifecycleAndRealXdbf() {
  using namespace crackdown;
  const fs::path repo_root(CRACKDOWN_REPO_ROOT);
  auto iso = crackdown::test_isolation::IsolatedTempDir::Create("lote11_loader_rt", repo_root);
  EXPECT(iso.ok());

  const fs::path fake_game_dir = iso.path() / "game_empty";
  const fs::path iso_user_dir = iso.path() / "user_data";
  fs::create_directories(fake_game_dir);
  fs::create_directories(iso_user_dir);

  LauncherAchievementsLoader loader;

  // The pre-launch loader never constructs a title runtime; only an injected live runtime is read.
  {
    std::ifstream in(repo_root / "src" / "launcher_achievements_loader.cpp", std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    EXPECT(!text.empty());
    EXPECT(text.find("make_unique<rex::kernel::TitleRuntime") == std::string::npos);
    EXPECT(text.find("rex::kernel::TitleRuntime runtime") == std::string::npos);
    EXPECT(text.find("live_runtime_->") != std::string::npos);
  }

  // 1. Launcher starts without installed game.
  AchievementLoadRequest req{fake_game_dir, iso_user_dir, {}, false, false, 1};
  loader.EnsureLoaded(req);
  EXPECT(loader.state() == AchievementCatalogState::kGameNotInstalled);
  EXPECT(loader.diagnostics().source == "none");
  EXPECT(loader.icons()->count() == 0);
  const uint64_t r0 = loader.refresh_count();
  // Repeated access without state change does not refresh.
  loader.EnsureLoaded(req);
  EXPECT(loader.refresh_count() == r0);

  // 2. Installed game directory missing default.xex -> kMetadataUnavailable (NOT kGameNotInstalled).
  req.game_ready = true;
  loader.EnsureLoaded(req);
  EXPECT(loader.state() == AchievementCatalogState::kMetadataUnavailable);
  EXPECT(loader.diagnostics().source == "default_xex_xdbf");
  EXPECT(loader.icons()->count() == 0);
  EXPECT(loader.refresh_count() == r0 + 1);

  // 3. Installed game directory with invalid default.xex -> safe failure, not kGameNotInstalled.
  {
    std::ofstream bad(fake_game_dir / "default.xex", std::ios::binary | std::ios::trunc);
    bad << "NOT_A_VALID_XEX2";
  }
  loader.Invalidate("corrupt_xex_test");
  loader.EnsureLoaded(req);
  EXPECT(loader.state() == AchievementCatalogState::kMetadataUnavailable ||
         loader.state() == AchievementCatalogState::kMetadataInvalid);
  EXPECT(loader.diagnostics().source == "default_xex_xdbf");
  EXPECT(loader.icons()->count() == 0);

  // 4. Optional read-only validation against real local Base and TU6 XEX metadata (never modifies game files).
  const fs::path real_base_dir = repo_root / "game" / "assets";
  const fs::path real_tu6_dir = repo_root / "out" / "tu6" / "game";
  std::error_code ec;
  if (fs::is_regular_file(real_base_dir / "default.xex", ec) && !ec) {
    // Simulate post-install refresh while launcher remains open.
    AchievementLoadRequest base_req{real_base_dir, iso_user_dir, {}, true, false, 1};
    loader.Invalidate("game_installed");
    loader.EnsureLoaded(base_req);
    EXPECT(loader.state() == AchievementCatalogState::kReady);
    EXPECT(loader.diagnostics().source == "default_xex_xdbf");
    EXPECT(loader.icons()->count() == loader.diagnostics().icons_available);
    EXPECT(loader.icons()->count() > 0);
    const auto base_totals = TotalAchievements(loader.entries());
    const auto base_diag = loader.diagnostics();
    std::printf("  [READ-ONLY BASE XDBF] count=%d gamerscore=%dG icons=%d lang=%u->%u\n",
                base_totals.total, base_totals.gamerscore_total, base_diag.icons_available,
                base_diag.requested_language, base_diag.resolved_language);
    EXPECT(base_totals.total > 0);
    EXPECT(base_totals.gamerscore_total > 0);
    EXPECT(base_diag.icons_available > 0);

    // Repeated access is cached.
    const uint64_t r_base = loader.refresh_count();
    loader.EnsureLoaded(base_req);
    EXPECT(loader.refresh_count() == r_base);

    // Language switch triggers refresh.
    AchievementLoadRequest fr_req = base_req;
    fr_req.xbox_language = 4;  // French
    loader.EnsureLoaded(fr_req);
    EXPECT(loader.state() == AchievementCatalogState::kReady);
    EXPECT(loader.refresh_count() == r_base + 1);
    std::printf("  [READ-ONLY BASE FR]   count=%d lang=%u->%u first='%s'\n",
                loader.diagnostics().definitions_loaded, loader.diagnostics().requested_language,
                loader.diagnostics().resolved_language,
                loader.entries().empty() ? "" : loader.entries().front().info.label.c_str());

    // Existing unlock preservation in isolated user_dir.
    const uint32_t sample_id = loader.entries().front().info.id;
    {
      fs::create_directories(iso_user_dir / "achievements");
      std::ofstream out(iso_user_dir / "achievements" / "4D5307DC.toml", std::ios::binary | std::ios::trunc);
      out << "[unlocked." << sample_id << "]\nfiletime = 133000000000000000\n";
    }
    loader.Invalidate("unlock_reload");
    loader.EnsureLoaded(base_req);
    EXPECT(loader.state() == AchievementCatalogState::kReady);
    EXPECT(TotalAchievements(loader.entries()).unlocked == 1);

    // Failed refresh preserves valid cached metadata.
    AchievementLoadRequest broken_req = base_req;
    broken_req.game_dir = iso.path() / "missing_dir";
    loader.EnsureLoaded(broken_req);
    EXPECT(loader.state() == AchievementCatalogState::kReady);
    EXPECT(TotalAchievements(loader.entries()).total == base_totals.total);

    // TU6 variant check if Default.xexp is present locally.
    if (fs::is_regular_file(real_tu6_dir / "Default.xexp", ec) && !ec) {
      AchievementLoadRequest tu6_req{real_base_dir, iso_user_dir, real_tu6_dir, true, true, 1};
      loader.EnsureLoaded(tu6_req);
      EXPECT(loader.state() == AchievementCatalogState::kReady);
      const auto tu6_totals = TotalAchievements(loader.entries());
      const auto tu6_diag = loader.diagnostics();
      std::printf("  [READ-ONLY TU6 XDBF]  count=%d gamerscore=%dG icons=%d lang=%u->%u\n",
                  tu6_totals.total, tu6_totals.gamerscore_total, tu6_diag.icons_available,
                  tu6_diag.requested_language, tu6_diag.resolved_language);
      EXPECT(tu6_totals.total >= base_totals.total);
      EXPECT(tu6_totals.gamerscore_total >= base_totals.gamerscore_total);
      EXPECT(tu6_totals.unlocked == 1);
    }

    // Reset releases the icon cache so a fresh load starts clean and never needs a running title.
    loader.Reset();
    EXPECT(loader.icons()->count() == 0);
    loader.EnsureLoaded(base_req);
    EXPECT(loader.state() == AchievementCatalogState::kReady);
    EXPECT(loader.diagnostics().source == "default_xex_xdbf");
    EXPECT(loader.icons()->count() > 0);
    loader.Reset();
    EXPECT(loader.icons()->count() == 0);
  }

  EXPECT(iso.SafeCleanup(repo_root));
}

class HostApp final : public rex::app::App {
 public:
  HostApp() : App("crackdown_lote11_runtime_tests") {}
};

}  // namespace

int main() {
  auto root = crackdown::test_isolation::IsolatedTempDir::Create("lote11_runtime_app", fs::path(CRACKDOWN_REPO_ROOT));
  if (!root.ok()) {
    std::printf("FAIL: crackdown_lote11_runtime_tests (isolated app root)\n");
    return 1;
  }
  HostApp app;
  const std::string root_argument = "--app.root=" + root.path().string();
  if (!app.Init(rex::CLIArgList::Parse(std::vector<std::string>{root_argument}))) {
    std::printf("FAIL: crackdown_lote11_runtime_tests (app init)\n");
    return 1;
  }
  g_files = REX_INTERFACE(rex::filesystem::IFileSystemFactory);
  if (!g_files) {
    std::printf("FAIL: crackdown_lote11_runtime_tests (file system factory)\n");
    app.Shutdown();
    return 1;
  }
  TestXdbfValidAndMalformed();
  TestAchievementManagerPersistenceAndNotifications();
  TestAchievementCatalogTranslatedInPlace();
  TestUserProfileLocalDisplayName();
  TestLauncherAchievementsLoaderLifecycleAndRealXdbf();
  app.Shutdown();
  REX_LOGGER().DetachFile();
  EXPECT(root.SafeCleanup(fs::path(CRACKDOWN_REPO_ROOT)));
  if (g_failures == 0) {
    std::printf("PASS: crackdown_lote11_runtime_tests\n");
    return 0;
  }
  std::printf("FAIL: crackdown_lote11_runtime_tests (%d failure(s))\n", g_failures);
  return 1;
}

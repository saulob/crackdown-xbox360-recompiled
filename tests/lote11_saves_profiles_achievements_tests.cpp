#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "check.h"
#include "language_setting.h"
#include "launcher_achievements.h"
#include "launcher_l10n.h"
#include "player_name.h"
#include "save_compat.h"
#include "save_generation.h"
#include "test_isolation.h"
#include "user_data.h"

namespace fs = std::filesystem;

namespace {

fs::path RepoRoot() { return fs::path(CRACKDOWN_REPO_ROOT); }

std::vector<uint8_t> MakeChunk(uint32_t version, uint32_t type, const std::vector<uint8_t>& payload) {
  std::vector<uint8_t> out(20 + payload.size(), 0);
  auto put_be32 = [&](size_t off, uint32_t v) {
    out[off + 0] = static_cast<uint8_t>((v >> 24) & 0xFF);
    out[off + 1] = static_cast<uint8_t>((v >> 16) & 0xFF);
    out[off + 2] = static_cast<uint8_t>((v >> 8) & 0xFF);
    out[off + 3] = static_cast<uint8_t>(v & 0xFF);
  };
  put_be32(0, 0x4352414Bu);  // "CRAK"
  put_be32(4, version);
  put_be32(8, type);
  put_be32(12, 0);
  put_be32(16, static_cast<uint32_t>(payload.size()));
  for (size_t i = 0; i < payload.size(); ++i) {
    out[20 + i] = payload[i];
  }
  return out;
}

void WriteBytes(const fs::path& path, const std::vector<uint8_t>& bytes) {
  fs::create_directories(path.parent_path());
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

void WriteSyntheticSave(const fs::path& user_root, uint32_t version, uint32_t chunk_type,
                        const std::vector<uint8_t>& payload) {
  auto profile = MakeChunk(version, 2, payload);
  WriteBytes(crackdown::ProfileBlobPath(user_root), profile);

  auto body = MakeChunk(version, chunk_type, payload);
  auto term = MakeChunk(version, 1, {});
  body.insert(body.end(), term.begin(), term.end());
  WriteBytes(crackdown::CampaignSavePath(user_root), body);
  WriteBytes(crackdown::CampaignHeaderPath(user_root), {0x01, 0x02, 0x03, 0x04});
}

void TestIsolatedUserDataPortableAndUnicode() {
  auto iso = crackdown::test_isolation::IsolatedTempDir::Create("lote11_userdata", RepoRoot());
  CHECK(iso.ok());

  const fs::path unicode_port = iso.path() / fs::path(u8"Crackdown \u00C7\u00E3o \u65E5\u672C");
  fs::create_directories(unicode_port);
  const auto sel = crackdown::SelectUserData({unicode_port, {}});
  CHECK(sel.outcome == crackdown::UserDataOutcome::kPortable);
  CHECK(sel.root == unicode_port / "user_data");
  CHECK(fs::is_directory(sel.root));
  const auto msg = crackdown::DescribeUserData(sel);
  CHECK(!msg.warning);
  CHECK(msg.text.find("user_data") != std::string::npos);

  // Explicit root pointing to an existing regular file must be rejected.
  const fs::path blocking_file = iso.path() / "not_a_dir";
  check::WriteText(blocking_file, "file");
  const auto bad_explicit = crackdown::SelectUserData({unicode_port, blocking_file});
  CHECK(bad_explicit.outcome == crackdown::UserDataOutcome::kNotWritable);
  CHECK(crackdown::DescribeUserData(bad_explicit).warning);
  CHECK(iso.SafeCleanup(RepoRoot()));
}

void TestSaveGenerationBaseTu6AndInterruptedRecovery() {
  auto iso = crackdown::test_isolation::IsolatedTempDir::Create("lote11_saves", RepoRoot());
  CHECK(iso.ok());
  const fs::path user_root = iso.path() / "user_data";

  // Base save created and switched to TU6 -> base snapshot preserved.
  WriteSyntheticSave(user_root, 4, 10, {0xAA, 0xBB});
  CHECK(crackdown::CheckSaves(user_root).combined == crackdown::content::SaveCompatibility::kBaseCompatible);

  const auto to_tu6 = crackdown::PrepareSaveGeneration(user_root, crackdown::SaveGeneration::kTitleUpdate6);
  CHECK(to_tu6.ok());
  CHECK(to_tu6.status == crackdown::SaveSwitchStatus::kSwitched);
  CHECK(to_tu6.preserved_snapshot);
  CHECK(crackdown::BaseSaveRestorable(user_root));

  // Simulate TU6 save written on top of live slot, then failed switch back to Base -> TU6 save stays intact.
  WriteSyntheticSave(user_root, 5, 25, {0xCC, 0xDD});
  CHECK(crackdown::CheckSaves(user_root).combined == crackdown::content::SaveCompatibility::kRequiresTitleUpdate6);

  crackdown::SaveFileOps failing_copy;
  failing_copy.copy_file = [](const fs::path&, const fs::path&) { return false; };
  const auto failed_switch =
      crackdown::PrepareSaveGeneration(user_root, crackdown::SaveGeneration::kBase, failing_copy);
  CHECK(failed_switch.blocks_play());
  CHECK(crackdown::CheckSaves(user_root).combined == crackdown::content::SaveCompatibility::kRequiresTitleUpdate6);

  // Normal switch back to Base restores preserved Base snapshot.
  const auto back_to_base = crackdown::PrepareSaveGeneration(user_root, crackdown::SaveGeneration::kBase);
  CHECK(back_to_base.ok());
  CHECK(back_to_base.restored_snapshot);
  CHECK(crackdown::CheckSaves(user_root).combined == crackdown::content::SaveCompatibility::kBaseCompatible);
  CHECK(iso.SafeCleanup(RepoRoot()));
}

void TestPlayerNameValidationAndStorageIsolation() {
  using crackdown::AcceptPlayerNameEdit;
  using crackdown::DisplayPlayerName;
  using crackdown::NormalizePlayerName;
  using crackdown::PlayerNameValidation;
  using crackdown::ValidatePlayerName;

  CHECK(DisplayPlayerName("") == "User");
  CHECK(DisplayPlayerName("   ") == "User");
  CHECK(DisplayPlayerName("  Agent 007  ") == "Agent 007");

  std::string out;
  CHECK(NormalizePlayerName("  Saulo  ", &out) && out == "Saulo");
  CHECK(ValidatePlayerName("123456789012345") == PlayerNameValidation::kOk);
  CHECK(ValidatePlayerName("1234567890123456") == PlayerNameValidation::kTooLong);
  CHECK(ValidatePlayerName("Bad\nName") == PlayerNameValidation::kControlChar);
  CHECK(ValidatePlayerName(std::string("\xFF\xFE", 2)) == PlayerNameValidation::kInvalidUtf8);

  // Valid multi-byte UTF-8 within 15 bytes.
  const std::string utf8_ok = reinterpret_cast<const char*>(u8"Jo\u00E3o");
  CHECK(ValidatePlayerName(utf8_ok) == PlayerNameValidation::kOk);
  CHECK(AcceptPlayerNameEdit("Agent", "1234567890123456") == "Agent");
  CHECK(AcceptPlayerNameEdit("Agent", "") == "");

  // Profile storage path is independent of display name.
  const fs::path root = fs::path("C:/fake_user_data");
  CHECK(crackdown::ProfileDirPath(root).filename() == "User");
}

void TestAchievementsCatalogDeduplicationAndSecretRules() {
  using crackdown::AchievementCatalogState;
  using crackdown::AchievementDescription;
  using crackdown::AchievementEntry;
  using crackdown::ClassifyAchievementCatalog;
  using crackdown::IsSecretLockedAchievement;
  using crackdown::TotalAchievements;

  CHECK(ClassifyAchievementCatalog(false, 0) == AchievementCatalogState::kUnavailable);
  CHECK(ClassifyAchievementCatalog(true, 0) == AchievementCatalogState::kEmpty);
  CHECK(ClassifyAchievementCatalog(true, 5) == AchievementCatalogState::kReady);

  AchievementEntry a1;
  a1.info.id = 10;
  a1.info.gamerscore = 20;
  a1.info.flags = 0x00000009u;  // type=1, SHOWUNACHIEVED=1
  a1.info.description = "Unlocked desc";
  a1.info.unachieved_description = "Locked desc";
  a1.unlocked = true;

  AchievementEntry a1_dup = a1;
  a1_dup.unlocked = true;

  AchievementEntry secret_locked;
  secret_locked.info.id = 20;
  secret_locked.info.gamerscore = 30;
  secret_locked.info.flags = 0x00000001u;  // type=1, SHOWUNACHIEVED=0 (secret)
  secret_locked.info.description = "Defeat the hidden boss";
  secret_locked.info.unachieved_description = "";
  secret_locked.unlocked = false;

  AchievementEntry secret_unlocked = secret_locked;
  secret_unlocked.info.id = 21;
  secret_unlocked.unlocked = true;

  const auto totals = TotalAchievements({a1, a1_dup, secret_locked, secret_unlocked});
  CHECK(totals.total == 3);
  CHECK(totals.unlocked == 2);
  CHECK(totals.gamerscore_total == 80);
  CHECK(totals.gamerscore_earned == 50);

  CHECK(IsSecretLockedAchievement(secret_locked));
  CHECK(AchievementDescription(secret_locked) == "Secret achievement");
  CHECK(!IsSecretLockedAchievement(secret_unlocked));
  CHECK(AchievementDescription(secret_unlocked) == "Defeat the hidden boss");
}

void TestLanguageMappingAndLauncherLocalization() {
  CHECK(crackdown::LanguageFor("en-US").xbox_language == 1);
  CHECK(crackdown::LanguageFor("ja-JP").xbox_language == 2);
  CHECK(crackdown::LanguageFor("de-DE").xbox_language == 3);
  CHECK(crackdown::LanguageFor("fr-FR").xbox_language == 4);
  CHECK(crackdown::LanguageFor("es-ES").xbox_language == 5);
  CHECK(crackdown::LanguageFor("es-LA").xbox_language == 5);
  CHECK(crackdown::LanguageFor("it-IT").xbox_language == 6);
  CHECK(crackdown::LanguageFor("pl-PL").xbox_language == 11);
  CHECK(crackdown::LanguageFor("unknown").xbox_language == 1);

  crackdown::SetLauncherLanguage("pt-BR");
  CHECK(std::string(crackdown::Tr("unlocked")) != "unlocked");
  CHECK(std::string(crackdown::Tr("UNLOCKED")) != "UNLOCKED");
  CHECK(std::string(crackdown::Tr("LOCKED")) != "LOCKED");
  CHECK(std::string(crackdown::Tr("Secret achievement")) != "Secret achievement");
  CHECK(std::string(crackdown::Tr("Player name")) != "Player name");
  CHECK(std::string(crackdown::Tr("Loading achievements...")) != "Loading achievements...");
  CHECK(std::string(crackdown::Tr("Achievement metadata could not be loaded from the installed game files.")) !=
        "Achievement metadata could not be loaded from the installed game files.");
  CHECK(std::string(crackdown::Tr("Achievement metadata in the installed game files is invalid or unsupported.")) !=
        "Achievement metadata in the installed game files is invalid or unsupported.");
  CHECK(std::string(crackdown::Tr("No achievements unlocked yet.")) != "No achievements unlocked yet.");
  crackdown::SetLauncherLanguage("en");
  CHECK(std::string(crackdown::Tr("UNLOCKED")) == "UNLOCKED");
}

void TestSdkPatchGuards0148To0152() {
  const fs::path dir(CRACKDOWN_PATCH_DIR);
  const auto p148 = check::ReadText(dir / "0148-xam-zero-size-profile-settings.patch");
  const auto p149 = check::ReadText(dir / "0149-profile-and-content-atomic-io.patch");
  const auto p150 = check::ReadText(dir / "0150-xdbf-bounds-validation.patch");
  const auto p151 = check::ReadText(dir / "0151-local-user-display-names.patch");
  const auto p152 = check::ReadText(dir / "0152-xam-offline-live-services.patch");

  CHECK(p148.find("setting_count > 32 || !setting_ids") != std::string::npos);
  CHECK(p148.find("*buffer_size_ptr = needed_size;") != std::string::npos);
  CHECK(p149.find("IsSafeContentFileName") != std::string::npos);
  CHECK(p149.find("+  ec = detail::ReplaceHostFile(temp, path, true);") != std::string::npos);
  CHECK(p150.find("data_size < sizeof(XDBFHeader)") != std::string::npos);
  CHECK(p151.find("local_player_1_name") != std::string::npos);
  CHECK(p151.find("local_player_4_name") != std::string::npos);
  CHECK(p152.find("XamUserCreateStatsEnumerator_entry") != std::string::npos);
  CHECK(p152.find("Xbox Marketplace unavailable offline") != std::string::npos);
  CHECK(p152.find("XamShowMarketplaceUI_entry") != std::string::npos);
}

}  // namespace

int main() {
  TestIsolatedUserDataPortableAndUnicode();
  TestSaveGenerationBaseTu6AndInterruptedRecovery();
  TestPlayerNameValidationAndStorageIsolation();
  TestAchievementsCatalogDeduplicationAndSecretRules();
  TestLanguageMappingAndLauncherLocalization();
  TestSdkPatchGuards0148To0152();
  return check::Finish("lote11_saves_profiles_achievements_tests");
}

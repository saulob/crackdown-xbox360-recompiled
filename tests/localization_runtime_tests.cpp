// Brazilian Portuguese on the SDK file system: the prepared folders are linked as the port links them, Free-For-All is
// mounted the way the content manager mounts a package, and the title's own paths read the translated files. The
// pack's Digest2.txt check is replayed over the served files.
// Needs the English game files under game/assets and Free-For-All under build/user_data; skips without them.
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include <rex/filesystem/file_system_factory.h>
#include <rex/init.h>

#include "glyph_overlay.h"
#include "localization/localization_overlay.h"
#include "localization/text_catalog.h"
#include "localization/text_formats.h"
#include "localization/xur_text.h"
#include "md5.h"
#include "test_isolation.h"

namespace fs = std::filesystem;
namespace rfs = rex::filesystem;

namespace {

int g_failures = 0;
rfs::IFileSystemFactory* g_factory = nullptr;

void Expect(bool cond, const char* expr, int line) {
  if (!cond) {
    std::printf("  FAIL line %d: %s\n", line, expr);
    std::fflush(stdout);
    ++g_failures;
  }
}

#define EXPECT(expr) Expect(static_cast<bool>(expr), #expr, __LINE__)

constexpr char kPackage[] = "AA10729E62721B4EAF674486684E31CD9B94AC4F";
constexpr char kEnglishScenes[] = "save0:\\Local\\en-US\\XUIFrontEnd\\Scene_CommonDLC.xzp";

std::vector<uint8_t> ReadHost(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

std::vector<uint8_t> ReadGuest(rfs::IFileSystem& files, const std::string& path) {
  auto stat = files.Stat(path);
  auto opened = files.Open(path, {rfs::Disposition::kOpen, rfs::Access::kReadAccess});
  if (!stat || !opened) {
    return {};
  }
  std::vector<uint8_t> bytes(size_t(stat->size));
  auto read = opened->file->Read(bytes, 0);
  return read && *read == bytes.size() ? bytes : std::vector<uint8_t>{};
}

void MountGame(rfs::IFileSystem& files, const fs::path& game) {
  rfs::MountEntry entry;
  entry.path = "\\Device\\Harddisk0\\Partition1";
  entry.type = rfs::ProviderType::kHostDirectory;
  entry.source = game;
  EXPECT(files.Mount(entry));
  EXPECT(files.Link("game:", entry.path));
}

// What ContentPackage does for a package folder (xam/content_manager.cpp): a writable host mount at the device path,
// which ends in a separator, and the root name linked to that path.
void MountPackage(rfs::IFileSystem& files, const std::string& device, const fs::path& folder,
                  const std::string& root = "save0:") {
  rfs::MountEntry entry;
  entry.path = device;
  entry.type = rfs::ProviderType::kHostDirectory;
  entry.source = folder;
  entry.flags = rfs::MountFlags::kWritable;
  EXPECT(files.Mount(entry));
  EXPECT(files.Link(root, device));
}

void UnmountPackage(rfs::IFileSystem& files, const std::string& device, const std::string& root = "save0:") {
  EXPECT(files.Unlink(root));
  EXPECT(files.Unmount(device));
}

// DLCValidate: every `"path" "md5"` line of Digest2.txt must match the file the title reads at that path.
size_t CheckDigest(rfs::IFileSystem& files, const std::string& root = "save0:") {
  const std::vector<uint8_t> digest = ReadGuest(files, root + "\\Digest2.txt");
  const std::string text(digest.begin(), digest.end());
  size_t checked = 0;
  size_t at = 0;
  while ((at = text.find('"', at)) != std::string::npos) {
    const size_t path_end = text.find('"', at + 1);
    const size_t md5_begin = path_end == std::string::npos ? path_end : text.find('"', path_end + 1);
    const size_t md5_end = md5_begin == std::string::npos ? md5_begin : text.find('"', md5_begin + 1);
    if (md5_end == std::string::npos) {
      break;
    }
    const std::string path = text.substr(at + 1, path_end - at - 1);
    const std::string md5 = text.substr(md5_begin + 1, md5_end - md5_begin - 1);
    const std::vector<uint8_t> bytes = ReadGuest(files, root + "\\" + path);
    if (bytes.empty() || crackdown::Md5Hex(bytes.data(), bytes.size()) != md5) {
      std::printf("  digest mismatch: %s\n", path.c_str());
      EXPECT(false);
    }
    ++checked;
    at = md5_end + 1;
  }
  return checked;
}

// The text of the element a dotted path names in a XUR scene of an archive.
std::u16string XurTextOf(const std::vector<uint8_t>& xzp, std::u16string_view scene, std::string_view path) {
  const auto archive = crackdown::localization::ReadArchive(xzp);
  if (!archive) {
    return {};
  }
  for (const auto& [name, bytes] : archive->files) {
    if (name == scene) {
      const auto elements = crackdown::localization::ReadXurElements(bytes);
      const auto* element = crackdown::localization::FindXurElement(elements, path);
      return element ? element->text : std::u16string{};
    }
  }
  return {};
}

std::u16string ValueOf(const std::vector<uint8_t>& xzp, std::u16string_view table, std::u16string_view key) {
  const auto archive = crackdown::localization::ReadArchive(xzp);
  if (!archive) {
    return {};
  }
  for (const auto& [name, bytes] : archive->files) {
    if (name != table) {
      continue;
    }
    if (const auto strings = crackdown::localization::ReadSceneStrings(bytes)) {
      for (const auto& [k, v] : strings->pairs) {
        if (k == key) {
          return v;
        }
      }
    }
  }
  return {};
}

void TestFreeForAllServedOnItsDevice(const fs::path& root, const fs::path& game, const fs::path& package) {
  std::printf("Free-For-All's en-US scenes and digest are served on whatever device the pack mounts on\n");
  const fs::path user_data = root / "user_data";
  const auto folders = crackdown::localization::PreparePortugueseFolders(game, {}, user_data, package);
  std::printf("  %s\n", folders.summary.c_str());
  EXPECT(folders.ready && !folders.free_for_all.empty());
  if (!folders.ready || folders.free_for_all.empty()) {
    return;
  }
  const std::vector<uint8_t> english = ReadHost(package / "Local" / "en-US" / "XUIFrontEnd" / "Scene_CommonDLC.xzp");
  const std::vector<uint8_t> common = ReadHost(package / "XUIFrontEnd" / "Scene_CommonDLC.xzp");
  const std::vector<uint8_t> built = ReadHost(folders.free_for_all / "Scene_CommonDLC.xzp");
  const std::vector<uint8_t> built_neutral = ReadHost(folders.free_for_all / "neutral" / "Scene_CommonDLC.xzp");
  EXPECT(!english.empty() && !built.empty() && english != built);
  EXPECT(!common.empty() && !built_neutral.empty() && common != built_neutral);

  auto files = g_factory->Create();
  MountGame(*files, game);
  EXPECT(crackdown::localization::LinkPortugueseFolders(*files, folders));
  MountPackage(*files, "\\Device\\Content\\1\\", package);
  // Before the DLC check runs, the pack still reads as shipped.
  EXPECT(ReadGuest(*files, kEnglishScenes) == english);

  crackdown::localization::RouteFreeForAllText();
  EXPECT(ReadGuest(*files, kEnglishScenes) == built);
  EXPECT(ReadGuest(*files, "\\Device\\Content\\1\\Local\\en-US\\XUIFrontEnd\\Scene_CommonDLC.xzp") == built);
  EXPECT(ReadGuest(*files, "save0:\\Digest2.txt") == ReadHost(folders.free_for_all / "Digest2.txt"));
  EXPECT(ReadGuest(*files, "SAVE0:\\xuifrontend\\scene_commondlc.xzp") == built_neutral);
  // The neutral scenes hold the English the menus draw; the title reads them from the pack's root, which the route serves.
  EXPECT(ReadGuest(*files, "save0:\\XUIFrontEnd\\Scene_CommonDLC.xzp") == built_neutral);
  EXPECT(ReadGuest(*files, "\\Device\\Content\\1\\XUIFrontEnd\\Scene_CommonDLC.xzp") == built_neutral);
  // What the main menu draws: the neutral scene read through the title's own path, not the string table.
  const std::vector<uint8_t> served_neutral = ReadGuest(*files, "save0:\\XUIFrontEnd\\Scene_CommonDLC.xzp");
  EXPECT(XurTextOf(served_neutral, u"menuHud_3.xur", "Menu.Menu.Tab2.campaign") == u"Campanha");
  EXPECT(XurTextOf(served_neutral, u"AgencyGarageCategory.xur", "AgencyGarageCategory.pageTitle") == u"Garagem da Agência");
  EXPECT(XurTextOf(common, u"menuHud_3.xur", "Menu.Menu.Tab2.campaign") != u"Campanha");
  EXPECT(ValueOf(ReadGuest(*files, kEnglishScenes), u"menuHud_3.xus", u"Menu.Menu.Tab2.campaign.Text").empty());
  EXPECT(CheckDigest(*files) == 40);

  // The pack reopens on another device; a different folder now on the old one keeps its own files.
  UnmountPackage(*files, "\\Device\\Content\\1\\");
  const fs::path stranger = root / "stranger";
  fs::create_directories(stranger);
  std::ofstream(stranger / "Digest2.txt", std::ios::binary) << "stranger";
  rfs::MountEntry entry;
  entry.path = "\\Device\\Content\\1\\";
  entry.type = rfs::ProviderType::kHostDirectory;
  entry.source = stranger;
  EXPECT(files->Mount(entry));
  EXPECT(files->Link("save1:", "\\Device\\Content\\1\\"));
  MountPackage(*files, "\\Device\\Content\\2\\", package);
  crackdown::localization::RouteFreeForAllText();
  const std::vector<uint8_t> stranger_digest = ReadGuest(*files, "save1:\\Digest2.txt");
  EXPECT(std::string(stranger_digest.begin(), stranger_digest.end()) == "stranger");
  EXPECT(ReadGuest(*files, kEnglishScenes) == built);
  EXPECT(CheckDigest(*files) == 40);
  UnmountPackage(*files, "\\Device\\Content\\2\\");
  EXPECT(files->Unlink("save1:"));
  EXPECT(files->Unmount("\\Device\\Content\\1\\"));
  crackdown::localization::RouteFreeForAllText();

  // The player's package is only read.
  EXPECT(ReadHost(package / "Local" / "en-US" / "XUIFrontEnd" / "Scene_CommonDLC.xzp") == english);
}

void TestWithoutTheRouteTheEnglishStays(const fs::path& root, const fs::path& game, const fs::path& package) {
  std::printf("without Free-For-All in the prepared folders nothing on the pack's device changes\n");
  const auto folders = crackdown::localization::PreparePortugueseFolders(game, {}, root / "plain");
  EXPECT(folders.ready && folders.free_for_all.empty());
  auto files = g_factory->Create();
  MountGame(*files, game);
  EXPECT(crackdown::localization::LinkPortugueseFolders(*files, folders));
  MountPackage(*files, "\\Device\\Content\\1\\", package);
  crackdown::localization::RouteFreeForAllText();
  EXPECT(ReadGuest(*files, kEnglishScenes) ==
         ReadHost(package / "Local" / "en-US" / "XUIFrontEnd" / "Scene_CommonDLC.xzp"));
  EXPECT(CheckDigest(*files) == 40);
  UnmountPackage(*files, "\\Device\\Content\\1\\");
}

fs::file_time_type StampTime(const fs::path& path) {
  std::error_code ec;
  return fs::last_write_time(path, ec);
}

// A launch after the first reads nothing of the archives: the folders are reused from the sizes and write times of their
// sources, and a source that changes, or an output that goes missing, builds them again.
void TestWarmFoldersAreReusedAndStaleOnesRebuilt(const fs::path& root, const fs::path& game, const fs::path& package) {
  std::printf("a warm start reuses the prepared folders; a changed source or a missing output rebuilds them\n");
  const fs::path copy = root / "package_copy";
  std::error_code ec;
  for (const char* file : {"Digest2.txt", "Local/en-US/XUIFrontEnd/Scene_CommonDLC.xzp", "XUIFrontEnd/Scene_CommonDLC.xzp"}) {
    fs::create_directories((copy / file).parent_path(), ec);
    fs::copy_file(package / file, copy / file, fs::copy_options::overwrite_existing, ec);
    EXPECT(!ec);
  }
  const fs::path user_data = root / "warm";
  const auto cold = crackdown::localization::PreparePortugueseFolders(game, {}, user_data, copy);
  EXPECT(cold.ready && !cold.free_for_all.empty());
  EXPECT(cold.summary.find("cached") == std::string::npos);
  if (!cold.ready || cold.free_for_all.empty()) {
    return;
  }
  std::printf("  cold: %s\n", cold.summary.c_str());
  const fs::path neutral = cold.free_for_all / "neutral" / "Scene_CommonDLC.xzp";
  const fs::path strings = cold.game / "GameStrings.str";
  const auto neutral_time = StampTime(neutral);
  const auto strings_time = StampTime(strings);
  const std::vector<uint8_t> neutral_bytes = ReadHost(neutral);

  const auto warm = crackdown::localization::PreparePortugueseFolders(game, {}, user_data, copy);
  std::printf("  warm: %s\n", warm.summary.c_str());
  EXPECT(warm.ready && warm.free_for_all == cold.free_for_all);
  EXPECT(warm.summary.find("game cached") != std::string::npos);
  EXPECT(warm.summary.find("Free-For-All cached") != std::string::npos);
  EXPECT(StampTime(neutral) == neutral_time && StampTime(strings) == strings_time);

  // A source with another write time is another input, even with the same bytes.
  fs::last_write_time(copy / "XUIFrontEnd" / "Scene_CommonDLC.xzp", neutral_time + std::chrono::hours(2), ec);
  EXPECT(!ec);
  const auto changed = crackdown::localization::PreparePortugueseFolders(game, {}, user_data, copy);
  EXPECT(changed.ready && changed.summary.find("Free-For-All cached") == std::string::npos);
  EXPECT(changed.summary.find("game cached") != std::string::npos);
  EXPECT(ReadHost(neutral) == neutral_bytes);

  fs::remove(neutral, ec);
  const auto rebuilt = crackdown::localization::PreparePortugueseFolders(game, {}, user_data, copy);
  EXPECT(rebuilt.ready && rebuilt.summary.find("Free-For-All cached") == std::string::npos);
  EXPECT(ReadHost(neutral) == neutral_bytes);
}

// The check the title never sees fail in log 049: opening a file at the root of a content device by its device path
// fails in the SDK ("no mount covers"), while the root name the title uses opens it. The route has to work with the
// second form, on any device and under any root name, and leave the pack's other files and languages alone.
void TestRootFileOpensOnlyThroughTheRootName(const fs::path& root, const fs::path& game, const fs::path& package) {
  std::printf("the pack's root files open through the root name, and the route serves them on any device and root\n");
  const auto folders = crackdown::localization::PreparePortugueseFolders(game, {}, root / "user_data", package);
  EXPECT(folders.ready && !folders.free_for_all.empty());
  if (!folders.ready || folders.free_for_all.empty()) {
    return;
  }
  auto files = g_factory->Create();
  MountGame(*files, game);
  EXPECT(crackdown::localization::LinkPortugueseFolders(*files, folders));
  MountPackage(*files, "\\Device\\Content\\7\\", package, "save3:");
  EXPECT(ReadGuest(*files, "\\Device\\Content\\7\\Digest2.txt").empty());
  EXPECT(!ReadGuest(*files, "save3:\\Digest2.txt").empty());

  crackdown::localization::RouteFreeForAllText();
  const std::vector<uint8_t> digest = ReadGuest(*files, "save3:\\Digest2.txt");
  EXPECT(digest == ReadHost(folders.free_for_all / "Digest2.txt"));
  EXPECT(digest != ReadHost(package / "Digest2.txt"));
  const std::vector<uint8_t> neutral = ReadGuest(*files, "save3:\\XUIFrontEnd\\Scene_CommonDLC.xzp");
  EXPECT(neutral == ReadHost(folders.free_for_all / "neutral" / "Scene_CommonDLC.xzp"));
  EXPECT(CheckDigest(*files, "save3:") == 40);
  std::printf("  served digest %s, neutral scenes %s\n", crackdown::Md5Hex(digest.data(), digest.size()).c_str(),
              crackdown::Md5Hex(neutral.data(), neutral.size()).c_str());

  // Everything the route does not name is the pack's own file.
  for (const char* other : {"Local\\fr-FR\\XUIFrontEnd\\Scene_CommonDLC.xzp", "Local\\ko-KR\\XUIFrontEnd\\Scene_CommonDLC.xzp",
                            "XUIFrontEnd\\StreetRaceSilver.bik", "Streaming\\fullcity_0200_DLC.resblock"}) {
    const fs::path host = package / other;
    std::error_code ec;
    if (!fs::exists(host, ec)) {
      continue;
    }
    const auto stat = files->Stat(std::string("save3:\\") + other);
    EXPECT(stat && stat->size == fs::file_size(host, ec));
  }
  EXPECT(ReadGuest(*files, "save3:\\Local\\fr-FR\\XUIFrontEnd\\Scene_CommonDLC.xzp") ==
         ReadHost(package / "Local" / "fr-FR" / "XUIFrontEnd" / "Scene_CommonDLC.xzp"));

  UnmountPackage(*files, "\\Device\\Content\\7\\", "save3:");
  crackdown::localization::RouteFreeForAllText();
}

// The text the screens the player named read through the guest's own paths, against the shipped English and the native
// Korean tables, which show the key is one the title looks up.
void TestMenuTextThroughTheGuestPaths(const fs::path& root, const fs::path& game, const fs::path& package) {
  std::printf("the menus' Portuguese text is what the title's own paths return\n");
  const auto folders = crackdown::localization::PreparePortugueseFolders(game, {}, root / "user_data", package);
  EXPECT(folders.ready && !folders.free_for_all.empty());
  if (!folders.ready || folders.free_for_all.empty()) {
    return;
  }
  auto files = g_factory->Create();
  MountGame(*files, game);
  EXPECT(crackdown::localization::LinkPortugueseFolders(*files, folders));
  MountPackage(*files, "\\Device\\Content\\1\\", package);
  crackdown::localization::RouteFreeForAllText();

  const std::vector<uint8_t> scene = ReadGuest(*files, "game:\\Local\\en-US\\XUIFrontEnd\\Scene.xzp");
  const std::vector<uint8_t> korean = ReadHost(game / "Local" / "ko-KR" / "XUIFrontEnd" / "Scene.xzp");
  const std::vector<uint8_t> english = ReadHost(game / "Local" / "en-US" / "XUIFrontEnd" / "Scene.xzp");
  EXPECT(!scene.empty() && !korean.empty() && scene != english);
  const std::u16string kAchievementsKey = u"Menu.Menu.Tab3.achievements.Text";
  EXPECT(ValueOf(english, u"menuHud_3.xus", kAchievementsKey) == u"Achievements");
  EXPECT(!ValueOf(korean, u"menuHud_3.xus", kAchievementsKey).empty());
  EXPECT(ValueOf(scene, u"menuHud_3.xus", kAchievementsKey) == u"Conquistas");
  const std::u16string kAgentKey = u"matchSelection.agentSkills.Text";
  EXPECT(!ValueOf(korean, u"matchSelection.xus", kAgentKey).empty());
  EXPECT(ValueOf(scene, u"matchSelection.xus", kAgentKey) == u"Níveis de Habilidade do Agente");

  const std::vector<uint8_t> strings = ReadGuest(*files, "game:\\Local\\en-US\\GameStrings.str");
  EXPECT(!strings.empty() && strings == ReadHost(folders.game / "GameStrings.str"));
  EXPECT(strings != ReadHost(game / "Local" / "en-US" / "GameStrings.str"));

  const std::vector<uint8_t> neutral = ReadGuest(*files, "save0:\\XUIFrontEnd\\Scene_CommonDLC.xzp");
  const std::vector<uint8_t> original = ReadHost(package / "XUIFrontEnd" / "Scene_CommonDLC.xzp");
  const std::vector<uint8_t> korean_pack = ReadHost(package / "Local" / "ko-KR" / "XUIFrontEnd" / "Scene_CommonDLC.xzp");
  struct Row {
    std::u16string_view scene;
    std::string_view path;
    std::u16string_view portuguese;
    std::u16string_view table_key;
  };
  const Row rows[] = {
      {u"menuHud_3.xur", "Menu.Menu.Tab2.campaign", u"Campanha", u"Menu.Menu.Tab2.campaign.Text"},
      {u"menuHud_3.xur", "Menu.XuiLabel_PauseButton", u"Jogo Pausado", u"Menu.XuiLabel_PauseButton.Text"},
      {u"AgencyGarageCategory.xur", "AgencyGarageCategory.pageTitle", u"Garagem da Agência",
       u"AgencyGarageCategory.pageTitle.Text"},
      {u"controllerOptions.xur", "controllerOptions.XuiTabScene1.Tab1.fire", u"Atirar / Arremessar",
       u"controllerOptions.XuiTabScene1.Tab1.fire.Text"},
  };
  for (const Row& row : rows) {
    const std::u16string shipped = XurTextOf(original, row.scene, row.path);
    const std::u16string served = XurTextOf(neutral, row.scene, row.path);
    std::printf("  %s: %s\n", std::string(row.path).c_str(), crackdown::localization::Utf16ToUtf8(served).c_str());
    EXPECT(!shipped.empty() && shipped != served);
    EXPECT(served == row.portuguese);
    const std::u16string table = u"" + std::u16string(row.scene.substr(0, row.scene.size() - 4)) + u".xus";
    EXPECT(!ValueOf(korean_pack, table, std::u16string(row.table_key)).empty());
  }
  UnmountPackage(*files, "\\Device\\Content\\1\\");
}

std::vector<std::string> ListGuest(rfs::IFileSystem& files, const std::string& path, std::string_view pattern) {
  std::vector<std::string> names;
  auto dir = files.Open(path, {rfs::Disposition::kOpen, rfs::Access::kReadAccess});
  if (!dir) {
    return names;
  }
  auto listing = dir->file->List(pattern);
  if (!listing) {
    return names;
  }
  while (auto entry = (*listing)->Next()) {
    names.push_back(entry->name);
  }
  return names;
}

void TestTheTitleFindsItsStringTables(const fs::path& root, const fs::path& game, const fs::path& package) {
  std::printf("the title's folder scan finds the Portuguese string table where it finds the English one\n");
  auto english = g_factory->Create();
  MountGame(*english, game);
  const auto shipped = ListGuest(*english, "game:\\Local\\en-US", "GameStrings*.str");
  std::printf("  English listing: %zu match(es)\n", shipped.size());
  EXPECT(!shipped.empty());

  const auto folders = crackdown::localization::PreparePortugueseFolders(game, {}, root / "user_data", package);
  EXPECT(folders.ready);
  if (!folders.ready) {
    return;
  }
  auto files = g_factory->Create();
  MountGame(*files, game);
  EXPECT(crackdown::localization::LinkPortugueseFolders(*files, folders));
  const auto served = ListGuest(*files, "game:\\Local\\en-US", "GameStrings*.str");
  std::printf("  Portuguese listing: %zu match(es)\n", served.size());
  EXPECT(served == shipped);
  for (const std::string& name : served) {
    EXPECT(!ReadGuest(*files, "game:\\Local\\en-US\\" + name).empty());
  }
}

// The registration order of the running title: the glyph overlay mounts its cache and links the two font files, then
// the Portuguese files are linked. The title's scan of the original folder must still find the tables.
void TestStringTablesAfterTheGlyphOverlay(const fs::path& root, const fs::path& game, const fs::path& package) {
  std::printf("the folder scan finds the string tables with the glyph overlay and the Portuguese files installed\n");
  const auto folders = crackdown::localization::PreparePortugueseFolders(game, {}, root / "user_data", package);
  EXPECT(folders.ready);
  if (!folders.ready) {
    return;
  }
  const fs::path cache = root / "glyph_cache" / "pt-BR";
  std::error_code ec;
  fs::create_directories(cache / "en-US", ec);
  for (const char* font : {"Crackdown_Font.abc", "Crackdown_Font.dds"}) {
    fs::copy_file(game / "Local" / "en-US" / font, cache / "en-US" / font, ec);
  }
  EXPECT(!ec);

  auto files = g_factory->Create();
  MountGame(*files, game);
  rfs::MountEntry glyphs;
  glyphs.path = "\\Device\\CrackdownGlyphs";
  glyphs.type = rfs::ProviderType::kHostDirectory;
  glyphs.source = cache;
  EXPECT(files->Mount(glyphs));
  for (const char* font : {"Crackdown_Font.abc", "Crackdown_Font.dds"}) {
    EXPECT(files->Link(std::string("\\Device\\Harddisk0\\Partition1\\Local\\en-US\\") + font,
                       std::string("\\Device\\CrackdownGlyphs\\en-US\\") + font));
  }
  EXPECT(crackdown::localization::LinkPortugueseFolders(*files, folders));

  const auto by_device = ListGuest(*files, "\\Device\\Harddisk0\\Partition1\\Local\\en-US", "GameStrings*.str");
  const auto by_alias = ListGuest(*files, "game:\\Local\\en-US", "GameStrings*.str");
  std::printf("  scan: %zu by device, %zu by alias\n", by_device.size(), by_alias.size());
  EXPECT(by_device.size() == 1 && by_alias.size() == 1);
  const auto pt_strings = ReadHost(folders.game / "GameStrings.str");
  EXPECT(ReadGuest(*files, "game:\\Local\\en-US\\GameStrings.str") == pt_strings);
  EXPECT(ReadGuest(*files, "game:\\local\\en-US\\GameStrings.str") == pt_strings);
  EXPECT(ReadGuest(*files, "game:\\Local\\en-US\\Subtitle.xzp") == ReadHost(folders.game / "Subtitle.xzp"));
  EXPECT(ReadGuest(*files, "game:\\Local\\en-US\\XUIFrontEnd\\Scene.xzp") ==
         ReadHost(folders.game / "XUIFrontEnd" / "Scene.xzp"));
  EXPECT(ReadGuest(*files, "game:\\Local\\en-US\\Crackdown_Font.abc") ==
         ReadHost(cache / "en-US" / "Crackdown_Font.abc"));
  EXPECT(!ListGuest(*files, "game:\\Local\\en-US", "*").empty());
  EXPECT(ListGuest(*files, "game:\\Local\\en-US", "Subtitle.xzp").size() == 1);
  EXPECT(!ListGuest(*files, "game:\\Local", "*").empty());

  const auto served = crackdown::localization::ReadStringTable(ReadGuest(*files, "game:\\Local\\en-US\\GameStrings.str"));
  const auto shipped = crackdown::localization::ReadStringTable(ReadHost(game / "Local" / "en-US" / "GameStrings.str"));
  EXPECT(served && shipped && served->ids == shipped->ids && served->names == shipped->names);
  if (!served || !shipped) {
    return;
  }
  const auto lookup = [](const crackdown::localization::StringTable& table, uint16_t id) -> const std::u16string* {
    const auto at = std::lower_bound(table.ids.begin(), table.ids.end(), id);
    return at != table.ids.end() && *at == id ? &table.strings[size_t(at - table.ids.begin())] : nullptr;
  };
  for (const uint16_t id : {175, 184, 870, 945, 946, 947, 1011, 1012, 1013, 1014, 1015, 1016, 1017, 1514}) {
    const std::u16string* english = lookup(*shipped, id);
    const std::u16string* portuguese = lookup(*served, id);
    EXPECT(english && portuguese && !english->empty() && !portuguese->empty() && *english != *portuguese);
    if (english && portuguese) {
      EXPECT(english->contains(u'<') == portuguese->contains(u'<'));
    }
  }
  size_t blanked = 0;
  for (size_t i = 0; i < shipped->strings.size(); ++i) {
    blanked += !shipped->strings[i].empty() && served->strings[i].empty();
  }
  EXPECT(blanked == 0);
}

// An unreachable prepared file leaves the English files and no link behind.
void TestAnUnreachableFileLeavesEnglish(const fs::path& root, const fs::path& game, const fs::path& package) {
  std::printf("a prepared file that cannot be read leaves the English text and no link\n");
  const auto folders = crackdown::localization::PreparePortugueseFolders(game, {}, root / "user_data", package);
  EXPECT(folders.ready);
  if (!folders.ready) {
    return;
  }
  const fs::path moved = folders.game / "Subtitle.xzp";
  const fs::path hidden = folders.game / "Subtitle.hidden";
  std::error_code ec;
  fs::rename(moved, hidden, ec);
  EXPECT(!ec);
  auto files = g_factory->Create();
  MountGame(*files, game);
  EXPECT(!crackdown::localization::LinkPortugueseFolders(*files, folders));
  EXPECT(!crackdown::localization::PortugueseTextActive());
  EXPECT(ReadGuest(*files, "game:\\Local\\en-US\\GameStrings.str") ==
         ReadHost(game / "Local" / "en-US" / "GameStrings.str"));
  fs::rename(hidden, moved, ec);
  EXPECT(!ec);
}

}  // namespace

// The running title's order with the real glyph overlay: it builds the font, links the two font files, then the Portuguese
// files are linked. The table scan, the table bytes and the fonts must all be served.
void TestProductionRegistrationSequence(const fs::path& root, const fs::path& game, const fs::path& package) {
  std::printf("the production glyph overlay and Portuguese registration leave every file reachable\n");
  const auto clock = [] { return std::chrono::steady_clock::now(); };
  const auto millis = [](auto from, auto to) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(to - from).count();
  };
  const auto cold_start = clock();
  const auto folders = crackdown::localization::PreparePortugueseFolders(game, {}, root / "user_data_prod", package);
  const auto cold_end = clock();
  EXPECT(folders.ready);
  if (!folders.ready) {
    return;
  }
  const auto warm = crackdown::localization::PreparePortugueseFolders(game, {}, root / "user_data_prod", package);
  const auto warm_end = clock();
  std::printf("  preparation: cold %lld ms, warm %lld ms\n", static_cast<long long>(millis(cold_start, cold_end)),
              static_cast<long long>(millis(cold_end, warm_end)));
  EXPECT(warm.ready && warm.game == folders.game);
  EXPECT(millis(cold_end, warm_end) < millis(cold_start, cold_end));
  auto files = g_factory->Create();
  MountGame(*files, game);
  crackdown::GlyphLanguageFolder language{"en-US", "pt-BR", folders.game, true};
  const bool glyphs = crackdown::InstallGlyphOverlay(*files, nullptr, language, root / "user_data_prod");
  std::printf("  glyph overlay installed: %s\n", glyphs ? "yes" : "no");
  EXPECT(glyphs);
  EXPECT(crackdown::localization::LinkPortugueseFolders(*files, folders));
  EXPECT(crackdown::localization::PortugueseTextActive());

  EXPECT(ListGuest(*files, "game:\\Local\\en-US", "GameStrings*.str").size() == 1);
  EXPECT(ListGuest(*files, "\\Device\\Harddisk0\\Partition1\\Local\\en-US", "GameStrings*.str").size() == 1);
  EXPECT(ReadGuest(*files, "game:\\Local\\en-US\\GameStrings.str") == ReadHost(folders.game / "GameStrings.str"));
  EXPECT(ReadGuest(*files, "game:\\Local\\en-US\\Subtitle.xzp") == ReadHost(folders.game / "Subtitle.xzp"));
  const auto font = ReadGuest(*files, "game:\\Local\\en-US\\Crackdown_Font.abc");
  EXPECT(!font.empty());
  const fs::path built_font = root / "user_data_prod" / "4D5307DC" / "glyphs" / "pt-BR" / "en-US" / "Crackdown_Font.abc";
  EXPECT(font == ReadHost(built_font));
  EXPECT(font != ReadHost(game / "Local" / "en-US" / "Crackdown_Font.abc"));
  EXPECT(!ReadGuest(*files, "game:\\Local\\en-US\\Crackdown_Font.dds").empty());
  for (const char* untouched : {"Subtitle.xzp"}) {
    EXPECT(ListGuest(*files, "game:\\Local\\en-US", untouched).size() == 1);
  }
  EXPECT(!ListGuest(*files, "game:\\Local\\en-US", "*").empty());
}

// An unreadable table, a missing game folder and a competing redirect of the same folder each leave English text and no
// Portuguese link.
void TestOverlayFailuresKeepEnglish(const fs::path& root, const fs::path& game, const fs::path& package) {
  std::printf("an invalid table, failed enumeration and a competing redirect keep the English text\n");
  const auto folders = crackdown::localization::PreparePortugueseFolders(game, {}, root / "user_data_fail", package);
  EXPECT(folders.ready);
  if (!folders.ready) {
    return;
  }
  const std::vector<uint8_t> english = ReadHost(game / "Local" / "en-US" / "GameStrings.str");

  {
    auto files = g_factory->Create();
    EXPECT(!crackdown::localization::LinkPortugueseFolders(*files, folders));
    EXPECT(!crackdown::localization::PortugueseTextActive());
  }
  {
    const fs::path competing = root / "competing" / "en-US";
    std::error_code ec;
    fs::create_directories(competing, ec);
    auto files = g_factory->Create();
    MountGame(*files, game);
    rfs::MountEntry other;
    other.path = "\\Device\\Competing";
    other.type = rfs::ProviderType::kHostDirectory;
    other.source = root / "competing";
    EXPECT(files->Mount(other));
    EXPECT(files->Link("\\Device\\Harddisk0\\Partition1\\Local\\en-US", "\\Device\\Competing\\en-US"));
    EXPECT(!crackdown::localization::LinkPortugueseFolders(*files, folders));
    EXPECT(!crackdown::localization::PortugueseTextActive());
  }
  {
    const fs::path table = folders.game / "GameStrings.str";
    const std::vector<uint8_t> prepared = ReadHost(table);
    {
      std::ofstream out(table, std::ios::binary | std::ios::trunc);
      out << "not a string table";
    }
    auto files = g_factory->Create();
    MountGame(*files, game);
    EXPECT(!crackdown::localization::LinkPortugueseFolders(*files, folders));
    EXPECT(!crackdown::localization::PortugueseTextActive());
    EXPECT(ReadGuest(*files, "game:\\Local\\en-US\\GameStrings.str") == english);
    std::ofstream out(table, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(prepared.data()), std::streamsize(prepared.size()));
  }
}

int main() {
  rex::Config config;
  config.modules = {"rexfilesystem"};
  if (auto started = rex::Init(config); !started) {
    std::printf("FAIL: crackdown_localization_runtime_tests (module init: %s)\n", started.error().message.c_str());
    return 1;
  }
  g_factory = REX_INTERFACE(rfs::IFileSystemFactory);
  if (!g_factory) {
    std::printf("FAIL: crackdown_localization_runtime_tests (file system factory)\n");
    rex::Shutdown();
    return 1;
  }

  const fs::path repo_root(CRACKDOWN_REPO_ROOT);
  const fs::path game = repo_root / "game" / "assets";
  const fs::path package =
      repo_root / "build" / "user_data" / "0000000000000000" / "4D5307DC" / "00000002" / kPackage;
  std::error_code ec;
  if (!fs::exists(game / "Local" / "en-US" / "GameStrings.str", ec) || !fs::exists(package / "Digest2.txt", ec)) {
    std::printf("SKIP: crackdown_localization_runtime_tests (no game files or Free-For-All under the repository)\n");
    g_factory = nullptr;
    rex::Shutdown();
    return 0;
  }
  auto iso = crackdown::test_isolation::IsolatedTempDir::Create("localization_rt", repo_root);
  EXPECT(iso.ok());
  if (iso.ok()) {
    TestFreeForAllServedOnItsDevice(iso.path(), game, package);
    TestRootFileOpensOnlyThroughTheRootName(iso.path(), game, package);
    TestMenuTextThroughTheGuestPaths(iso.path(), game, package);
    TestTheTitleFindsItsStringTables(iso.path(), game, package);
    TestStringTablesAfterTheGlyphOverlay(iso.path(), game, package);
    TestProductionRegistrationSequence(iso.path(), game, package);
    TestAnUnreachableFileLeavesEnglish(iso.path(), game, package);
    TestOverlayFailuresKeepEnglish(iso.path(), game, package);
    TestWithoutTheRouteTheEnglishStays(iso.path(), game, package);
    TestWarmFoldersAreReusedAndStaleOnesRebuilt(iso.path(), game, package);
    EXPECT(iso.SafeCleanup(repo_root));
  }

  g_factory = nullptr;
  rex::Shutdown();
  if (g_failures == 0) {
    std::printf("PASS: crackdown_localization_runtime_tests\n");
    return 0;
  }
  std::printf("FAIL: crackdown_localization_runtime_tests (%d failure(s))\n", g_failures);
  return 1;
}

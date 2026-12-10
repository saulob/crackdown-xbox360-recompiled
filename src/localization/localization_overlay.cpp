#include "localization/localization_overlay.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <fstream>
#include <future>
#include <initializer_list>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include <rex/filesystem/file_system.h>
#include <rex/logging/log_category.h>

#include "game_files.h"
#include "localization/online_names.h"
#include "localization/pt_br_resources.h"
#include "localization/text_formats.h"
#include "md5.h"
#include "sha256.h"

namespace crackdown::localization {
namespace {

namespace fs = std::filesystem;

// Bumped when the built files change for the same inputs, so caches rebuild.
constexpr std::string_view kGeneratorVersion = "ptbr-7";
constexpr std::string_view kMountPath = "\\Device\\CrackdownPtBr";
constexpr std::string_view kGameDevice = "/Device/Harddisk0/Partition1";
constexpr std::string_view kUpdateDevice = "/Device/Harddisk0/PartitionUpdate";
constexpr std::string_view kGameFolder = "\\Device\\Harddisk0\\Partition1\\Local\\en-US";
constexpr std::string_view kUpdateFolder = "\\Device\\Harddisk0\\PartitionUpdate\\Local\\en-US";

struct ServedFile {
  const char* original;  // under the device, forward slashes
  const char* served;    // under the prepared game or update folder
};
constexpr ServedFile kGameFiles[] = {{"Local/en-US/GameStrings.str", "GameStrings.str"},
                                     {"Local/en-US/Subtitle.xzp", "Subtitle.xzp"},
                                     {"Local/en-US/XUIFrontEnd/Scene.xzp", "XUIFrontEnd/Scene.xzp"},
                                     {"XUIFrontEnd/Scene.xzp", "neutral/Scene.xzp"}};
constexpr ServedFile kUpdateFiles[] = {{"Local/en-US/GameStrings_DLC.str", "GameStrings_DLC.str"}};
constexpr const char* kNeutralScene = "neutral/Scene.xzp";
// The VFS drops a redirected directory whose own name is not in the original parent, and the title opens Local\en-US to
// scan it for the string tables; the prepared folders therefore keep this name.
constexpr std::string_view kGuestFolder = "en-US";

// The Free-For-All scenes the dlc_scenes catalog was written against: its English lives in them, not in the en-US
// tables, so another revision of the pack keeps its English.
constexpr std::string_view kFreeForAllScenesSha256 = "66f67cd7b0803d67dd05d578babe0abbe143e1c4aab7355ed381980d7aa5d9bf";
constexpr std::string_view kFreeForAllScenes = "XUIFrontEnd/Scene_CommonDLC.xzp";  // the language-neutral XUR scenes
constexpr std::string_view kFreeForAllEnglish = "Local/en-US/XUIFrontEnd/Scene_CommonDLC.xzp";
constexpr std::string_view kFreeForAllDigest = "Digest2.txt";
constexpr std::string_view kDigestEnglishEntry = "\"Local\\en-US\\XUIFrontEnd\\Scene_CommonDLC.xzp\" \"";
constexpr std::string_view kDigestNeutralEntry = "\"XUIFrontEnd\\Scene_CommonDLC.xzp\" \"";
// The package paths the title opens that the prepared files replace, relative to the content device. A served file keeps
// the name of the file it replaces: the SDK drops a redirected node whose name is not in the folder it was opened from.
struct PackRoute {
  std::string relative;  // under the content device, as the title opens it
  std::string served;    // under <mount>\dlc
};

const std::vector<PackRoute>& PortugueseRoutes() {
  static const std::vector<PackRoute> routes = {
      {"Local\\en-US\\XUIFrontEnd\\Scene_CommonDLC.xzp", "Scene_CommonDLC.xzp"},
      {"XUIFrontEnd\\Scene_CommonDLC.xzp", "neutral\\Scene_CommonDLC.xzp"},
      {"Digest2.txt", "Digest2.txt"},
  };
  return routes;
}

std::atomic<bool> g_active{false};

struct FreeForAllRoute {
  std::mutex mutex;
  rex::filesystem::IFileSystem* file_system = nullptr;
  fs::path package;
  std::string mount;  // the host directory mount the prepared files are served from
  std::vector<PackRoute> routes;
  std::vector<std::string> links;
  std::string device;  // the last device served, for the log
};
FreeForAllRoute g_free_for_all;

std::optional<std::vector<uint8_t>> ReadFile(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    return std::nullopt;
  }
  return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), {});
}

bool WriteFile(const fs::path& path, const std::vector<uint8_t>& bytes) {
  std::error_code ec;
  fs::create_directories(path.parent_path(), ec);
  const fs::path temp = path.string() + ".tmp";
  {
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    if (!out) {
      return false;
    }
  }
  fs::rename(temp, path, ec);
  return !ec;
}

std::string FileIdentity(const std::optional<fs::path>& path) {
  std::error_code ec;
  if (!path) {
    return "absent";
  }
  const uintmax_t size = fs::file_size(*path, ec);
  const auto time = fs::last_write_time(*path, ec).time_since_epoch().count();
  return ec ? "unreadable" : std::to_string(size) + ":" + std::to_string(time);
}

// What a built folder depends on: the generator, the catalogs and each source file's size and write time. Sources are
// not read, so an unchanged folder costs a few stat calls.
std::string StampOf(const std::vector<std::optional<fs::path>>& inputs) {
  static const std::string catalogs = PortugueseCatalogDigest();
  Sha256 hash;
  hash.Update(kGeneratorVersion.data(), kGeneratorVersion.size());
  hash.Update(catalogs.data(), catalogs.size());
  for (const std::optional<fs::path>& input : inputs) {
    const std::string identity = FileIdentity(input) + ";";
    hash.Update(identity.data(), identity.size());
  }
  const Sha256Digest digest = hash.Finish();
  std::string hex;
  for (const uint8_t b : digest) {
    hex.push_back("0123456789abcdef"[b >> 4]);
    hex.push_back("0123456789abcdef"[b & 15]);
  }
  return hex;
}

bool IsBuilt(const fs::path& folder, const std::string& stamp, std::initializer_list<const char*> outputs) {
  const auto cached = ReadFile(folder / "stamp");
  if (!cached || std::string(cached->begin(), cached->end()) != stamp) {
    return false;
  }
  std::error_code ec;
  for (const char* output : outputs) {
    if (!fs::is_regular_file(folder / output, ec) || fs::file_size(folder / output, ec) == 0) {
      return false;
    }
  }
  return true;
}

// Where a cold build spends its time, for the log.
class Laps {
 public:
  void Read() { read_ = Lap(); }
  void Build() { build_ = Lap(); }
  void Write() { write_ = Lap(); }
  std::string Text() const {
    return " [read " + std::to_string(read_) + " ms, build " + std::to_string(build_) + " ms, write " +
           std::to_string(write_) + " ms]";
  }

 private:
  long long Lap() {
    const auto now = std::chrono::steady_clock::now();
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now - last_).count();
    last_ = now;
    return ms;
  }
  std::chrono::steady_clock::time_point last_ = std::chrono::steady_clock::now();
  long long read_ = 0, build_ = 0, write_ = 0;
};

std::string Describe(const char* what, const ApplyStats& stats) {
  return std::string(what) + " " + std::to_string(stats.replaced) + " translated, " + std::to_string(stats.kept) +
         " kept, " + std::to_string(stats.stale) + " stale";
}

std::string Describe(const XurLayoutStats& layout) {
  return "widened " + std::to_string(layout.buttons) + " buttons, " + std::to_string(layout.tabs) + " tabs, " +
         std::to_string(layout.labels) + " labels, " + std::to_string(layout.panels) + " panels in " + std::to_string(layout.scenes) + " scenes";
}

// Copies the rest of an English folder (anything not built) so the linked folder still holds every file.
bool MirrorRest(const fs::path& source, const fs::path& target, const std::vector<std::string>& built) {
  std::error_code ec;
  for (auto it = fs::recursive_directory_iterator(source, ec); !ec && it != fs::recursive_directory_iterator();
       it.increment(ec)) {
    const fs::path relative = fs::relative(it->path(), source, ec);
    if (it->is_directory(ec)) {
      fs::create_directories(target / relative, ec);
      continue;
    }
    const std::string name = relative.generic_string();
    bool skip = false;
    for (const std::string& file : built) {
      skip = skip || (name.size() == file.size() &&
                          std::equal(name.begin(), name.end(), file.begin(), [](char a, char b) {
                            return std::tolower(uint8_t(a)) == std::tolower(uint8_t(b));
                          }));
    }
    if (skip) {
      continue;
    }
    const fs::path destination = target / relative;
    std::error_code probe;
    if (fs::is_regular_file(destination, probe) && fs::file_size(destination, probe) == it->file_size(ec) &&
        fs::last_write_time(destination, probe) >= it->last_write_time(ec)) {
      continue;
    }
    fs::copy_file(it->path(), destination, fs::copy_options::overwrite_existing, ec);
    if (ec) {
      return false;
    }
  }
  return !ec;
}

bool PrepareGame(const fs::path& game_root, const fs::path& folder, std::string& summary) {
  const auto strings_path = FindGameFile(game_root, "Local/en-US/GameStrings.str");
  const auto subtitles_path = FindGameFile(game_root, "Local/en-US/Subtitle.xzp");
  const auto scene_path = FindGameFile(game_root, "Local/en-US/XUIFrontEnd/Scene.xzp");
  const auto spanish_path = FindGameFile(game_root, "Local/es-ES/XUIFrontEnd/Scene.xzp");
  const auto neutral_path = FindGameFile(game_root, "XUIFrontEnd/Scene.xzp");
  if (!strings_path || !subtitles_path || !scene_path) {
    summary = "the English text files are missing";
    return false;
  }
  const std::string stamp = StampOf({strings_path, subtitles_path, scene_path, spanish_path, neutral_path});
  if (IsBuilt(folder, stamp, {"GameStrings.str", "Subtitle.xzp", "XUIFrontEnd/Scene.xzp", kNeutralScene})) {
    summary = "cached";
    return true;
  }
  Laps laps;
  const auto strings = ReadFile(*strings_path);
  const auto subtitles = ReadFile(*subtitles_path);
  const auto scene = ReadFile(*scene_path);
  const auto spanish = spanish_path ? ReadFile(*spanish_path) : std::nullopt;
  const auto neutral = neutral_path ? ReadFile(*neutral_path) : std::nullopt;
  if (!strings || !subtitles || !scene || !neutral) {
    summary = "the English text files cannot be read";
    return false;
  }
  laps.Read();
  const auto built_strings = BuildStringTable(*strings, PortugueseCatalog(CatalogKind::kGameStrings));
  const auto built_subtitles = BuildSubtitles(*subtitles, PortugueseCatalog(CatalogKind::kSubtitles));
  const auto built_scene = BuildScene(*scene, PortugueseCatalog(CatalogKind::kScenes),
                                      PortugueseCatalog(CatalogKind::kCredits),
                                      spanish ? std::span<const uint8_t>(*spanish) : std::span<const uint8_t>());
  const auto built_neutral = BuildNeutralScene(*neutral, PortugueseCatalog(CatalogKind::kScenes));
  if (!built_strings || !built_subtitles || !built_scene || !built_neutral) {
    summary = "an English text file has an unexpected layout";
    return false;
  }
  laps.Build();
  std::error_code ec;
  fs::remove(folder / "stamp", ec);
  if (!WriteFile(folder / "GameStrings.str", built_strings->bytes) ||
      !WriteFile(folder / "Subtitle.xzp", built_subtitles->bytes) ||
      !WriteFile(folder / "XUIFrontEnd" / "Scene.xzp", built_scene->bytes) ||
      !WriteFile(folder / kNeutralScene, built_neutral->bytes) ||
      !MirrorRest(strings_path->parent_path(), folder, {"GameStrings.str", "Subtitle.xzp", "XUIFrontEnd/Scene.xzp"}) ||
      !WriteFile(folder / "stamp", std::vector<uint8_t>(stamp.begin(), stamp.end()))) {
    summary = "cannot write " + folder.string();
    return false;
  }
  laps.Write();
  summary = Describe("strings", built_strings->stats) + "; " + Describe("subtitles", built_subtitles->stats) + "; " +
            Describe("scenes", built_scene->stats) + "; " +
            Describe("neutral scenes", built_neutral->stats) + ", " + Describe(built_neutral->layout) + laps.Text();
  return true;
}

bool PrepareUpdate(const fs::path& update_root, const fs::path& folder, std::string& summary) {
  const auto source = FindGameFile(update_root, "Local/en-US/GameStrings_DLC.str");
  if (!source) {
    summary = "no update strings";
    return false;
  }
  const std::string stamp = StampOf({source});
  if (IsBuilt(folder, stamp, {"GameStrings_DLC.str"})) {
    summary = "cached";
    return true;
  }
  const auto strings = ReadFile(*source);
  const auto built = strings ? BuildStringTable(*strings, PortugueseCatalog(CatalogKind::kGameStringsDlc))
                             : std::nullopt;
  std::error_code ec;
  fs::remove(folder / "stamp", ec);
  if (!built || !WriteFile(folder / "GameStrings_DLC.str", built->bytes) ||
      !MirrorRest(source->parent_path(), folder, {"GameStrings_DLC.str"}) ||
      !WriteFile(folder / "stamp", std::vector<uint8_t>(stamp.begin(), stamp.end()))) {
    summary = built ? "cannot write " + folder.string() : "unexpected layout";
    return false;
  }
  summary = Describe("strings", built->stats);
  return true;
}

bool SameHex(std::string_view a, std::string_view b) {
  return std::equal(a.begin(), a.end(), b.begin(), b.end(),
                    [](char x, char y) { return std::tolower(uint8_t(x)) == std::tolower(uint8_t(y)); });
}

// Digest2.txt lists `"path" "md5"` lines; the title checks every file of the pack against it. `entry` is the line's
// start through the opening quote of its md5, and the line changes only when it names the file this build started from.
std::optional<std::string> RewriteDigest(std::string_view digest, std::string_view entry, std::string_view original_md5,
                                         std::string_view built_md5) {
  const size_t at = digest.find(entry);
  if (at == std::string_view::npos || digest.find(entry, at + 1) != std::string_view::npos) {
    return std::nullopt;
  }
  const size_t begin = at + entry.size();
  if (digest.size() < begin + original_md5.size() + 1 || digest[begin + original_md5.size()] != '"' ||
      !SameHex(digest.substr(begin, original_md5.size()), original_md5)) {
    return std::nullopt;
  }
  std::string out(digest);
  out.replace(begin, original_md5.size(), built_md5);
  return out;
}

constexpr const char* kFreeForAllOutputs[] = {"Scene_CommonDLC.xzp", "neutral/Scene_CommonDLC.xzp", "Digest2.txt"};

bool PrepareFreeForAll(const fs::path& package, const fs::path& folder, std::string& summary) {
  const auto neutral_path = FindGameFile(package, kFreeForAllScenes);
  const auto english_path = FindGameFile(package, kFreeForAllEnglish);
  const auto digest_path = FindGameFile(package, kFreeForAllDigest);
  if (!neutral_path || !english_path || !digest_path) {
    summary = "pack files missing, English kept";
    return false;
  }
  const std::string stamp = StampOf({neutral_path, english_path, digest_path});
  if (IsBuilt(folder, stamp, {kFreeForAllOutputs[0], kFreeForAllOutputs[1], kFreeForAllOutputs[2]})) {
    summary = "cached";
    return true;
  }
  Laps laps;
  const auto neutral = ReadFile(*neutral_path);
  const auto english = ReadFile(*english_path);
  const auto digest = ReadFile(*digest_path);
  if (!neutral || !english || !digest) {
    summary = "pack files cannot be read, English kept";
    return false;
  }
  laps.Read();
  if (Sha256Hex(*neutral) != kFreeForAllScenesSha256) {
    summary = "unknown scene revision, English kept";
    return false;
  }
  const auto built = BuildFreeForAllScene(*english, PortugueseCatalog(CatalogKind::kCredits));
  const auto built_neutral = BuildNeutralScene(*neutral, PortugueseCatalog(CatalogKind::kDlcScenes));
  if (!built || !built_neutral) {
    summary = "unexpected scene layout, English kept";
    return false;
  }
  std::optional<std::string> rewritten =
      RewriteDigest(std::string_view(reinterpret_cast<const char*>(digest->data()), digest->size()),
                    kDigestEnglishEntry, Md5Hex(english->data(), english->size()),
                    Md5Hex(built->bytes.data(), built->bytes.size()));
  if (rewritten) {
    rewritten = RewriteDigest(*rewritten, kDigestNeutralEntry, Md5Hex(neutral->data(), neutral->size()),
                              Md5Hex(built_neutral->bytes.data(), built_neutral->bytes.size()));
  }
  if (!rewritten) {
    summary = "the digest does not list the English scenes, English kept";
    return false;
  }
  laps.Build();
  std::error_code ec;
  fs::remove(folder / "stamp", ec);
  if (!WriteFile(folder / kFreeForAllOutputs[0], built->bytes) ||
      !WriteFile(folder / kFreeForAllOutputs[1], built_neutral->bytes) ||
      !WriteFile(folder / kFreeForAllOutputs[2], std::vector<uint8_t>(rewritten->begin(), rewritten->end())) ||
      !WriteFile(folder / "stamp", std::vector<uint8_t>(stamp.begin(), stamp.end()))) {
    summary = "cannot write " + folder.string();
    return false;
  }
  laps.Write();
  summary = Describe("language scenes", built->stats) + ", " + Describe("neutral scenes", built_neutral->stats) + ", " +
            Describe(built_neutral->layout) + laps.Text();
  return true;
}

struct Prefetch {
  std::mutex mutex;
  std::future<PortugueseFolders> work;
  std::string key;
};
Prefetch g_prefetch;

std::string RequestKey(const fs::path& game_root, const fs::path& update_root, const fs::path& user_data_root,
                       const fs::path& free_for_all_package) {
  return game_root.string() + "|" + update_root.string() + "|" + user_data_root.string() + "|" +
         free_for_all_package.string();
}

struct ServedRead {
  std::vector<uint8_t> bytes;
  std::string error;  // empty when bytes were read
};

ServedRead ReadServed(rex::filesystem::IFileSystem& file_system, const std::string& path) {
  using rex::filesystem::Access;
  using rex::filesystem::Disposition;
  const auto stat = file_system.Stat(path);
  if (!stat) {
    return {{}, "stat " + path + ": " + stat.error().GetDescription()};
  }
  auto opened = file_system.Open(path, {Disposition::kOpen, Access::kReadAccess});
  if (!opened) {
    return {{}, "open " + path + ": " + opened.error().GetDescription()};
  }
  ServedRead served;
  served.bytes.resize(size_t(stat->size));
  const auto read = opened->file->Read(served.bytes, 0);
  if (!read || *read != served.bytes.size()) {
    return {{}, "read " + path + ": " + (read ? "short read" : read.error().GetDescription())};
  }
  return served;
}

std::string DigestMd5Of(std::string_view digest, std::string_view relative) {
  const std::string entry = "\"" + std::string(relative) + "\" \"";
  const size_t at = digest.find(entry);
  return at == std::string_view::npos ? std::string() : std::string(digest.substr(at + entry.size(), 32));
}

// A file directly under a content device cannot be opened by its device path: the mount path ends in a separator, so
// the folder of the request does not match it. The title reaches the package through its root name (`save0:`), which
// resolves to the device path with the separator, so the check goes through a link of the same shape.
constexpr std::string_view kProbeRoot = "crackdown_ptbr_probe:";

// An empty string when the bytes the title reads from each routed path are the ones the served Digest2.txt lists, else
// the first operation that failed or differed.
std::string VerifyServedRoutes(rex::filesystem::IFileSystem& file_system, const std::string& device,
                               const std::vector<PackRoute>& routes) {
  const std::string root(kProbeRoot);
  if (auto linked = file_system.Link(root, device); !linked) {
    return "link " + root + " to " + device + ": " + linked.error().GetDescription();
  }
  const auto verify = [&]() -> std::string {
    const ServedRead digest = ReadServed(file_system, root + "\\Digest2.txt");
    if (!digest.error.empty()) {
      return digest.error;
    }
    const std::string_view digest_text(reinterpret_cast<const char*>(digest.bytes.data()), digest.bytes.size());
    for (const PackRoute& route : routes) {
      const std::string_view relative = route.relative;
      if (relative == kFreeForAllDigest) {
        continue;
      }
      const ServedRead served = ReadServed(file_system, root + "\\" + std::string(relative));
      if (!served.error.empty()) {
        return served.error;
      }
      const std::string md5 = Md5Hex(served.bytes.data(), served.bytes.size());
      const std::string listed = DigestMd5Of(digest_text, relative);
      if (!SameHex(md5, listed)) {
        return std::string(relative) + " is " + md5 + ", the digest lists " + listed;
      }
      REXLOG_INFO("LOCALIZATION_ROUTE read {} on {}: size={} md5={}", relative, device, served.bytes.size(), md5);
    }
    return {};
  };
  const std::string failure = verify();
  (void)file_system.Unlink(root);
  return failure;
}

struct FileLink {
  std::string original;
  fs::path served;
};

std::string ListStringTables(rex::filesystem::IFileSystem& file_system, std::string_view folder,
                             std::vector<std::string>& names) {
  auto opened = file_system.Open(std::string(folder), {rex::filesystem::Disposition::kOpen,
                                                       rex::filesystem::Access::kReadAccess});
  if (!opened) {
    return "open " + std::string(folder) + ": " + opened.error().GetDescription();
  }
  auto listing = opened->file->List("GameStrings*.str");
  if (!listing) {
    return "list " + std::string(folder) + ": " + listing.error().GetDescription();
  }
  while (auto entry = (*listing)->Next()) {
    names.push_back(entry->name);
  }
  return {};
}

// The title lists the original folder for its string tables and then opens what it found: the scan must still see
// the tables, and every open must return the prepared bytes.
std::string VerifyLinks(rex::filesystem::IFileSystem& file_system, std::string_view folder,
                        const std::vector<FileLink>& links, std::string_view label) {
  std::vector<std::string> tables;
  if (std::string failure = ListStringTables(file_system, folder, tables); !failure.empty()) {
    return failure;
  }
  std::string listed;
  for (const std::string& name : tables) {
    listed += (listed.empty() ? "" : ", ") + name;
  }
  for (const FileLink& link : links) {
    const ServedRead read = ReadServed(file_system, link.original);
    if (!read.error.empty()) {
      return read.error;
    }
    const auto expected = ReadFile(link.served);
    if (!expected || read.bytes != *expected) {
      return link.original + " does not return the prepared file";
    }
    const std::string name = fs::path(link.original).filename().string();
    const bool is_table = name.starts_with("GameStrings");
    if (is_table && std::none_of(tables.begin(), tables.end(),
                                 [&](const std::string& found) { return SameHex(found, name); })) {
      return "the scan of " + std::string(label) + " lists " + (listed.empty() ? "nothing" : listed) + ", not " + name;
    }
  }
  REXLOG_INFO("Portuguese text: the title's scan of {} finds {} and reads the prepared files", label, listed);
  return {};
}

std::string GuestPath(std::string_view device, std::string_view relative) {
  std::string path(device);
  path += '/';
  path += relative;
  std::replace(path.begin(), path.end(), '/', '\\');
  return path;
}

void LinkFiles(rex::filesystem::IFileSystem& file_system, std::string_view mount_path, std::string_view device,
               std::string_view served_name, std::string_view guest_folder, const fs::path& served_folder,
               std::span<const ServedFile> files, std::vector<FileLink>& links, std::string& failure) {
  for (const ServedFile& file : files) {
    FileLink link{GuestPath(device, file.original), served_folder / file.served};
    const std::string target = GuestPath(
        std::string(mount_path) + "/" + std::string(served_name) + "/" + std::string(guest_folder), file.served);
    if (auto linked = file_system.Link(link.original, target); !linked) {
      failure = "link " + link.original + ": " + linked.error().GetDescription();
      return;
    }
    links.push_back(std::move(link));
  }
}

}  // namespace

PortugueseFolders PreparePortugueseFolders(const fs::path& game_root, const fs::path& update_root,
                                           const fs::path& user_data_root, const fs::path& free_for_all_package) {
  const auto started = std::chrono::steady_clock::now();
  PortugueseFolders folders;
  const fs::path root = user_data_root / "4D5307DC" / "localization" / "pt-BR";
  std::string game_summary;
  if (!PrepareGame(game_root, root / "game" / kGuestFolder, game_summary)) {
    folders.summary = "English kept: " + game_summary;
    return folders;
  }
  folders.ready = true;
  folders.game = root / "game" / kGuestFolder;
  folders.summary = "game " + game_summary;
  if (!update_root.empty()) {
    std::string update_summary;
    if (PrepareUpdate(update_root, root / "update" / kGuestFolder, update_summary)) {
      folders.update = root / "update" / kGuestFolder;
    }
    folders.summary += "; Title Update 6 " + update_summary;
  }
  if (!free_for_all_package.empty()) {
    std::string dlc_summary;
    if (PrepareFreeForAll(free_for_all_package, root / "dlc", dlc_summary)) {
      folders.free_for_all = root / "dlc";
      folders.free_for_all_package = free_for_all_package;
    }
    folders.summary += "; Free-For-All " + dlc_summary;
  }
  const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
  folders.summary += " (" + std::to_string(elapsed.count()) + " ms)";
  return folders;
}

void BeginPortuguesePreparation(const fs::path& game_root, const fs::path& update_root, const fs::path& user_data_root,
                                const fs::path& free_for_all_package) {
  std::lock_guard lock(g_prefetch.mutex);
  g_prefetch.key = RequestKey(game_root, update_root, user_data_root, free_for_all_package);
  g_prefetch.work = std::async(std::launch::async, [=] {
    return PreparePortugueseFolders(game_root, update_root, user_data_root, free_for_all_package);
  });
}

PortugueseFolders TakePortuguesePreparation(const fs::path& game_root, const fs::path& update_root,
                                            const fs::path& user_data_root, const fs::path& free_for_all_package) {
  std::future<PortugueseFolders> work;
  {
    std::lock_guard lock(g_prefetch.mutex);
    if (g_prefetch.work.valid() &&
        g_prefetch.key == RequestKey(game_root, update_root, user_data_root, free_for_all_package)) {
      work = std::move(g_prefetch.work);
    }
  }
  return work.valid() ? work.get()
                      : PreparePortugueseFolders(game_root, update_root, user_data_root, free_for_all_package);
}

// A table the title cannot parse would leave it with no text, so the English files stay instead.
std::string ValidateTables(const PortugueseFolders& folders) {
  const std::pair<fs::path, std::string_view> tables[] = {{folders.game / "GameStrings.str", "GameStrings.str"},
                                                          {folders.update / "GameStrings_DLC.str", "GameStrings_DLC.str"}};
  for (const auto& [path, name] : tables) {
    if (path.parent_path().empty()) {
      continue;
    }
    const auto bytes = ReadFile(path);
    const auto table = bytes ? ReadStringTable(*bytes) : std::nullopt;
    if (!table || table->strings.empty()) {
      return std::string(name) + " is not a readable string table";
    }
  }
  return {};
}

bool LinkPortugueseFolders(rex::filesystem::IFileSystem& file_system, const PortugueseFolders& folders) {
  if (!folders.ready) {
    return false;
  }
  if (const std::string invalid = ValidateTables(folders); !invalid.empty()) {
    REXLOG_WARN("Portuguese text: English text kept, {}", invalid);
    g_active.store(false, std::memory_order_relaxed);
    return false;
  }
  rex::filesystem::MountEntry mount;
  mount.path = std::string(kMountPath);
  mount.type = rex::filesystem::ProviderType::kHostDirectory;
  mount.source = folders.game.parent_path().parent_path();
  mount.flags = rex::filesystem::MountFlags::kNone;
  if (auto mounted = file_system.Mount(mount); !mounted) {
    REXLOG_WARN("Portuguese text: could not mount {}: {}", mount.source.string(), mounted.error().GetDescription());
    return false;
  }
  std::vector<FileLink> game_links;
  std::vector<FileLink> update_links;
  std::string failure;
  LinkFiles(file_system, kMountPath, kGameDevice, "game", kGuestFolder, folders.game, kGameFiles, game_links, failure);
  if (failure.empty() && !folders.update.empty()) {
    LinkFiles(file_system, kMountPath, kUpdateDevice, "update", kGuestFolder, folders.update, kUpdateFiles,
             update_links, failure);
  }
  if (failure.empty()) {
    failure = VerifyLinks(file_system, kGameFolder, game_links, "the game folder");
  }
  if (failure.empty() && !update_links.empty()) {
    failure = VerifyLinks(file_system, kUpdateFolder, update_links, "the update folder");
  }
  if (!failure.empty()) {
    for (const auto* links : {&game_links, &update_links}) {
      for (const FileLink& link : *links) {
        (void)file_system.Unlink(link.original);
      }
    }
    REXLOG_WARN("Portuguese text: English text kept, the translated files are not reachable: {}", failure);
    g_active.store(false, std::memory_order_relaxed);
    return false;
  }
  {
    const bool route = !folders.free_for_all.empty();
    std::lock_guard lock(g_free_for_all.mutex);
    g_free_for_all.file_system = route ? &file_system : nullptr;
    g_free_for_all.package = route ? folders.free_for_all_package : fs::path();
    g_free_for_all.mount = std::string(kMountPath);
    g_free_for_all.routes = PortugueseRoutes();
    g_free_for_all.links.clear();
    g_free_for_all.device.clear();
  }
  g_active.store(true, std::memory_order_relaxed);
  return true;
}

bool PortugueseTextActive() { return g_active.load(std::memory_order_relaxed); }

void RouteFreeForAllText() {
  std::lock_guard lock(g_free_for_all.mutex);
  rex::filesystem::IFileSystem* file_system = g_free_for_all.file_system;
  if (!file_system) {
    return;
  }
  // A device index is reused after its package closes, so the previous links never outlive this check.
  for (const std::string& link : g_free_for_all.links) {
    (void)file_system->Unlink(link);
  }
  g_free_for_all.links.clear();
  std::string device;
  for (const rex::filesystem::MountEntry& mount : file_system->GetMounts()) {
    std::error_code ec;
    if (mount.path.starts_with("\\Device\\Content\\") && fs::equivalent(mount.source, g_free_for_all.package, ec)) {
      device = mount.path.ends_with('\\') ? mount.path : mount.path + "\\";
      break;
    }
  }
  if (device.empty()) {
    return;
  }
  for (const PackRoute& route : g_free_for_all.routes) {
    const std::string target = g_free_for_all.mount + "\\dlc\\" + route.served;
    // `save0:\x` resolves to the device path followed by `\x`, so its doubled separator is linked as well.
    for (const std::string& link : {device + route.relative, device + "\\" + route.relative}) {
      if (auto linked = file_system->Link(link, target); linked) {
        g_free_for_all.links.push_back(link);
      } else {
        REXLOG_WARN("Portuguese text: could not link {}: {}", link, linked.error().GetDescription());
      }
    }
  }
  if (device == g_free_for_all.device) {
    return;
  }
  if (const std::string failure = VerifyServedRoutes(*file_system, device, g_free_for_all.routes); !failure.empty()) {
    for (const std::string& link : g_free_for_all.links) {
      (void)file_system->Unlink(link);
    }
    g_free_for_all.links.clear();
    REXLOG_WARN("LOCALIZATION_ROUTE refused on {}, the pack's own files stay: {}", device, failure);
    return;
  }
  g_free_for_all.device = device;
  REXLOG_INFO("LOCALIZATION_ROUTE Free-For-All files verified and served on {} ({} links)", device,
              g_free_for_all.links.size());
}

// ---- Online wording for the languages the game ships ----

namespace {

constexpr std::string_view kOnlineGeneratorVersion = "online-2";
constexpr std::string_view kOnlineMountPath = "\\Device\\CrackdownOnline";
constexpr std::string_view kOnlinePackScene = "Scene_CommonDLC.xzp";
constexpr std::string_view kOnlinePackNeutral = "neutral/Scene_CommonDLC.xzp";

std::atomic<bool> g_online_active{false};

std::string OnlineStamp(const std::vector<std::optional<fs::path>>& inputs, std::string_view language) {
  const std::string digest = OnlineNamesDigest();
  Sha256 hash;
  hash.Update(kOnlineGeneratorVersion.data(), kOnlineGeneratorVersion.size());
  hash.Update(language.data(), language.size());
  hash.Update(digest.data(), digest.size());
  for (const std::optional<fs::path>& input : inputs) {
    const std::string identity = FileIdentity(input) + ";";
    hash.Update(identity.data(), identity.size());
  }
  const Sha256Digest result = hash.Finish();
  std::string hex;
  for (const uint8_t b : result) {
    hex.push_back("0123456789abcdef"[b >> 4]);
    hex.push_back("0123456789abcdef"[b & 15]);
  }
  return hex;
}

bool PrepareOnlineGame(const fs::path& game_root, std::string_view language, const fs::path& folder,
                       std::string& summary) {
  const std::string local = "Local/" + std::string(language) + "/";
  const auto strings_path = FindGameFile(game_root, local + "GameStrings.str");
  const auto scene_path = FindGameFile(game_root, local + "XUIFrontEnd/Scene.xzp");
  if (!strings_path || !scene_path) {
    summary = "the language's text files are missing";
    return false;
  }
  const auto neutral_path = FindGameFile(game_root, "XUIFrontEnd/Scene.xzp");
  const std::string stamp = OnlineStamp({strings_path, scene_path, neutral_path}, language);
  if (IsBuilt(folder, stamp, {"GameStrings.str", "XUIFrontEnd/Scene.xzp"})) {
    summary = "cached";
    return true;
  }
  const auto strings = ReadFile(*strings_path);
  const auto scene = ReadFile(*scene_path);
  if (!strings || !scene) {
    summary = "the language's text files cannot be read";
    return false;
  }
  const auto built_strings = BuildOnlineStrings(*strings, language);
  const auto built_scene = BuildOnlineScenes(*scene, language);
  if (!built_strings || !built_scene) {
    summary = "a text file has an unexpected layout";
    return false;
  }
  // The menu fit is an extra: a neutral scene that cannot be read or is not the shipped one leaves the wording alone.
  const auto neutral = neutral_path ? ReadFile(*neutral_path) : std::nullopt;
  const auto built_neutral = neutral ? BuildTrimmedNeutralScene(*neutral) : std::nullopt;
  const bool serve_neutral = built_neutral && built_neutral->stats.replaced != 0;
  std::error_code ec;
  fs::remove(folder / "stamp", ec);
  fs::remove(folder / kNeutralScene, ec);
  if (!WriteFile(folder / "GameStrings.str", built_strings->bytes) ||
      !WriteFile(folder / "XUIFrontEnd" / "Scene.xzp", built_scene->bytes) ||
      (serve_neutral && !WriteFile(folder / kNeutralScene, built_neutral->bytes)) ||
      !MirrorRest(strings_path->parent_path(), folder, {"GameStrings.str", "XUIFrontEnd/Scene.xzp"}) ||
      !WriteFile(folder / "stamp", std::vector<uint8_t>(stamp.begin(), stamp.end()))) {
    summary = "cannot write " + folder.string();
    return false;
  }
  summary = Describe("strings", built_strings->stats) + "; " + Describe("scenes", built_scene->stats) +
            (serve_neutral ? "; multiplayer popup without System Link" : "; multiplayer popup kept");
  return true;
}

// What the pack's prepared folder holds, so the link step knows which routes to serve.
struct OnlinePackFiles {
  bool language_scene = false;
  bool neutral_scene = false;
};

std::optional<OnlinePackFiles> PrepareOnlineFreeForAll(const fs::path& package, std::string_view language,
                                                       const fs::path& folder, std::string& summary) {
  const std::string local = "Local/" + std::string(language) + "/XUIFrontEnd/Scene_CommonDLC.xzp";
  const auto neutral_path = FindGameFile(package, kFreeForAllScenes);
  const auto language_path = FindGameFile(package, local);
  const auto digest_path = FindGameFile(package, kFreeForAllDigest);
  if (!neutral_path || !language_path || !digest_path) {
    summary = "pack files missing, the pack's own text kept";
    return std::nullopt;
  }
  const std::string stamp = OnlineStamp({neutral_path, language_path, digest_path}, language);
  const bool english = language == "en-US";
  const auto cached = ReadFile(folder / "stamp");
  const auto cached_files = ReadFile(folder / "files");
  if (cached && cached_files && std::string(cached->begin(), cached->end()) == stamp &&
      IsBuilt(folder, stamp, {"Digest2.txt"})) {
    OnlinePackFiles files;
    const std::string listed(cached_files->begin(), cached_files->end());
    files.language_scene = listed.find('L') != std::string::npos;
    files.neutral_scene = listed.find('N') != std::string::npos;
    summary = "cached";
    return files;
  }
  const auto neutral = ReadFile(*neutral_path);
  const auto language_scene = ReadFile(*language_path);
  const auto digest = ReadFile(*digest_path);
  if (!neutral || !language_scene || !digest) {
    summary = "pack files cannot be read, the pack's own text kept";
    return std::nullopt;
  }
  if (Sha256Hex(*neutral) != kFreeForAllScenesSha256) {
    summary = "unknown scene revision, the pack's own text kept";
    return std::nullopt;
  }
  const auto built_language = BuildOnlineScenes(*language_scene, language);
  std::optional<BuiltResource> built_neutral;
  if (english) {
    built_neutral = BuildNeutralScene(*neutral, OnlineNeutralCatalog());
  }
  if (!built_language || (english && !built_neutral)) {
    summary = "unexpected scene layout, the pack's own text kept";
    return std::nullopt;
  }
  OnlinePackFiles files;
  files.language_scene = built_language->stats.replaced != 0;
  files.neutral_scene = built_neutral && built_neutral->stats.replaced != 0;
  if (!files.language_scene && !files.neutral_scene) {
    summary = "nothing to change";
    return std::nullopt;
  }
  const std::string language_entry = "\"Local\\" + std::string(language) + "\\XUIFrontEnd\\Scene_CommonDLC.xzp\" \"";
  std::optional<std::string> rewritten = std::string(reinterpret_cast<const char*>(digest->data()), digest->size());
  if (files.language_scene) {
    rewritten = RewriteDigest(*rewritten, language_entry, Md5Hex(language_scene->data(), language_scene->size()),
                              Md5Hex(built_language->bytes.data(), built_language->bytes.size()));
  }
  if (rewritten && files.neutral_scene) {
    rewritten = RewriteDigest(*rewritten, kDigestNeutralEntry, Md5Hex(neutral->data(), neutral->size()),
                              Md5Hex(built_neutral->bytes.data(), built_neutral->bytes.size()));
  }
  if (!rewritten) {
    summary = "the digest does not list the scenes, the pack's own text kept";
    return std::nullopt;
  }
  std::error_code ec;
  fs::remove(folder / "stamp", ec);
  const std::string listed = std::string(files.language_scene ? "L" : "") + (files.neutral_scene ? "N" : "");
  if ((files.language_scene && !WriteFile(folder / kOnlinePackScene, built_language->bytes)) ||
      (files.neutral_scene && !WriteFile(folder / kOnlinePackNeutral, built_neutral->bytes)) ||
      !WriteFile(folder / "Digest2.txt", std::vector<uint8_t>(rewritten->begin(), rewritten->end())) ||
      !WriteFile(folder / "files", std::vector<uint8_t>(listed.begin(), listed.end())) ||
      !WriteFile(folder / "stamp", std::vector<uint8_t>(stamp.begin(), stamp.end()))) {
    summary = "cannot write " + folder.string();
    return std::nullopt;
  }
  summary = std::string(files.language_scene ? "language scenes " : "") + (files.neutral_scene ? "neutral scenes " : "") +
            "built";
  return files;
}

// The package paths served for the pack: the language scenes and neutral scenes that changed, and the digest that lists
// their new hashes.
std::vector<PackRoute> OnlineRoutes(std::string_view language, const OnlinePackFiles& files) {
  std::vector<PackRoute> routes;
  if (files.language_scene) {
    routes.push_back({"Local\\" + std::string(language) + "\\XUIFrontEnd\\Scene_CommonDLC.xzp", "Scene_CommonDLC.xzp"});
  }
  if (files.neutral_scene) {
    routes.push_back({"XUIFrontEnd\\Scene_CommonDLC.xzp", "neutral\\Scene_CommonDLC.xzp"});
  }
  routes.push_back({"Digest2.txt", "Digest2.txt"});
  return routes;
}

}  // namespace

OnlineNameFolders PrepareOnlineNameFolders(const fs::path& game_root, const fs::path& user_data_root,
                                           const fs::path& free_for_all_package, std::string_view language_key) {
  OnlineNameFolders folders;
  folders.language = std::string(language_key);
  if (!HasOnlineNames(language_key)) {
    folders.summary = "no Online wording for this language";
    return folders;
  }
  const fs::path root = user_data_root / "4D5307DC" / "localization" / "online" / language_key;
  std::string game_summary;
  if (!PrepareOnlineGame(game_root, language_key, root / "game" / language_key, game_summary)) {
    folders.summary = "Xbox Live wording kept: " + game_summary;
    return folders;
  }
  folders.ready = true;
  folders.game = root / "game" / language_key;
  folders.summary = "game " + game_summary;
  if (!free_for_all_package.empty()) {
    std::string pack_summary;
    if (const auto files = PrepareOnlineFreeForAll(free_for_all_package, language_key, root / "dlc", pack_summary)) {
      folders.free_for_all = root / "dlc";
      folders.free_for_all_package = free_for_all_package;
      folders.pack_language_scene = files->language_scene;
      folders.pack_neutral_scene = files->neutral_scene;
    }
    folders.summary += "; Free-For-All " + pack_summary;
  }
  return folders;
}

bool LinkOnlineNameFolders(rex::filesystem::IFileSystem& file_system, const OnlineNameFolders& folders) {
  if (!folders.ready) {
    return false;
  }
  const auto table = ReadFile(folders.game / "GameStrings.str");
  const auto parsed = table ? ReadStringTable(*table) : std::nullopt;
  if (!parsed || parsed->strings.empty()) {
    REXLOG_WARN("Online wording: the game's wording kept, GameStrings.str is not a readable string table");
    g_online_active.store(false, std::memory_order_relaxed);
    return false;
  }
  rex::filesystem::MountEntry mount;
  mount.path = std::string(kOnlineMountPath);
  mount.type = rex::filesystem::ProviderType::kHostDirectory;
  mount.source = folders.game.parent_path().parent_path();
  mount.flags = rex::filesystem::MountFlags::kNone;
  if (auto mounted = file_system.Mount(mount); !mounted) {
    REXLOG_WARN("Online wording: could not mount {}: {}", mount.source.string(), mounted.error().GetDescription());
    return false;
  }
  const std::string local = "Local/" + folders.language;
  const std::string strings_original = local + "/GameStrings.str";
  const std::string scene_original = local + "/XUIFrontEnd/Scene.xzp";
  const ServedFile served[] = {{strings_original.c_str(), "GameStrings.str"},
                               {scene_original.c_str(), "XUIFrontEnd/Scene.xzp"}};
  std::vector<FileLink> links;
  std::string failure;
  LinkFiles(file_system, kOnlineMountPath, kGameDevice, "game", folders.language, folders.game, served, links, failure);
  if (failure.empty()) {
    failure = VerifyLinks(file_system, GuestPath(kGameDevice, local), links, "the game folder");
  }
  if (!failure.empty()) {
    for (const FileLink& link : links) {
      (void)file_system.Unlink(link.original);
    }
    REXLOG_WARN("Online wording: the game's wording kept, the prepared files are not reachable: {}", failure);
    g_online_active.store(false, std::memory_order_relaxed);
    return false;
  }
  std::error_code probe;
  if (fs::is_regular_file(folders.game / kNeutralScene, probe)) {
    const ServedFile neutral[] = {{"XUIFrontEnd/Scene.xzp", kNeutralScene}};
    std::vector<FileLink> neutral_links;
    std::string neutral_failure;
    LinkFiles(file_system, kOnlineMountPath, kGameDevice, "game", folders.language, folders.game, neutral, neutral_links,
              neutral_failure);
    if (neutral_failure.empty()) {
      neutral_failure = VerifyLinks(file_system, GuestPath(kGameDevice, local), neutral_links, "the game folder");
    }
    if (!neutral_failure.empty()) {
      for (const FileLink& link : neutral_links) {
        (void)file_system.Unlink(link.original);
      }
      REXLOG_WARN("Online wording: the multiplayer popup keeps its shipped layout, {}", neutral_failure);
    }
  }
  {
    const bool route = !folders.free_for_all.empty();
    std::lock_guard lock(g_free_for_all.mutex);
    g_free_for_all.file_system = route ? &file_system : nullptr;
    g_free_for_all.package = route ? folders.free_for_all_package : fs::path();
    g_free_for_all.mount = std::string(kOnlineMountPath);
    g_free_for_all.routes =
        route ? OnlineRoutes(folders.language, {folders.pack_language_scene, folders.pack_neutral_scene})
              : std::vector<PackRoute>();
    g_free_for_all.links.clear();
    g_free_for_all.device.clear();
  }
  g_online_active.store(true, std::memory_order_relaxed);
  return true;
}

bool OnlineWordingActive() { return g_online_active.load(std::memory_order_relaxed); }

}  // namespace crackdown::localization

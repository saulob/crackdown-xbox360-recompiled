// Headless runtime test: the cache device and the legacy save layout on the real patched ReXGlue file system.
// Every fixture lives in an isolated temporary directory; no real user_data, window or audio is touched.

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <rex/filesystem/file_system_factory.h>
#include <rex/init.h>

#include "cache_device.h"
#include "save_compat.h"
#include "test_isolation.h"

namespace fs = std::filesystem;
namespace rfs = rex::filesystem;
using crackdown::content::SaveCompatibility;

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

constexpr rfs::Access kRead = rfs::Access::kReadAccess;
constexpr rfs::Access kWrite = rfs::Access::kReadAccess | rfs::Access::kWriteAccess;

template <typename T>
bool FailedWith(const rex::Result<T>& result, rfs::FileSystemError code) {
  return !result && rfs::CodeOf(result.error()) == code;
}

std::vector<uint8_t> Chunk(uint32_t version, uint32_t type, const std::vector<uint8_t>& payload) {
  std::vector<uint8_t> out(20, 0);
  const auto put32 = [&](size_t at, uint32_t value) {
    for (int i = 0; i < 4; ++i) {
      out[at + size_t(i)] = uint8_t(value >> (24 - 8 * i));
    }
  };
  put32(0, 0x4352414Bu);
  put32(4, version);
  put32(8, type);
  put32(16, uint32_t(payload.size()));
  out.insert(out.end(), payload.begin(), payload.end());
  return out;
}

std::vector<uint8_t> LegacyCampaign() {
  std::vector<uint8_t> bytes = Chunk(4, 7, {1, 2, 3, 4, 5, 6, 7, 8});
  const std::vector<uint8_t> terminator = Chunk(4, 1, {});
  bytes.insert(bytes.end(), terminator.begin(), terminator.end());
  return bytes;
}

void WriteHost(const fs::path& path, const std::vector<uint8_t>& bytes) {
  fs::create_directories(path.parent_path());
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
}

std::vector<uint8_t> ReadHost(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

std::vector<uint8_t> ReadGuest(rfs::IFileSystem& files, const std::string& path) {
  auto stat = files.Stat(path);
  auto opened = files.Open(path, {rfs::Disposition::kOpen, kRead});
  if (!stat || !opened) {
    return {};
  }
  std::vector<uint8_t> bytes(size_t(stat->size));
  auto read = opened->file->Read(bytes, 0);
  return read && *read == bytes.size() ? bytes : std::vector<uint8_t>{};
}

bool WriteGuest(rfs::IFileSystem& files, const std::string& path, rfs::Disposition disposition,
                const std::vector<uint8_t>& bytes) {
  auto opened = files.Open(path, {disposition, kWrite});
  if (!opened) {
    return false;
  }
  auto written = opened->file->Write(bytes, 0);
  return written && *written == bytes.size();
}

bool IsDirectory(rfs::IFileSystem& files, const std::string& path) {
  auto stat = files.Stat(path);
  return stat && rfs::HasFlags(stat->attributes, rfs::FileAttributes::kDirectory);
}

std::unique_ptr<rfs::IFileSystem> CacheFileSystem(const fs::path& user_data) {
  auto files = g_factory->Create();
  EXPECT(MountCacheDevice(*files, user_data));
  EXPECT(files->Link("cache:", "\\Device\\cache0"));
  return files;
}

void TestCacheResolvesAfterTheLink(const fs::path& root) {
  auto files = g_factory->Create();
  EXPECT(MountCacheDevice(*files, root / "early"));
  EXPECT(FailedWith(files->Stat("cache:\\XuiFrontend"), rfs::FileSystemError::kNoMount));
  EXPECT(files->Link("cache:", "\\Device\\cache0"));
  EXPECT(FailedWith(files->Stat("cache:\\XuiFrontend"), rfs::FileSystemError::kNotFound));
  EXPECT(IsDirectory(*files, "cache:\\"));
  EXPECT(fs::is_directory(root / "early" / "4D5307DC" / "cache"));
}

void TestCacheDirectoriesAndCollisions(const fs::path& root) {
  auto files = CacheFileSystem(root / "dirs");
  const rfs::OpenOptions create_directory{rfs::Disposition::kCreate, kWrite, true};
  const rfs::OpenOptions open_directory{rfs::Disposition::kOpenIf, kWrite, true};

  EXPECT(files->Open("cache:\\XuiFrontend", create_directory));
  EXPECT(FailedWith(files->Open("cache:\\XuiFrontend", create_directory), rfs::FileSystemError::kExists));
  EXPECT(FailedWith(files->Open("cache:\\xuifrontend", create_directory), rfs::FileSystemError::kExists));
  EXPECT(files->Open("cache:\\XuiFrontend", open_directory));
  EXPECT(IsDirectory(*files, "cache:\\xuifrontend\\"));

  EXPECT(files->CreateDirectories("cache:\\local\\en-US\\xuifrontend"));
  EXPECT(IsDirectory(*files, "cache:\\LOCAL\\en-us\\XuiFrontend"));
  EXPECT(files->CreateDirectories("cache:\\local\\en-US\\xuifrontend"));
  EXPECT(fs::is_directory(root / "dirs" / "4D5307DC" / "cache" / "local" / "en-US" / "xuifrontend"));

  EXPECT(FailedWith(files->Open("cache:\\XuiFrontend\\en-US\\scene.xzp", {rfs::Disposition::kOpen, kRead}),
                    rfs::FileSystemError::kPathNotFound));
  EXPECT(FailedWith(files->Open("cache:\\XuiFrontend\\scene.xzp", {rfs::Disposition::kOpen, kRead}),
                    rfs::FileSystemError::kNotFound));
}

void TestCacheExtractionRoundTrip(const fs::path& root) {
  auto files = CacheFileSystem(root / "extract");
  const std::vector<uint8_t> scene = {'S', 'c', 'e', 'n', 'e', 0, 1, 2, 3};
  EXPECT(files->CreateDirectories("cache:\\XuiFrontend"));
  EXPECT(WriteGuest(*files, "cache:\\XuiFrontend\\Scene.xzp", rfs::Disposition::kCreate, scene));
  EXPECT(ReadGuest(*files, "cache:\\xuifrontend\\scene.XZP") == scene);
  EXPECT(ReadHost(root / "extract" / "4D5307DC" / "cache" / "XuiFrontend" / "Scene.xzp") == scene);

  const std::vector<uint8_t> replaced = {9, 9};
  EXPECT(WriteGuest(*files, "cache:\\XuiFrontend\\Scene.xzp", rfs::Disposition::kOverwriteIf, replaced));
  EXPECT(ReadGuest(*files, "cache:\\XuiFrontend\\Scene.xzp") == replaced);
}

void TestCacheContainment(const fs::path& root) {
  const fs::path base = root / "contain";
  auto files = CacheFileSystem(base);
  const rfs::OpenOptions create{rfs::Disposition::kCreate, kWrite};
  const std::vector<std::string> escapes = {
      "cache:\\..\\escape.txt", "cache:\\XuiFrontend\\..\\..\\escape.txt", "cache:\\..\\..\\..\\escape.txt",
      "cache:\\..\\4D5307DC\\cache\\..\\escape.txt"};
  for (const std::string& path : escapes) {
    {
      auto opened = files->Open(path, create);
    }
    EXPECT(!fs::exists(base / "escape.txt"));
    EXPECT(!fs::exists(base / "4D5307DC" / "escape.txt"));
    EXPECT(!fs::exists(base.parent_path() / "escape.txt"));
  }
  EXPECT(!files->Open("", create));
  EXPECT(!files->Open("cache:\\XuiFrontend\\a:b", create));
#if defined(_WIN32)
  for (const char* name : {"cache:\\CON", "cache:\\nul.txt", "cache:\\Aux", "cache:\\COM1", "cache:\\lpt9.xzp"}) {
    EXPECT(!files->Open(name, create));
  }
  EXPECT(!files->Open("cache:\\trailing.", create));
#endif
}

void TestCacheRejectsAMissingFolder(const fs::path& root) {
  auto files = g_factory->Create();
  const fs::path blocker = root / "blocked";
  WriteHost(blocker, {1});
  EXPECT(!MountCacheDevice(*files, blocker));
  EXPECT(FailedWith(files->Stat("\\Device\\cache0"), rfs::FileSystemError::kNoMount));
}

rfs::MountEntry HostMount(std::string path, const fs::path& source, rfs::MountFlags flags) {
  rfs::MountEntry entry;
  entry.path = std::move(path);
  entry.type = rfs::ProviderType::kHostDirectory;
  entry.source = source;
  entry.flags = flags;
  return entry;
}

void TestGameDataStaysReadOnly(const fs::path& root) {
  const fs::path game = root / "game";
  WriteHost(game / "default.xex", {1, 2, 3});
  auto files = g_factory->Create();
  EXPECT(files->Mount(HostMount("\\Device\\Harddisk0\\Partition1", game, rfs::MountFlags::kNone)));
  EXPECT(files->Link("game:", "\\Device\\Harddisk0\\Partition1"));
  EXPECT(ReadGuest(*files, "game:\\default.xex") == std::vector<uint8_t>({1, 2, 3}));
  EXPECT(!files->Open("game:\\new.bin", {rfs::Disposition::kCreate, kWrite}));
  EXPECT(!files->Open("game:\\default.xex", {rfs::Disposition::kOverwriteIf, kWrite}));
  EXPECT(!files->Remove("game:\\default.xex"));
  EXPECT(ReadHost(game / "default.xex") == std::vector<uint8_t>({1, 2, 3}));
  EXPECT(!fs::exists(game / "new.bin"));
}

struct LegacySave {
  fs::path user_data;
  fs::path container;
  fs::path header;
  fs::path profile;
  std::vector<uint8_t> campaign;
  std::vector<uint8_t> header_bytes;
  std::vector<uint8_t> profile_bytes;
};

LegacySave MakeLegacySave(const fs::path& base) {
  LegacySave save;
  save.user_data = base;
  save.campaign = LegacyCampaign();
  save.header_bytes.assign(328, 0x5A);
  save.profile_bytes = Chunk(4, 2, {9, 9, 9});
  WriteHost(crackdown::CampaignSavePath(base), save.campaign);
  WriteHost(crackdown::CampaignHeaderPath(base), save.header_bytes);
  WriteHost(crackdown::ProfileBlobPath(base), save.profile_bytes);
  save.container = crackdown::CampaignContainerPath(base);
  save.header = crackdown::CampaignHeaderPath(base);
  save.profile = crackdown::ProfileBlobPath(base);
  return save;
}

void MountSave(rfs::IFileSystem& files, const fs::path& container, rfs::MountFlags flags) {
  EXPECT(files.Mount(HostMount("\\Device\\Content\\1\\", container, flags)));
  EXPECT(files.Link("save:", "\\Device\\Content\\1\\"));
}

void TestLegacySaveOpensAndRoundTrips(const fs::path& root) {
  const LegacySave save = MakeLegacySave(root / "legacy");
  const auto check = crackdown::CheckSaves(save.user_data);
  EXPECT(check.profile == SaveCompatibility::kBaseCompatible);
  EXPECT(check.campaign == SaveCompatibility::kBaseCompatible);

  auto files = g_factory->Create();
  MountSave(*files, save.container, rfs::MountFlags::kWritable);
  EXPECT(ReadGuest(*files, "save:\\Crackdown.sav") == save.campaign);
  EXPECT(ReadGuest(*files, "SAVE:\\crackdown.SAV") == save.campaign);

  std::vector<uint8_t> updated = save.campaign;
  updated[23] ^= 0x7F;
  EXPECT(WriteGuest(*files, "save:\\Crackdown.sav", rfs::Disposition::kOpen, updated));
  EXPECT(ReadHost(crackdown::CampaignSavePath(save.user_data)) == updated);
  EXPECT(ReadGuest(*files, "save:\\Crackdown.sav") == updated);
  EXPECT(crackdown::CheckSaves(save.user_data).campaign == SaveCompatibility::kBaseCompatible);

  EXPECT(ReadHost(save.header) == save.header_bytes);
  EXPECT(ReadHost(save.profile) == save.profile_bytes);
}

void TestNewPlayerDataCreatesTheContainer(const fs::path& root) {
  const fs::path user_data = root / "fresh";
  const fs::path container = crackdown::CampaignContainerPath(user_data);
  fs::create_directories(container);
  EXPECT(crackdown::CheckSaves(user_data).combined == SaveCompatibility::kNoSave);

  auto files = g_factory->Create();
  MountSave(*files, container, rfs::MountFlags::kWritable);
  EXPECT(FailedWith(files->Open("save:\\Crackdown.sav", {rfs::Disposition::kOpen, kRead}),
                    rfs::FileSystemError::kNotFound));
  const std::vector<uint8_t> created = Chunk(4, 1, {});
  EXPECT(WriteGuest(*files, "save:\\Crackdown.sav", rfs::Disposition::kCreate, created));
  EXPECT(ReadHost(crackdown::CampaignSavePath(user_data)) == created);
  EXPECT(crackdown::CheckSaves(user_data).campaign == SaveCompatibility::kBaseCompatible);
}

void TestFailedWriteKeepsTheSave(const fs::path& root) {
  const LegacySave save = MakeLegacySave(root / "failure");
  auto files = g_factory->Create();
  MountSave(*files, save.container, rfs::MountFlags::kNone);

  EXPECT(!files->Open("save:\\Crackdown.sav", {rfs::Disposition::kOverwriteIf, kWrite}));
  EXPECT(!files->Remove("save:\\Crackdown.sav"));
  EXPECT(!files->Open("save:\\Crackdown.sav\\..\\..\\Headers\\x", {rfs::Disposition::kCreate, kWrite}));
  EXPECT(ReadHost(crackdown::CampaignSavePath(save.user_data)) == save.campaign);

  auto writable = g_factory->Create();
  MountSave(*writable, save.container, rfs::MountFlags::kWritable);
  EXPECT(!writable->Remove("save:\\missing.bin"));
  EXPECT(ReadGuest(*writable, "save:\\Crackdown.sav") == save.campaign);
}

void TestEmptyBaseSaveOpensAndIsReplaced(const fs::path& root) {
  const fs::path user_data = root / "empty";
  const fs::path container = crackdown::CampaignContainerPath(user_data);
  const std::vector<uint8_t> empty = Chunk(4, 1, {});
  WriteHost(crackdown::CampaignSavePath(user_data), empty);
  EXPECT(crackdown::CheckSaves(user_data).campaign == SaveCompatibility::kBaseCompatible);

  auto files = g_factory->Create();
  MountSave(*files, container, rfs::MountFlags::kWritable);
  EXPECT(ReadGuest(*files, "save:\\Crackdown.sav") == empty);

  const std::vector<uint8_t> replacement = LegacyCampaign();
  EXPECT(WriteGuest(*files, "save:\\Crackdown.sav", rfs::Disposition::kOverwriteIf, replacement));
  EXPECT(ReadHost(crackdown::CampaignSavePath(user_data)) == replacement);
  EXPECT(ReadGuest(*files, "save:\\Crackdown.sav") == replacement);
}

void TestMountLifetimeKeepsTheSave(const fs::path& root) {
  const LegacySave save = MakeLegacySave(root / "lifetime");
  auto files = g_factory->Create();
  MountSave(*files, save.container, rfs::MountFlags::kWritable);
  EXPECT(ReadGuest(*files, "save:\\Crackdown.sav") == save.campaign);

  EXPECT(files->Unlink("save:"));
  EXPECT(files->Unmount("\\Device\\Content\\1\\"));
  EXPECT(FailedWith(files->Stat("save:\\Crackdown.sav"), rfs::FileSystemError::kNoMount));
  EXPECT(ReadHost(crackdown::CampaignSavePath(save.user_data)) == save.campaign);

  MountSave(*files, save.container, rfs::MountFlags::kWritable);
  EXPECT(ReadGuest(*files, "save:\\Crackdown.sav") == save.campaign);
}

void TestOpenHandleKeepsTheSaveOnReplace(const fs::path& root) {
  const LegacySave save = MakeLegacySave(root / "stale");
  auto files = g_factory->Create();
  MountSave(*files, save.container, rfs::MountFlags::kWritable);
  {
    auto held = files->Open("save:\\Crackdown.sav", {rfs::Disposition::kOpen, kRead});
    EXPECT(held);
    std::error_code ec;
    fs::remove_all(save.container, ec);
    if (fs::exists(save.container)) {
      EXPECT(ReadHost(crackdown::CampaignSavePath(save.user_data)) == save.campaign);
    }
  }
  std::error_code ec;
  fs::remove_all(save.container, ec);
  EXPECT(!ec && !fs::exists(save.container));
}

}  // namespace

int main() {
  rex::Config config;
  config.modules = {"rexfilesystem"};
  if (auto started = rex::Init(config); !started) {
    std::printf("FAIL: crackdown_cache_device_tests (module init: %s)\n", started.error().message.c_str());
    return 1;
  }
  g_factory = REX_INTERFACE(rfs::IFileSystemFactory);
  if (!g_factory) {
    std::printf("FAIL: crackdown_cache_device_tests (file system factory)\n");
    rex::Shutdown();
    return 1;
  }

  const fs::path repo_root(CRACKDOWN_REPO_ROOT);
  auto iso = crackdown::test_isolation::IsolatedTempDir::Create("cache_device_rt", repo_root);
  EXPECT(iso.ok());
  if (iso.ok()) {
    const fs::path root = iso.path();
    TestCacheResolvesAfterTheLink(root);
    TestCacheDirectoriesAndCollisions(root);
    TestCacheExtractionRoundTrip(root);
    TestCacheContainment(root);
    TestCacheRejectsAMissingFolder(root);
    TestGameDataStaysReadOnly(root);
    TestLegacySaveOpensAndRoundTrips(root);
    TestNewPlayerDataCreatesTheContainer(root);
    TestFailedWriteKeepsTheSave(root);
    TestEmptyBaseSaveOpensAndIsReplaced(root);
    TestMountLifetimeKeepsTheSave(root);
    TestOpenHandleKeepsTheSaveOnReplace(root);
    EXPECT(iso.SafeCleanup(repo_root));
  }

  g_factory = nullptr;
  rex::Shutdown();
  if (g_failures == 0) {
    std::printf("PASS: crackdown_cache_device_tests\n");
    return 0;
  }
  std::printf("FAIL: crackdown_cache_device_tests (%d failure(s))\n", g_failures);
  return 1;
}

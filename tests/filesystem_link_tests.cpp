// File links on the SDK file system. A link that names a file of another mount must open like it stats, and checking
// that the file is still there belongs to the mount that holds it, never to the folder the link sits in.
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

#include <rex/filesystem/file_system_factory.h>
#include <rex/init.h>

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

constexpr char kLinked[] = "\\Device\\A\\Local\\en-US\\strings.bin";
constexpr char kTarget[] = "\\Device\\B\\served\\strings.bin";
constexpr char kSibling[] = "\\Device\\A\\Local\\en-US\\sibling.bin";

void Write(const fs::path& path, const std::string& text) {
  fs::create_directories(path.parent_path());
  std::ofstream(path, std::ios::binary | std::ios::trunc) << text;
}

std::string Read(rfs::IFileSystem& files, const std::string& path) {
  const auto stat = files.Stat(path);
  auto opened = files.Open(path, {rfs::Disposition::kOpen, rfs::Access::kReadAccess});
  if (!stat || !opened) {
    return {};
  }
  std::string bytes(size_t(stat->size), '\0');
  const auto read = opened->file->Read(std::span<uint8_t>(reinterpret_cast<uint8_t*>(bytes.data()), bytes.size()), 0);
  return read && *read == bytes.size() ? bytes : std::string();
}

bool CanOpen(rfs::IFileSystem& files, const std::string& path) {
  return bool(files.Open(path, {rfs::Disposition::kOpen, rfs::Access::kReadAccess}));
}

struct World {
  fs::path a, b;
  std::unique_ptr<rfs::IFileSystem> files;

  World(const fs::path& root, const char* name) : a(root / name / "a"), b(root / name / "b") {
    Write(a / "Local" / "en-US" / "strings.bin", "english");
    Write(a / "Local" / "en-US" / "sibling.bin", "sibling");
    Write(b / "served" / "strings.bin", "portuguese");
    files = g_factory->Create();
    Mount("\\Device\\A", a);
    Mount("\\Device\\B", b);
  }

  void Mount(const char* path, const fs::path& source) {
    rfs::MountEntry entry;
    entry.path = path;
    entry.type = rfs::ProviderType::kHostDirectory;
    entry.source = source;
    EXPECT(files->Mount(entry));
  }
};

void TestCrossMountLink(const fs::path& root) {
  std::printf("a link to a file of another mount opens, repeatedly, and leaves both mounts intact\n");
  World w(root, "cross");
  EXPECT(w.files->Link(kLinked, kTarget));
  EXPECT(Read(*w.files, kLinked) == "portuguese");
  for (int i = 0; i < 8; ++i) {
    EXPECT(Read(*w.files, kLinked) == "portuguese");
  }
  EXPECT(Read(*w.files, kTarget) == "portuguese");
  EXPECT(Read(*w.files, kSibling) == "sibling");
  EXPECT(w.files->Stat(kLinked) && w.files->Stat(kLinked)->size == 10);
  EXPECT(w.files->Unlink(kLinked));
  EXPECT(Read(*w.files, kLinked) == "english");
  EXPECT(Read(*w.files, kTarget) == "portuguese");
}

void TestSameMountLink(const fs::path& root) {
  std::printf("a link inside one mount opens\n");
  World w(root, "same");
  Write(w.a / "other" / "served.bin", "served");
  EXPECT(w.files->Link(kLinked, "\\Device\\A\\other\\served.bin"));
  EXPECT(Read(*w.files, kLinked) == "served");
  EXPECT(Read(*w.files, kLinked) == "served");
  EXPECT(Read(*w.files, "\\Device\\A\\other\\served.bin") == "served");
  EXPECT(Read(*w.files, kSibling) == "sibling");
}

void TestMissingAndDeletedTargets(const fs::path& root) {
  std::printf("a missing or deleted target is refused without disturbing the mounts, and returns with the file\n");
  World w(root, "gone");
  EXPECT(w.files->Link(kLinked, "\\Device\\B\\served\\absent.bin"));
  EXPECT(!w.files->Stat(kLinked));
  EXPECT(!CanOpen(*w.files, kLinked));
  EXPECT(Read(*w.files, kSibling) == "sibling");
  EXPECT(w.files->Unlink(kLinked));

  EXPECT(w.files->Link(kLinked, kTarget));
  EXPECT(Read(*w.files, kLinked) == "portuguese");
  fs::remove(w.b / "served" / "strings.bin");
  EXPECT(!CanOpen(*w.files, kLinked));
  EXPECT(!CanOpen(*w.files, kTarget));
  EXPECT(Read(*w.files, kSibling) == "sibling");
  Write(w.b / "served" / "strings.bin", "restored");
  EXPECT(Read(*w.files, kLinked) == "restored");

  fs::remove(w.a / "Local" / "en-US" / "sibling.bin");
  EXPECT(!CanOpen(*w.files, kSibling));
  EXPECT(Read(*w.files, kLinked) == "restored");
}

void TestOpenFileKeepsReading(const fs::path& root) {
  std::printf("a file opened through a link keeps its bytes while the mounts change around it\n");
  World w(root, "lifetime");
  EXPECT(w.files->Link(kLinked, kTarget));
  auto first = w.files->Open(kLinked, {rfs::Disposition::kOpen, rfs::Access::kReadAccess});
  EXPECT(first);
  if (!first) {
    return;
  }
  EXPECT(Read(*w.files, kLinked) == "portuguese");
  std::vector<uint8_t> bytes(10);
  const auto read = first->file->Read(bytes, 0);
  EXPECT(read && *read == 10 && std::string(bytes.begin(), bytes.end()) == "portuguese");
  EXPECT(Read(*w.files, kSibling) == "sibling");
  const auto again = first->file->Read(bytes, 0);
  EXPECT(again && *again == 10);
}

void TestLayersAndOverlayPrecedence(const fs::path& root) {
  std::printf("a link to a mount with VFS overlays serves the top layer and follows the overlay\n");
  World w(root, "layers");
  const fs::path overlay_one = root / "layers" / "overlay1";
  const fs::path overlay_two = root / "layers" / "overlay2";
  Write(overlay_one / "served" / "strings.bin", "overlay one");
  Write(overlay_two / "served" / "strings.bin", "overlay two");
  EXPECT(w.files->Link(kLinked, kTarget));
  EXPECT(Read(*w.files, kLinked) == "portuguese");
  EXPECT(w.files->AddVFSOverlay("\\Device\\B", rfs::MountSource{overlay_one, nullptr}));
  EXPECT(Read(*w.files, kLinked) == "overlay one");
  EXPECT(w.files->AddVFSOverlay("\\Device\\B", rfs::MountSource{overlay_two, nullptr}));
  EXPECT(Read(*w.files, kLinked) == "overlay two");
  EXPECT(Read(*w.files, kTarget) == "overlay two");
  EXPECT(Read(*w.files, kSibling) == "sibling");
  EXPECT(w.files->RemoveVFSOverlay("\\Device\\B", rfs::MountSource{overlay_two, nullptr}));
  EXPECT(Read(*w.files, kLinked) == "overlay one");
  EXPECT(w.files->RemoveVFSOverlay("\\Device\\B", rfs::MountSource{overlay_one, nullptr}));
  EXPECT(Read(*w.files, kLinked) == "portuguese");
  EXPECT(Read(*w.files, kSibling) == "sibling");
}

void TestUnmountAndRemount(const fs::path& root) {
  std::printf("a link follows its target mount out and back\n");
  World w(root, "mount");
  EXPECT(w.files->Link(kLinked, kTarget));
  EXPECT(Read(*w.files, kLinked) == "portuguese");
  EXPECT(w.files->Unmount("\\Device\\B"));
  EXPECT(!CanOpen(*w.files, kLinked));
  EXPECT(Read(*w.files, kSibling) == "sibling");
  w.Mount("\\Device\\B", w.b);
  EXPECT(Read(*w.files, kLinked) == "portuguese");
}

void TestConcurrentOpens(const fs::path& root) {
  std::printf("threads opening through the link and its folder together all read their own file\n");
  World w(root, "threads");
  EXPECT(w.files->Link(kLinked, kTarget));
  std::atomic<int> bad{0};
  std::vector<std::thread> threads;
  for (int t = 0; t < 4; ++t) {
    threads.emplace_back([&, t] {
      for (int i = 0; i < 200; ++i) {
        const bool linked = (i + t) % 2 == 0;
        const std::string got = Read(*w.files, linked ? kLinked : kSibling);
        if (got != (linked ? "portuguese" : "sibling")) {
          ++bad;
        }
      }
    });
  }
  for (std::thread& thread : threads) {
    thread.join();
  }
  EXPECT(bad == 0);
}

}  // namespace

int main() {
  rex::Config config;
  config.modules = {"rexfilesystem"};
  if (auto started = rex::Init(config); !started) {
    std::printf("FAIL: crackdown_filesystem_link_tests (module init: %s)\n", started.error().message.c_str());
    return 1;
  }
  g_factory = REX_INTERFACE(rfs::IFileSystemFactory);
  if (!g_factory) {
    std::printf("FAIL: crackdown_filesystem_link_tests (file system factory)\n");
    rex::Shutdown();
    return 1;
  }
  const fs::path repo_root(CRACKDOWN_REPO_ROOT);
  auto iso = crackdown::test_isolation::IsolatedTempDir::Create("filesystem_link", repo_root);
  EXPECT(iso.ok());
  if (iso.ok()) {
    TestCrossMountLink(iso.path());
    TestSameMountLink(iso.path());
    TestMissingAndDeletedTargets(iso.path());
    TestOpenFileKeepsReading(iso.path());
    TestLayersAndOverlayPrecedence(iso.path());
    TestUnmountAndRemount(iso.path());
    TestConcurrentOpens(iso.path());
    EXPECT(iso.SafeCleanup(repo_root));
  }
  g_factory = nullptr;
  rex::Shutdown();
  if (g_failures == 0) {
    std::printf("PASS: crackdown_filesystem_link_tests\n");
    return 0;
  }
  std::printf("FAIL: crackdown_filesystem_link_tests (%d failure(s))\n", g_failures);
  return 1;
}

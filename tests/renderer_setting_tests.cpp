#include "check.h"
#include "renderer_setting.h"
#include "settings_file.h"

using namespace crackdown;

namespace {

std::string Drop(const std::string& text) { return DropUnusableRendererSetting(text, true); }

void TestUsableChoicesAreKept() {
  for (const char* line : {"gpu = \"any\"\n", "gpu = \"d3d12\"\n", "gpu.driver = 'vulkan'\n", "gpu = \"vulkan,any\" # x\n"}) {
    CHECK(Drop(line) == line);
  }
  CHECK(DropUnusableRendererSetting("gpu = \"d3d12\"\n", false).empty());
}

void TestUnusableChoicesAreRemovedAndTheRestKept() {
  const std::string controls = "keybind_right_trigger = \"E,O,LMB\"\r\nvsync = true\r\nunknown_new_key = 1\r\n";
  for (const char* line : {"gpu = \"\"", "gpu = \"xenos\"", "gpu.driver = \"\"", "gpu = 3", "gpu = \"d3d11\"",
                           "gpu = \"any,\"", "gpu ="}) {
    CHECK(Drop(controls + line + "\r\n") == controls);
    CHECK(Drop(std::string(line) + "\r\n" + controls) == controls);
  }
  CHECK(Drop("gpu_plugin = \"\"\n") == "gpu_plugin = \"\"\n");
}

void TestControlChangesNeverTouchTheRenderer() {
  const std::string saved = "keybind_a = \"X\"\n";
  CHECK(Drop(saved) == saved);
}

void TestMigrationKeepsBackupAndIsIdempotent() {
  check::TempDir dir;
  const auto file = dir.path() / "settings.toml";
  const std::string original = "gpu = \"\"\nvsync = false\n";
  check::WriteText(file, original);
  CHECK(MigratePlayerSettings(file, [](const std::string& t) { return DropUnusableRendererSetting(t, true); }));
  CHECK(check::ReadText(file) == "vsync = false\n");
  CHECK(check::ReadText(dir.path() / "settings.toml.bak") == original);
  CHECK(!std::filesystem::exists(dir.path() / "settings.toml.tmp"));
  CHECK(!MigratePlayerSettings(file, [](const std::string& t) { return DropUnusableRendererSetting(t, true); }));
}

void TestInterruptedWriteLeavesOriginal() {
  check::TempDir dir;
  const auto file = dir.path() / "settings.toml";
  check::WriteText(file, "gpu = \"\"\n");
  std::filesystem::create_directory(dir.path() / "settings.toml.tmp");
  CHECK(!MigratePlayerSettings(file, [](const std::string& t) { return DropUnusableRendererSetting(t, true); }));
  CHECK(check::ReadText(file) == "gpu = \"\"\n");
}

}  // namespace

void TestVulkanSelectionFollowsTheSdk() {
  for (const char* driver : {"", "any", "d3d12", " d3d12 ", "d3d12,vulkan"}) {
    CHECK(!SelectsVulkan(driver, true));
  }
  for (const char* driver : {"vulkan", " vulkan", "vulkan,any"}) {
    CHECK(SelectsVulkan(driver, true));
  }
  for (const char* driver : {"", "any", "vulkan"}) {
    CHECK(SelectsVulkan(driver, false));
  }
}

int main() {
  TestVulkanSelectionFollowsTheSdk();
  TestUsableChoicesAreKept();
  TestUnusableChoicesAreRemovedAndTheRestKept();
  TestControlChangesNeverTouchTheRenderer();
  TestMigrationKeepsBackupAndIsIdempotent();
  TestInterruptedWriteLeavesOriginal();
  return check::Finish("renderer_setting_tests");
}

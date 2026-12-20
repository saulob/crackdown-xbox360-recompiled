// Lote 15: Linux, Vulkan and Steam Deck parity tests.

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "check.h"
#include "graphics_adapters.h"
#include "internal_render_scale.h"
#include "presentation_setting.h"
#include "relaunch_command.h"

namespace fs = std::filesystem;

namespace {

fs::path RepoRoot() {
  return fs::path(CRACKDOWN_SRC_DIR) / "..";
}

std::string Read(const char* relative) {
  return check::ReadText(RepoRoot() / relative);
}

bool Has(const std::string& text, const std::string& needle) {
  return text.find(needle) != std::string::npos;
}

void TestVulkanAndLinuxSdkPatchesPresent() {
  std::printf("Vulkan performance, correctness, RenderDoc and Linux runtime SDK patches are present\n");
  const fs::path patch_dir = RepoRoot() / "patches" / "rexglue-sdk";
  const char* required_patches[] = {
      "0011-vulkan-device-preference.patch",
      "0027-linux-command-thread-wait.linux.patch",
      "0038-vulkan-submissions-and-occlusion.patch",
      "0039-vulkan-render-target-transfers.patch",
      "0040-vulkan-edram-dump-dirty-tiles.patch",
      "0043-vulkan-resolve-copy-into-textures.patch",
      "0046-vulkan-resolve-deferred-writeback.patch",
      "0049-vulkan-internal-render-scale.patch",
      "0053-vulkan-occlusion-query-results.patch",
      "0058-vulkan-readback-resolve-max-bytes.patch",
      "0067-sdl-video-failure-guidance.linux.patch",
      "0117-vulkan-vram-fallback-and-device-fault.patch",
      "0118-vulkan-device-lost-and-crash-guards.patch",
      "0128-posix-private-guest-memory-unlink.linux.patch",
      "0137-vulkan-per-draw-vertex-buffer-residency.patch",
      "0138-vulkan-streamed-dynamic-pages.patch",
      "0139-vulkan-unchanged-constant-writes.patch",
      "0140-vulkan-float-constant-runs.patch",
      "0141-vulkan-index-buffer-binding-memo.patch",
      "0142-gpu-plugin-thinlto.linux.patch",
      "0143-texture-mip-layout.patch",
      "0153-inline-bit-scan-forward.linux.patch",
      "0154-texture-cache-resolve-target-index.linux.patch",
      "0155-vulkan-draw-state-memo.patch",
  };
  for (const char* name : required_patches) {
    const fs::path path = patch_dir / name;
    CHECK(fs::is_regular_file(path));
    const std::string body = check::ReadText(path);
    CHECK(Has(body, "diff --git "));
  }
  const std::string p153 = Read("patches/rexglue-sdk/0153-inline-bit-scan-forward.linux.patch");
  CHECK(Has(p153, "std::countr_zero"));
  const std::string p154 = Read("patches/rexglue-sdk/0154-texture-cache-resolve-target-index.linux.patch");
  CHECK(Has(p154, "textures_by_base_page_"));
  const std::string p155 = Read("patches/rexglue-sdk/0155-vulkan-draw-state-memo.patch");
  CHECK(Has(p155, "IsDrawStateMemoEnabled()"));
  CHECK(Has(p155, "first_run"));
}

void TestVulkanInternalRenderScaleAndPresentation() {
  std::printf("Vulkan internal render target path and VSync present-mode selection\n");
  CHECK(!crackdown::RequiredVulkanRenderTargetPath(100, "").has_value());
  CHECK(crackdown::RequiredVulkanRenderTargetPath(75, "") == "fbo");
  CHECK(crackdown::RequiredVulkanRenderTargetPath(50, "") == "fbo");
  CHECK(!crackdown::RequiredVulkanRenderTargetPath(75, "fsi").has_value());
  CHECK(crackdown::RequiredRenderTargetPath(75, "") == "rtv");
  CHECK(crackdown::RequiredVulkanRenderTargetPath(100, "", true) == "fbo");
  CHECK(!crackdown::RequiredVulkanRenderTargetPath(100, "fsi", true).has_value());
  CHECK(!crackdown::RequiredVulkanRenderTargetPath(100, "", false).has_value());

  const auto linux_vsync = crackdown::VsyncOffSettingsForPlatform(false);
  CHECK(linux_vsync.size() == 3);
  CHECK(linux_vsync[0] == "vulkan_allow_present_mode_immediate");
  CHECK(linux_vsync[1] == "vulkan_allow_present_mode_mailbox");
  CHECK(linux_vsync[2] == "vulkan_allow_present_mode_fifo_relaxed");

  // VSync On disallows immediate/mailbox/fifo_relaxed -> guaranteed FIFO.
  CHECK(crackdown::SelectVulkanPresentMode(false, false, false, true, true, true) ==
        crackdown::VulkanPresentMode::kFifo);
  // VSync Off prefers immediate -> mailbox -> fifo_relaxed -> FIFO fallback.
  CHECK(crackdown::SelectVulkanPresentMode(true, true, true, true, true, true) ==
        crackdown::VulkanPresentMode::kImmediate);
  CHECK(crackdown::SelectVulkanPresentMode(true, true, true, false, true, true) ==
        crackdown::VulkanPresentMode::kMailbox);
  CHECK(crackdown::SelectVulkanPresentMode(true, true, true, false, false, true) ==
        crackdown::VulkanPresentMode::kFifoRelaxed);
  CHECK(crackdown::SelectVulkanPresentMode(true, true, true, false, false, false) ==
        crackdown::VulkanPresentMode::kFifo);
}

void TestAppImageRelaunchAndAdapterResolution() {
  std::printf("AppImage relaunch preserves original AppImage path and GPU adapter resolution\n");
  const auto cmd = crackdown::MakeRelaunchCommand(
      {"/tmp/.mount_crack/usr/bin/crackdown", "--user_data_root=/home/deck/data"},
      "/home/deck/Games/Crackdown Recompiled.AppImage", "/tmp/.mount_crack/usr/bin/crackdown",
      "--crackdown_skip_launcher=true");
  CHECK(cmd.has_value());
  if (cmd) {
    CHECK(cmd->executable == "/home/deck/Games/Crackdown Recompiled.AppImage");
    CHECK(cmd->argv.size() == 3);
    CHECK(cmd->argv[0] == "/home/deck/Games/Crackdown Recompiled.AppImage");
    CHECK(cmd->argv[1] == "--user_data_root=/home/deck/data");
    CHECK(cmd->argv[2] == "--crackdown_skip_launcher=true");
  }
  const auto direct = crackdown::MakeRelaunchCommand(
      {"/opt/crackdown/crackdown"}, nullptr, "/opt/crackdown/crackdown", "--crackdown_skip_launcher=true");
  CHECK(direct.has_value() && direct->executable == "/opt/crackdown/crackdown");

  // Steam Deck APU + discrete eGPU ordering and fallback.
  const std::vector<crackdown::GraphicsAdapter> deck_adapters = {
      {1, "AMD Radeon RX 7800 XT", 0x1002, 0x747E, uint64_t(16) << 30, 0, "24.2.1"},
      {0, "AMD Custom GPU 0405 (RADV VANGOGH)", 0x1002, 0x163F, uint64_t(4) << 30, 0, "24.2.1"},
  };
  CHECK(crackdown::ResolveGraphicsAdapter("0", deck_adapters) == 0);
  CHECK(crackdown::ResolveGraphicsAdapter("1", deck_adapters) == 1);
  CHECK(crackdown::ResolveGraphicsAdapter("9", deck_adapters) == 1);
}

void TestSyntheticAppDirAndPackagingGates() {
  std::printf("AppImage runtime pin, FUSE fallback, glibc/GLIBCXX/CXXABI and RPATH gates\n");
  const std::string baseline = Read("patches/appimage-runtime/baseline.env");
  CHECK(Has(baseline, "RUNTIME_REPO=https://github.com/AppImage/type2-runtime.git"));
  CHECK(Has(baseline, "RUNTIME_TAG=20251108"));
  CHECK(Has(baseline, "RUNTIME_COMMIT=dd6cebedcbddde9c82f89b011e8e1d40b6e43868"));
  CHECK(Has(baseline, "RUNTIME_SHA256="));
  CHECK(fs::is_regular_file(RepoRoot() / "patches/appimage-runtime/0001-extract-and-run-when-fuse-fails.patch"));

  const std::string runtime_sh = Read("tools/build-appimage-runtime.sh");
  CHECK(Has(runtime_sh, "--check-image"));
  CHECK(Has(runtime_sh, ".digest_md5"));

  const std::string pkg = Read("tools/package-linux.sh");
  CHECK(Has(pkg, "MAX_GLIBC=2.31"));
  CHECK(Has(pkg, "GLIBCXX_"));
  CHECK(Has(pkg, "CXXABI_"));
  CHECK(Has(pkg, "provided_cxx="));
  CHECK(Has(pkg, "for f in \"${RUNTIME_LIBS[@]}\"; do"));
  CHECK(Has(pkg, "--check-image \"$OUT\"") || Has(pkg, "--check-image \"$OUT_TMP\""));
  CHECK(Has(pkg, "./verify.AppImage --appimage-extract"));
  CHECK(Has(pkg, "bash \"$ROOT/tools/check-appdir-files.sh\" \"$APPDIR\""));
  const std::string scan = Read("tools/check-appdir-files.sh");
  CHECK(Has(scan, "*renderdoc*"));
  CHECK(Has(scan, "bug_reports*"));
  CHECK(Has(scan, "*pipeline_cache*"));

  const std::string apprun = Read("packaging/linux/AppRun");
  CHECK(Has(apprun, "GLIBCXX_3.4.32"));
  CHECK(Has(apprun, "exec \"$HERE/usr/bin/crackdown\" \"$@\""));

  const std::string desktop = Read("packaging/linux/io.github.saulob.crackdown.desktop");
  CHECK(Has(desktop, "StartupWMClass=io.github.saulob.crackdown"));
  CHECK(Has(desktop, "Categories=Game;"));

  // Exercise isolated temporary AppDir fixture creation and cleanup using Lote 14 isolation guards.
  check::TempDir fixture;
  const fs::path bin_dir = fixture.path() / "usr" / "bin";
  const fs::path lib_dir = fixture.path() / "usr" / "lib";
  fs::create_directories(bin_dir);
  fs::create_directories(lib_dir);
  {
    std::ofstream(bin_dir / "crackdown") << "ELF";
    std::ofstream(bin_dir / "librexruntime.so") << "ELF";
    std::ofstream(bin_dir / "librexgpu-xenos.so") << "ELF";
    std::ofstream(fixture.path() / "AppRun") << apprun;
    std::ofstream(fixture.path() / "io.github.saulob.crackdown.desktop") << desktop;
  }
  CHECK(fs::is_regular_file(bin_dir / "crackdown"));
  CHECK(fs::is_regular_file(bin_dir / "librexruntime.so"));
  CHECK(fs::is_regular_file(bin_dir / "librexgpu-xenos.so"));
  CHECK(!fs::exists(fixture.path() / "user_data"));
}

void TestLinuxParityImplementationsInSources() {
  std::printf("Linux GPU enumeration, settings, crash reporting, curl safety and libdl linkage\n");
  const std::string adapters = Read("src/graphics_adapters.cpp");
  CHECK(Has(adapters, "libvulkan.so.1"));
  CHECK(Has(adapters, "VK_PHYSICAL_DEVICE_TYPE_CPU"));
  CHECK(Has(adapters, "ListVulkanAdapters"));
  CHECK(Has(adapters, "vkGetPhysicalDeviceMemoryProperties"));
  CHECK(Has(adapters, "MESA_VK_DEVICE_SELECT"));

  const std::string settings = Read("src/settings.cpp");
  CHECK(Has(settings, "vulkan_device"));
  CHECK(Has(settings, "render_target_path_vulkan"));
  CHECK(Has(settings, "MESA_VK_DEVICE_SELECT"));

  const std::string crash = Read("src/crash_report.cpp");
  CHECK(Has(crash, "sigaltstack"));
  CHECK(Has(crash, "SA_RESETHAND"));
  CHECK(Has(crash, "HandleFatalSignal"));
  CHECK(Has(crash, "UtcTimeFromUnixSeconds"));
  CHECK(!Has(crash, "dladdr("));
  CHECK(!Has(crash, "backtrace("));
  CHECK(!Has(crash, "localtime_r("));

  const std::string http = Read("src/launcher_http.cpp");
  CHECK(Has(http, "mkdtemp"));
  CHECK(Has(http, "execvp(\"curl\""));
  CHECK(Has(http, "--max-redirs"));
  CHECK(Has(http, "=https,http"));
  CHECK(!Has(http, "popen("));

  const std::string cmake = Read("CMakeLists.txt");
  CHECK(Has(cmake, "target_link_libraries(crackdown PRIVATE Threads::Threads ${CMAKE_DL_LIBS})"));

  const std::string platform_src = Read("src/platform.cpp");
  CHECK(Has(platform_src, "#include <imgui.h>"));
  CHECK(!Has(platform_src, "GImGui"));

  const std::string probe_src = Read("src/decoded_image_probe.cpp");
  CHECK(Has(probe_src, "/proc/self/exe"));
  CHECK(Has(probe_src, "execv("));
  CHECK(!Has(probe_src, "standalone decoder is unavailable on this platform"));

  const std::string gamepad_src = Read("src/imgui_gamepad.cpp");
  CHECK(Has(gamepad_src, "#if defined(_WIN32)\n  bool xinput_connected = false;") ||
        Has(gamepad_src, "#if defined(_WIN32)\r\n  bool xinput_connected = false;"));

  const std::string launcher_cmake = Read("cmake/crackdown_launcher.cmake");
  CHECK(Has(launcher_cmake, "FILE_PERMISSIONS OWNER_READ OWNER_WRITE GROUP_READ WORLD_READ"));
  // The launcher is patched in a copy under the build folder, whose git calls ignore the execute bit a Windows drive reports;
  // no script changes modes recursively in the checkout.
  CHECK(Has(launcher_cmake, "\"${GIT_EXECUTABLE}\" -c core.fileMode=false -C \"${output_dir}\" apply --ignore-whitespace --check"));
  CHECK(Has(launcher_cmake, "\"${GIT_EXECUTABLE}\" -c core.fileMode=false -C \"${output_dir}\" apply --ignore-whitespace \"${_patch}\""));
  CHECK(Has(launcher_cmake, "set(_trg_patched_dir \"${CMAKE_BINARY_DIR}/trg-launcher-patched\")"));
  for (const char* script : {"tools/package-linux.sh", "tools/build.sh", "tools/rexglue-stack.sh", "tools/_validation.sh"}) {
    CHECK(!Has(Read(script), "chmod -R"));
  }

  // Windows and Linux codegen identity checks must match the exact same codegen patch paths
  // (src/codegen/ and resources/templates/codegen/) and exclude Linux-only runtime patches.
  const std::string ps_codegen = Read("tools/codegen-inputs.ps1");
  const std::string sh_codegen = Read("tools/check-guest-code.sh");
  CHECK(Has(ps_codegen, "^diff --git a/(src/codegen/|resources/templates/codegen/)"));
  CHECK(Has(sh_codegen, "^diff --git a/(src/codegen/|resources/templates/codegen/)"));
  CHECK(Has(sh_codegen, "*.linux.patch"));
  // These runtime patches do not touch codegen paths.
  for (const char* name : {"patches/rexglue-sdk/0153-inline-bit-scan-forward.linux.patch",
                           "patches/rexglue-sdk/0154-texture-cache-resolve-target-index.linux.patch",
                           "patches/rexglue-sdk/0155-vulkan-draw-state-memo.patch"}) {
    const std::string body = Read(name);
    CHECK(!Has(body, "diff --git a/src/codegen/"));
    CHECK(!Has(body, "diff --git a/resources/templates/codegen/"));
  }
}

}  // namespace

int main() {
  TestVulkanAndLinuxSdkPatchesPresent();
  TestVulkanInternalRenderScaleAndPresentation();
  TestAppImageRelaunchAndAdapterResolution();
  TestSyntheticAppDirAndPackagingGates();
  TestLinuxParityImplementationsInSources();
  return check::Finish("lote15_linux_vulkan_parity_tests");
}

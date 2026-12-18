// Writes the decrypted, decompressed guest image of an Xbox 360 XEX to a file, loading it the same way
// `rexglue codegen` does (a title runtime that is loaded and never launched).
//   dump_image <game_root> <xex name> <out.bin> [<update_root>]
// With <update_root> the image is patched with <update_root>/Default.xexp, applied the way the Title Update 6
// executable applies it: title.update_root and runtime.xex_patch=update:\Default.xexp.
// Prints "base size" so analysis scripts know where the image starts.
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

#include <rex/apu/audio_system.h>
#include <rex/app/app.h>
#include <rex/gpu/graphics_system.h>
#include <rex/hid/input_system.h>
#include <rex/kernel/module.h>
#include <rex/kernel/object/module_object.h>
#include <rex/kernel/object/object_table.h>
#include <rex/kernel/runtime_settings.h>
#include <rex/kernel/title_paths.h>
#include <rex/kernel/title_runtime.h>
#include <rex/path_settings.h>
#include <rex/ppc/image.h>
#include <rex/ui/ui_system.h>

namespace {

// No driver is selected, so nothing opens a window or an audio device.
class DumpApp final : public rex::app::App {
 public:
  DumpApp() : App("crackdown_dump_image") {}

 protected:
  rex::Result<void> OnConfigure(rex::SettingsRegistry&) override {
    REX_TRY_VOID(REX_PATHS().user_root.SetText(rex::SettingLayer::kTitle, "{title.game_root}"));
    REX_TRY_VOID(GetUI().GetSettings().driver.SetText(rex::SettingLayer::kTitle, "none"));
    REX_TRY_VOID(GetInput().GetSettings().drivers.SetText(rex::SettingLayer::kTitle, "none"));
    REX_TRY_VOID(GetAudio().GetSettings().driver.SetText(rex::SettingLayer::kTitle, "none"));
    REX_TRY_VOID(GetGraphics().GetSettings().driver.SetText(rex::SettingLayer::kTitle, "none"));
    return rex::Ok();
  }
};

}  // namespace

int main(int argc, char** argv) {
  if (argc != 4 && argc != 5) {
    std::fprintf(stderr, "usage: dump_image <game_root> <xex name> <out.bin> [<update_root>]\n");
    return 2;
  }
  DumpApp app;
  if (auto started = app.Init(rex::CLIArgList::Parse(std::span<const std::string>{})); !started) {
    std::fprintf(stderr, "app start failed: %s\n", started.error().GetDescription().c_str());
    return 1;
  }
  int result = 1;
  {
    rex::kernel::TitleRuntime runtime;
    rex::kernel::TitlePaths& title = runtime.GetTitlePaths();
    bool configured = title.game_root.Set(argv[1]).has_value() && title.entry.Set(argv[2]).has_value();
    if (configured && argc == 5) {
      configured = title.update_root.Set(argv[4]).has_value() &&
                   runtime.GetRuntimeSettings().xex_patch.Set("update:\\Default.xexp").has_value();
    }
    if (!configured) {
      std::fprintf(stderr, "runtime settings refused\n");
    } else if (auto loaded = runtime.Load(); !loaded) {
      std::fprintf(stderr, "XEX load failed: %s\n", loaded.error().GetDescription().c_str());
    } else {
      const auto module = runtime.GetObjectTable().Get<rex::kernel::ModuleObject>(
          runtime.GetModuleRegistry().GetExecutable().value_or(0));
      const auto* xex = module ? module->GetXEX() : nullptr;
      if (!xex) {
        std::fprintf(stderr, "no executable module after load\n");
      } else {
        const uint32_t base = xex->GetBaseAddress();
        const uint32_t size = xex->GetImageSize();
        const auto bytes = runtime.GetGuestMemory().GetReadOnlySpan(base, size);
        std::ofstream out(argv[3], std::ios::binary);
        if (bytes && out.write(reinterpret_cast<const char*>(bytes->data()), static_cast<std::streamsize>(size))) {
          std::printf("0x%08X 0x%08X\n", base, size);
          result = 0;
        } else {
          std::fprintf(stderr, "cannot write %s\n", argv[3]);
        }
      }
    }
    runtime.Unload(rex::kernel::TitleUnloadReason::kTitleExit);
  }
  app.Shutdown();
  return result;
}

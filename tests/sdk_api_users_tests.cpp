// Project-side users of the APIs added by SDK patches 0158-0163: each patch declares the API and the project calls it.
#include <filesystem>
#include <string>

#include "check.h"

namespace {

using check::ReadText;

bool Has(const std::string& text, const char* needle) {
  return text.find(needle) != std::string::npos;
}

std::string Src(const char* name) {
  return ReadText(std::filesystem::path(CRACKDOWN_SRC_DIR) / name);
}

std::string AllPatches() {
  std::string all;
  for (const auto& entry : std::filesystem::directory_iterator(CRACKDOWN_PATCH_DIR)) {
    if (entry.path().extension() == ".patch") {
      all += ReadText(entry.path());
    }
  }
  return all;
}

void TestMouseLockSuspended(const std::string& patches) {
  CHECK(Has(patches, "SetMouseLockSuspended"));
  const std::string look = Src("mouse_look.cpp");
  CHECK(Has(look, "input->SetMouseLockSuspended(suspended)"));
  CHECK(Has(look, "SuspendPointerLock(!captured)"));
  CHECK(Has(look, "SuspendPointerLock(false);"));
}

// Upstream gates pads by focus unless hid.background_input is on; the title layer pins it off.
void TestPadFocusGate(const std::string& patches) {
  CHECK(!Has(patches, "pad_focus_gate"));
  CHECK(Has(Src("crackdown_app.h"),
            "GetInput().GetSettings().background_input.SetText(rex::SettingLayer::kTitle, \"false\")"));
}

void TestDecodeImageRgba(const std::string& patches) {
  CHECK(Has(patches, "DecodeImageRGBA"));
  CHECK(Has(Src("ui_texture.cpp"), "rex::ui::DecodeImageRGBA(data, size, width, height)"));
}

void TestOpenXexTitleXdbf(const std::string& patches) {
  CHECK(Has(patches, "OpenXEXTitleXDBF"));
  const std::string loader = Src("launcher_achievements_loader.cpp");
  CHECK(Has(loader, "factory->OpenXEXTitleXDBF("));
  CHECK(Has(loader, "ErrorCategory::kNotFound"));
}

void TestWindowQueries(const std::string& patches) {
  CHECK(Has(patches, "IsMinimized"));
  CHECK(Has(patches, "IsFullscreen"));
  CHECK(Has(patches, "GetContentScale"));
  const std::string window = Src("window_host.cpp");
  CHECK(Has(window, "ui_->IsMinimized()"));
  CHECK(Has(window, "ui.GetContentScale()"));
  CHECK(Has(window, "return ui.IsFullscreen();"));
}

void TestReservedDeviceName(const std::string& patches) {
  CHECK(Has(patches, "IsReservedDeviceName"));
}

}  // namespace

int main() {
  const std::string patches = AllPatches();
  CHECK(!patches.empty());
  TestMouseLockSuspended(patches);
  TestPadFocusGate(patches);
  TestDecodeImageRgba(patches);
  TestOpenXexTitleXdbf(patches);
  TestWindowQueries(patches);
  TestReservedDeviceName(patches);
  return check::Finish("sdk_api_users");
}

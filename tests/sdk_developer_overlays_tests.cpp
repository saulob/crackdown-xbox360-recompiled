#include <filesystem>
#include <string>

#include "check.h"

namespace {

const std::filesystem::path kRepo = std::filesystem::path(CRACKDOWN_SRC_DIR) / "..";

std::string Patch() {
  return check::ReadText(kRepo / "patches" / "rexglue-sdk-v0.12" / "0178-ui-no-sdk-developer-overlays.patch");
}

bool Has(const std::string& text, const char* needle) { return text.find(needle) != std::string::npos; }

void TestPatchRemovesEverySdkOverlayRegistration() {
  const std::string patch = Patch();
  CHECK(!patch.empty());
  for (const char* entry : {"-    {\"debug\", {VirtualKey::kF3}, nullptr},", "-    {\"console\", {VirtualKey::kOem3}, nullptr},",
                            "-    {\"settings\", {VirtualKey::kF4}, nullptr},",
                            "-    {\"achievements\", {VirtualKey::kF7}, nullptr},",
                            "-  if (auto added = overlays->Add(kStandardOverlayEntries); !added) {"}) {
    CHECK(Has(patch, entry));
  }
  CHECK(!Has(patch, "\n+  if (auto added"));
  CHECK(!Has(patch, "\n+    {\""));
}

void TestApplicationAddsNoSdkOverlayOrBind() {
  const std::string app = check::ReadText(std::filesystem::path(CRACKDOWN_SRC_DIR) / "crackdown_app.h");
  for (const char* forbidden : {"AddOverlays", "ShowOverlay", "ToggleOverlay", "ui.bind", "bind.console", "bind.settings",
                                "bind.debug", "bind.achievements"}) {
    CHECK(!Has(app, forbidden));
  }
}

void TestCrackdownShortcutsRemainRegistered() {
  const std::string app = check::ReadText(std::filesystem::path(CRACKDOWN_SRC_DIR) / "crackdown_app.h");
  CHECK(Has(app, "CheatMenuKey>(ui, [this] { GetUI().PostTask([this] { ToggleCheatMenu(); }); })"));
  CHECK(Has(app, "rex::VirtualKey::kF7"));
  const std::string key = check::ReadText(std::filesystem::path(CRACKDOWN_SRC_DIR) / "cheat_menu_key.h");
  CHECK(Has(key, "rex::VirtualKey::kF10"));
}

void TestPlayerFacingTextNamesNoSdkMenu() {
  for (const char* file : {"README.md", "docs/build-workflow.md"}) {
    const std::string text = check::ReadText(kRepo / file);
    CHECK(!Has(text, "F3 overlay"));
    CHECK(!Has(text, "F4 menu"));
    CHECK(!Has(text, "SDK console"));
  }
}

}  // namespace

int main() {
  TestPatchRemovesEverySdkOverlayRegistration();
  TestApplicationAddsNoSdkOverlayOrBind();
  TestCrackdownShortcutsRemainRegistered();
  TestPlayerFacingTextNamesNoSdkMenu();
  return check::Finish("sdk_developer_overlays_tests");
}

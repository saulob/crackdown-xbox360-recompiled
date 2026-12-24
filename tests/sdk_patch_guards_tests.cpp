#include <filesystem>
#include <regex>
#include <set>
#include <string>

#include "check.h"
#include "main_menu_quit_state.h"

namespace {

std::string ReadPatch(const char* prefix) {
  for (const auto& entry : std::filesystem::directory_iterator(CRACKDOWN_PATCH_DIR)) {
    const std::string name = entry.path().filename().string();
    if (name.rfind(prefix, 0) == 0) return check::ReadText(entry.path());
  }
  return {};
}

bool HasLine(const std::string& text, const std::string& line) {
  size_t at = 0;
  while ((at = text.find(line, at)) != std::string::npos) {
    const size_t end = at + line.size();
    const bool starts_line = at == 0 || text[at - 1] == '\n';
    const bool ends_line = end == text.size() || text[end] == '\n' || text[end] == '\r';
    if (starts_line && ends_line) return true;
    at = end;
  }
  return false;
}

bool ChangedLinesContain(const std::string& patch, const std::string& text) {
  size_t at = 0;
  while (at < patch.size()) {
    size_t end = patch.find('\n', at);
    if (end == std::string::npos) end = patch.size();
    const bool changed = (patch[at] == '+' || patch[at] == '-') && patch.compare(at, 3, "+++") != 0 &&
                         patch.compare(at, 3, "---") != 0;
    if (changed && patch.substr(at, end - at).find(text) != std::string::npos) return true;
    at = end + 1;
  }
  return false;
}

// The pinned patched SDK source tree; empty when the build has not prepared it.
std::filesystem::path SdkSourceRoot() {
  const std::filesystem::path root(CRACKDOWN_SDK_SRC_DIR);
  return std::filesystem::exists(root / "CMakeLists.txt") ? root : std::filesystem::path();
}

std::string ReadSdkSource(const std::filesystem::path& sdk, const char* relative) {
  const std::filesystem::path file = sdk / relative;
  CHECK(std::filesystem::exists(file));
  return check::ReadText(file);
}

// Patches the SDK absorbed or rewrote stay out of the stack: applying one again would change code that is already right.
void TestAbsorbedPatchesStayRetired() {
  for (const char* prefix : {"0060-", "0064-", "0086-", "0088-", "0089-", "0091-", "0093-", "0105-", "0106-", "0109-",
                             "0111-", "0112-", "0146-"}) {
    CHECK(ReadPatch(prefix).empty());
  }
}

void TestXamEnumerateCountStartsAtZero() {
  const std::filesystem::path sdk = SdkSourceRoot();
  if (sdk.empty()) return;
  const std::string text = ReadSdkSource(sdk, "src/xam/xam_enum.cpp");
  const size_t entry = text.find("u32 XamEnumerate_entry(");
  CHECK(entry != std::string::npos);
  const std::string enumerate = text.substr(entry);
  CHECK(enumerate.find("u32 item_count = 0;") != std::string::npos);
  CHECK(enumerate.find("u32 item_count = 0;") < enumerate.find("EnumerateItems("));
  CHECK(text.find("*items_returned = result == kernel::X_ERROR_SUCCESS ? item_count : 0;") != std::string::npos);
  const size_t run = text.find("auto run = [handle, buffer_ptr]");
  CHECK(run != std::string::npos);
  CHECK(text.find("u32 item_count = 0;", run) < text.find("write_items(", run));
}

// 0041: the swizzle of a copied texture is refreshed on every binding, also when a reload through one of them clears it.
void TestTextureReloadRefreshesEveryBinding() {
  const std::filesystem::path sdk = SdkSourceRoot();
  if (sdk.empty()) return;
  const std::string text = ReadSdkSource(sdk, "src/gpu/xenos/pipeline/texture/cache.cpp");
  const size_t commit = text.find("bool TextureCache::CommitPreparedTextureLoad(");
  const size_t request = text.find("void TextureCache::RequestTextures(");
  CHECK(commit != std::string::npos && request > commit);
  const size_t reset = text.find("SetTextureRedBlueSwapped(texture, false);", commit);
  CHECK(reset < request);
  const size_t setter = text.find("void TextureCache::SetTextureRedBlueSwapped(");
  CHECK(setter != std::string::npos);
  CHECK(text.find("texture_bindings_in_sync_ &= ~(UINT32_C(1) << i);", setter) < text.find("\n}\n", setter));
  const size_t raw = text.find(".SetContentRedBlueSwapped(");
  CHECK(raw != std::string::npos && text.find(".SetContentRedBlueSwapped(", raw + 1) == std::string::npos);
}

void TestMassiveCountHookIsWired() {
  const std::filesystem::path root = std::filesystem::path(CRACKDOWN_PATCH_DIR) / "../..";
  const std::string overrides = check::ReadText(root / "config/overrides.toml");
  const size_t hook = overrides.find("address = 0x82AA0A6C");
  CHECK(hook != std::string::npos);
  CHECK(overrides.find("name = \"crackdown_massive_server_count_guard\"", hook) != std::string::npos);
  const std::string cmake = check::ReadText(root / "CMakeLists.txt");
  CHECK(cmake.find("src/massive_server_guard.cpp") != std::string::npos);
}

void TestXamLaunchTitleOwnsPath() {
  const std::filesystem::path sdk = SdkSourceRoot();
  if (sdk.empty()) return;
  const std::string text = ReadSdkSource(sdk, "src/xam/xam_info.cpp");
  CHECK(text.find("std::string path(raw_name_ptr.GetValue());") != std::string::npos);
}

void TestCompareStringNUsesRealLengths() {
  const std::string patch = ReadPatch("0087-");
  CHECK(!patch.empty());
  CHECK(patch.find("src/kernel/xboxkrnl/xboxkrnl_rtl.cpp") != std::string::npos);
  CHECK(HasLine(patch, "+  if (ret == 0) {"));
  CHECK(HasLine(patch, "+    ret = static_cast<int>(len1) - static_cast<int>(len2);"));
  const std::filesystem::path sdk = SdkSourceRoot();
  if (sdk.empty()) return;
  const std::string text = ReadSdkSource(sdk, "src/kernel/xboxkrnl/xboxkrnl_rtl.cpp");
  CHECK(text.find("auto len = std::min(len1, len2);") != std::string::npos);
  CHECK(text.find("auto len = std::min(string_1_len, string_2_len);") == std::string::npos);
}

void TestScissorEdgesCompareSigned() {
  const std::filesystem::path sdk = SdkSourceRoot();
  if (sdk.empty()) return;
  const std::string text = ReadSdkSource(sdk, "src/gpu/xenos/draw_extent_estimator.cpp");
  CHECK(text.find("if (scissor_bottom >= static_cast<i32>(xenos::kTexture2DCubeMaxWidthHeight)) {") !=
        std::string::npos);
  CHECK(text.find("if (scissor_right >= static_cast<i32>(xenos::kTexture2DCubeMaxWidthHeight)) {") !=
        std::string::npos);
}

void TestD3D12TextureLayerSizeInitialised() {
  const std::filesystem::path sdk = SdkSourceRoot();
  if (sdk.empty()) return;
  const std::string text = ReadSdkSource(sdk, "src/gpu/xenos/d3d12/texture_cache.cpp");
  CHECK(text.find("u64 host_layer_size_base = 0;") != std::string::npos);
}

void TestUnusedResolveCountersRemoved() {
  const std::string patch = ReadPatch("0090-");
  CHECK(!patch.empty());
  CHECK(patch.find("src/gpu/xenos/d3d12/render_target_cache.h") != std::string::npos);
  CHECK(HasLine(patch, "-  u64 direct_resolve_success_count_ = 0;"));
  CHECK(HasLine(patch, "-  u64 direct_resolve_fallback_count_ = 0;"));
  const std::filesystem::path sdk = SdkSourceRoot();
  if (sdk.empty()) return;
  const std::string header = ReadSdkSource(sdk, "src/gpu/xenos/d3d12/render_target_cache.h");
  CHECK(header.find("direct_resolve_attempt_count_") != std::string::npos);
#if defined(_WIN32)  // Patch 0090 is a .windows.patch: only the Windows tree drops the unused counters.
  CHECK(header.find("direct_resolve_success_count_") == std::string::npos);
  CHECK(header.find("direct_resolve_fallback_count_") == std::string::npos);
#endif
}

void TestMakePacketType0SetsOneRegister() {
  const std::filesystem::path sdk = SdkSourceRoot();
  if (sdk.empty()) return;
  const std::string text = ReadSdkSource(sdk, "include/rex/xenos/packet.h");
  CHECK(text.find("(((count - 1) & 0x3FFF) << 16) | (one_reg ? 1u << 15 : 0u) | (index & 0x7FFF)") !=
        std::string::npos);
}

void TestLedgeSnapDownHookIsWired() {
  const std::filesystem::path root = std::filesystem::path(CRACKDOWN_PATCH_DIR) / "../..";
  const std::string overrides = check::ReadText(root / "config/overrides.toml");
  const size_t hook = overrides.find("address = 0x822B5634");
  CHECK(hook != std::string::npos);
  CHECK(overrides.find("name = \"crackdown_ledge_snap_down\"", hook) != std::string::npos);
  CHECK(overrides.find("registers = [\"f0\"]", hook) != std::string::npos);
  CHECK(overrides.find("after_instruction = false", hook) != std::string::npos);
  const std::string cmake = check::ReadText(root / "CMakeLists.txt");
  CHECK(cmake.find("src/character_step_fixes.cpp") != std::string::npos);
}

void TestRagdollPoseDtHookIsWired() {
  const std::filesystem::path root = std::filesystem::path(CRACKDOWN_PATCH_DIR) / "../..";
  const std::string overrides = check::ReadText(root / "config/overrides.toml");
  const size_t hook = overrides.find("address = 0x822BA2E8");
  CHECK(hook != std::string::npos);
  CHECK(overrides.find("name = \"crackdown_ragdoll_pose_dt\"", hook) != std::string::npos);
  CHECK(overrides.find("registers = [\"f1\", \"r29\"]", hook) != std::string::npos);
  CHECK(overrides.find("after_instruction = false", hook) != std::string::npos);
  const std::string cmake = check::ReadText(root / "CMakeLists.txt");
  CHECK(cmake.find("src/character_step_fixes.cpp") != std::string::npos);
  const std::string source = check::ReadText(root / "src/character_step_fixes.cpp");
  CHECK(source.find("void crackdown_ragdoll_pose_dt") != std::string::npos);
}

void TestCameraLiftDivisorHookIsWired() {
  const std::filesystem::path root = std::filesystem::path(CRACKDOWN_PATCH_DIR) / "../..";
  const std::string overrides = check::ReadText(root / "config/overrides.toml");
  const size_t hook = overrides.find("address = 0x8228FDDC");
  CHECK(hook != std::string::npos);
  CHECK(overrides.find("name = \"crackdown_camera_lift_divisor\"", hook) != std::string::npos);
  CHECK(overrides.find("registers = [\"f13\"]", hook) != std::string::npos);
  CHECK(overrides.find("after_instruction = false", hook) != std::string::npos);
  const std::string source = check::ReadText(root / "src/character_step_fixes.cpp");
  CHECK(source.find("void crackdown_camera_lift_divisor") != std::string::npos);
}

void TestCameraRollbackHookIsWired() {
  const std::filesystem::path root = std::filesystem::path(CRACKDOWN_PATCH_DIR) / "../..";
  const std::string source = check::ReadText(root / "src/nan_guards.cpp");
  CHECK(source.find("void crackdown::hooks::CameraUpdate(") != std::string::npos);
  CHECK(source.find("crackdown::guest::Plausible(camera)") != std::string::npos);
  CHECK(source.find("if (plausible)") != std::string::npos);
  CHECK(source.find("if (!plausible)") != std::string::npos);
  CHECK(source.find("crackdown::nan_guard::kMaxCameraBytes") != std::string::npos);
  const size_t call = source.find("original(ctx, base);", source.find("void crackdown::hooks::CameraUpdate("));
  CHECK(call != std::string::npos);
  CHECK(source.find("original(ctx, base);", call + 1) == std::string::npos);
  CHECK(check::ReadText(root / "src/guest_bindings_base.cpp").find("CRACKDOWN_BIND(82287130, CameraUpdate)") !=
        std::string::npos);
  CHECK(check::ReadText(root / "src/guest_bindings_tu6.cpp").find("CRACKDOWN_BIND(822AE1E0, CameraUpdate)") !=
        std::string::npos);
  const std::string cmake = check::ReadText(root / "CMakeLists.txt");
  CHECK(cmake.find("src/nan_guards.cpp") != std::string::npos);
}

void TestMainMenuQuitHookIsWired() {
  const std::filesystem::path root = std::filesystem::path(CRACKDOWN_PATCH_DIR) / "../..";
  const std::string overrides = check::ReadText(root / "config/overrides.toml");
  const size_t handler = overrides.find("address = 0x8267839C");
  CHECK(handler != std::string::npos);
  CHECK(overrides.find("name = \"crackdown_main_menu_quit_use_handler\"", handler) != std::string::npos);
  CHECK(overrides.find("jump_address = 0x826783A0", handler) != std::string::npos);
  const size_t attached = overrides.find("address = 0x826783B4");
  CHECK(attached != std::string::npos);
  CHECK(overrides.find("name = \"crackdown_main_menu_quit_handler_attached\"", attached) != std::string::npos);
  CHECK(overrides.find("jump_address = 0x826783B8", attached) != std::string::npos);
  const size_t hook = overrides.find("address = 0x826783B8");
  CHECK(hook != std::string::npos);
  CHECK(overrides.find("name = \"crackdown_main_menu_quit_enable\"", hook) != std::string::npos);
  CHECK(overrides.find("registers = [\"r4\", \"r11\", \"r31\"]", hook) != std::string::npos);
  CHECK(overrides.find("after_instruction = true", hook) != std::string::npos);
  CHECK(overrides.find("address = 0x826783C0") == std::string::npos);
  const size_t popup = overrides.find("address = 0x82678778");
  CHECK(popup != std::string::npos);
  CHECK(overrides.find("name = \"crackdown_main_menu_quit_popup_state\"", popup) != std::string::npos);
  CHECK(overrides.find("registers = [\"r11\"]", popup) != std::string::npos);
  const std::string source = check::ReadText(root / "src/main_menu_quit.cpp");
  CHECK(source.find("void crackdown_main_menu_quit_use_handler()") != std::string::npos);
  CHECK(source.find("void crackdown_main_menu_quit_handler_attached()") != std::string::npos);
  CHECK(source.find("void crackdown_main_menu_quit_enable(PPCRegister& enabled, PPCRegister& control, "
                    "PPCRegister& self)") != std::string::npos);
  for (const char* handler : {"MenuPopupOpen", "MenuPopupYes", "MenuPopupNo", "MenuPopupDestroyed", "MenuStringById",
                              "MenuBlockDestroyed"}) {
    CHECK(source.find(std::string("void crackdown::hooks::") + handler + "(") != std::string::npos);
  }
  const std::string base_bindings = check::ReadText(root / "src/guest_bindings_base.cpp");
  const std::string tu6_bindings = check::ReadText(root / "src/guest_bindings_tu6.cpp");
  for (const char* binding :
       {"(82678768, MenuPopupOpen)", "(826587F8, MenuPopupYes)", "(826586B0, MenuPopupNo)",
        "(82658560, MenuPopupDestroyed)", "(82381F28, MenuStringById)", "(82677CB8, MenuBlockDestroyed)"}) {
    CHECK(base_bindings.find(std::string("CRACKDOWN_BIND") + binding) != std::string::npos);
  }
  for (const char* binding :
       {"(826F5250, MenuPopupOpen)", "(826D1A70, MenuPopupYes)", "(826D1928, MenuPopupNo)",
        "(826D17D8, MenuPopupDestroyed)", "(823C1B80, MenuStringById)", "(826F4180, MenuBlockDestroyed)"}) {
    CHECK(tu6_bindings.find(std::string("CRACKDOWN_BIND") + binding) != std::string::npos);
  }
  const std::string tu6_overrides = check::ReadText(root / "config/tu6/overrides.toml");
  const size_t tu6_handler = tu6_overrides.find("\naddress = 0x826F4B74");
  CHECK(tu6_handler != std::string::npos);
  CHECK(tu6_overrides.find("name = \"crackdown_main_menu_quit_use_handler\"", tu6_handler) != std::string::npos);
  CHECK(tu6_overrides.find("jump_address = 0x826F4B78", tu6_handler) != std::string::npos);
  const size_t tu6_attached = tu6_overrides.find("\naddress = 0x826F4B8C");
  CHECK(tu6_attached != std::string::npos);
  CHECK(tu6_overrides.find("name = \"crackdown_main_menu_quit_handler_attached\"", tu6_attached) != std::string::npos);
  CHECK(tu6_overrides.find("jump_address = 0x826F4B90", tu6_attached) != std::string::npos);
  const size_t tu6_hook = tu6_overrides.find("\naddress = 0x826F4B90");
  CHECK(tu6_hook != std::string::npos);
  CHECK(tu6_overrides.find("name = \"crackdown_main_menu_quit_enable\"", tu6_hook) != std::string::npos);
  CHECK(tu6_overrides.find("registers = [\"r4\", \"r11\", \"r31\"]", tu6_hook) != std::string::npos);
  const size_t tu6_popup = tu6_overrides.find("\naddress = 0x826F5260");
  CHECK(tu6_popup != std::string::npos);
  CHECK(tu6_overrides.find("name = \"crackdown_main_menu_quit_popup_state\"", tu6_popup) != std::string::npos);
  CHECK(source.find("__imp__sub_82690F68") == std::string::npos);
  CHECK(source.find("__imp__sub_8265D630") == std::string::npos);
  CHECK(source.find("__imp__sub_8213BF98") == std::string::npos);
  CHECK(source.find("835D47B0") == std::string::npos);
  CHECK(source.find("QuitConfirmOverlay") == std::string::npos);
  CHECK(!std::filesystem::exists(root / "src/quit_confirm_overlay.cpp"));
  CHECK(!std::filesystem::exists(root / "src/quit_confirm_overlay.h"));
}

void TestPauseMenuSaveAndQuitStaysGuestOwned() {
  using crackdown::main_menu_quit::Begin;
  using crackdown::main_menu_quit::QuitState;

  QuitState pause;
  CHECK(pause.BeginQuit() == Begin::PassThrough);
  CHECK(!pause.ShowPopup());
  CHECK(!pause.Confirming());
  CHECK(!pause.InMainMenu());

  QuitState menu;
  menu.EnterMainMenu();
  CHECK(!menu.ShowPopup());
  CHECK(menu.BeginQuit() == Begin::Started);
  CHECK(menu.BeginQuit() == Begin::Busy);
  CHECK(menu.ShowPopup());
  CHECK(menu.Confirming());
  menu.EndQuit();
  CHECK(!menu.Confirming());
  CHECK(menu.InMainMenu());
  CHECK(menu.BeginQuit() == Begin::Started);
  menu.EndQuit();
  CHECK(menu.BeginQuit() == Begin::Started);
  CHECK(menu.ShowPopup());
  menu.Leave();
  CHECK(!menu.Confirming());
  CHECK(!menu.InMainMenu());
  CHECK(menu.BeginQuit() == Begin::PassThrough);

  const std::filesystem::path root = std::filesystem::path(CRACKDOWN_PATCH_DIR) / "../..";
  const std::string source = check::ReadText(root / "src/main_menu_quit.cpp");
  CHECK(source.find("g_native_confirmation") == std::string::npos);
  CHECK(source.find("if (crackdown::main_menu_quit::InFrontend(base))") != std::string::npos);
  CHECK(source.find("if (crackdown::main_menu_quit::ShowNativeConfirmation())") != std::string::npos);
  const size_t yes = source.find("void crackdown::hooks::MenuPopupYes(");
  const size_t gate = source.find("if (!crackdown::main_menu_quit::NativeConfirmationActive())", yes);
  const size_t invoke = source.find("InvokeQuitHandler();", yes);
  CHECK(gate != std::string::npos && invoke != std::string::npos && gate < invoke);
  CHECK(source.find("InvokeQuitHandler();", invoke + 1) == std::string::npos);
  const size_t apply = source.find("void ApplyStringOverride");
  const size_t confirming = source.find("g_state.Confirming()", apply);
  CHECK(confirming != std::string::npos);
  CHECK(source.find("OverrideString(g_save_and_quit_override", apply) > confirming);
  CHECK(source.find("OverrideString(g_quit_override", apply) > confirming);
}

void TestMainMenuQuitUsesWindowCloseExit() {
  const std::filesystem::path root = std::filesystem::path(CRACKDOWN_PATCH_DIR) / "../..";
  const std::string app = check::ReadText(root / "src/crackdown_app.h");
  const size_t closing = app.find("case Type::kClosing:");
  CHECK(closing != std::string::npos);
  CHECK(app.find("ExitClassification::kWindowClose", closing) != std::string::npos);
  CHECK(app.find("BeginShutdown();", closing) != std::string::npos);
  CHECK(app.find("void RequestHardExitFromUIThread()") != std::string::npos);
  CHECK(app.find("SetQuitHandler([this] { RequestHardExitFromUIThread(); })") != std::string::npos);
  const size_t request = app.find("void RequestHardExitFromUIThread()");
  const size_t begin = app.find("void BeginShutdown()", request);
  CHECK(app.find("ExitClassification::kInGameQuit", request) < begin);
  CHECK(app.find("GetUI().PostTask([this] { BeginShutdown(); });", request) < begin);
  CHECK(begin != std::string::npos);
  CHECK(app.find("rex::app::RequestShutdown(0);", begin) != std::string::npos);
  CHECK(app.find("std::_Exit(0);") == std::string::npos);
  const std::string quit = check::ReadText(root / "src/main_menu_quit.cpp");
  CHECK(quit.find("DEBUG_SAULO") == std::string::npos);
  CHECK(quit.find("InvokeQuitHandler();") != std::string::npos);
  CHECK(quit.find("QuitFromUIThread") == std::string::npos);
}

void TestMouseLookHooksAreWired() {
  const std::filesystem::path root = std::filesystem::path(CRACKDOWN_PATCH_DIR) / "../..";
  const std::string overrides = check::ReadText(root / "config/overrides.toml");
  const size_t a = overrides.find("address = 0x824FC15C");
  CHECK(a != std::string::npos);
  CHECK(overrides.find("name = \"crackdown_mouse_look_camera_a\"", a) != std::string::npos);
  CHECK(overrides.find("registers = [\"f25\", \"f31\"]", a) != std::string::npos);
  const size_t b = overrides.find("address = 0x824FABF0");
  CHECK(b != std::string::npos);
  CHECK(overrides.find("name = \"crackdown_mouse_look_camera_b\"", b) != std::string::npos);
  CHECK(overrides.find("registers = [\"f28\", \"f31\"]", b) != std::string::npos);
  const std::string cmake = check::ReadText(root / "CMakeLists.txt");
  CHECK(cmake.find("src/mouse_look.cpp") != std::string::npos);
}

void TestMouseLookPatchSuppressesStick() {
  const std::string patch = ReadPatch("0055-");
  CHECK(!patch.empty());
  CHECK(patch.find("REX_SETTING(bool, mnk_mouse_stick, true,") != std::string::npos);
  CHECK(patch.find("settings_.mnk_mouse.Get() && settings_.mnk_mouse_stick.Get()") != std::string::npos);
  const std::filesystem::path sdk = SdkSourceRoot();
  if (sdk.empty()) return;
  const std::string text = ReadSdkSource(sdk, "src/hid/keyboard_mouse_pad.cpp");
  CHECK(text.find("settings_.mnk_mouse.Get() && settings_.mnk_mouse_stick.Get()") != std::string::npos);
  const std::filesystem::path root = std::filesystem::path(CRACKDOWN_PATCH_DIR) / "../..";
  const std::string source = check::ReadText(root / "src/mouse_look.cpp");
  CHECK(source.find("settings.mnk_mouse_stick.SetText(rex::SettingLayer::kRuntime") != std::string::npos);
}

struct MidasmHook {
  const char* address;
  const char* name;
  const char* registers;
  bool after;
};

// The block of one [[midasm_hook]] entry, from its address line to the next entry.
std::string HookBlock(const std::string& overrides, const std::string& address) {
  const std::string line = "address = " + address;
  size_t at = 0;
  while ((at = overrides.find(line, at)) != std::string::npos) {
    const size_t next = at + line.size();
    if (next == overrides.size() || overrides[next] == '\n' || overrides[next] == '\r') break;
    at = next;
  }
  if (at == std::string::npos) return {};
  const size_t end = overrides.find("[[midasm_hook]]", at);
  return overrides.substr(at, end == std::string::npos ? std::string::npos : end - at);
}

void TestHighFrameRateHooksAreWired() {
  const std::filesystem::path root = std::filesystem::path(CRACKDOWN_PATCH_DIR) / "../..";
  const std::string overrides = check::ReadText(root / "config/overrides.toml");
  const std::string fixes = check::ReadText(root / "src/character_step_fixes.cpp");
  const std::string pacing = check::ReadText(root / "src/frame_pacing.cpp");
  const MidasmHook hooks[] = {
      {"0x822A2DB8", "crackdown_ground_snap_decay", "[\"f13\"]", false},
      {"0x822A2E28", "crackdown_ground_snap_lerp", "[\"f13\"]", true},
      {"0x822AA8F4", "crackdown_first_gravity_step", "[\"f0\", \"f13\"]", true},
      {"0x822AA924", "crackdown_character_commanded_speed", "[\"r31\", \"r30\"]", false},
      {"0x822ABEA8", "crackdown_followed_speed", "[\"f0\", \"r31\", \"r17\"]", true},
      {"0x822E191C", "crackdown_hit_merge_window", "[\"r11\"]", true},
      {"0x822BA48C", "crackdown_ragdoll_tick_window", "[\"r10\"]", true},
      {"0x823672B0", "crackdown_projectile_probe_dt", "[\"ctx\"]", false},
      {"0x823308DC", "crackdown_crowd_anim_step", "[\"f0\"]", true},
      {"0x8233871C", "crackdown_crowd_move_step", "[\"f0\"]", true},
      {"0x82338850", "crackdown_crowd_smoothing_step", "[\"ctx\"]", true},
      {"0x823311C0", "crackdown_crowd_integrate_step", "[\"ctx\"]", true},
      {"0x82331650", "crackdown_crowd_ped_spawn", "[\"r3\"]", true},
      {"0x823FF534", "crackdown_cosmetic_timer_step", "[\"f13\"]", true},
  };
  for (const MidasmHook& hook : hooks) {
    const std::string block = HookBlock(overrides, hook.address);
    CHECK(!block.empty());
    CHECK(block.find(std::string("name = \"") + hook.name + "\"") != std::string::npos);
    CHECK(block.find(std::string("registers = ") + hook.registers) != std::string::npos);
    CHECK(block.find(hook.after ? "after_instruction = true" : "after_instruction = false") != std::string::npos);
    const std::string definition = std::string("void ") + hook.name + "(";
    CHECK(fixes.find(definition) != std::string::npos || pacing.find(definition) != std::string::npos);
  }
  for (const char* wiring : {"crackdown::CrowdTiming g_crowd;", "g_crowd.SetLockstep(active);",
                             "if (agreed && !was_agreed) g_crowd.Clear();", "g_crowd.Spawned(ped);",
                             "g_crowd.Integrate(ctx,", "g_crowd.Smooth(ctx,"}) {
    CHECK(pacing.find(wiring) != std::string::npos);
  }
}

// The two Title Update 6 routines that step with an unscaled 1/30, with their address map rows; the third (8221E810)
// uses 1/30 as a fixed look-ahead recomputed every update and stays as the title has it.
void TestTitleUpdate6StepHooksAreWired() {
  const std::filesystem::path root = std::filesystem::path(CRACKDOWN_PATCH_DIR) / "../..";
  const std::string overrides = check::ReadText(root / "config/tu6/overrides.toml");
  const std::string base_overrides = check::ReadText(root / "config/overrides.toml");
  const std::string map = check::ReadText(root / "config/tu6/address-map.csv");
  const std::string pacing = check::ReadText(root / "src/frame_pacing.cpp");
  const MidasmHook hooks[] = {
      {"0x8254F810", "crackdown_tu6_update_step", "[\"f29\"]", true},
      {"0x825676E8", "crackdown_tu6_tick_fade", "[\"r11\", \"f0\"]", false},
  };
  for (const MidasmHook& hook : hooks) {
    const std::string block = HookBlock(overrides, hook.address);
    CHECK(block.find(std::string("name = \"") + hook.name + "\"") != std::string::npos);
    CHECK(block.find(std::string("registers = ") + hook.registers) != std::string::npos);
    CHECK(block.find(hook.after ? "after_instruction = true" : "after_instruction = false") != std::string::npos);
    CHECK(base_overrides.find(hook.name) == std::string::npos);
  }
  CHECK(HookBlock(overrides, "0x825676E8").find("jump_address_on_true = 0x82567714") != std::string::npos);
  CHECK(pacing.find("void crackdown_tu6_update_step(PPCRegister& step)") != std::string::npos);
  CHECK(pacing.find("bool crackdown_tu6_tick_fade(PPCRegister& elapsed, PPCRegister& fade)") != std::string::npos);
  CHECK(map.find("site,crackdown_tu6_update_step,,8254F810,,C3AB8084,") != std::string::npos);
  CHECK(map.find("site,crackdown_tu6_tick_fade,,825676E8,,2F0B001E,") != std::string::npos);
  CHECK(overrides.find("0x8221E8B0") == std::string::npos);
}

// One intentional hook per guest address: codegen would emit two calls at a repeated midasm address.
void TestMidasmAddressesAreUnique() {
  const std::filesystem::path root = std::filesystem::path(CRACKDOWN_PATCH_DIR) / "../..";
  const std::regex address(R"(\naddress = (0x[0-9A-Fa-f]+))");
  for (const char* file : {"config/overrides.toml", "config/tu6/overrides.toml"}) {
    const std::string overrides = check::ReadText(root / file);
    std::set<std::string> seen;
    size_t count = 0;
    for (auto it = std::sregex_iterator(overrides.begin(), overrides.end(), address); it != std::sregex_iterator();
         ++it) {
      ++count;
      CHECK(seen.insert((*it)[1].str()).second);
    }
    CHECK(count == seen.size() && count >= 38);
  }
}

// A guest function has at most one replacement per build, and only the binding files name guest functions.
void TestRawHooksAreUnique() {
  const std::filesystem::path root = std::filesystem::path(CRACKDOWN_PATCH_DIR) / "../..";
  const std::regex binding(R"(CRACKDOWN_BIND(?:_REPLACEMENT)?\(([0-9A-F]{8}), )");
  for (const char* file : {"src/guest_bindings_base.cpp", "src/guest_bindings_tu6.cpp"}) {
    const std::string text = check::ReadText(root / file);
    std::set<std::string> seen;
    size_t count = 0;
    for (auto it = std::sregex_iterator(text.begin(), text.end(), binding); it != std::sregex_iterator(); ++it) {
      ++count;
      CHECK(seen.insert((*it)[1].str()).second);
    }
    CHECK(count == seen.size() && count >= 40);
  }
  const std::string base_bindings = check::ReadText(root / "src/guest_bindings_base.cpp");
  CHECK(base_bindings.find("CRACKDOWN_BIND(823263D8, FrameTimer)") != std::string::npos);
  CHECK(base_bindings.find("CRACKDOWN_BIND(82287130, CameraUpdate)") != std::string::npos);
  for (const auto& entry : std::filesystem::recursive_directory_iterator(root / "src")) {
    const std::string name = entry.path().filename().string();
    const std::string ext = entry.path().extension().string();
    if ((ext != ".cpp" && ext != ".h") || name.rfind("guest_binding", 0) == 0) continue;
    const std::string text = check::ReadText(entry.path());
    CHECK(text.find("REX_HOOK_RAW(sub_") == std::string::npos);
    CHECK(text.find("REX_EXTERN(__imp__sub_") == std::string::npos);
  }
}

// System Link is the game's own: its menu is only watched, never hidden, and each guest's network start and stop open
// and close it.
void TestSystemLinkIsOffered() {
  const std::filesystem::path root = std::filesystem::path(CRACKDOWN_PATCH_DIR) / "../..";
  const std::string base_bindings = check::ReadText(root / "src/guest_bindings_base.cpp");
  const std::string tu6_bindings = check::ReadText(root / "src/guest_bindings_tu6.cpp");
  CHECK(base_bindings.find("CRACKDOWN_BIND(824613C8, NetworkStart)") != std::string::npos);
  CHECK(base_bindings.find("CRACKDOWN_BIND(82460D60, NetworkStop)") != std::string::npos);
  CHECK(tu6_bindings.find("CRACKDOWN_BIND(824B38E8, NetworkStart)") != std::string::npos);
  CHECK(tu6_bindings.find("CRACKDOWN_BIND(824B3280, NetworkStop)") != std::string::npos);
  CHECK(base_bindings.find("CRACKDOWN_BIND(82696898, MultiplayerMenuBuilt)") != std::string::npos);
  CHECK(tu6_bindings.find("CRACKDOWN_BIND(8271C328, MultiplayerMenuBuilt)") != std::string::npos);
  CHECK(base_bindings.find("SystemLinkHandlerBound") == std::string::npos);
  CHECK(tu6_bindings.find("SystemLinkHandlerBound") == std::string::npos);
}

void TestFrameTimerNeverPublishesZero() {
  const std::filesystem::path root = std::filesystem::path(CRACKDOWN_PATCH_DIR) / "../..";
  const std::string pacing = check::ReadText(root / "src/frame_pacing.cpp");
  CHECK(pacing.find("void crackdown::hooks::FrameTimer(") != std::string::npos);
  CHECK(pacing.find("crackdown::Layout().measured_frame_ms") != std::string::npos);
  CHECK(pacing.find("crackdown::TakeFrameMs(g_frame_ms_fraction)") != std::string::npos);
  CHECK(pacing.find("crackdown::TakeWhole(g_frame_ms_fraction)") == std::string::npos);
}

// Vector multiply-add and dot product are bit exact: the codegen default is the exact mode of the SDK's helpers, and a
// build without -mfma still runs on CPUs without FMA3.
void TestVectorMultiplyAddIsFused() {
  const std::string patch = ReadPatch("0095-");
  CHECK(!patch.empty());
  CHECK(patch.find("diff --git a/src/codegen/config.h b/src/codegen/config.h") != std::string::npos);
  for (const char* member : {"vmaddfp", "vnmsubfp", "vmsum3fp128", "vmsum4fp128"}) {
    CHECK(patch.find(std::string("-  VectorMath ") + member + " = VectorMath::kFast;") != std::string::npos);
    CHECK(patch.find(std::string("+  VectorMath ") + member + " = VectorMath::kExact;") != std::string::npos);
  }
  CHECK(patch.find("-  VectorMath vrefp") == std::string::npos);

  const std::filesystem::path root = std::filesystem::path(CRACKDOWN_PATCH_DIR) / "../..";
  CHECK(check::ReadText(root / "cmake/rexglue_pregenerated.cmake").find("-mfma") == std::string::npos);
  for (const char* guest : {"generated/default/crackdown_recomp.0.cpp", "generated/tu6/crackdown_recomp.0.cpp"}) {
    const std::string code = check::ReadText(root / guest);
    CHECK(code.find("rex::ppc::simd::MultiplyAdd(") != std::string::npos);
    CHECK(code.find("rex::ppc::simd::NegativeMultiplySubtract(") != std::string::npos);
    CHECK(code.find("rex::ppc::simd::DotProduct3(") != std::string::npos);
  }

  const std::filesystem::path sdk = SdkSourceRoot();
  if (sdk.empty()) return;
  const std::string config = ReadSdkSource(sdk, "src/codegen/config.h");
  for (const char* member : {"vmaddfp", "vnmsubfp", "vmsum3fp128", "vmsum4fp128", "vrsqrtefp"}) {
    CHECK(config.find(std::string("VectorMath ") + member + " = VectorMath::kExact;") != std::string::npos);
  }
}

void TestXmaStallGuards() {
  const std::string patch = ReadPatch("0096-");
  CHECK(!patch.empty());
  CHECK(patch.find("diff --git a/src/kernel/xma/context.cpp b/src/kernel/xma/context.cpp") != std::string::npos);
  CHECK(HasLine(patch, "+        current_frame_remaining_subframes_ == 0) {"));
  CHECK(HasLine(patch, "+    data.output_buffer_write_offset = data.output_buffer_read_offset;"));
  if (HasLine(patch, "+  if (remaining_subframe_blocks_in_output_buffer_ == 0 && output_rb.IsEmpty()) {")) {
    CHECK(HasLine(patch, "-  if (output_rb.IsEmpty()) {"));
    return;
  }
  // v0.15 clears output_buffer_valid upstream only when the work wrote and the ring is full, so the patch keeps the
  // no-progress stall guard and not the older rule.
  CHECK(HasLine(patch, "+    if (pre_remaining_subframes == 0 && data.input_buffer_read_offset == pre_decode_offset &&"));
  CHECK(!ChangedLinesContain(patch, "remaining_subframe_blocks_in_output_buffer_ == 0 && output_rb.IsEmpty()"));
  const std::filesystem::path sdk = SdkSourceRoot();
  if (sdk.empty()) return;
  CHECK(ReadSdkSource(sdk, "src/kernel/xma/context.cpp").find("if (wrote_any && output_rb.IsEmpty()) {") !=
        std::string::npos);
}

// Painting waits on the frame-latency object, and every way the swap chain changes keeps or releases it.
void TestPresentLatencyWait() {
  const std::string patch = ReadPatch("0103-");
  CHECK(!patch.empty());
  CHECK(patch.find("diff --git a/src/gpu/xenos/host/d3d12/d3d12_presenter.cpp") != std::string::npos);
  CHECK(HasLine(patch, "+      swap_chain_desc.Flags |= DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;"));
  CHECK(HasLine(patch, "+    const UINT resize_flags ="));
  CHECK(HasLine(patch, "+        DXGI_FORMAT_UNKNOWN, resize_flags));"));
  CHECK(HasLine(patch, "+    CloseHandle(frame_latency_waitable);"));
  CHECK(HasLine(patch, "+    WaitForSingleObjectEx(paint_context_.frame_latency_waitable, 100, TRUE);"));
  CHECK(HasLine(patch, "+  REX_SETTING(bool, present_latency_wait, true,"));
  CHECK(!ChangedLinesContain(patch, "Present("));
}

// The vehicle action hook swaps the hkStepInfo's step for the call and puts the title's words back after it.
void TestVehicleActionHookIsWired() {
  const std::filesystem::path root = std::filesystem::path(CRACKDOWN_PATCH_DIR) / "../..";
  const std::string hook = check::ReadText(root / "src/vehicle_action_step.cpp");
  CHECK(hook.find("void crackdown::hooks::VehicleAction(") != std::string::npos);
  CHECK(hook.find("Store32(base, info + kDeltaTime, dt_bits)") != std::string::npos);
  CHECK(hook.find("Store32(base, info + kInvDeltaTime, inv_bits)") != std::string::npos);
  CHECK(check::ReadText(root / "CMakeLists.txt").find("src/vehicle_action_step.cpp") != std::string::npos);
}

// The Title Update 6 guest applies its patch from the update folder through --xex_patch; unset, the sibling file
// is still used, and a patch file never looks for a patch of its own.
void TestXexPatchOverride() {
  const std::string patch = ReadPatch("0104-");
  CHECK(!patch.empty());
  CHECK(patch.find("diff --git a/src/kernel/user_module.cpp b/src/kernel/user_module.cpp") != std::string::npos);
  CHECK(HasLine(patch, "+  REX_SETTING(std::string, xex_patch, \"\","));
  CHECK(HasLine(patch, "+  if (is_xex_patch_path(path)) {"));
  CHECK(HasLine(patch, "+    return LoadXEXContinue(owning_runtime, *this);"));
  CHECK(patch.find("patch_override.empty() ? path + \"p\" : patch_override") != std::string::npos);
  CHECK(HasLine(patch, "-  if (auto patch_entry = fs->Stat(path + \"p\")) {"));
  const std::filesystem::path root = std::filesystem::path(CRACKDOWN_PATCH_DIR) / "../..";
  const std::string app = check::ReadText(root / "src/crackdown_app.h");
  CHECK(app.find("GetRuntimeSettings().xex_patch.SetText(rex::SettingLayer::kRuntime,") != std::string::npos);
  const std::string guests = check::ReadText(root / "cmake/crackdown_guests.cmake");
  CHECK(guests.find("crackdown_add_guest(tu6 guest_tu6_") != std::string::npos);
}

void TestLote1PatchSeriesIntegrity() {
  const std::regex pattern(R"(^([0-9]{4})-[a-z0-9]+(-[a-z0-9]+)*(\.(windows|linux))?\.patch$)");
  std::set<std::string> numbers;
  for (const auto& entry : std::filesystem::directory_iterator(CRACKDOWN_PATCH_DIR)) {
    if (entry.path().extension() != ".patch") continue;
    const std::string name = entry.path().filename().string();
    std::smatch match;
    CHECK(std::regex_match(name, match, pattern));
    if (match.size() > 1) {
      CHECK(numbers.insert(match[1].str()).second);
    }
  }
  CHECK(HasLine(ReadPatch("0107-"), "+    key = std::exchange(module->user.recompiled_key, {});"));
  CHECK(HasLine(ReadPatch("0108-"),
                "+             \"BaseHeap::Release failed because {:08X} is not a region start (heap {:08X})\","));
  CHECK(HasLine(ReadPatch("0110-"), "+    Platform::InitHostExceptions(csr);"));
}

// Behavior that Crackdown's retired kernel patches (0105, 0106, 0109, 0111, 0112) added is part of the SDK source now.
void TestAbsorbedKernelBehaviorIsInSdkSource() {
  const std::filesystem::path sdk = SdkSourceRoot();
  if (sdk.empty()) return;
  const std::string thread = ReadSdkSource(sdk, "src/kernel/kernel_thread.cpp");
  const size_t suspend = thread.find("X_STATUS KernelThread::SelfSuspend(");
  CHECK(suspend != std::string::npos);
  CHECK(thread.find("CheckStop();", suspend) < thread.find("WaitForResume(lock);", suspend));
  CHECK(thread.find("thread_state_->IsStopRequested()") != std::string::npos);

  const std::string threading = ReadSdkSource(sdk, "src/kernel/xboxkrnl/xboxkrnl_threading.cpp");
  CHECK(threading.find("if (stoppable && KernelThread::IsStopPending()) {") != std::string::npos);
  CHECK(threading.find("throw rex::ThreadStop{};") != std::string::npos);

  const std::string xex = ReadSdkSource(sdk, "src/kernel/xex_module.cpp");
  CHECK(xex.find("LookupHeap(base_address_)->Reset()") == std::string::npos);

  const std::string memory = ReadSdkSource(sdk, "src/kernel/memory.cpp");
  const size_t protect = memory.find("bool PhysicalHeap::Protect(");
  CHECK(protect != std::string::npos);
  // Since v0.14 (971e765) the callbacks run before the heap locks are taken; the range is still checked before
  // either heap changes.
  const size_t invalidate = memory.find("TriggerCallbacksLocked(address, size, true, true, false);", protect);
  const size_t heap_lock = memory.find("std::lock_guard<std::recursive_mutex> heap_lock(heap_mutex_);", protect);
  const size_t checks = memory.find("parent_heap_->CheckProtectRangeLocked(", protect);
  const size_t change = memory.find("parent_heap_->ProtectLocked(", protect);
  CHECK(invalidate != std::string::npos && invalidate < heap_lock);
  CHECK(checks != std::string::npos && checks < change);

  const std::string ob = ReadSdkSource(sdk, "src/kernel/xboxkrnl/xboxkrnl_ob.cpp");
  CHECK(ob.find("REX_EXPORT(__imp__ObReferenceObject, rex::kernel::xboxkrnl::ObReferenceObject_entry)") !=
        std::string::npos);
  const std::string table = ReadSdkSource(sdk, "src/kernel/object_table.cpp");
  CHECK(table.find("++raw->pointer_refs;") != std::string::npos);
}

void TestHostHooksUseGuestPtr() {
  const std::filesystem::path root = std::filesystem::path(CRACKDOWN_PATCH_DIR) / "../..";
  for (const char* rel : {"src/achievements_input.cpp", "src/cheat_menu_input.cpp"}) {
    const std::string text = check::ReadText(root / rel);
    CHECK(text.find("rex::memory::GuestPtr") != std::string::npos);
    CHECK(text.find("base + ") == std::string::npos);
  }
  const std::string mouse = check::ReadText(root / "src/mouse_look.cpp");
  CHECK(mouse.find("crackdown::guest::Load32(base,") != std::string::npos);
  CHECK(mouse.find("base + ") == std::string::npos);
}

// 0180: the unlock notification takes its heading from the application, and the port sets it for Brazilian Portuguese.
void TestAchievementToastHeadingIsSettable() {
  const std::string patch = ReadPatch("0180-");
  CHECK(ChangedLinesContain(patch, "REX_UI_API void SetAchievementToastHeading(std::string_view heading);"));
  CHECK(ChangedLinesContain(patch, "-    ImGui::TextUnformatted(\"Achievement Unlocked\");"));
  CHECK(ChangedLinesContain(patch, "+    ImGui::TextUnformatted(Heading().c_str());"));
  const std::filesystem::path root = std::filesystem::path(CRACKDOWN_PATCH_DIR) / "../..";
  const std::string source = check::ReadText(root / "src/title_language.cpp");
  CHECK(source.find("rex::ui::SetAchievementToastHeading(\"Conquista Desbloqueada\");") != std::string::npos);
  CHECK(source.find("TranslateAchievementCatalog(runtime->GetAchievementManager())") != std::string::npos);
}

// 0181: the in-game ImGui bakes a vector font at the framebuffer density, with the bitmap font as the fallback.
void TestOverlayFontIsVectorAtFramebufferDensity() {
  const std::string patch = ReadPatch("0181-");
  CHECK(ChangedLinesContain(patch, "+  io.DisplayFramebufferScale = ImVec2(content_scale_, content_scale_);"));
  CHECK(ChangedLinesContain(patch, "io.Fonts->AddFontFromFileTTF(ui_font.string().c_str(), kUiFontSize"));
  CHECK(ChangedLinesContain(patch, "AddFontFromMemoryCompressedBase85TTF(kProggyTinyCompressedDataBase85"));
  CHECK(ChangedLinesContain(patch, "constexpr f32 kUiFontSize = 14.0f;"));
  // The bundled fonts replace the Windows-only MS Gothic, so every platform draws Japanese, Korean and Chinese.
  CHECK(ChangedLinesContain(patch, "return rex::platform::GetExecutableFolder() / \"fonts\" / name;"));
  CHECK(ChangedLinesContain(patch, "BundledFont(\"LiberationSans-Regular.ttf\")};"));
  CHECK(ChangedLinesContain(patch, "BundledFont(\"NotoSansCJKjp-Regular-Subset.otf\");"));
  CHECK(ChangedLinesContain(patch, "-  const char* jp_font_path = \"C:\\\\Windows\\\\Fonts\\\\msgothic.ttc\";"));
  CHECK(patch.find("+  const char* jp_font_path") == std::string::npos);
}

// 0182: production resolves and texture bindings are logged once per shape, in code both backends share.
void TestNativeUiHdTelemetryIsBoundedAndShared() {
  const std::string patch = ReadPatch("0182-");
  CHECK(ChangedLinesContain(patch, "NATIVE_UI_HD resolve:"));
  CHECK(ChangedLinesContain(patch, "NATIVE_UI_HD texture:"));
  CHECK(ChangedLinesContain(patch, "seen.size() >= 48"));
  CHECK(ChangedLinesContain(patch, "seen.size() >= 96"));
  CHECK(patch.find("src/gpu/xenos/draw_state.cpp") != std::string::npos);
  CHECK(patch.find("src/gpu/xenos/pipeline/texture/cache.cpp") != std::string::npos);
  CHECK(patch.find("d3d12/") == std::string::npos && patch.find("vulkan/") == std::string::npos);
}

// 0183: a guest wait for any socket event must not become a wait for all of them.
void TestWsaWaitAllIsNotTheKernelWaitType() {
  const std::string patch = ReadPatch("0183-");
  CHECK(ChangedLinesContain(patch, "+  const u32 wait_type = wait_all ? 0 : 1;"));
  CHECK(ChangedLinesContain(patch, "+        handles, wait_type, 6, 1, alertable"));
  CHECK(ChangedLinesContain(patch, "-        handles, wait_all, 6, 1, alertable"));
}

// 0185: a file reached through a link is checked against the parent of its own node.
void TestOpenChecksTheNodesOwnParent() {
  const std::string patch = ReadPatch("0185-");
  CHECK(ChangedLinesContain(patch, "+    Node* owner = parent ? node->GetParent() : nullptr;"));
  CHECK(ChangedLinesContain(patch, "+    if (owner && owner->HasChildVanished(*node)) {"));
  CHECK(ChangedLinesContain(patch, "+      owner->RemoveChild(*node);"));
  CHECK(ChangedLinesContain(patch, "-    if (parent && parent->HasChildVanished(*node)) {"));
  CHECK(ChangedLinesContain(patch, "-      parent->RemoveChild(*node);"));
  CHECK(patch.find("src/filesystem/file_system.cpp") != std::string::npos);
}

// 0066, 0172, 0186: routine file misses, successes and a stopped command processor are not warnings or errors.
void TestRoutineFileAndShutdownLogging() {
  const std::string probes = ReadPatch("0066-");
  CHECK(ChangedLinesContain(probes, "+          status == kernel::X_STATUS_OBJECT_PATH_NOT_FOUND);"));
  CHECK(ChangedLinesContain(probes, "+  return creates_directory && status == kernel::X_STATUS_OBJECT_NAME_COLLISION;"));
  CHECK(ChangedLinesContain(probes, "+      REXFS_DEBUG(\"no mount covers '{}'\", path);"));
  CHECK(ChangedLinesContain(probes, "-      REXFS_ERROR(\"no mount covers '{}'\", path);"));
  CHECK(ChangedLinesContain(probes, "+    REXKRNL_DEBUG(\"NtCreateFile directory exists path='{}'\", target_path);"));

  const std::string requests = ReadPatch("0172-");
  CHECK(ChangedLinesContain(requests, "+  if (!file || !IsErrorStatus(result) || result == X_STATUS_END_OF_FILE) {"));
  CHECK(ChangedLinesContain(requests, "+  static rex::filesystem::RepeatedFailureFilter failures;"));
  CHECK(ChangedLinesContain(requests, "+  const auto verdict = failures.Check(request, result, path);"));
  CHECK(requests.find("logged.fetch_add") == std::string::npos);
  CHECK(requests.find("\\Content\\") == std::string::npos);
  for (const char* call : {"LogFileRequest(\"NtReadFile\"", "LogFileRequest(\"NtReadFileScatter\"", "LogFileRequest(\"NtWriteFile\""}) {
    CHECK(requests.find(call) != std::string::npos);
  }

  const std::string shutdown = ReadPatch("0186-");
  CHECK(ChangedLinesContain(shutdown, "+  if (packet_cancelled_) {"));
  CHECK(ChangedLinesContain(shutdown, "+        packet_cancelled_ = true;"));
  CHECK(ChangedLinesContain(shutdown, "+  bool packet_cancelled_ = false;"));
  CHECK(ChangedLinesContain(shutdown, "+      if (ClassifyPacketOutcome(false, packet_cancelled_, worker_running_) =="));
  CHECK(ChangedLinesContain(shutdown, "+        REXGPU_INFO(\"indirect buffer cancelled by the command processor shutdown\");"));
  CHECK(ChangedLinesContain(shutdown, "+        REXGPU_ERROR(\"indirect buffer failed to execute a packet\");"));
  CHECK(ChangedLinesContain(shutdown, "+            \"WAIT_REG_MEM cancelled by the command processor shutdown: {} {:#x} function={} \""));
  CHECK(shutdown.find("src/gpu/xenos/command_processor.cpp") != std::string::npos);
  CHECK(shutdown.find("src/gpu/xenos/command_processor.h") != std::string::npos);
  CHECK(shutdown.find("src/gpu/xenos/packet_cancellation.h") != std::string::npos);
}

// 0187, 0188: a frame waits within its budget for a pipeline still being created; off by default in the SDK. The
// D3D12 stored pipeline loader keeps to the title's worker cap.
void TestPipelineWaitAndPerformanceSummary() {
  const std::string shared = ReadPatch("0187-");
  CHECK(ChangedLinesContain(shared, "+      i32, async_shader_wait_ms, 0,"));
  CHECK(ChangedLinesContain(shared, "+  REX_SETTING(bool, performance_summary, false,"));
  CHECK(ChangedLinesContain(shared, "+    if (!pipeline_wait_.Wait("));
  CHECK(ChangedLinesContain(shared, "+      frame_used_async_placeholder_pipeline_ = true;"));
  CHECK(ChangedLinesContain(shared, "+    pipeline_wait_.BeginFrame(GetXenosSettings().async_shader_wait_ms.Get());"));
  CHECK(ChangedLinesContain(shared, "+    creation_done_cond_.notify_all();"));
  CHECK(ChangedLinesContain(shared, "+  NotePerformanceFrame();"));
  CHECK(shared.find("src/gpu/xenos/pipeline_creation.h") != std::string::npos);
  CHECK(shared.find("src/gpu/xenos/performance_summary.h") != std::string::npos);
  CHECK(shared.find("d3d12/") == std::string::npos);
  CHECK(ChangedLinesContain(shared, "+    return Bottleneck::kFrameLimit;"));
  CHECK(ChangedLinesContain(shared, "+      ++totals_.budget_skipped;"));
  CHECK(ChangedLinesContain(shared, "+f64 XenosGraphicsDriverBase::GetVblankIntervalMs() const {"));
  CHECK(ChangedLinesContain(shared, "+        slot.first_draw_share_sum += std::min(1.0, double(slot.first_draw) / draws);"));
  CHECK(shared.find("native_scale") == std::string::npos);

  const std::string d3d12 = ReadPatch("0188-");
  CHECK(ChangedLinesContain(d3d12, "+      !pipeline_wait_.Wait([this, pipeline_handle](PipelineWaitBudget::Clock::time_point deadline) {"));
  CHECK(ChangedLinesContain(d3d12, "+    creation_done_cond_.notify_all();"));
  CHECK(ChangedLinesContain(d3d12, "+      StorageLoaderThreads(logical_processor_count,"));
  CHECK(ChangedLinesContain(d3d12, "-            logical_processor_count - static_cast<size_t>(1));"));
  CHECK(ChangedLinesContain(d3d12, "+            storage_loader_threads);"));
  CHECK(ChangedLinesContain(d3d12, "+  if (video_memory_adapter_ && SUCCEEDED(video_memory_adapter_->QueryVideoMemoryInfo("));
  CHECK(d3d12.find("vulkan/") == std::string::npos);
}

// 0189, 0190: an evicted readback buffer can still have its copy pending, so both backends retire it behind the fence.
void TestReadbackEvictionWaitsForTheFence() {
  const std::string common = ReadPatch("0189-");
  CHECK(ChangedLinesContain(common, "+  EvictReadbackEntries("));
  CHECK(ChangedLinesContain(common, "-        dfn.vkDestroyBuffer(device, readback.buffers[i], nullptr);"));
  CHECK(ChangedLinesContain(common, "-        dfn.vkFreeMemory(device, readback.memories[i], nullptr);"));
  CHECK(ChangedLinesContain(common, "+        RetireReadbackHandles("));
  CHECK(ChangedLinesContain(common, "+            readback, GetCurrentSubmission(),"));
  CHECK(ChangedLinesContain(common, "destroy_buffers_,"));
  CHECK(ChangedLinesContain(common, "+            destroy_memory_);"));
  CHECK(common.find("d3d12/") == std::string::npos);

  const std::string d3d12 = ReadPatch("0190-");
  CHECK(ChangedLinesContain(d3d12, "+  EvictReadbackEntries("));
  CHECK(ChangedLinesContain(d3d12, "-        readback.buffers[i]->Release();"));
  CHECK(ChangedLinesContain(d3d12, "+        RetireReadbackResources(readback, submission_current_, resources_for_deletion_);"));
  CHECK(d3d12.find("vulkan/") == std::string::npos);
}

}  // namespace

int main() {
  TestReadbackEvictionWaitsForTheFence();
  TestPipelineWaitAndPerformanceSummary();
  TestRoutineFileAndShutdownLogging();
  TestOpenChecksTheNodesOwnParent();
  TestWsaWaitAllIsNotTheKernelWaitType();
  TestNativeUiHdTelemetryIsBoundedAndShared();
  TestOverlayFontIsVectorAtFramebufferDensity();
  TestAchievementToastHeadingIsSettable();
  TestXamEnumerateCountStartsAtZero();
  TestAbsorbedPatchesStayRetired();
  TestMassiveCountHookIsWired();
  TestTextureReloadRefreshesEveryBinding();
  TestLedgeSnapDownHookIsWired();
  TestRagdollPoseDtHookIsWired();
  TestCameraLiftDivisorHookIsWired();
  TestCameraRollbackHookIsWired();
  TestMainMenuQuitHookIsWired();
  TestMainMenuQuitUsesWindowCloseExit();
  TestPauseMenuSaveAndQuitStaysGuestOwned();
  TestXamLaunchTitleOwnsPath();
  TestCompareStringNUsesRealLengths();
  TestScissorEdgesCompareSigned();
  TestD3D12TextureLayerSizeInitialised();
  TestUnusedResolveCountersRemoved();
  TestMakePacketType0SetsOneRegister();
  TestMouseLookHooksAreWired();
  TestMouseLookPatchSuppressesStick();
  TestHighFrameRateHooksAreWired();
  TestTitleUpdate6StepHooksAreWired();
  TestMidasmAddressesAreUnique();
  TestRawHooksAreUnique();
  TestFrameTimerNeverPublishesZero();
  TestSystemLinkIsOffered();
  TestVectorMultiplyAddIsFused();
  TestXmaStallGuards();
  TestPresentLatencyWait();
  TestVehicleActionHookIsWired();
  TestXexPatchOverride();
  TestLote1PatchSeriesIntegrity();
  TestAbsorbedKernelBehaviorIsInSdkSource();
  TestHostHooksUseGuestPtr();
  return check::Finish("sdk_patch_guards_tests");
}

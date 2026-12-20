// The guest addresses of the two builds stay apart: shared host code reads them through the layout, bindings and
// midasm hooks name each build's own functions, and config/tu6/address-map.csv, the developer record of how every
// Title Update 6 value was found, agrees with all of them.

#include <cmath>
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <tuple>
#include <vector>

#include "cheats.h"
#include "check.h"
#include "guest_layout.h"
#include "ppc_locator.h"

namespace fs = std::filesystem;
using crackdown::GuestLayout;
using crackdown::kLayoutBase;
using crackdown::kLayoutTitleUpdate6;

namespace {

fs::path Root() {
  return fs::path(CRACKDOWN_SRC_DIR) / "..";
}

std::string Read(const fs::path& relative) {
  return check::ReadText(Root() / relative);
}

struct Row {
  std::string kind, name, tu0, tu6, tu0_word, tu6_word, tu0_size, tu6_size, evidence;
};

std::vector<Row> LoadMap() {
  std::vector<Row> rows;
  std::istringstream in(Read("config/tu6/address-map.csv"));
  std::string line;
  std::getline(in, line);
  while (std::getline(in, line)) {
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) {
      line.pop_back();
    }
    if (line.empty()) {
      continue;
    }
    std::vector<std::string> fields;
    size_t from = 0;
    for (int i = 0; i < 8; ++i) {
      const size_t comma = line.find(',', from);
      fields.push_back(line.substr(from, comma - from));
      from = comma + 1;
    }
    fields.push_back(line.substr(from));
    rows.push_back({fields[0], fields[1], fields[2], fields[3], fields[4], fields[5], fields[6], fields[7], fields[8]});
  }
  return rows;
}

uint32_t Hex(const std::string& text) {
  return uint32_t(std::stoul(text, nullptr, 16));
}

std::string Upper(std::string text) {
  std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return char(std::toupper(c)); });
  return text;
}

using Accessor = std::function<uint32_t(const GuestLayout&)>;

// Every layout field the record carries, by its record name.
std::map<std::string, Accessor> Accessors() {
  std::map<std::string, Accessor> a;
  a["camera_aspect"] = [](const GuestLayout& l) { return l.camera_aspect; };
  a["camera_manager"] = [](const GuestLayout& l) { return l.camera_manager; };
  a["time_scale"] = [](const GuestLayout& l) { return l.time_scale; };
  a["timing_object"] = [](const GuestLayout& l) { return l.timing_object; };
  a["limiter_frame_rate"] = [](const GuestLayout& l) { return l.limiter_frame_rate; };
  a["measured_frame_valid"] = [](const GuestLayout& l) { return l.measured_frame_valid; };
  a["measured_frame_ms"] = [](const GuestLayout& l) { return l.measured_frame_ms; };
  a["player_controller"] = [](const GuestLayout& l) { return l.player_controller; };
  a["coop_session"] = [](const GuestLayout& l) { return l.coop_session; };
  a["sync_checksum_manager"] = [](const GuestLayout& l) { return l.sync_checksum_manager; };
  a["network_manager"] = [](const GuestLayout& l) { return l.network_manager; };
  a["network_session"] = [](const GuestLayout& l) { return l.network_session; };
  a["water_manager"] = [](const GuestLayout& l) { return l.water_manager; };
  a["entity_manager"] = [](const GuestLayout& l) { return l.entity_manager; };
  a["font_object"] = [](const GuestLayout& l) { return l.font_object; };
  a["camera_tuning"] = [](const GuestLayout& l) { return l.camera_tuning; };
  a["presentation_flag"] = [](const GuestLayout& l) { return l.presentation_flag; };
  a["frontend_singleton"] = [](const GuestLayout& l) { return l.frontend_singleton; };
  for (size_t i = 0; i < 5; ++i) {
    a["thrown_weapon_vtable_" + std::to_string(i)] = [i](const GuestLayout& l) { return l.thrown_weapon_vtables[i]; };
  }
  a["repeat_present_return"] = [](const GuestLayout& l) { return l.repeat_present_return; };
  a["console_language_return"] = [](const GuestLayout& l) { return l.console_language_return; };
  a["null_audio_return"] = [](const GuestLayout& l) { return l.null_audio_return; };
  const char* waits[] = {"fence", "ring_space", "ring_progress", "swap_throttle", "resource"};
  for (size_t i = 0; i < 5; ++i) {
    a[std::string("gpu_wait_") + waits[i] + "_return"] = [i](const GuestLayout& l) { return l.gpu_wait_returns[i]; };
  }
  a["character_look_target"] = [](const GuestLayout& l) { return l.character_look_target; };
  a["character_ragdoll_flags"] = [](const GuestLayout& l) { return l.character_ragdoll_flags; };
  a["character_ragdoll_mask"] = [](const GuestLayout& l) { return uint32_t(l.character_ragdoll_mask); };
  a["character_primary_equipment"] = [](const GuestLayout& l) { return l.character_primary_equipment; };
  a["character_secondary_equipment"] = [](const GuestLayout& l) { return l.character_secondary_equipment; };
  a["character_vehicle"] = [](const GuestLayout& l) { return l.character_vehicle; };
  a["character_vehicle_flags"] = [](const GuestLayout& l) { return l.character_vehicle_flags; };
  a["vehicle_state"] = [](const GuestLayout& l) { return l.vehicle_state; };
  a["controller_desired_velocity"] = [](const GuestLayout& l) { return l.controller_desired_velocity; };
  a["controller_aim_0"] = [](const GuestLayout& l) { return l.controller_aim[0]; };
  a["controller_aim_1"] = [](const GuestLayout& l) { return l.controller_aim[1]; };
  a["action_character"] = [](const GuestLayout& l) { return l.action_character; };
  a["sequence_state"] = [](const GuestLayout& l) { return l.sequence_state; };
  a["camera_bytes"] = [](const GuestLayout& l) { return l.camera_bytes; };
  a["camera_fov"] = [](const GuestLayout& l) { return l.camera_fov; };
  a["camera_zoom"] = [](const GuestLayout& l) { return l.camera_zoom; };
  a["camera_velocity"] = [](const GuestLayout& l) { return l.camera_velocity; };
  a["camera_target"] = [](const GuestLayout& l) { return l.camera_target; };
  a["camera_previous_target"] = [](const GuestLayout& l) { return l.camera_previous_target; };
  a["camera_listener_point"] = [](const GuestLayout& l) { return l.camera_listener_point; };
  a["hit_merge_ticks"] = [](const GuestLayout& l) { return l.hit_merge_ticks; };
  a["jump_height_cheat"] = [](const GuestLayout& l) { return uint32_t(l.jump_height_cheat); };
  a["jump_gravity_constant"] = [](const GuestLayout& l) { return l.jump_gravity_constant; };
  a["orb_pickup_vtable"] = [](const GuestLayout& l) { return l.orb_pickup_vtable; };
  a["orb_list_vtable"] = [](const GuestLayout& l) { return l.orb_list_vtable; };
  a["orb_supply_points"] = [](const GuestLayout& l) { return l.orb_supply_points; };
  a["orb_unset_pan"] = [](const GuestLayout& l) { return l.orb_unset_pan; };
  a["orb_pan_factor"] = [](const GuestLayout& l) { return l.orb_pan_factor; };
  a["options_object"] = [](const GuestLayout& l) { return l.options_object; };
  a["options_music_volume"] = [](const GuestLayout& l) { return l.options_music_volume; };
  a["options_voice_volume"] = [](const GuestLayout& l) { return l.options_voice_volume; };
  a["aim_action"] = [](const GuestLayout& l) { return l.aim_action; };
  a["character_targeting"] = [](const GuestLayout& l) { return l.character_targeting; };
  a["controller_zoomed"] = [](const GuestLayout& l) { return l.controller_zoomed; };
  a["targeting_forced_target"] = [](const GuestLayout& l) { return l.targeting_forced_target; };
  a["camera_aim_framing"] = [](const GuestLayout& l) { return l.camera_aim_framing; };
  a["camera_state"] = [](const GuestLayout& l) { return l.camera_state; };
  a["camera_controller"] = [](const GuestLayout& l) { return l.camera_controller; };
  a["controller_yaw"] = [](const GuestLayout& l) { return l.controller_yaw; };
  a["controller_pitch"] = [](const GuestLayout& l) { return l.controller_pitch; };
  a["targeting_locked"] = [](const GuestLayout& l) { return l.targeting_locked; };
  return a;
}

std::set<std::string> BindingAddresses(const std::string& text) {
  std::set<std::string> found;
  const std::regex binding(R"(CRACKDOWN_(?:BIND|BIND_REPLACEMENT|GUEST_CALL)\(([0-9A-F]{8}))");
  for (auto it = std::sregex_iterator(text.begin(), text.end(), binding); it != std::sregex_iterator(); ++it) {
    found.insert((*it)[1].str());
  }
  return found;
}

std::map<std::string, std::string> MidasmHooks(const std::string& overrides) {
  std::map<std::string, std::string> hooks;
  const std::regex hook(R"re(address = 0x([0-9A-F]{8})\r?\nname = "(\w+)")re");
  for (auto it = std::sregex_iterator(overrides.begin(), overrides.end(), hook); it != std::sregex_iterator(); ++it) {
    hooks[(*it)[1].str()] = (*it)[2].str();
  }
  return hooks;
}

void TestRecordMatchesTheLayout() {
  std::printf("the address record equals both layout tables\n");
  const std::map<std::string, Accessor> accessors = Accessors();
  std::set<std::string> covered;
  for (const Row& row : LoadMap()) {
    if (row.kind != "data" && row.kind != "return" && row.kind != "layout") {
      continue;
    }
    const auto it = accessors.find(row.name);
    CHECK(it != accessors.end());
    if (it == accessors.end()) {
      continue;
    }
    covered.insert(row.name);
    const bool hex = row.kind != "layout";
    CHECK(it->second(kLayoutBase) == (hex ? Hex(row.tu0) : uint32_t(std::stoul(row.tu0))));
    CHECK(it->second(kLayoutTitleUpdate6) == (hex ? Hex(row.tu6) : uint32_t(std::stoul(row.tu6))));
  }
  for (const auto& [name, accessor] : accessors) {
    CHECK(covered.count(name) == 1);
  }
}

void TestBindingsMatchTheRecord() {
  std::printf("each build's bindings are exactly the record's functions of that build\n");
  std::set<std::string> base, tu6;
  for (const Row& row : LoadMap()) {
    if (row.kind != "fn" && row.kind != "call") {
      continue;
    }
    CHECK(!row.tu0.empty() || !row.tu6.empty());
    if (!row.tu0.empty()) {
      base.insert(Upper(row.tu0));
    }
    if (!row.tu6.empty()) {
      tu6.insert(Upper(row.tu6));
    }
  }
  CHECK(BindingAddresses(Read("src/guest_bindings_base.cpp")) == base);
  CHECK(BindingAddresses(Read("src/guest_bindings_tu6.cpp")) == tu6);
}

void TestMidasmHooksMatchTheRecord() {
  std::printf("each build's midasm hooks are exactly the record's sites of that build\n");
  std::map<std::string, std::string> base, tu6;
  for (const Row& row : LoadMap()) {
    if (row.kind != "site") {
      continue;
    }
    if (!row.tu0.empty()) {
      base[Upper(row.tu0)] = row.name;
    }
    CHECK(!row.tu6.empty());
    tu6[Upper(row.tu6)] = row.name;
  }
  CHECK(MidasmHooks(Read("config/overrides.toml")) == base);
  CHECK(MidasmHooks(Read("config/tu6/overrides.toml")) == tu6);
}

void TestNoAddressIsSharedBetweenBuilds() {
  std::printf("no guest address of one build is used as an address of the other\n");
  std::set<std::string> base, tu6;
  for (const Row& row : LoadMap()) {
    if (row.kind == "layout") {
      continue;
    }
    if (!row.tu0.empty()) {
      base.insert(Upper(row.tu0));
    }
    if (!row.tu6.empty()) {
      tu6.insert(Upper(row.tu6));
    }
  }
  CHECK(!base.empty() && !tu6.empty());
  for (const std::string& address : tu6) {
    CHECK(base.count(address) == 0);
  }
  for (const std::string& address : base) {
    CHECK(address.size() == 8);
  }
  for (const std::string& address : tu6) {
    const uint32_t value = Hex(address);
    CHECK(value >= 0x82000000 && value < 0x84000000);
  }
}

// Only the layout, the bindings and the hook configs may spell a guest address. The base addresses are checked in
// every other source, the Title Update 6 ones in all of them but their own files.
void TestSharedSourcesNameNoGuestAddress() {
  std::printf("shared host sources carry no guest address of either build\n");
  std::vector<std::string> base, tu6;
  for (const Row& row : LoadMap()) {
    if (row.kind == "layout") {
      continue;
    }
    if (!row.tu0.empty()) {
      base.push_back(Upper(row.tu0));
    }
    if (!row.tu6.empty()) {
      tu6.push_back(Upper(row.tu6));
    }
  }
  const std::set<std::string> allowed = {"guest_layout.h", "guest_bindings_base.cpp", "guest_bindings_tu6.cpp",
                                         "ppc_locator_base.cpp", "ppc_locator_tu6.cpp"};
  size_t scanned = 0;
  for (const auto& entry : fs::recursive_directory_iterator(Root() / "src")) {
    const std::string ext = entry.path().extension().string();
    if ((ext != ".cpp" && ext != ".h") || allowed.count(entry.path().filename().string())) {
      continue;
    }
    const std::string text = Upper(check::ReadText(entry.path()));
    ++scanned;
    for (const std::string& address : base) {
      CHECK(text.find(address) == std::string::npos);
    }
    for (const std::string& address : tu6) {
      CHECK(text.find(address) == std::string::npos);
    }
  }
  CHECK(scanned > 50);
}

void TestEveryCriticalTitleUpdate6TargetIsMapped() {
  std::printf("the critical hooks of the base build all have a Title Update 6 target\n");
  const std::set<std::string> unmapped = {"jump launch"};
  size_t functions = 0;
  for (const Row& row : LoadMap()) {
    if (row.kind != "fn") {
      continue;
    }
    ++functions;
    if (unmapped.count(row.name)) {
      CHECK(row.tu6.empty());
      continue;
    }
    CHECK(!row.tu6.empty());
    CHECK(Hex(row.tu6) != 0);
    CHECK(Hex(row.tu6) % 4 == 0);
    // A Title Update 6 only function has no base function to compare with.
    CHECK(row.tu0.empty() || row.evidence.find("ratio ") != std::string::npos);
    // A one-branch import thunk is identified by the import it reaches, not by its length.
    CHECK(std::stoul(row.tu6_size) >= 8 || row.evidence.starts_with("import thunk of "));
  }
  CHECK(functions >= 45);
}

void TestTheLayoutsDifferWhereTheGuestsDo() {
  std::printf("the layouts share nothing that moved\n");
  const std::map<std::string, Accessor> accessors = Accessors();
  for (const Row& row : LoadMap()) {
    if (row.kind != "data" && row.kind != "return") {
      continue;
    }
    const Accessor& get = accessors.at(row.name);
    CHECK(get(kLayoutBase) != get(kLayoutTitleUpdate6));
  }
  CHECK(&crackdown::LayoutFor(crackdown::content::GuestBuild::kBase) == &kLayoutBase);
  CHECK(&crackdown::LayoutFor(crackdown::content::GuestBuild::kTitleUpdate6) == &kLayoutTitleUpdate6);
  CHECK(kLayoutBase.hit_merge_ticks == 10 && kLayoutTitleUpdate6.hit_merge_ticks == 5);
  CHECK(kLayoutBase.character_ragdoll_mask == 0xFF && kLayoutTitleUpdate6.character_ragdoll_mask == 0x20);
}

void TestJumpHeightIsAvailableInBothBuilds() {
  std::printf("the jump height cheat has a launch path in the base and the Title Update 6 guests\n");
  using crackdown::cheats::Cheat;
  CHECK(kLayoutBase.jump_height_cheat && kLayoutTitleUpdate6.jump_height_cheat);
  CHECK(Read("src/guest_bindings_base.cpp").find("JumpLaunch") != std::string::npos);
  CHECK(Read("src/guest_bindings_tu6.cpp").find("JumpLaunch") == std::string::npos);
  const std::string overrides = Read("config/tu6/overrides.toml");
  CHECK(overrides.find("name = \"crackdown_jump_launch_displacement\"") != std::string::npos);
  CHECK(overrides.find("address = 0x8231EAA0") != std::string::npos);
  CHECK(Read("src/cheat_hooks.cpp").find("void crackdown_jump_launch_displacement(") != std::string::npos);
  CHECK(kLayoutBase.jump_gravity_constant == 0x8207047C && kLayoutTitleUpdate6.jump_gravity_constant == 0x82070594);
  for (const Cheat cheat : {Cheat::InfiniteHealth, Cheat::MovementSpeed, Cheat::JumpHeight, Cheat::NoFallDamage,
                            Cheat::InfiniteAmmo, Cheat::InfiniteGrenades, Cheat::InfiniteVehicleHealth,
                            Cheat::VehicleSpeed, Cheat::AgilityOrbsOnMap, Cheat::HiddenOrbsOnMap}) {
    CHECK(crackdown::cheats::Supported(cheat));
  }
}

void TestGrenadeThrowIsHookedInBothBuildsAndSeparateFromAmmo() {
  std::printf("the native throw action's consumption decision is hooked in both builds, apart from the firearm hooks\n");
  for (const auto& [path, decision, spent] :
       {std::tuple{"config/overrides.toml", "address = 0x82310538", "address = 0x823105B0"},
        std::tuple{"config/tu6/overrides.toml", "address = 0x8234353C", "address = 0x823435B4"}}) {
    const std::string overrides = Read(path);
    CHECK(overrides.find(decision) != std::string::npos && overrides.find(spent) != std::string::npos);
    CHECK(overrides.find("registers = [\"r10\", \"r11\", \"r31\", \"r30\"]") != std::string::npos);
  }
  const std::string hooks = Read("src/cheat_hooks.cpp");
  const size_t fire = hooks.find("void crackdown::hooks::FireWeaponTracked");
  CHECK(fire != std::string::npos);
  CHECK(hooks.substr(fire, 400).find("InfiniteGrenades") == std::string::npos &&
        hooks.substr(fire, 400).find("OwnedFirearm") != std::string::npos);
  const size_t begin = hooks.find("bool BeginGrenadeThrow(");
  const size_t end = hooks.find("void EndGrenadeThrow(");
  CHECK(begin != std::string::npos && end != std::string::npos && begin < end);
  const std::string body = hooks.substr(begin, end - begin);
  for (const char* needed : {"CheckedMemory::ForGuestThread()", "Enabled(Cheat::InfiniteGrenades)", "SinglePlayer(base)",
                             "ReadThrow(", "Layout().action_character"}) {
    CHECK(body.find(needed) != std::string::npos);
  }
  CHECK(body.find("InfiniteAmmo") == std::string::npos && body.find("Store") == std::string::npos);
  for (const char* gone : {"GrenadeConsume", "KeepGrenadeCount", "RestoreSpentClip"}) {
    CHECK(hooks.find(gone) == std::string::npos);
  }
  CHECK(Read("src/guest_hooks.h").find("Grenade") == std::string::npos);
}

void TestGrenadeTelemetryIsBoundedAndPrefixed() {
  std::printf("GRENADE_CHEAT diagnostics are prefixed, bounded, kept by the log filter and never scan character fields\n");
  const std::string hooks = Read("src/cheat_hooks.cpp");
  size_t lines = 0;
  for (size_t at = hooks.find("GRENADE_CHEAT"); at != std::string::npos; at = hooks.find("GRENADE_CHEAT", at + 1)) {
    ++lines;
  }
  CHECK(lines >= 6);
  CHECK(hooks.find("kGrenadeLogBudget = 48") != std::string::npos && hooks.find("TakeGrenadeLog()") != std::string::npos);
  CHECK(hooks.find("FirstGrenadeReject") != std::string::npos && hooks.find("GrenadeRejectText") != std::string::npos);
  CHECK(hooks.find("kLocalThrowLogBudget = 24") != std::string::npos &&
        hooks.find("kRejectedThrowLogBudget = 12") != std::string::npos);
  for (const char* event : {"enabled\" : \"disabled\"", "validated grenade", "started by the local player",
                            "after consumption", "HUD source", "throw rejected", "\"ownership\"", "\"invalid pointer\""}) {
    CHECK(hooks.find(event) != std::string::npos);
  }
  const std::string filter = Read("src/log_filter.cpp");
  CHECK(filter.find("\"GRENADE_CHEAT \"") != std::string::npos && filter.find("\"UI_DIAG \"") != std::string::npos);
  CHECK(hooks.find("TrackGrenadeCheat(character, available)") != std::string::npos);
  for (const char* gone : {"ScanGrenades", "PollTrackedGrenades", "TrackedGrenade", "character field +", "ClassifyGrenade"}) {
    CHECK(hooks.find(gone) == std::string::npos);
  }
}

struct ThrownClassCheck {
  const char* image;
  const GuestLayout& layout;
  uint32_t total_getter_slot;
  uint32_t set_reserve_slot;
  uint32_t decision;
};

// Every thrown class counts reserve plus clip for the HUD and spends the reserve through the same setter, and the
// hooked instruction is the native keep-grenade bit test.
void CheckThrownClassesInImage(const ThrownClassCheck& build) {
  const std::filesystem::path image = Root() / "out" / "tu6" / build.image;
  if (!std::filesystem::exists(image)) {
    std::printf("  skipped: no image at %s\n", image.string().c_str());
    return;
  }
  std::ifstream in(image, std::ios::binary);
  auto word = [&](uint32_t address) {
    unsigned char bytes[4] = {};
    in.clear();
    in.seekg(std::streamoff(address - 0x82000000u));
    in.read(reinterpret_cast<char*>(bytes), 4);
    return uint32_t(bytes[0]) << 24 | uint32_t(bytes[1]) << 16 | uint32_t(bytes[2]) << 8 | uint32_t(bytes[3]);
  };
  CHECK(word(build.decision - 4) == 0x554A06F6u);  // rlwinm r10,r10,0,27,27
  CHECK(word(build.decision) == 0x2B0A0000u);      // cmplwi cr6,r10,0
  for (const uint32_t vtable : build.layout.thrown_weapon_vtables) {
    const uint32_t total = word(vtable + build.total_getter_slot);
    CHECK(word(total) == 0x81630524u && word(total + 4) == 0x81430520u && word(total + 8) == 0x7C6B5214u);
    const uint32_t set_reserve = word(vtable + build.set_reserve_slot);
    CHECK(word(set_reserve + 20) == 0x4E800020u && word(set_reserve + 24) == 0x90830524u);
  }
}

void TestThrownWeaponClassesMatchTheGuestImageWhenPresent() {
  std::printf("each thrown weapon class and both hook sites match the guest images\n");
  CheckThrownClassesInImage({"default_image.bin", kLayoutTitleUpdate6, 1120, 1204, 0x8234353C});
  CheckThrownClassesInImage({"tu0_image.bin", kLayoutBase, 1112, 1196, 0x82310538});
}

void TestJumpLaunchDisplacementScalesTheLaunchVelocityBySqrtOfTheFactor() {
  std::printf("the scaled displacement makes the launch velocity sqrt(factor) times the original\n");
  const float air_time = 0.5f;
  const float gravity_term = 9.0f;
  const float displacement = 4.0f;
  const float original = (displacement - gravity_term * air_time * air_time) / air_time;
  for (const int factor : {2, 4, 6, 8, 10}) {
    const float scaled = crackdown::cheats::ScaledLaunchDisplacement(displacement, air_time, gravity_term, factor);
    const float velocity = (scaled - gravity_term * air_time * air_time) / air_time;
    CHECK(std::fabs(velocity - original * std::sqrt(float(factor))) < 1e-3f);
  }
  CHECK(crackdown::cheats::ScaledLaunchDisplacement(displacement, air_time, gravity_term, 1) == displacement);
  CHECK(crackdown::cheats::ScaledLaunchDisplacement(displacement, 0.0f, gravity_term, 4) == displacement);
}

std::string Hex8(uint32_t value) {
  static constexpr char kDigits[] = "0123456789ABCDEF";
  std::string out(8, '0');
  for (int i = 0; i < 8; ++i) {
    out[size_t(7 - i)] = kDigits[value & 0xF];
    value >>= 4;
  }
  return out;
}

void TestLocatorTablesUseRecordedAddressesOnly() {
  std::printf("the build-specific locator tables only use recorded addresses of their own build\n");
  std::set<std::string> base, tu6;
  for (const Row& row : LoadMap()) {
    if (row.kind == "layout") {
      continue;
    }
    if (!row.tu0.empty()) {
      base.insert(Upper(row.tu0));
    }
    if (!row.tu6.empty()) {
      tu6.insert(Upper(row.tu6));
    }
  }
  const std::vector<crackdown::ppc::LocatorDescriptor> base_sites = crackdown::ppc::BaseLocatorInventory();
  const std::vector<crackdown::ppc::LocatorDescriptor> tu6_sites = crackdown::ppc::Tu6LocatorInventory();
  CHECK(base_sites.size() == 30);
  CHECK(tu6_sites.size() == 30);
  for (const crackdown::ppc::LocatorDescriptor& site : base_sites) {
    CHECK(!site.pattern.empty());
    const std::string address = Hex8(site.guest_address);
    CHECK(base.count(address) == 1);
    CHECK(tu6.count(address) == 0);
  }
  for (const crackdown::ppc::LocatorDescriptor& site : tu6_sites) {
    CHECK(!site.pattern.empty());
    const std::string address = Hex8(site.guest_address);
    CHECK(tu6.count(address) == 1);
    CHECK(base.count(address) == 0);
  }
  CHECK(crackdown::ppc::ProductionLocatorInventory().size() == 60);
}

}  // namespace

int main() {
  TestRecordMatchesTheLayout();
  TestBindingsMatchTheRecord();
  TestMidasmHooksMatchTheRecord();
  TestNoAddressIsSharedBetweenBuilds();
  TestSharedSourcesNameNoGuestAddress();
  TestEveryCriticalTitleUpdate6TargetIsMapped();
  TestTheLayoutsDifferWhereTheGuestsDo();
  TestJumpHeightIsAvailableInBothBuilds();
  TestGrenadeThrowIsHookedInBothBuildsAndSeparateFromAmmo();
  TestGrenadeTelemetryIsBoundedAndPrefixed();
  TestThrownWeaponClassesMatchTheGuestImageWhenPresent();
  TestJumpLaunchDisplacementScalesTheLaunchVelocityBySqrtOfTheFactor();
  TestLocatorTablesUseRecordedAddressesOnly();
  return check::Finish("guest_layout_tests");
}

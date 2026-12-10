// Free Aim: LT on foot aims without the game's lock-on; everything else keeps the original targeting.

#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include <toml++/toml.hpp>

#include "check.h"
#include "free_aim_rules.h"
#include "guest_layout.h"
#include "ppc_locator.h"
#include "settings_file.h"
#include "test_isolation.h"

namespace fs = std::filesystem;
using namespace crackdown;
using free_aim::Engagement;
using free_aim::Sample;

namespace {

constexpr uint32_t kController = 0x40001000;
constexpr uint32_t kCharacter = 0x40100000;
constexpr uint32_t kTargeting = 0x40200000;
constexpr uint32_t kVehicle = 0x40300000;
constexpr uint32_t kOtherController = 0x40002000;
constexpr uint32_t kCamera = 0x40700000;
constexpr float kControllerYaw = 1.25f;
constexpr float kControllerPitch = -0.4f;
constexpr uint32_t kEnemy = 0x40800000;
// A targeting handle keeps its object as object + 32 in its third word; the candidate handle sits 240 bytes after the
// locked one in both builds.
constexpr uint32_t kHandleLink = 12;
constexpr uint32_t kCandidateFromLocked = 240;

class FakeGuest {
 public:
  uint32_t Load32(uint32_t address) const {
    return uint32_t(Load8(address)) << 24 | uint32_t(Load8(address + 1)) << 16 | uint32_t(Load8(address + 2)) << 8 |
           Load8(address + 3);
  }
  uint8_t Load8(uint32_t address) const {
    const auto it = bytes_.find(address);
    return it == bytes_.end() ? 0 : it->second;
  }
  void Store32(uint32_t address, uint32_t value) {
    for (int i = 0; i < 4; ++i) {
      bytes_[address + uint32_t(i)] = uint8_t(value >> (24 - 8 * i));
    }
  }
  void Store8(uint32_t address, uint8_t value) { bytes_[address] = value; }

 private:
  std::map<uint32_t, uint8_t> bytes_;
};

// The local player standing with a weapon: the controller is the player controller, its character owns its targeting.
FakeGuest OnFootPlayer(const GuestLayout& layout) {
  FakeGuest guest;
  guest.Store32(layout.player_controller, kController);
  guest.Store32(kController + free_aim::kControllerCharacter, kCharacter + free_aim::kCharacterLinkBias);
  guest.Store32(kCharacter + layout.character_targeting, kTargeting);
  guest.Store32(kTargeting + free_aim::kTargetingOwner, kCharacter);
  return guest;
}

// The player's camera follows the player's controller; the game clears the lock flag each frame before the hook.
FakeGuest PlayerWithCamera(const GuestLayout& layout) {
  FakeGuest guest = OnFootPlayer(layout);
  guest.Store32(kCamera + layout.camera_controller, kController);
  guest.Store32(kController + layout.controller_yaw, std::bit_cast<uint32_t>(kControllerYaw));
  guest.Store32(kController + layout.controller_pitch, std::bit_cast<uint32_t>(kControllerPitch));
  return guest;
}

void SetCandidate(FakeGuest& guest, const GuestLayout& layout, uint32_t enemy) {
  guest.Store32(kTargeting + layout.targeting_locked + kCandidateFromLocked, enemy ? enemy + 32 : 0);
}

void SetLocked(FakeGuest& guest, const GuestLayout& layout, uint32_t enemy) {
  guest.Store32(kTargeting + layout.targeting_locked, enemy ? enemy + 32 : 0);
}

// The targeting vtable's GetTarget (slot +32): the locked object, else the candidate.
uint32_t GetTarget(const FakeGuest& guest, const GuestLayout& layout) {
  const uint32_t locked = guest.Load32(kTargeting + layout.targeting_locked);
  const uint32_t link = locked ? locked : guest.Load32(kTargeting + layout.targeting_locked + kCandidateFromLocked);
  return link ? link - 32 : 0;
}

// One pass of the aim view's target choice. The target branch calls slot +44, which reads the locked link and
// dereferences it unchecked: a null link is the guest null read of the crash.
struct AimViewPass {
  bool target_branch = false;
  bool null_read = false;
};

AimViewPass RunAimView(const FakeGuest& guest, const GuestLayout& layout, const Engagement& engagement, int64_t now,
                       bool hooked) {
  uint32_t target = GetTarget(guest, layout);
  if (hooked) {
    target = free_aim::AimViewTarget(guest, layout, engagement, kCamera, target, now);
  }
  AimViewPass pass;
  pass.target_branch = target != 0;
  pass.null_read = pass.target_branch && guest.Load32(kTargeting + layout.targeting_locked) == 0;
  return pass;
}

uint8_t AimFlag(const FakeGuest& guest, const GuestLayout& layout) {
  return guest.Load8(kCamera + layout.camera_aim_framing);
}

const GuestLayout* const kLayouts[] = {&kLayoutBase, &kLayoutTitleUpdate6};

void TestDefaultOff() {
  std::printf("off by default and off means the game's own lock-on\n");
  for (const GuestLayout* layout : kLayouts) {
    const FakeGuest guest = OnFootPlayer(*layout);
    const Sample sample = free_aim::ReadSample(guest, *layout, kController);
    CHECK(!free_aim::Engages(false, sample, true));
    CHECK(free_aim::LockRequest(true, false));
    CHECK(!free_aim::LockRequest(false, false));
  }
  Engagement fresh;
  CHECK(!fresh.EngagedFor(kTargeting, 0));
  CHECK(std::string(free_aim::kSetting) == "crackdown_free_aim");
  const std::string settings = check::ReadText(fs::path(CRACKDOWN_SRC_DIR) / "settings.h");
  CHECK(settings.find("REX_SETTING(bool, free_aim, false,") != std::string::npos);
}

void TestStandsDownInCoop() {
  std::printf("a co-op session turns Free Aim off, and leaving it turns it back on\n");
  for (const GuestLayout* layout : kLayouts) {
    FakeGuest guest = OnFootPlayer(*layout);
    CHECK(free_aim::Allowed(true, guest, *layout));
    CHECK(!free_aim::Allowed(false, guest, *layout));
    guest.Store32(layout->coop_session, kEnemy);
    CHECK(!free_aim::Allowed(true, guest, *layout));
    guest.Store32(layout->coop_session, 0);
    CHECK(free_aim::Allowed(true, guest, *layout));
  }
}

void TestSettingPersists() {
  std::printf("the launcher's choice survives the player's settings file\n");
  check::TempDir dir;
  const fs::path file = dir.path() / "settings.toml";
  for (const bool on : {true, false}) {
    const std::string text = std::string(free_aim::kSetting) + " = " + (on ? "true" : "false") + "\nother = 1\n";
    CHECK(WriteFileAtomic(file, text));
    CHECK(CheckPlayerSettings(file).state == SettingsFileState::kValid);
    CHECK(check::ReadText(file) == text);
    const toml::table table = toml::parse(check::ReadText(file));
    CHECK(table[free_aim::kSetting].value<bool>() == on);
  }
}

void TestEngagesOnlyForTheOnFootPlayerHoldingAim() {
  std::printf("LT on foot engages; every other state keeps the original targeting, in both builds\n");
  for (const GuestLayout* layout : kLayouts) {
    FakeGuest guest = OnFootPlayer(*layout);
    Sample sample = free_aim::ReadSample(guest, *layout, kController);
    CHECK(sample.targeting == kTargeting && sample.local_player && sample.on_foot);
    CHECK(!sample.zoomed && !sample.forced_target);
    CHECK(free_aim::Engages(true, sample, true));
    CHECK(!free_aim::Engages(true, sample, false));

    FakeGuest driving = guest;
    driving.Store32(kCharacter + layout->character_vehicle, kVehicle);
    CHECK(!free_aim::Engages(true, free_aim::ReadSample(driving, *layout, kController), true));

    FakeGuest scoped = guest;
    scoped.Store8(kController + layout->controller_zoomed, 1);
    CHECK(!free_aim::Engages(true, free_aim::ReadSample(scoped, *layout, kController), true));

    FakeGuest scripted = guest;
    scripted.Store32(kTargeting + layout->targeting_forced_target, 0x40400000);
    CHECK(!free_aim::Engages(true, free_aim::ReadSample(scripted, *layout, kController), true));

    CHECK(!free_aim::Engages(true, free_aim::ReadSample(guest, *layout, kOtherController), true));

    FakeGuest foreign = guest;
    foreign.Store32(kTargeting + free_aim::kTargetingOwner, 0x40500000);
    sample = free_aim::ReadSample(foreign, *layout, kController);
    CHECK(sample.targeting == 0 && !free_aim::Engages(true, sample, true));

    FakeGuest unlinked = guest;
    unlinked.Store32(kController + free_aim::kControllerCharacter, 0);
    CHECK(!free_aim::Engages(true, free_aim::ReadSample(unlinked, *layout, kController), true));
  }
}

void TestBuildsReadTheirOwnFields() {
  std::printf("each build reads its own targeting, zoom and forced-target fields\n");
  CHECK(kLayoutBase.character_targeting != kLayoutTitleUpdate6.character_targeting);
  CHECK(kLayoutBase.controller_zoomed != kLayoutTitleUpdate6.controller_zoomed);
  CHECK(kLayoutBase.targeting_forced_target != kLayoutTitleUpdate6.targeting_forced_target);
  CHECK(kLayoutBase.aim_action != kLayoutTitleUpdate6.aim_action);
  const FakeGuest base_player = OnFootPlayer(kLayoutBase);
  CHECK(free_aim::ReadSample(base_player, kLayoutTitleUpdate6, kController).targeting == 0);
  const FakeGuest tu6_player = OnFootPlayer(kLayoutTitleUpdate6);
  CHECK(free_aim::ReadSample(tu6_player, kLayoutBase, kController).targeting == 0);
}

void TestLockAndAcquisitionFollowTheEngagement() {
  std::printf("while engaged the player's lock and candidate are refused; others keep theirs\n");
  for (const GuestLayout* layout : kLayouts) {
    FakeGuest guest = OnFootPlayer(*layout);
    Engagement engagement;
    CHECK(engagement.Record(kTargeting, true, 1000));
    CHECK(engagement.EngagedFor(guest, *layout, kTargeting, 1010));
    CHECK(!free_aim::LockRequest(true, engagement.EngagedFor(guest, *layout, kTargeting, 1010)));
    CHECK(!engagement.EngagedFor(guest, *layout, 0x40600000, 1010));

    guest.Store32(kCharacter + layout->character_vehicle, kVehicle);
    CHECK(!engagement.EngagedFor(guest, *layout, kTargeting, 1010));
  }
}

void TestTransitions() {
  std::printf("engagement changes only on transitions and lapses when the input stops\n");
  Engagement engagement;
  CHECK(!engagement.Record(kTargeting, false, 0));
  CHECK(engagement.Record(kTargeting, true, 100));
  CHECK(!engagement.Record(kTargeting, true, 133));
  CHECK(engagement.EngagedFor(kTargeting, 133 + free_aim::kStaleMs));
  CHECK(!engagement.EngagedFor(kTargeting, 134 + free_aim::kStaleMs));
  CHECK(!engagement.EngagedFor(kTargeting, 50));
  CHECK(engagement.Record(kTargeting, false, 200));
  CHECK(!engagement.EngagedFor(kTargeting, 200));
  for (int press = 0; press < 3; ++press) {
    CHECK(engagement.Record(kTargeting, true, 300 + press * 100));
    CHECK(engagement.EngagedFor(kTargeting, 310 + press * 100));
    CHECK(engagement.Record(kTargeting, false, 350 + press * 100));
    CHECK(!engagement.EngagedFor(kTargeting, 360 + press * 100));
  }
  CHECK(engagement.Record(kTargeting, true, 1000));
  engagement.Reset();
  CHECK(!engagement.EngagedFor(kTargeting, 1000));
}

void TestCameraAimViewFollowsTheEngagement() {
  std::printf("the camera's lock flag is raised only while free aim is engaged and never cleared, in both builds\n");
  for (const GuestLayout* layout : kLayouts) {
    FakeGuest guest = PlayerWithCamera(*layout);
    Engagement engagement;
    CHECK(!free_aim::RaiseCameraAim(guest, *layout, engagement, kCamera, 1000));
    CHECK(AimFlag(guest, *layout) == 0);

    engagement.Record(kTargeting, false, 1000);
    CHECK(!free_aim::RaiseCameraAim(guest, *layout, engagement, kCamera, 1000));
    CHECK(AimFlag(guest, *layout) == 0);

    engagement.Record(kTargeting, true, 1100);
    CHECK(free_aim::RaiseCameraAim(guest, *layout, engagement, kCamera, 1110));
    CHECK(AimFlag(guest, *layout) == 1);

    engagement.Record(kTargeting, false, 1200);
    guest.Store8(kCamera + layout->camera_aim_framing, 0);
    CHECK(!free_aim::RaiseCameraAim(guest, *layout, engagement, kCamera, 1210));
    CHECK(AimFlag(guest, *layout) == 0);

    guest.Store8(kCamera + layout->camera_aim_framing, 1);
    CHECK(!free_aim::RaiseCameraAim(guest, *layout, engagement, kCamera, 1210));
    CHECK(AimFlag(guest, *layout) == 1);
  }
}

void TestCameraAimViewExclusions() {
  std::printf("vehicles, scoped aim, scripted targets, other players and a stalled input keep the original camera\n");
  for (const GuestLayout* layout : kLayouts) {
    const FakeGuest player = PlayerWithCamera(*layout);
    Engagement engagement;
    engagement.Record(kTargeting, true, 1000);
    {
      FakeGuest guest = player;
      CHECK(free_aim::RaiseCameraAim(guest, *layout, engagement, kCamera, 1000));
    }
    {
      FakeGuest guest = player;
      guest.Store32(kCharacter + layout->character_vehicle, kVehicle);
      CHECK(!free_aim::RaiseCameraAim(guest, *layout, engagement, kCamera, 1000));
      CHECK(AimFlag(guest, *layout) == 0);
    }
    {
      FakeGuest guest = player;
      guest.Store8(kController + layout->controller_zoomed, 1);
      CHECK(!free_aim::RaiseCameraAim(guest, *layout, engagement, kCamera, 1000));
    }
    {
      FakeGuest guest = player;
      guest.Store32(kTargeting + layout->targeting_forced_target, 0x40400000);
      CHECK(!free_aim::RaiseCameraAim(guest, *layout, engagement, kCamera, 1000));
    }
    {
      FakeGuest guest = player;
      guest.Store32(kCamera + layout->camera_controller, kOtherController);
      CHECK(!free_aim::RaiseCameraAim(guest, *layout, engagement, kCamera, 1000));
    }
    {
      FakeGuest guest = player;
      CHECK(!free_aim::RaiseCameraAim(guest, *layout, engagement, 0, 1000));
      CHECK(!free_aim::RaiseCameraAim(guest, *layout, engagement, kCamera, 1001 + free_aim::kStaleMs));
      CHECK(AimFlag(guest, *layout) == 0);
    }
  }
}

void TestInterruptedTransitions() {
  std::printf("repeated and interrupted aim presses raise the flag only while the input reports\n");
  for (const GuestLayout* layout : kLayouts) {
    FakeGuest guest = PlayerWithCamera(*layout);
    Engagement engagement;
    int64_t now = 0;
    for (int press = 0; press < 4; ++press) {
      guest.Store8(kCamera + layout->camera_aim_framing, 0);
      CHECK(!free_aim::RaiseCameraAim(guest, *layout, engagement, kCamera, now));
      engagement.Record(kTargeting, true, now + 16);
      CHECK(free_aim::RaiseCameraAim(guest, *layout, engagement, kCamera, now + 17));
      engagement.Record(kTargeting, false, now + 33);
      guest.Store8(kCamera + layout->camera_aim_framing, 0);
      CHECK(!free_aim::RaiseCameraAim(guest, *layout, engagement, kCamera, now + 34));
      now += 50;
    }
    engagement.Record(kTargeting, true, now);
    CHECK(free_aim::RaiseCameraAim(guest, *layout, engagement, kCamera, now + free_aim::kStaleMs));
    guest.Store8(kCamera + layout->camera_aim_framing, 0);
    CHECK(!free_aim::RaiseCameraAim(guest, *layout, engagement, kCamera, now + free_aim::kStaleMs + 1));
    engagement.Record(kTargeting, true, now + 1000);
    CHECK(free_aim::RaiseCameraAim(guest, *layout, engagement, kCamera, now + 1001));
    CHECK(AimFlag(guest, *layout) == 1);
  }
}

void TestAimViewKeepsTheControllersOwnYaw() {
  std::printf("the aim view keeps the controller's yaw while engaged, whatever enemies are around\n");
  for (const GuestLayout* layout : kLayouts) {
    FakeGuest guest = PlayerWithCamera(*layout);
    Engagement engagement;
    CHECK(!free_aim::CameraAimYaw(guest, *layout, engagement, kCamera, 1000));
    engagement.Record(kTargeting, true, 1000);
    std::optional<float> yaw = free_aim::CameraAimYaw(guest, *layout, engagement, kCamera, 1010);
    CHECK(yaw && *yaw == kControllerYaw);

    guest.Store32(kTargeting + 960, 0x40800000);
    guest.Store32(kTargeting + 720, 0x40800000);
    yaw = free_aim::CameraAimYaw(guest, *layout, engagement, kCamera, 1010);
    CHECK(yaw && *yaw == kControllerYaw);

    guest.Store32(kController + layout->controller_yaw, std::bit_cast<uint32_t>(-2.5f));
    yaw = free_aim::CameraAimYaw(guest, *layout, engagement, kCamera, 1020);
    CHECK(yaw && *yaw == -2.5f);

    CHECK(!free_aim::CameraAimYaw(guest, *layout, engagement, kCamera, 1011 + free_aim::kStaleMs));
    engagement.Record(kTargeting, false, 1030);
    CHECK(!free_aim::CameraAimYaw(guest, *layout, engagement, kCamera, 1040));
  }
}

void TestCameraFieldsPerBuild() {
  std::printf("each build reads its own camera flag, state, controller and yaw fields\n");
  CHECK(kLayoutBase.camera_aim_framing != kLayoutTitleUpdate6.camera_aim_framing);
  CHECK(kLayoutBase.camera_state != kLayoutTitleUpdate6.camera_state);
  CHECK(kLayoutBase.camera_controller != kLayoutTitleUpdate6.camera_controller);
  CHECK(kLayoutBase.controller_yaw != kLayoutTitleUpdate6.controller_yaw);
  FakeGuest base_player = PlayerWithCamera(kLayoutBase);
  Engagement engagement;
  engagement.Record(kTargeting, true, 1000);
  CHECK(!free_aim::RaiseCameraAim(base_player, kLayoutTitleUpdate6, engagement, kCamera, 1000));
  CHECK(!free_aim::CameraAimYaw(base_player, kLayoutTitleUpdate6, engagement, kCamera, 1000));
  FakeGuest tu6_player = PlayerWithCamera(kLayoutTitleUpdate6);
  CHECK(!free_aim::RaiseCameraAim(tu6_player, kLayoutBase, engagement, kCamera, 1000));
  CHECK(!free_aim::CameraAimYaw(tu6_player, kLayoutBase, engagement, kCamera, 1000));
  CHECK(free_aim::kAimCameraState == 4);
}

void TestCrashMechanism() {
  std::printf("an unlocked candidate in the forced aim view reaches the unchecked locked read; the hook prevents it\n");
  for (const GuestLayout* layout : kLayouts) {
    FakeGuest guest = PlayerWithCamera(*layout);
    Engagement engagement;
    engagement.Record(kTargeting, true, 1000);
    SetCandidate(guest, *layout, kEnemy);
    CHECK(GetTarget(guest, *layout) == kEnemy);
    CHECK(RunAimView(guest, *layout, engagement, 1000, false).null_read);
    const AimViewPass pass = RunAimView(guest, *layout, engagement, 1000, true);
    CHECK(!pass.target_branch && !pass.null_read);
  }
}

void TestEnemiesEnteringAndLeaving() {
  std::printf("enemies entering and leaving the targeting area never pull the free aim view\n");
  for (const GuestLayout* layout : kLayouts) {
    FakeGuest guest = PlayerWithCamera(*layout);
    Engagement engagement;
    int64_t now = 2000;
    for (int frame = 0; frame < 12; ++frame, now += 16) {
      engagement.Record(kTargeting, true, now);
      SetCandidate(guest, *layout, frame % 3 == 0 ? 0 : kEnemy + uint32_t(frame) * 0x100);
      const AimViewPass pass = RunAimView(guest, *layout, engagement, now, true);
      CHECK(!pass.target_branch && !pass.null_read);
      const std::optional<float> pitch = free_aim::CameraAimPitch(guest, *layout, engagement, kCamera, now);
      CHECK(pitch && *pitch == kControllerPitch);
    }
  }
}

void TestOriginalTargetingIsKept() {
  std::printf("off, released, a real lock, a vehicle, a scope or a scripted target keep the aim view's own target\n");
  for (const GuestLayout* layout : kLayouts) {
    const FakeGuest player = PlayerWithCamera(*layout);
    Engagement engaged;
    engaged.Record(kTargeting, true, 1000);
    Engagement released;
    released.Record(kTargeting, false, 1000);
    {
      FakeGuest guest = player;
      SetLocked(guest, *layout, kEnemy);
      const AimViewPass pass = RunAimView(guest, *layout, released, 1000, true);
      CHECK(pass.target_branch && !pass.null_read);
      CHECK(RunAimView(guest, *layout, engaged, 1000, true).target_branch);
    }
    {
      FakeGuest guest = player;
      SetCandidate(guest, *layout, kEnemy);
      CHECK(RunAimView(guest, *layout, released, 1000, true).target_branch);
      CHECK(RunAimView(guest, *layout, engaged, 1001 + free_aim::kStaleMs, true).target_branch);
    }
    const auto excluded = [&](FakeGuest guest) {
      SetCandidate(guest, *layout, kEnemy);
      CHECK(free_aim::AimViewTarget(guest, *layout, engaged, kCamera, kEnemy, 1000) == kEnemy);
      CHECK(!free_aim::CameraAimPitch(guest, *layout, engaged, kCamera, 1000));
      CHECK(!free_aim::CameraAimYaw(guest, *layout, engaged, kCamera, 1000));
    };
    FakeGuest driving = player;
    driving.Store32(kCharacter + layout->character_vehicle, kVehicle);
    excluded(driving);
    FakeGuest scoped = player;
    scoped.Store8(kController + layout->controller_zoomed, 1);
    excluded(scoped);
    FakeGuest scripted = player;
    scripted.Store32(kTargeting + layout->targeting_forced_target, 0x40400000);
    excluded(scripted);
    CHECK(free_aim::AimViewTarget(player, *layout, engaged, kCamera, 0, 1000) == 0);
  }
}

void TestAimViewKeepsTheControllersPitch() {
  std::printf("the aim view keeps the controller's pitch, so vertical and diagonal aim follow the stick and mouse\n");
  for (const GuestLayout* layout : kLayouts) {
    FakeGuest guest = PlayerWithCamera(*layout);
    Engagement engagement;
    CHECK(!free_aim::CameraAimPitch(guest, *layout, engagement, kCamera, 1000));
    engagement.Record(kTargeting, true, 1000);
    const float steps[][2] = {{0.0f, 0.3f}, {0.0f, -0.6f}, {0.5f, 0.2f}, {-0.7f, -0.25f}};
    int64_t now = 1000;
    for (const auto& step : steps) {
      now += 16;
      engagement.Record(kTargeting, true, now);
      guest.Store32(kController + layout->controller_yaw, std::bit_cast<uint32_t>(step[0]));
      guest.Store32(kController + layout->controller_pitch, std::bit_cast<uint32_t>(step[1]));
      const std::optional<float> yaw = free_aim::CameraAimYaw(guest, *layout, engagement, kCamera, now);
      const std::optional<float> pitch = free_aim::CameraAimPitch(guest, *layout, engagement, kCamera, now);
      CHECK(yaw && *yaw == step[0]);
      CHECK(pitch && *pitch == step[1]);
    }
    guest.Store32(kController + layout->controller_pitch, 0x7FC00000u);
    CHECK(!free_aim::CameraAimPitch(guest, *layout, engagement, kCamera, now));
    engagement.Record(kTargeting, false, now + 16);
    guest.Store32(kController + layout->controller_pitch, std::bit_cast<uint32_t>(kControllerPitch));
    CHECK(!free_aim::CameraAimPitch(guest, *layout, engagement, kCamera, now + 16));
  }
}

void TestNativeReticleOnly() {
  std::printf("the port draws no reticle of its own and leaves the aim ray's point to the game\n");
  const std::string header = check::ReadText(fs::path(CRACKDOWN_SRC_DIR) / "free_aim.h");
  const std::string source = check::ReadText(fs::path(CRACKDOWN_SRC_DIR) / "free_aim.cpp");
  const std::string app = check::ReadText(fs::path(CRACKDOWN_SRC_DIR) / "crackdown_app.h");
  CHECK(header.find("IUISystem") == std::string::npos);
  CHECK(source.find("imgui") == std::string::npos && source.find("AddDialog") == std::string::npos);
  CHECK(app.find("FreeAimReticle") == std::string::npos);
  CHECK(source.find("guest::Store32(base, entity_out, 0)") != std::string::npos);
}

// The camera mode change from the aim view to the normal view: it stores a pitch and a yaw toward the view's target
// point to the controller, with the exit hooks in front of both stores.
void RunModeChangeToNormal(FakeGuest& guest, const GuestLayout& layout, const free_aim::UnlockedView& view,
                           float native_yaw, float native_pitch) {
  const auto pitch = free_aim::ExitAngle(guest, layout, view, kCamera, layout.controller_pitch);
  guest.Store32(kController + layout.controller_pitch, std::bit_cast<uint32_t>(pitch.value_or(native_pitch)));
  const auto yaw = free_aim::ExitAngle(guest, layout, view, kCamera, layout.controller_yaw);
  guest.Store32(kController + layout.controller_yaw, std::bit_cast<uint32_t>(yaw.value_or(native_yaw)));
  guest.Store32(kCamera + layout.camera_state, 0);
}

float Angle(const FakeGuest& guest, uint32_t offset) {
  return std::bit_cast<float>(guest.Load32(kController + offset));
}

void TestReleaseKeepsTheAimedDirection() {
  std::printf("leaving an unlocked aim view keeps the controller's angles, however far the player turned, each time\n");
  for (const GuestLayout* layout : kLayouts) {
    FakeGuest guest = PlayerWithCamera(*layout);
    free_aim::UnlockedView view;
    const float turned[] = {0.0f, 1.6f, 3.1f, -3.1f, 6.2f, -1.57f};
    for (const float yaw : turned) {
      guest.Store32(kCamera + layout->camera_state, free_aim::kAimCameraState);
      view.Hold(kCamera);
      guest.Store32(kController + layout->controller_yaw, std::bit_cast<uint32_t>(yaw));
      guest.Store32(kController + layout->controller_pitch, std::bit_cast<uint32_t>(0.3f));
      RunModeChangeToNormal(guest, *layout, view, yaw + 3.0f, -1.2f);
      view.Drop();
      CHECK(Angle(guest, layout->controller_yaw) == yaw);
      CHECK(Angle(guest, layout->controller_pitch) == 0.3f);
    }
  }
}

void TestNativeExitIsKept() {
  std::printf("a locked, never-held, other-camera or non-aim-view exit keeps the game's re-aim\n");
  for (const GuestLayout* layout : kLayouts) {
    FakeGuest guest = PlayerWithCamera(*layout);
    guest.Store32(kCamera + layout->camera_state, free_aim::kAimCameraState);
    free_aim::UnlockedView view;
    CHECK(!free_aim::ExitAngle(guest, *layout, view, kCamera, layout->controller_yaw));
    view.Hold(kCamera + 0x10000);
    CHECK(!free_aim::ExitAngle(guest, *layout, view, kCamera, layout->controller_yaw));
    view.Hold(kCamera);
    view.Drop();
    RunModeChangeToNormal(guest, *layout, view, 2.0f, -0.9f);
    CHECK(Angle(guest, layout->controller_yaw) == 2.0f);
    CHECK(Angle(guest, layout->controller_pitch) == -0.9f);
    view.Hold(kCamera);
    guest.Store32(kCamera + layout->camera_state, 10);
    CHECK(!free_aim::ExitAngle(guest, *layout, view, kCamera, layout->controller_yaw));
    guest.Store32(kCamera + layout->camera_state, free_aim::kAimCameraState);
    guest.Store32(kController + layout->controller_yaw, 0x7FC00000u);
    CHECK(!free_aim::ExitAngle(guest, *layout, view, kCamera, layout->controller_yaw));
    guest.Store32(kCamera + layout->camera_controller, 0);
    CHECK(!free_aim::ExitAngle(guest, *layout, view, kCamera, layout->controller_yaw));
  }
}

void TestOffLeavesTheHooksInert() {
  std::printf("with Free Aim off the host hooks never touch the camera or the controller\n");
  const std::string source = check::ReadText(fs::path(CRACKDOWN_SRC_DIR) / "free_aim.cpp");
  const size_t lock = source.find("void crackdown_free_aim_camera_lock");
  const size_t yaw = source.find("void crackdown_free_aim_camera_yaw");
  const size_t pitch = source.find("void crackdown_free_aim_camera_pitch");
  const size_t target = source.find("void crackdown_free_aim_view_target");
  CHECK(lock != std::string::npos && yaw != std::string::npos && pitch != std::string::npos &&
        target != std::string::npos);
  CHECK(source.find("base && Enabled()", lock) < yaw);
  CHECK(source.find("!base || !Enabled()", yaw) < pitch);
  CHECK(source.find("!base || !Enabled()", pitch) < target);
  const size_t exit_pitch = source.find("void crackdown_free_aim_exit_pitch");
  const size_t exit_yaw = source.find("void crackdown_free_aim_exit_yaw");
  CHECK(exit_pitch != std::string::npos && exit_yaw != std::string::npos);
  CHECK(source.find("!base || !Enabled()", target) < exit_pitch);
  CHECK(source.find("!base || !Enabled()", exit_pitch) < exit_yaw);
  CHECK(source.find("!base || !Enabled()", exit_yaw) != std::string::npos);
}

struct Row {
  std::string kind, name;
  uint32_t tu0 = 0, tu6 = 0, tu0_size = 0, tu6_size = 0, tu0_word = 0, tu6_word = 0;
};

uint32_t HexOr0(const std::string& text) {
  return text.empty() ? 0 : uint32_t(std::stoul(text, nullptr, 16));
}

std::vector<Row> AddressMap() {
  std::vector<Row> rows;
  std::istringstream in(check::ReadText(fs::path(CRACKDOWN_SRC_DIR) / ".." / "config" / "tu6" / "address-map.csv"));
  std::string line;
  std::getline(in, line);
  while (std::getline(in, line)) {
    std::vector<std::string> fields;
    std::stringstream cells(line);
    std::string cell;
    while (fields.size() < 8 && std::getline(cells, cell, ',')) {
      fields.push_back(cell);
    }
    if (fields.size() < 8) {
      continue;
    }
    Row row{fields[0], fields[1], 0, 0, 0, 0, 0, 0};
    if (row.kind != "layout") {
      row.tu0 = HexOr0(fields[2]);
      row.tu6 = HexOr0(fields[3]);
      row.tu0_word = HexOr0(fields[4]);
      row.tu6_word = HexOr0(fields[5]);
    }
    row.tu0_size = fields[6].empty() ? 0 : uint32_t(std::stoul(fields[6]));
    row.tu6_size = fields[7].empty() ? 0 : uint32_t(std::stoul(fields[7]));
    rows.push_back(row);
  }
  return rows;
}

void TestNoOverlapWithExistingPatches() {
  std::printf("the free aim functions hold no other hook or patch site in either build\n");
  const std::vector<Row> rows = AddressMap();
  const std::vector<std::string> mine = {"targeting input", "target lock", "find best target", "aim ray"};
  size_t found = 0;
  for (const Row& own : rows) {
    if (own.kind != "fn" || std::find(mine.begin(), mine.end(), own.name) == mine.end()) {
      continue;
    }
    ++found;
    CHECK(own.tu0 && own.tu6 && own.tu0_size && own.tu6_size);
    for (const Row& other : rows) {
      if (&other == &own || other.kind == "layout") {
        continue;
      }
      CHECK(!(other.tu0 >= own.tu0 && other.tu0 < own.tu0 + own.tu0_size));
      CHECK(!(other.tu6 >= own.tu6 && other.tu6 < own.tu6 + own.tu6_size));
      if (other.kind == "fn" && other.tu0_size) {
        CHECK(!(own.tu0 >= other.tu0 && own.tu0 < other.tu0 + other.tu0_size));
      }
      if (other.kind == "fn" && other.tu6_size) {
        CHECK(!(own.tu6 >= other.tu6 && own.tu6 < other.tu6 + other.tu6_size));
      }
    }
  }
  CHECK(found == mine.size());
}

void TestCameraSitesInTheRecord() {
  std::printf("the camera hook sites sit inside their camera functions and touch no other hook, in both builds\n");
  const std::vector<Row> rows = AddressMap();
  const std::vector<std::string> sites = {"crackdown_free_aim_camera_lock", "crackdown_free_aim_camera_yaw",
                                          "crackdown_free_aim_view_target", "crackdown_free_aim_camera_pitch",
                                          "crackdown_free_aim_exit_pitch",  "crackdown_free_aim_exit_yaw"};
  const std::vector<std::string> scans = {"camera aim flag", "camera aim yaw",     "camera aim yaw",
                                          "camera aim yaw",  "camera mode change", "camera mode change"};
  const auto without_cr = [](const fs::path& path) {
    std::string text = check::ReadText(path);
    text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
    return text;
  };
  const std::string base_overrides = without_cr(fs::path(CRACKDOWN_SRC_DIR) / ".." / "config" / "overrides.toml");
  const std::string tu6_overrides = without_cr(fs::path(CRACKDOWN_SRC_DIR) / ".." / "config" / "tu6" / "overrides.toml");
  for (size_t i = 0; i < sites.size(); ++i) {
    const Row* site = nullptr;
    const Row* scan = nullptr;
    for (const Row& row : rows) {
      if (row.kind == "site" && row.name == sites[i]) {
        site = &row;
      }
      if (row.kind == "scan" && row.name == scans[i]) {
        scan = &row;
      }
    }
    CHECK(site && scan);
    if (!site || !scan) {
      continue;
    }
    CHECK(site->tu0 >= scan->tu0 && site->tu0 < scan->tu0 + scan->tu0_size);
    CHECK(site->tu6 >= scan->tu6 && site->tu6 < scan->tu6 + scan->tu6_size);
    CHECK(site->tu0_word != 0 && site->tu6_word != 0);
    char text[128];
    std::snprintf(text, sizeof(text), "address = 0x%08X\nname = \"%s\"", site->tu0, sites[i].c_str());
    CHECK(base_overrides.find(text) != std::string::npos);
    std::snprintf(text, sizeof(text), "address = 0x%08X\nname = \"%s\"", site->tu6, sites[i].c_str());
    CHECK(tu6_overrides.find(text) != std::string::npos);
    for (const Row& other : rows) {
      if (&other == site || other.kind == "layout") {
        continue;
      }
      if (other.kind == "site") {
        CHECK(other.tu0 != site->tu0 && other.tu6 != site->tu6);
      }
      if (other.kind == "fn" && other.tu0_size) {
        CHECK(!(site->tu0 >= other.tu0 && site->tu0 < other.tu0 + other.tu0_size));
      }
      if (other.kind == "fn" && other.tu6_size) {
        CHECK(!(site->tu6 >= other.tu6 && site->tu6 < other.tu6 + other.tu6_size));
      }
    }
  }
}

std::vector<uint8_t> LoadFile(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

void TestFingerprints() {
  std::printf("each build's free aim hooks have their own fingerprint, exact in that build's image\n");
  const std::vector<ppc::LocatorDescriptor> inventory = ppc::ProductionLocatorInventory();
  const fs::path repo = test_isolation::RepoRootFromSrcDir();
  const std::map<std::string, fs::path> images = {{"Base", repo / "out" / "tu6" / "tu0_image.bin"},
                                                  {"Title Update 6", repo / "out" / "tu6" / "default_image.bin"}};
  for (const auto& [build, path] : images) {
    std::vector<const ppc::LocatorDescriptor*> sites;
    for (const ppc::LocatorDescriptor& site : inventory) {
      if (site.feature == "Free aim" && site.build == build) {
        CHECK(site.pattern.size() == 8);
        sites.push_back(&site);
      }
    }
    CHECK(sites.size() == 7);
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) {
      std::printf("skip: %s image not present under out/tu6\n", build.c_str());
      continue;
    }
    const std::vector<uint8_t> image = LoadFile(path);
    const ppc::ScanRange range{0x82000000u, image.data(), image.size(), true};
    for (const ppc::LocatorDescriptor* site : sites) {
      const ppc::SiteMatch match = ppc::ScanSite(range, *site, {});
      CHECK(match.status == ppc::SiteStatus::kExact);
      CHECK(match.match_count == 1);
      CHECK(!match.candidate_addresses.empty() && match.candidate_addresses[0] == site->guest_address);
    }
    const bool base_image = build == "Base";
    for (const Row& row : AddressMap()) {
      const uint32_t address = base_image ? row.tu0 : row.tu6;
      if (row.kind != "site" || row.name.rfind("crackdown_free_aim_", 0) != 0) {
        continue;
      }
      const size_t offset = address - 0x82000000u;
      CHECK(offset + 4 <= image.size());
      const uint32_t word = uint32_t(image[offset]) << 24 | uint32_t(image[offset + 1]) << 16 |
                            uint32_t(image[offset + 2]) << 8 | image[offset + 3];
      CHECK(word == (base_image ? row.tu0_word : row.tu6_word));
    }
  }
}

uint32_t WordAt(const std::vector<uint8_t>& image, uint32_t address) {
  const size_t offset = address - 0x82000000u;
  if (offset + 4 > image.size()) {
    return 0;
  }
  return uint32_t(image[offset]) << 24 | uint32_t(image[offset + 1]) << 16 | uint32_t(image[offset + 2]) << 8 |
         image[offset + 3];
}

void TestHookRegistersInTheImages() {
  std::printf("each build's image holds the registers and fields the camera hooks and the targeting model assume\n");
  const fs::path repo = test_isolation::RepoRootFromSrcDir();
  const std::vector<Row> rows = AddressMap();
  const auto find = [&](const std::string& kind, const std::string& name) {
    for (const Row& row : rows) {
      if (row.kind == kind && row.name == name) {
        return row;
      }
    }
    CHECK(false);
    return Row{};
  };
  for (const bool base_build : {true, false}) {
    const GuestLayout& layout = base_build ? kLayoutBase : kLayoutTitleUpdate6;
    const fs::path path = repo / "out" / "tu6" / (base_build ? "tu0_image.bin" : "default_image.bin");
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) {
      std::printf("skip: %s not present under out/tu6\n", path.filename().string().c_str());
      continue;
    }
    const std::vector<uint8_t> image = LoadFile(path);
    const auto at = [&](const Row& row) { return base_build ? row.tu0 : row.tu6; };
    const uint32_t lwz_r11_r31 = 0x817F0000u;
    const uint32_t lwz_r3_r31 = 0x807F0000u;

    const uint32_t target = at(find("site", "crackdown_free_aim_view_target"));
    CHECK(WordAt(image, target - 4) == 0x4E800421u);
    CHECK(WordAt(image, target + 8) == 0x2B030000u);

    const uint32_t pitch = at(find("site", "crackdown_free_aim_camera_pitch"));
    CHECK(WordAt(image, pitch - 4) == (lwz_r11_r31 | layout.camera_controller));
    CHECK(WordAt(image, pitch + 8) == (0xD1AB0000u | layout.controller_pitch));

    const uint32_t yaw = at(find("site", "crackdown_free_aim_camera_yaw"));
    CHECK(WordAt(image, yaw) == (lwz_r3_r31 | layout.camera_controller));

    const uint32_t exit_pitch = at(find("site", "crackdown_free_aim_exit_pitch"));
    CHECK(WordAt(image, exit_pitch) == (0xD00B0000u | layout.controller_pitch));
    const uint32_t exit_yaw = at(find("site", "crackdown_free_aim_exit_yaw"));
    CHECK(WordAt(image, exit_yaw - 12) == (lwz_r3_r31 | layout.camera_controller));

    const uint32_t get_target = at(find("scan", "targeting get target"));
    CHECK(WordAt(image, get_target) == (0x39430000u | (layout.targeting_locked - kHandleLink)));
    CHECK(WordAt(image, get_target + 4) == (0x816A0000u | kHandleLink));
    const uint32_t candidate = WordAt(image, get_target + 32);
    CHECK(candidate == (0x39630000u | (layout.targeting_locked - kHandleLink + kCandidateFromLocked)));

    const uint32_t locked_point = at(find("scan", "targeting locked aim point"));
    CHECK(WordAt(image, locked_point + 28) == (lwz_r11_r31 | layout.targeting_locked));
  }
}

}  // namespace

int main() {
  TestDefaultOff();
  TestStandsDownInCoop();
  TestSettingPersists();
  TestEngagesOnlyForTheOnFootPlayerHoldingAim();
  TestBuildsReadTheirOwnFields();
  TestLockAndAcquisitionFollowTheEngagement();
  TestTransitions();
  TestCameraAimViewFollowsTheEngagement();
  TestCameraAimViewExclusions();
  TestInterruptedTransitions();
  TestAimViewKeepsTheControllersOwnYaw();
  TestCameraFieldsPerBuild();
  TestCrashMechanism();
  TestEnemiesEnteringAndLeaving();
  TestOriginalTargetingIsKept();
  TestAimViewKeepsTheControllersPitch();
  TestNativeReticleOnly();
  TestReleaseKeepsTheAimedDirection();
  TestNativeExitIsKept();
  TestOffLeavesTheHooksInert();
  TestNoOverlapWithExistingPatches();
  TestCameraSitesInTheRecord();
  TestFingerprints();
  TestHookRegistersInTheImages();
  return check::Finish("free_aim_tests");
}

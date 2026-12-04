// Getting Busy Bonus Pack: the choice lives in the Free-For-All header's license mask, and nothing else changes.

#include <cstring>
#include <map>
#include <string>

#include "check.h"
#include "content_state.h"
#include "getting_busy.h"
#include "sha256.h"
#include "startup_selection.h"
#include "stfs_builder.h"
#include "title_memory.h"

namespace fs = std::filesystem;
using namespace stfs_test;
using namespace crackdown;
using content::DlcPack;
using content::GettingBusyRequirement;

namespace {

constexpr size_t kHeaderBytes = 0x148;
constexpr size_t kNameOffset = 264;
constexpr size_t kNameBytes = 42;
constexpr char kCapabilities[] = "3\r\n";

Bytes Xexp() {
  Bytes data = Pattern(6000, 1);
  std::memcpy(data.data(), "XEX2", 4);
  PutBe32(data, 0x14, 1);
  PutBe32(data, 0x18, 0x000005FF);
  PutBe32(data, 0x1C, 0x100);
  PutBe32(data, 0x100, 0x2394);
  PutBe32(data, 0x104, 0x601);
  PutBe32(data, 0x108, 0x001);
  return data;
}

TitleUpdateDescriptor Update() {
  const Bytes xexp = Xexp();
  Sha256 hash;
  hash.Update(xexp.data(), xexp.size());
  return {xexp.size(), hash.Finish(), 0x601, 0x001};
}

Bytes UpdatePackage() {
  BuildOptions options;
  options.content_type = content::kTitleUpdateContentType;
  options.media_id = content::kMediaId;
  return BuildPackage({File("Default.xexp", -1, Xexp()), Dir("Local", -1), Dir("en-US", 1),
                       File("GameStrings_DLC.str", 2, Pattern(500, 3))},
                      options);
}

Bytes FreeForAllPackage(const char* capabilities = kCapabilities) {
  BuildOptions options;
  options.display_name = u"Free-For-All Pack";
  options.license_bits = 1;
  options.first_license_unrestricted = true;
  std::vector<Item> items = {File("Digest2.txt", -1, Pattern(100, 1)), File("Agents.txt", -1, Pattern(100, 2))};
  if (capabilities) {
    items.push_back(File("Capabilities.txt", -1, Bytes(capabilities, capabilities + std::strlen(capabilities))));
  }
  return BuildPackage(items, options);
}

Bytes FourPlayPackage() {
  BuildOptions options;
  options.display_name = u"Four-Play Pack";
  options.license_bits = 1;
  options.first_license_unrestricted = true;
  return BuildPackage({File("Agents.txt", -1, Pattern(228, 1)), File("Capabilities.txt", -1, Bytes{'1'}),
                       File("Digest.txt", -1, Pattern(582, 3)), File("FullCity_DLCAgents.dff", -1, Pattern(10396, 4)),
                       Dir("Streaming", -1), Dir("XUIFrontEnd", -1),
                       File("FullCity_DLCAgents.resblock", 4, Pattern(30000, 5)), File("Scene.xzp", 5, Pattern(9000, 6))},
                      options);
}

// Every regular file under a folder, by relative path.
std::map<std::string, Bytes> Tree(const fs::path& root) {
  std::map<std::string, Bytes> out;
  std::error_code ec;
  for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
    if (it->is_regular_file()) {
      out[fs::relative(it->path(), root).generic_string()] = ReadBytes(it->path());
    }
  }
  return out;
}

struct Env {
  Env() { fs::create_directories(user); }
  fs::path Write(const Bytes& bytes) const {
    const fs::path file = dir.path() / "package.bin";
    WriteBytes(file, bytes);
    return file;
  }
  bool InstallUpdate() const { return InstallTitleUpdate(Write(UpdatePackage()), user, {}, Update()).ok(); }
  bool InstallPack(const Bytes& bytes, DlcInfo* info = nullptr) const {
    return InstallDlc(Write(bytes), user, true, {}, info).ok();
  }
  ContentSnapshot Read(const DlcLicensePolicy& policy = {}) const { return ReadContentSnapshot(user, true, Update(), policy); }
  fs::path Header(const std::string& id) const { return DlcHeaderPath(user, id); }
  uint32_t Mask(DlcPack pack) const {
    for (const DlcInfo& info : ListInstalledDlc(user)) {
      if (info.pack == pack) {
        return info.license_mask;
      }
    }
    return 0xFFFFFFFFu;
  }
  void WriteSettings(const std::string& text) const { check::WriteText(user / "settings.toml", text); }

  check::TempDir dir;
  fs::path user = dir.path() / "user_data";
};

// Stands in for the player's own data: nothing here may change.
void WriteSaves(const Env& env) {
  const fs::path title = DlcFolder(env.user).parent_path();
  WriteBytes(title / "00000001" / "profile.bin", Pattern(900, 21));
  WriteBytes(title / "00000001" / "Campaign.sav", Pattern(4000, 22));
  WriteBytes(env.user / "shader_cache" / "a.bin", Pattern(300, 23));
}

void TestParseCapabilities() {
  std::printf("Capabilities.txt is a number; anything else reads as none\n");
  CHECK(ParseCapabilities("3\r\n") == 3);
  CHECK(ParseCapabilities("  1") == 1);
  CHECK(ParseCapabilities("2") == 2);
  CHECK(ParseCapabilities("") == 0);
  CHECK(ParseCapabilities("abc") == 0);
  CHECK(ParseCapabilities("99999999999") == 0);
}

void TestRequirements() {
  std::printf("Getting Busy needs Title Update 6, then a verified Free-For-All Pack that carries it\n");
  content::ContentState state;
  CHECK(content::CheckGettingBusy(state) == GettingBusyRequirement::kTitleUpdate);
  state.title_update_usable = true;
  CHECK(content::CheckGettingBusy(state) == GettingBusyRequirement::kFreeForAll);
  state.free_for_all_installed = true;
  CHECK(content::CheckGettingBusy(state) == GettingBusyRequirement::kUnverified);
  state.free_for_all_carries_getting_busy = true;
  CHECK(content::CheckGettingBusy(state) == GettingBusyRequirement::kMet);
  state.title_update_usable = false;
  CHECK(content::CheckGettingBusy(state) == GettingBusyRequirement::kTitleUpdate);

  Env env;
  CHECK(env.InstallUpdate());
  CHECK(content::CheckGettingBusy(env.Read().State()) == GettingBusyRequirement::kFreeForAll);
  CHECK(env.InstallPack(FourPlayPackage()));
  CHECK(content::CheckGettingBusy(env.Read().State()) == GettingBusyRequirement::kFreeForAll);
  CHECK(env.InstallPack(FreeForAllPackage()));
  CHECK(content::CheckGettingBusy(env.Read().State()) == GettingBusyRequirement::kMet);
}

void TestPackWithoutCapabilityIsUnverified() {
  std::printf("a Free-For-All Pack without the capability cannot be switched and is never rewritten\n");
  Env env;
  CHECK(env.InstallUpdate());
  DlcInfo info;
  CHECK(env.InstallPack(FreeForAllPackage(nullptr), &info));
  CHECK(content::CheckGettingBusy(env.Read().State()) == GettingBusyRequirement::kUnverified);
  const Bytes header = ReadBytes(env.Header(info.content_id));
  CHECK(RepairDlcLicenseMasks(env.user, {false}) == 0);
  CHECK(RepairDlcLicenseMasks(env.user, {true}) == 0);
  CHECK(ReadBytes(env.Header(info.content_id)) == header);

  Env odd;
  CHECK(odd.InstallUpdate());
  CHECK(odd.InstallPack(FreeForAllPackage("1\r\n"), &info));
  CHECK(content::CheckGettingBusy(odd.Read().State()) == GettingBusyRequirement::kUnverified);
}

void TestOffAndOn() {
  std::printf("Off clears bit 0 of the Free-For-All header mask, On sets it, and only those 4 bytes move\n");
  Env env;
  CHECK(env.InstallUpdate());
  DlcInfo ffa;
  DlcInfo four_play;
  CHECK(env.InstallPack(FourPlayPackage(), &four_play));
  CHECK(env.InstallPack(FreeForAllPackage(), &ffa));
  WriteSaves(env);

  const Bytes original = ReadBytes(env.Header(ffa.content_id));
  CHECK(original.size() == kHeaderBytes + 4 && original[kHeaderBytes] == 1);
  const Bytes four_play_header = ReadBytes(env.Header(four_play.content_id));
  const std::map<std::string, Bytes> before = Tree(env.user);

  CHECK(env.Read({false}).dlc.size() == 2);
  const Bytes off = ReadBytes(env.Header(ffa.content_id));
  CHECK(off.size() == kHeaderBytes);
  CHECK(off == Bytes(original.begin(), original.begin() + kHeaderBytes));
  CHECK(env.Mask(DlcPack::kFreeForAll) == 0);
  CHECK(env.Mask(DlcPack::kFourPlay) == 1);
  CHECK(ReadBytes(env.Header(four_play.content_id)) == four_play_header);

  const ContentSnapshot off_snapshot = env.Read({false});
  CHECK(ReadBytes(env.Header(ffa.content_id)) == off);
  CHECK(content::CheckGettingBusy(off_snapshot.State()) == GettingBusyRequirement::kMet);

  env.Read({true});
  CHECK(ReadBytes(env.Header(ffa.content_id)) == original);
  CHECK(env.Mask(DlcPack::kFreeForAll) == 1);
  CHECK(!fs::exists(fs::path(env.Header(ffa.content_id)) += ".tmp"));
  CHECK(Tree(env.user) == before);
}

void TestEveryOtherMaskBitIsKept() {
  std::printf("the other license bits survive a switch\n");
  Env env;
  CHECK(env.InstallUpdate());
  DlcInfo ffa;
  CHECK(env.InstallPack(FreeForAllPackage(), &ffa));
  Bytes header = ReadBytes(env.Header(ffa.content_id));
  header[kHeaderBytes] = 0x05;
  WriteBytes(env.Header(ffa.content_id), header);

  CHECK(RepairDlcLicenseMasks(env.user, {false}) == 1);
  CHECK(env.Mask(DlcPack::kFreeForAll) == 4);
  CHECK(RepairDlcLicenseMasks(env.user, {true}) == 1);
  CHECK(env.Mask(DlcPack::kFreeForAll) == 5);
  CHECK(RepairDlcLicenseMasks(env.user, {true}) == 0);
}

void TestInstalledNameLength() {
  std::printf("an install whose folder and header names carry the 42-character ID is switched too\n");
  Env env;
  CHECK(env.InstallUpdate());
  DlcInfo ffa;
  CHECK(env.InstallPack(FreeForAllPackage(), &ffa));
  const std::string long_id = ffa.content_id + "4D";
  fs::rename(DlcFolder(env.user) / ffa.content_id, DlcFolder(env.user) / long_id);
  fs::rename(env.Header(ffa.content_id), env.Header(long_id));
  Bytes header = ReadBytes(env.Header(long_id));
  std::fill(header.begin() + kNameOffset, header.begin() + kNameOffset + kNameBytes, uint8_t(0));
  std::memcpy(&header[kNameOffset], long_id.data(), long_id.size());
  WriteBytes(env.Header(long_id), header);
  const Bytes files = ReadBytes(DlcFolder(env.user) / long_id / "Digest2.txt");

  CHECK(content::CheckGettingBusy(env.Read({false}).State()) == GettingBusyRequirement::kMet);
  CHECK(ReadBytes(env.Header(long_id)).size() == kHeaderBytes);
  CHECK(env.Mask(DlcPack::kFreeForAll) == 0);
  env.Read({true});
  CHECK(ReadBytes(env.Header(long_id)).size() == kHeaderBytes + 4 && env.Mask(DlcPack::kFreeForAll) == 1);
  CHECK(ReadBytes(DlcFolder(env.user) / long_id / "Digest2.txt") == files);
}

void TestUnverifiedHeaderIsLeftAlone() {
  std::printf("a missing or foreign header is never created or rewritten\n");
  Env env;
  CHECK(env.InstallUpdate());
  DlcInfo ffa;
  CHECK(env.InstallPack(FreeForAllPackage(), &ffa));

  Bytes header = ReadBytes(env.Header(ffa.content_id));
  Bytes foreign = header;
  foreign[7] ^= 0x01;
  WriteBytes(env.Header(ffa.content_id), foreign);
  CHECK(RepairDlcLicenseMasks(env.user, {false}) == 0);
  CHECK(ReadBytes(env.Header(ffa.content_id)) == foreign);
  CHECK(content::CheckGettingBusy(env.Read({false}).State()) != GettingBusyRequirement::kMet);

  fs::remove(env.Header(ffa.content_id));
  CHECK(RepairDlcLicenseMasks(env.user, {false}) == 0);
  CHECK(!fs::exists(env.Header(ffa.content_id)));
}

void TestNothingInstalled() {
  std::printf("with no pack installed the switch writes nothing\n");
  Env env;
  CHECK(RepairDlcLicenseMasks(env.user, {false}) == 0);
  CHECK(Tree(env.user).empty());
  CHECK(content::CheckGettingBusy(env.Read({false}).State()) == GettingBusyRequirement::kTitleUpdate);
}

void TestSavedChoice() {
  std::printf("the saved choice is read from the player's settings and a damaged one never turns it off\n");
  Env env;
  const fs::path file = env.user / "settings.toml";
  CHECK(ReadSavedGettingBusy(file));
  env.WriteSettings("crackdown_getting_busy_enabled = false\n");
  CHECK(!ReadSavedGettingBusy(file));
  env.WriteSettings("crackdown_getting_busy_enabled = true\n");
  CHECK(ReadSavedGettingBusy(file));
  env.WriteSettings("crackdown_getting_busy_enabled=\"false\"\r\nother = 1\r\n");
  CHECK(!ReadSavedGettingBusy(file));
  env.WriteSettings("  crackdown_getting_busy_enabled =\tfalse  \n");
  CHECK(!ReadSavedGettingBusy(file));
  env.WriteSettings("# crackdown_getting_busy_enabled = false\n");
  CHECK(ReadSavedGettingBusy(file));
  env.WriteSettings("crackdown_getting_busy_enabled = false\ncrackdown_getting_busy_enabled = true\n");
  CHECK(ReadSavedGettingBusy(file));
  env.WriteSettings("crackdown_getting_busy_enabled = maybe\n");
  CHECK(ReadSavedGettingBusy(file));
  env.WriteSettings("crackdown_getting_busy_enabled_other = false\n");
  CHECK(ReadSavedGettingBusy(file));
  env.WriteSettings(std::string(2 * 1024 * 1024, 'x'));
  CHECK(ReadSavedGettingBusy(file));
  fs::remove(file);
  CHECK(ReadSavedGettingBusy(file));
  CHECK(PlayerSettingsPath(env.user) == file);
}

StartupSelection Start(const Env& env, std::optional<bool> getting_busy = std::nullopt) {
  return SelectStartup({env.dir.path(), {}}, true, {}, Update(), {}, getting_busy);
}

void TestStartupAppliesTheChoice() {
  std::printf("a start brings the header to the saved choice, so a changed choice takes effect on the next launch\n");
  Env env;
  CHECK(env.InstallUpdate());
  DlcInfo ffa;
  CHECK(env.InstallPack(FreeForAllPackage(), &ffa));
  WriteSaves(env);
  const std::map<std::string, Bytes> saves = [&] {
    std::map<std::string, Bytes> out;
    for (const auto& [name, bytes] : Tree(env.user)) {
      if (name.find(".header") == std::string::npos) {
        out[name] = bytes;
      }
    }
    return out;
  }();

  CHECK(Start(env).content.title_update_usable && env.Mask(DlcPack::kFreeForAll) == 1);

  env.WriteSettings("crackdown_getting_busy_enabled = false\n");
  StartupSelection start = Start(env);
  CHECK(start.build == content::GuestBuild::kTitleUpdate6 && !content::UnsafeContent(start.content));
  CHECK(env.Mask(DlcPack::kFreeForAll) == 0);

  env.WriteSettings("crackdown_getting_busy_enabled = true\n");
  Start(env);
  CHECK(env.Mask(DlcPack::kFreeForAll) == 1);

  Start(env, false);
  CHECK(env.Mask(DlcPack::kFreeForAll) == 0);
  Start(env, true);
  CHECK(env.Mask(DlcPack::kFreeForAll) == 1);

  env.WriteSettings("crackdown_getting_busy_enabled = false\n");
  Start(env, true);
  CHECK(env.Mask(DlcPack::kFreeForAll) == 1);

  std::map<std::string, Bytes> after;
  for (const auto& [name, bytes] : Tree(env.user)) {
    if (name.find(".header") == std::string::npos && name != "settings.toml") {
      after[name] = bytes;
    }
  }
  CHECK(after == saves);
}

void TestFourPlayIsUnaffected() {
  std::printf("Four-Play and the base game are the same with Getting Busy on or off\n");
  Env env;
  DlcInfo four_play;
  CHECK(env.InstallPack(FourPlayPackage(), &four_play));
  const std::map<std::string, Bytes> before = Tree(env.user);
  env.WriteSettings("crackdown_getting_busy_enabled = false\n");
  const StartupSelection start = Start(env);
  CHECK(start.build == content::GuestBuild::kBase);
  std::map<std::string, Bytes> after = Tree(env.user);
  after.erase("settings.toml");
  CHECK(after == before);
}

bool Contains(const std::vector<std::string>& lines, const std::string& text) {
  for (const std::string& line : lines) {
    if (line.find(text) != std::string::npos) {
      return true;
    }
  }
  return false;
}

void TestSessionLogNamesIdentityAndEffectiveState() {
  std::printf("the session log names each pack by its content ID and the effective Getting Busy state\n");
  Env env;
  CHECK(env.InstallUpdate());
  DlcInfo four_play;
  DlcInfo ffa;
  CHECK(env.InstallPack(FourPlayPackage(), &four_play));
  CHECK(env.InstallPack(FreeForAllPackage(), &ffa));
  const content::GuestBuild tu6 = content::GuestBuild::kTitleUpdate6;

  std::vector<std::string> lines = DescribeInstalledContent(ListInstalledDlc(env.user), tu6, true);
  CHECK(lines.size() == 3);
  CHECK(Contains(lines, "Content: Four-Play Pack " + four_play.content_id + " verified license=1 capabilities=1"));
  CHECK(Contains(lines, "Content: Free-For-All Pack " + ffa.content_id + " verified license=1 capabilities=3"));
  CHECK(lines.back() == "Getting Busy: setting=on effective=on");

  env.Read({false});
  lines = DescribeInstalledContent(ListInstalledDlc(env.user), tu6, false);
  CHECK(Contains(lines, "Content: Free-For-All Pack " + ffa.content_id + " verified license=0 capabilities=3"));
  CHECK(lines.back() == "Getting Busy: setting=off effective=off (Free-For-All license bit 0 is clear)");

  env.Read({true});
  lines = DescribeInstalledContent(ListInstalledDlc(env.user), content::GuestBuild::kBase, true);
  CHECK(lines.back() == "Getting Busy: setting=on effective=off (the guest is not Title Update 6)");
}

void TestSessionLogReasonsWithoutTheContent() {
  std::printf("the session log says why Getting Busy is off when its content is missing\n");
  Env env;
  const content::GuestBuild tu6 = content::GuestBuild::kTitleUpdate6;
  CHECK(DescribeInstalledContent(ListInstalledDlc(env.user), tu6, true) ==
        std::vector<std::string>{"Getting Busy: setting=on effective=off (no verified Free-For-All Pack)"});

  CHECK(env.InstallUpdate());
  DlcInfo ffa;
  CHECK(env.InstallPack(FreeForAllPackage(nullptr), &ffa));
  std::vector<std::string> lines = DescribeInstalledContent(ListInstalledDlc(env.user), tu6, true);
  CHECK(lines.back() == "Getting Busy: setting=on effective=off (Free-For-All Capabilities.txt lacks it)");

  Bytes header = ReadBytes(env.Header(ffa.content_id));
  header[7] ^= 0x01;
  WriteBytes(env.Header(ffa.content_id), header);
  lines = DescribeInstalledContent(ListInstalledDlc(env.user), tu6, true);
  CHECK(lines.size() == 2);
  CHECK(Contains(lines, ffa.content_id + " unverified"));
  CHECK(lines.back() == "Getting Busy: setting=on effective=off (no verified Free-For-All Pack)");
}

void TestTitleMemoryCap() {
  std::printf("the title memory cap is removed and described for the log\n");
  CHECK(kTitleMemoryCapMb == 0);
  CHECK(DescribeTitleMemoryCap(0) == "unlimited");
  CHECK(DescribeTitleMemoryCap(480) == "480 MiB");
}

void TestSourcesUseTheSharedPlumbing() {
  std::printf("the setting is registered as a restart-bound game setting\n");
  const fs::path src = fs::path(CRACKDOWN_SRC_DIR);
  CHECK(check::ReadText(src / "settings.h").find("getting_busy_enabled") != std::string::npos);
  CHECK(check::ReadText(src / "setting_access.cpp").find("crackdown_getting_busy_enabled") != std::string::npos);
  CHECK(check::ReadText(src / "settings.cpp").find("kGettingBusySetting") != std::string::npos);
  CHECK(check::ReadText(src / "crackdown_app.h").find("getting_busy") != std::string::npos);
}

}  // namespace

int main() {
  TestParseCapabilities();
  TestRequirements();
  TestPackWithoutCapabilityIsUnverified();
  TestOffAndOn();
  TestEveryOtherMaskBitIsKept();
  TestInstalledNameLength();
  TestUnverifiedHeaderIsLeftAlone();
  TestNothingInstalled();
  TestSavedChoice();
  TestStartupAppliesTheChoice();
  TestFourPlayIsUnaffected();
  TestSessionLogNamesIdentityAndEffectiveState();
  TestSessionLogReasonsWithoutTheContent();
  TestTitleMemoryCap();
  TestSourcesUseTheSharedPlumbing();
  return check::Finish("getting_busy_tests");
}

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include "check.h"
#include "launcher_l10n.h"
#include "online/content_match.h"
#include "online/protocol.h"
#include "online_content.h"
#include "online_refusal_text.h"

using namespace crackdown;
using content::DlcPack;
using content::GuestBuild;
using online::ContentVerdict;

namespace crackdown {
std::vector<std::string> g_notices;
void ShowNotice(const std::string& text) { g_notices.push_back(text); }
std::filesystem::path BundledFontFolder() { return {}; }
}  // namespace crackdown

namespace {

DlcInfo Pack(DlcPack pack, bool verified, uint32_t capabilities = 0) {
  DlcInfo info;
  info.pack = pack;
  info.verified = verified;
  info.capabilities = capabilities;
  return info;
}

struct Setup {
  const char* name;
  std::vector<DlcInfo> installed;
  bool getting_busy;
};

// FFA ships Capabilities.txt 3, which selects the Getting Busy capability, and Four-Play 1.
std::vector<Setup> Setups() {
  const DlcInfo ffa = Pack(DlcPack::kFreeForAll, true, 3);
  const DlcInfo four = Pack(DlcPack::kFourPlay, true, 1);
  return {{"none", {}, true},
          {"Four-Play", {four}, true},
          {"FFA, Getting Busy on", {ffa}, true},
          {"FFA, Getting Busy off", {ffa}, false},
          {"Four-Play + FFA, Getting Busy on", {four, ffa}, true},
          {"Four-Play + FFA, Getting Busy off", {four, ffa}, false}};
}

const char* Describe(ContentVerdict verdict) {
  switch (verdict) {
    case ContentVerdict::kCompatible: return "joins";
    case ContentVerdict::kJoinerLacks: return "content_missing";
    case ContentVerdict::kHostLacks: return "content_mismatch";
    case ContentVerdict::kGettingBusyOnly: return "getting_busy_mismatch";
    case ContentVerdict::kHostUnstated: return "content_unknown";
    case ContentVerdict::kUnverified: return "content_unverified";
  }
  return "?";
}

// Printed with --matrix: every host and joiner combination of the known packs.
void TestMatrix(bool print) {
  for (const GuestBuild build : {GuestBuild::kBase, GuestBuild::kTitleUpdate6}) {
    if (print) std::printf("guest %s\n", build == GuestBuild::kBase ? "base" : "tu6");
    for (const Setup& host : Setups()) {
      for (const Setup& joiner : Setups()) {
        const uint32_t host_mask = OnlineContentMask(host.installed, build, host.getting_busy);
        const uint32_t joiner_mask = OnlineContentMask(joiner.installed, build, joiner.getting_busy);
        const ContentVerdict verdict = online::CompareContent(joiner_mask, true, host_mask);
        const ContentVerdict reverse = online::CompareContent(host_mask, true, joiner_mask);
        if (print) std::printf("  host [%s] joiner [%s] -> %s\n", host.name, joiner.name, Describe(verdict));
        CHECK((verdict == ContentVerdict::kCompatible) == (host_mask == joiner_mask));
        CHECK((reverse == ContentVerdict::kCompatible) == (verdict == ContentVerdict::kCompatible));
        // Packs, not Getting Busy: a strict subset on either side is named from that side, in both directions.
        const uint32_t host_packs = host_mask & ~online::kContentGettingBusy;
        const uint32_t joiner_packs = joiner_mask & ~online::kContentGettingBusy;
        if (host_packs != joiner_packs && (host_packs | joiner_packs) == host_packs) {
          CHECK(verdict == ContentVerdict::kJoinerLacks && reverse == ContentVerdict::kHostLacks);
        }
        if (host_packs != joiner_packs && (host_packs | joiner_packs) == joiner_packs) {
          CHECK(verdict == ContentVerdict::kHostLacks && reverse == ContentVerdict::kJoinerLacks);
        }
        if (host_packs == joiner_packs && host_mask != joiner_mask) {
          CHECK(verdict == ContentVerdict::kGettingBusyOnly && reverse == ContentVerdict::kGettingBusyOnly);
        }
      }
    }
  }
}

void TestEachDifference() {
  using namespace online;
  const uint32_t ffa = kContentFreeForAll | kContentKeysToTheCity;
  CHECK(CompareContent(0, true, 0) == ContentVerdict::kCompatible);
  CHECK(CompareContent(ffa, true, ffa) == ContentVerdict::kCompatible);
  // Free-For-All, both directions.
  CHECK(CompareContent(0, true, ffa) == ContentVerdict::kJoinerLacks);
  CHECK(CompareContent(ffa, true, 0) == ContentVerdict::kHostLacks);
  // Four-Play, both directions.
  CHECK(CompareContent(0, true, kContentFourPlay) == ContentVerdict::kJoinerLacks);
  CHECK(CompareContent(kContentFourPlay, true, 0) == ContentVerdict::kHostLacks);
  CHECK(CompareContent(ffa, true, ffa | kContentFourPlay) == ContentVerdict::kJoinerLacks);
  CHECK(CompareContent(ffa | kContentFourPlay, true, ffa) == ContentVerdict::kHostLacks);
  CHECK(CompareContent(kContentFourPlay, true, ffa) == ContentVerdict::kJoinerLacks);
  // Getting Busy alone, both directions; a pack difference is named before it.
  CHECK(CompareContent(ffa, true, ffa | kContentGettingBusy) == ContentVerdict::kGettingBusyOnly);
  CHECK(CompareContent(ffa | kContentGettingBusy, true, ffa) == ContentVerdict::kGettingBusyOnly);
  CHECK(CompareContent(kContentGettingBusy, true, ffa) == ContentVerdict::kJoinerLacks);
  CHECK(CompareContent(ffa | kContentGettingBusy, true, kContentFourPlay) == ContentVerdict::kJoinerLacks);
  // A host that states nothing is not a host with no content, whatever this machine has.
  CHECK(CompareContent(0, false, 0) == ContentVerdict::kHostUnstated);
  CHECK(CompareContent(ffa, false, 0) == ContentVerdict::kHostUnstated);
  // Unverified content is unknown even when both sides look equal; it outranks every other answer.
  CHECK(CompareContent(kContentUnverified, true, 0) == ContentVerdict::kUnverified);
  CHECK(CompareContent(ffa | kContentUnverified, true, ffa) == ContentVerdict::kUnverified);
  CHECK(CompareContent(kContentUnverified, false, 0) == ContentVerdict::kUnverified);
  // Bits outside the known mask never decide.
  CHECK(CompareContent(0xFFFFFF00u, true, 0) == ContentVerdict::kCompatible);
  CHECK(CompareContent(0, true, 0xFFFFFF00u) == ContentVerdict::kCompatible);
}

void TestVerdictCodes() {
  using online::ContentReasonCode;
  CHECK(ContentReasonCode(ContentVerdict::kCompatible).empty());
  CHECK(ContentReasonCode(ContentVerdict::kJoinerLacks) == "content_missing");
  CHECK(ContentReasonCode(ContentVerdict::kHostLacks) == "content_mismatch");
  CHECK(ContentReasonCode(ContentVerdict::kGettingBusyOnly) == "getting_busy_mismatch");
  CHECK(ContentReasonCode(ContentVerdict::kHostUnstated) == "content_unknown");
  CHECK(ContentReasonCode(ContentVerdict::kUnverified) == "content_unverified");
  for (const ContentVerdict verdict :
       {ContentVerdict::kJoinerLacks, ContentVerdict::kHostLacks, ContentVerdict::kGettingBusyOnly,
        ContentVerdict::kHostUnstated, ContentVerdict::kUnverified}) {
    const std::string code(ContentReasonCode(verdict));
    CHECK(online::DescribeServiceError(code).find("refused the request") == std::string::npos);
    CHECK(!RefusalNotice(code, "en-US", {}).empty());
  }
}

void TestMask() {
  const uint32_t ffa = online::kContentFreeForAll | online::kContentKeysToTheCity;
  const DlcInfo free_for_all = Pack(DlcPack::kFreeForAll, true, content::kGettingBusyCapability);
  CHECK(OnlineContentMask({}, GuestBuild::kBase, true) == 0);
  CHECK(OnlineContentMask({Pack(DlcPack::kFourPlay, true)}, GuestBuild::kBase, true) == online::kContentFourPlay);
  CHECK(OnlineContentMask({free_for_all}, GuestBuild::kTitleUpdate6, true) == (ffa | online::kContentGettingBusy));
  CHECK(OnlineContentMask({free_for_all}, GuestBuild::kTitleUpdate6, false) == ffa);
  // A folder that failed verification leaves the content unknown, whatever it is called and whatever else is installed.
  CHECK(OnlineContentMask({Pack(DlcPack::kUnknown, false)}, GuestBuild::kBase, true) == online::kContentUnverified);
  CHECK(OnlineContentMask({Pack(DlcPack::kFourPlay, false)}, GuestBuild::kBase, true) == online::kContentUnverified);
  CHECK(OnlineContentMask({free_for_all, Pack(DlcPack::kUnknown, false)}, GuestBuild::kTitleUpdate6, true) ==
        (ffa | online::kContentGettingBusy | online::kContentUnverified));
  // Neither the unverified marker nor any unknown bit is ever sent.
  CHECK((online::kContentUnverified & online::kContentMask) == 0);
}

struct Language {
  const char* key;
  bool latin1;
  bool japanese;
};

constexpr Language kLanguages[] = {
    {"en-US", true, false}, {"fr-FR", true, false}, {"de-DE", true, false},  {"it-IT", true, false},
    {"es-ES", true, false}, {"es-LA", true, false}, {"cs-CZ", false, false}, {"pl-PL", false, false},
    {"hu-HU", false, false}, {"ja-JP", false, true}, {"ko-KR", false, false}, {"zh-TW", false, false},
    {"pt-BR", true, false},
};
constexpr const char* kCodes[] = {"version_mismatch",      "content_missing", "content_mismatch",
                                  "getting_busy_mismatch", "content_unknown", "content_unverified"};
// Shown when the host/join popup opens without online play; the LAN option stays usable.
constexpr const char* kAvailabilityCodes[] = {"online_off", "online_unavailable"};
constexpr const char* kSessionCodes[] = {"network_game_ended"};

void TestNoticeCatalog() {
  CHECK(std::size(kLanguages) == 13);
  const NoticeFont wide{.latin_extended = true, .cjk = true};
  std::vector<const char*> codes(std::begin(kCodes), std::end(kCodes));
  codes.insert(codes.end(), std::begin(kAvailabilityCodes), std::end(kAvailabilityCodes));
  codes.insert(codes.end(), std::begin(kSessionCodes), std::end(kSessionCodes));
  for (const char* code : codes) {
    const std::string english = RefusalNotice(code, "en-US", {});
    CHECK(!english.empty() && NoticeFontCovers(english, {}));
    for (const Language& language : kLanguages) {
      const char* raw = RefusalText(code, language.key);
      CHECK(raw != nullptr && *raw != '\0');
      if (!raw) continue;
      const std::string own = raw;
      if (std::string_view(language.key) != "en-US") CHECK(own != english);
      // The notice is the language's own text only when the font draws all of it, English otherwise.
      const std::string plain = RefusalNotice(code, language.key, {});
      CHECK(plain == (NoticeFontCovers(own, {}) ? own : english));
      if (language.latin1) CHECK(plain == own);
      const std::string with_japanese = RefusalNotice(code, language.key, wide);
      CHECK(with_japanese == (NoticeFontCovers(own, wide) ? own : english));
      if (language.japanese) CHECK(!NoticeFontCovers(own, {}));
      // With the bundled fonts every language shows its own text, on every platform.
      CHECK(with_japanese == own);
      CHECK(NoticeFontCovers(plain, {}) && NoticeFontCovers(with_japanese, wide));
    }
  }
  // Japanese is drawn only when its font was merged.
  CHECK(RefusalNotice("content_missing", "ja-JP", NoticeFont{.cjk = true}) !=
        RefusalNotice("content_missing", "en-US", {}));
  CHECK(RefusalNotice("content_missing", "ja-JP", {}) == RefusalNotice("content_missing", "en-US", {}));
  CHECK(RefusalNotice("content_missing", "xx-XX", {}) == RefusalNotice("content_missing", "en-US", {}));
  CHECK(RefusalNotice("party_full", "en-US", {}).empty());
  CHECK(RefusalNotice("", "en-US", {}).empty());
}

void TestInviteRefusalNotices() {
  for (const Language& language : kLanguages) {
    for (const char* code : kCodes) {
      CHECK(InviteRefusalNotice(code, language.key, {}) == RefusalNotice(code, language.key, {}));
    }
    for (const char* code : {"not_in_game", "party_full", "not_friends", "unreachable"}) {
      const std::string notice = InviteRefusalNotice(code, language.key, {});
      CHECK(!notice.empty() && NoticeFontCovers(notice, {}));
    }
  }
  CHECK(InviteRefusalNotice("not_in_game", "en-US", {}) == "Your friend is not in the game.");
  CHECK(InviteRefusalNotice("not_in_game", "cs-CZ", {}) == "Your friend is not in the game.");
}

void TestRefusalRepeatGate() {
  RefusalRepeatGate gate;
  CHECK(gate.Admit("A", "version_mismatch", 10));
  CHECK(!gate.Admit("A", "version_mismatch", 15));
  CHECK(!gate.Admit("A", "version_mismatch", 10 + RefusalRepeatGate::kRefusalRepeatSeconds - 0.1));
  CHECK(gate.Admit("B", "version_mismatch", 16));
  CHECK(gate.Admit("B", "content_missing", 17));
  CHECK(gate.Admit("B", "content_missing", 17 + RefusalRepeatGate::kRefusalRepeatSeconds));
}

void TestShowInviteRefusalReachesThePresentationBoundaryOnce() {
  for (const Language& language : kLanguages) {
    SetActiveLanguage(language.key);
    for (const char* code : kCodes) {
      g_notices.clear();
      const std::string friend_code = std::string("P-") + language.key + code;
      ShowInviteRefusal(friend_code, code);
      ShowInviteRefusal(friend_code, code);
      CHECK(g_notices.size() == 2);
      CHECK(g_notices[0] == InviteRefusalNotice(code, language.key, CurrentNoticeFont()) && g_notices[1] == g_notices[0]);
    }
  }
  SetActiveLanguage("en-US");
  g_notices.clear();
  ShowInviteRefusal("Q-1", "not_in_game");
  CHECK(g_notices.size() == 1 && g_notices[0] == "Your friend is not in the game.");

  g_notices.clear();
  for (int attempt = 0; attempt < 5; ++attempt) ShowInviteRefusal("Q-2", "busy");
  CHECK(g_notices.size() == 1);
}

void TestFontCoverage() {
  CHECK(NoticeFontCovers("", {}));
  CHECK(NoticeFontCovers("Getting Busy", {}));
  CHECK(NoticeFontCovers("n\xC3\xA3o \xC3\xA9", {}));
  CHECK(!NoticeFontCovers("hr\xC3\xA1\xC4\x8D", {}));
  CHECK(NoticeFontCovers("hr\xC3\xA1\xC4\x8D", NoticeFont{.latin_extended = true}));
  CHECK(!NoticeFontCovers("hr\xC3\xA1\xC4\x8D", NoticeFont{.cjk = true}));
  CHECK(!NoticeFontCovers("\xE6\x97\xA5\xE6\x9C\xAC", {}));
  CHECK(NoticeFontCovers("\xE6\x97\xA5\xE6\x9C\xAC", NoticeFont{.cjk = true}));
  CHECK(!NoticeFontCovers("\xED\x95\x9C", {}));
  CHECK(NoticeFontCovers("\xED\x95\x9C", NoticeFont{.cjk = true}));
  CHECK(!NoticeFontCovers("\xD0\x96", NoticeFont{.latin_extended = true, .cjk = true}));
  CHECK(!NoticeFontCovers("\xC3", {}));
  CHECK(!NoticeFontCovers("\xE6\x97", NoticeFont{.cjk = true}));
  CHECK(!NoticeFontCovers("a\xC3\x28", {}));
}

void TestActiveLanguage() {
  SetActiveLanguage("ko-KR");
  CHECK(ActiveLanguageKey() == "ko-KR");
  SetActiveLanguage("pt-BR");
  CHECK(ActiveLanguageKey() == "pt-BR" && PortugueseBrazilSelected());
  SetActiveLanguage("en-US");
  CHECK(ActiveLanguageKey() == "en-US" && !PortugueseBrazilSelected());
}

void TestShowOnlineRefusal() {
  const std::string_view codes[] = {"version_mismatch", "content_missing", "content_mismatch",
                                    "getting_busy_mismatch", "content_unknown", "content_unverified"};
  for (const Language& language : kLanguages) {
    SetActiveLanguage(language.key);
    for (const std::string_view code : codes) {
      g_notices.clear();
      ShowOnlineRefusal(code);
      CHECK(g_notices.size() == 1 && g_notices[0] == RefusalNotice(code, language.key, CurrentNoticeFont()));
    }
  }
  g_notices.clear();
  ShowOnlineRefusal("party_full");
  ShowOnlineRefusal("");
  CHECK(g_notices.empty());
  SetActiveLanguage("en-US");
}

}  // namespace

// The runtime's notice font follows the bundled fonts, not the operating system's.
void TestNoticeFontFollowsBundledFonts() {
  const std::filesystem::path folder = std::filesystem::temp_directory_path() / "crackdown-notice-font-test";
  std::error_code ec;
  std::filesystem::remove_all(folder, ec);
  std::filesystem::create_directories(folder);
  const NoticeFont none = NoticeFontIn(folder);
  CHECK(!none.latin_extended && !none.cjk);
  std::ofstream(folder / kNoticeTextFont) << "font";
  std::ofstream(folder / kNoticeCjkFont) << "font";
  const NoticeFont both = NoticeFontIn(folder);
  CHECK(both.latin_extended && both.cjk);
  CHECK(!NoticeFontIn({}).latin_extended && !NoticeFontIn({}).cjk);
  std::filesystem::remove_all(folder, ec);
}

// The shipped subset is the one the notices are checked against.
void TestBundledFontsAreShipped() {
  const std::filesystem::path fonts = std::filesystem::path(CRACKDOWN_SRC_DIR) / ".." / "packaging" / "fonts";
  CHECK(std::filesystem::is_regular_file(fonts / kNoticeTextFont));
  CHECK(std::filesystem::is_regular_file(fonts / kNoticeCjkFont));
  const NoticeFont shipped = NoticeFontIn(fonts);
  CHECK(shipped.latin_extended && shipped.cjk);
}

int main(int argc, char** argv) {
  TestMatrix(argc > 1 && std::string_view(argv[1]) == "--matrix");
  TestEachDifference();
  TestVerdictCodes();
  TestMask();
  TestNoticeCatalog();
  TestFontCoverage();
  TestNoticeFontFollowsBundledFonts();
  TestBundledFontsAreShipped();
  TestActiveLanguage();
  TestShowOnlineRefusal();
  TestInviteRefusalNotices();
  TestRefusalRepeatGate();
  TestShowInviteRefusalReachesThePresentationBoundaryOnce();
  return check::Finish("online_content_match_tests");
}

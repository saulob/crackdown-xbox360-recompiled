#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "be_bytes.h"
#include "check.h"
#include "launcher_l10n.h"
#include "online_content.h"
#include "online_tabs.h"
#include "player_match.h"
#include "player_match_net.h"
#include "socket_select.h"
#include "socket_trace.h"

using namespace crackdown;

namespace {

online::PlayerMatchAd Ad(const std::string& session, const std::string& player, int slots = 2) {
  online::PlayerMatchAd ad;
  ad.session = session;
  ad.player = player;
  ad.slots = slots;
  return ad;
}

void TestVirtualXuid() {
  const uint64_t a = VirtualXuid("ABCD-EFGH");
  CHECK(a == VirtualXuid("ABCD-EFGH"));
  CHECK(a != VirtualXuid("ABCD-EFGJ"));
  CHECK((a >> 48) == 0x0009);
  CHECK((a & 0x0000FFFFFFFFFFFFull) != 0);
  CHECK(AdXuid(Ad("0011223344556677", "ABCD-EFGH")) == a);
  // A public row carries no friend code: its host is named by the session.
  CHECK(AdXuid(Ad("0011223344556677", "")) == VirtualXuid("session:0011223344556677"));
}

void TestSessionId() {
  const std::vector<uint8_t> bytes = SessionIdBytes("0011223344556677");
  CHECK(bytes.size() == kXnkidBytes);
  CHECK(bytes[0] == 0x00 && bytes[1] == 0x11 && bytes[7] == 0x77);
  CHECK(SessionIdText(bytes.data()) == "0011223344556677");
  CHECK(SessionIdValue("0011223344556677") == 0x0011223344556677ull);
  CHECK(SessionIdBytes("00112233445566zz") == std::vector<uint8_t>(kXnkidBytes, 0));
  CHECK(SessionIdBytes("0011") == std::vector<uint8_t>(kXnkidBytes, 0));
  CHECK(SessionIdText(SessionIdBytes("ABCDEF0123456789").data()) == "abcdef0123456789");
}

void TestNetKey() {
  uint8_t id_a[kXnkidBytes], key_a[kXnkeyBytes], id_b[kXnkidBytes], key_b[kXnkeyBytes];
  MakeNetKey(42, id_a, key_a);
  MakeNetKey(42, id_b, key_b);
  CHECK(std::memcmp(id_a, id_b, kXnkidBytes) == 0 && std::memcmp(key_a, key_b, kXnkeyBytes) == 0);
  CHECK((id_a[0] & 0xF0) == 0);
  MakeNetKey(43, id_b, key_b);
  CHECK(std::memcmp(key_a, key_b, kXnkeyBytes) != 0);
}

void TestSessionInfo() {
  uint8_t info[kSessionInfoBytes];
  std::memset(info, 0xCC, sizeof info);
  const uint64_t host = VirtualXuid("HOST-CODE");
  WriteSessionInfo(info, "0011223344556677", host, SyntheticAddress(host));
  CHECK(SessionIdText(info) == "0011223344556677");
  CHECK(XnAddrXuid(info + kXnAddrInfoOffset) == host);
  // Every member derives the same key from the session, so the host and the guest agree on it.
  uint8_t again[kSessionInfoBytes];
  WriteSessionInfo(again, "0011223344556677", host, SyntheticAddress(host));
  CHECK(std::memcmp(info + kXnkeyInfoOffset, again + kXnkeyInfoOffset, kXnkeyBytes) == 0);
}

void TestSearchResults() {
  std::vector<uint8_t> buffer(kSearchHeaderBytes + 3 * kSearchResultBytes, 0xEE);
  const std::vector<online::PlayerMatchAd> ads = {Ad("0011223344556677", "AAAA-BBBB"),
                                                  Ad("8899aabbccddeeff", "", 9)};
  const uint32_t address = 0x40001000;
  CHECK(WriteSearchResults(buffer.data(), address, uint32_t(buffer.size()), 4, ads) == 2);
  CHECK(LoadBE32(buffer.data(), 0) == 2);
  CHECK(LoadBE32(buffer.data(), 4) == address + kSearchHeaderBytes);
  const uint8_t* first = buffer.data() + kSearchHeaderBytes;
  CHECK(SessionIdText(first) == "0011223344556677");
  CHECK(LoadBE32(first, kSessionInfoBytes) == 1);      // one open public slot of two
  CHECK(LoadBE32(first, kSessionInfoBytes + 8) == 1);  // the host fills the other
  const uint8_t* second = first + kSearchResultBytes;
  CHECK(LoadBE32(second, kSessionInfoBytes) == uint32_t(online::kMaxParty) - 1);  // slots are capped to the party
  CHECK(XnAddrXuid(second + kXnAddrInfoOffset) == VirtualXuid("session:8899aabbccddeeff"));

  CHECK(WriteSearchResults(buffer.data(), address, uint32_t(buffer.size()), 1, ads) == 1);
  CHECK(WriteSearchResults(buffer.data(), address, kSearchHeaderBytes + kSearchResultBytes - 1, 4, ads) == 0);
  CHECK(WriteSearchResults(buffer.data(), address, uint32_t(buffer.size()), 4, {}) == 0);
  CHECK(LoadBE32(buffer.data(), 0) == 0 && LoadBE32(buffer.data(), 4) == 0);

  std::vector<uint8_t> by_id(kSearchByIdBytes, 0xEE);
  CHECK(WriteSearchByIdResult(by_id.data(), address, kSearchByIdBytes, ads[0]));
  CHECK(LoadBE32(by_id.data(), 0) == 1);
  CHECK(!WriteSearchByIdResult(by_id.data(), address, kSearchHeaderBytes, ads[0]));
}

void TestSessionValues() {
  SessionValues values;
  StoreSessionValue(values, 0x9, 2);
  StoreSessionValue(values, 0x10000010, 77);
  StoreSessionValue(values, 0x20000047, 0x0054006500730074ull);
  StoreSessionValue(values, 0x9, 3);  // a later set replaces the value
  StoreSessionValue(values, 0x40000001, 1);  // strings are not carried
  CHECK(values.size() == 3);
  CHECK(SessionContext(0x9) && !SessionContext(0x10000010));
  CHECK(SessionValueBytes(0x9) == 4 && SessionValueBytes(0x10000010) == 4 && SessionValueBytes(0x20000047) == 8);
  const SessionValues back = DecodeSessionValues(EncodeSessionValues(values));
  CHECK(back.size() == 3);
  CHECK(back[0].id == 0x9 && back[0].value == 3);
  CHECK(back[2].value == 0x0054006500730074ull);
  CHECK(DecodeSessionValues("zz").empty());
  CHECK(DecodeSessionValues("0000000900").empty());
  SessionValues many;
  for (uint32_t i = 0; i < kMostSessionValues + 5; ++i) StoreSessionValue(many, 0x100 + i, i);
  CHECK(many.size() == kMostSessionValues);
}

void TestSearchResultValues() {
  SessionValues values;
  StoreSessionValue(values, 0x9, 2);
  StoreSessionValue(values, 0x1000022F, 4);
  StoreSessionValue(values, 0x20000047, 0x1122334455667788ull);
  online::PlayerMatchAd ad = Ad("0011223344556677", "AAAA-BBBB");
  ad.attributes = EncodeSessionValues(values);
  const std::vector<online::PlayerMatchAd> ads = {ad, ad};
  const uint32_t address = 0x40001004;  // not 8-aligned: the property array still has to be
  std::vector<uint8_t> buffer(2 * kSearchBytesPerResult, 0xEE);
  CHECK(WriteSearchResults(buffer.data(), address, uint32_t(buffer.size()), 4, ads) == 2);
  for (uint32_t i = 0; i < 2; ++i) {
    const uint8_t* result = buffer.data() + kSearchHeaderBytes + i * kSearchResultBytes;
    CHECK(LoadBE32(result, kSessionInfoBytes + 16) == 2);
    CHECK(LoadBE32(result, kSessionInfoBytes + 20) == 1);
    const uint32_t properties = LoadBE32(result, kSessionInfoBytes + 24);
    const uint32_t contexts = LoadBE32(result, kSessionInfoBytes + 28);
    CHECK(properties % 8 == 0 && properties >= address + kSearchHeaderBytes + 2 * kSearchResultBytes);
    CHECK(contexts == properties + 2 * 24);
    const uint8_t* property = buffer.data() + (properties - address);
    CHECK(LoadBE32(property, 0) == 0x1000022F && property[8] == 1 && LoadBE32(property, 16) == 4);
    CHECK(LoadBE32(property, 24) == 0x20000047 && property[24 + 8] == 2);
    CHECK(LoadBE64(property, 24 + 16) == 0x1122334455667788ull);
    const uint8_t* context = buffer.data() + (contexts - address);
    CHECK(LoadBE32(context, 0) == 0x9 && LoadBE32(context, 4) == 2);
  }
  // Room for the results but not their values: nothing is written.
  std::vector<uint8_t> small(kSearchHeaderBytes + 2 * kSearchResultBytes, 0xEE);
  CHECK(WriteSearchResults(small.data(), address, uint32_t(small.size()), 4, ads) == 0);
  CHECK(small[0] == 0xEE);
}

void TestSessionMatches() {
  const SessionValues host = {{0x9, 2}, {0xB, 1}, {0x10000010, 77}, {0x1000022F, 4}};
  CHECK(SessionMatches(host, {}));
  CHECK(SessionMatches(host, {{0x9, 2}, {0xB, 1}, {0x10000010, 77}}));
  CHECK(!SessionMatches(host, {{0x9, 1}}));
  CHECK(!SessionMatches(host, {{0x10000010, 78}}));  // another build
  CHECK(SessionMatches(host, {{0x9, 5}}));            // the searcher takes any
  CHECK(SessionMatches({{0x9, 5}}, {{0x9, 1}}));      // the host takes any
  CHECK(SessionMatches(host, {{0xB, 2}}));
  CHECK(SessionMatches(host, {{0x8, 1}}));            // not published
  CHECK(SessionMatches(host, {{0x1000022F, 9}}));     // skills only rank, in the title

  const std::optional<DlcUse> dlc = SessionDlcUse({{kDlcFeaturesProperty, 32}, {kDlcResourcesProperty, 3}});
  CHECK(dlc && dlc->features == 32 && dlc->resources == 3);
  CHECK(!SessionDlcUse({{kDlcFeaturesProperty, 32}}) && !SessionDlcUse(host));
}

void TestJoinRefusal() {
  CHECK(JoinRefusalResult("") == 0);
  CHECK(JoinRefusalResult("party_full") == 0x80155202);
  CHECK(JoinRefusalResult("not_found") == 0x80155200);
  CHECK(JoinRefusalResult("host_left") == 0x80155200);
  CHECK(JoinRefusalResult("expired") == 0x80155200);
  CHECK(JoinRefusalResult("rate_limit") == 0x80151100);
  CHECK(JoinRefusalResult("link_lost") == 0x80151100);
  CHECK(JoinRefusalResult("anything_else") == 0x80004005);
}

void TestInviteInfo() {
  uint8_t info[kInviteInfoBytes];
  const uint64_t me = VirtualXuid("MEME-MEME");
  const uint64_t host = VirtualXuid("HOST-HOST");
  WriteInviteInfo(info, me, host, SyntheticAddress(host), "0011223344556677");
  CHECK(LoadBE64(info, 0) == me);
  CHECK(LoadBE64(info, 8) == host);
  CHECK(LoadBE32(info, 16) == kCrackdownTitleId);
  CHECK(SessionIdText(info + 20) == "0011223344556677");
  CHECK(XnAddrXuid(info + 20 + kXnAddrInfoOffset) == host);
  CHECK(LoadBE32(info, 80) == 1);
}

void TestPrivacyAndProfile() {
  CHECK(std::string(PrivacyOfOption(0)) == online::kPrivacyPublic);
  CHECK(std::string(PrivacyOfOption(1)) == online::kPrivacyFriends);
  CHECK(std::string(PrivacyOfOption(2)) == online::kPrivacyPrivate);
  CHECK(std::string(PrivacyOfOption(0xFFFFFFFF)) == online::kPrivacyPrivate);
  CHECK(LiveProfileUser(0, true) && !LiveProfileUser(1, true) && !LiveProfileUser(0, false));
  CHECK(LivePrivilegeUser(kAnyUser, true) && !LivePrivilegeUser(2, true));
}

void TestSyntheticAddresses() {
  const uint64_t a = VirtualXuid("AAAA-AAAA");
  CHECK(IsSyntheticAddress(SyntheticAddress(a)));
  CHECK(SyntheticAddress(a) == SyntheticAddress(a));
  CHECK((SyntheticAddress(a) & 0xFF) != 0 && (SyntheticAddress(a) & 0xFF) != 0xFF);
  // Two members whose hashes collide still get different addresses, and keep them while they stay.
  const uint64_t b = a ^ 0x0000010000000000ull;
  CHECK(SyntheticAddress(a) == SyntheticAddress(b));
  SyntheticAddressBook book;
  book.Update({{1, a}, {2, b}});
  CHECK(book.AddressOf(a) != book.AddressOf(b));
  CHECK(IsSyntheticAddress(book.AddressOf(b)));
  const uint32_t kept = book.AddressOf(b);
  book.Update({{2, b}});
  CHECK(book.AddressOf(b) == kept);
}

void TestXnAddr() {
  uint8_t xnaddr[kXnAddrBytes];
  const uint64_t xuid = VirtualXuid("CODE-CODE");
  WriteXnAddr(xnaddr, xuid, SyntheticAddress(xuid));
  CHECK(XnAddrXuid(xnaddr) == xuid);
  bool tagged = false;
  for (uint32_t i = 0; i + 4 <= kXnAddrBytes; ++i) tagged = tagged || std::memcmp(xnaddr + i, "CKDN", 4) == 0;
  CHECK(tagged);
  // A real console address, or ours with a foreign IP, is not one of ours.
  WriteXnAddr(xnaddr, xuid, 0xC0A80001);
  CHECK(!XnAddrXuid(xnaddr));
  std::memset(xnaddr, 0, sizeof xnaddr);
  CHECK(!XnAddrXuid(xnaddr));
}

void TestRoutes() {
  online::ActivePeer peer;
  peer.match = "m1";
  peer.slot = 2;
  peer.player = "PEER-PEER";
  CHECK(RouteFor(peer).has_value());
  CHECK(RouteFor(peer)->xuid == VirtualXuid("PEER-PEER"));
  peer.slot = online::kMaxParty + 1;
  CHECK(!RouteFor(peer));
  peer.slot = 1;
  peer.host = true;
  SyntheticAddressBook book;
  const std::vector<PeerRoute> routes = RoutesFor({peer}, 2, VirtualXuid("ME-ME"), book);
  CHECK(routes.size() == 1);
  CHECK(HostRoute(routes) == &routes[0]);
  CHECK(RouteForXuid(routes, VirtualXuid("PEER-PEER")) == &routes[0]);
  CHECK(RouteForAddress(routes, routes[0].address) == &routes[0]);
  CHECK(RouteForAddress(routes, 0x0A530000) == nullptr);
  CHECK(NetRoutesOf(routes).size() == 1);
}

void TestQos() {
  QosTarget reachable;
  reachable.reachable = true;
  reachable.data = {1, 2, 3};
  reachable.rtt_ms = 40;
  const std::vector<QosTarget> targets = {reachable, QosTarget{}};
  const uint32_t bytes = QosResultBytes(targets);
  CHECK(bytes == kQosHeaderBytes + 2 * kQosInfoBytes + 3);
  CHECK(QosResultBytes({}) == kQosHeaderBytes + kQosInfoBytes);
  std::vector<uint8_t> out(bytes, 0xEE);
  const uint32_t address = 0x40002000;
  WriteQosResult(out.data(), address, targets);
  CHECK(LoadBE32(out.data(), 0) == 2);
  const uint8_t* first = out.data() + kQosHeaderBytes;
  CHECK(first[0] == (kQosComplete | kQosTargetContacted | kQosDataReceived));
  CHECK(LoadBE16(first, 2) == 1 && LoadBE16(first, 4) == 1);
  CHECK(LoadBE16(first, 6) == 3);
  CHECK(LoadBE32(first, 8) == address + kQosHeaderBytes + 2 * kQosInfoBytes);
  CHECK(LoadBE16(first, 12) == 40 && LoadBE16(first, 14) == 40);
  CHECK(out[kQosHeaderBytes + 2 * kQosInfoBytes] == 1 && out[bytes - 1] == 3);
  const uint8_t* second = first + kQosInfoBytes;
  CHECK(second[0] == (kQosComplete | kQosTargetDisabled));

  online::PlayerMatchAd ad = Ad("0011223344556677", "HOST-QOSS");
  ad.qos = "0a0b";
  uint8_t xnaddr[kXnAddrBytes];
  WriteXnAddr(xnaddr, AdXuid(ad), SyntheticAddress(AdXuid(ad)));
  const QosTarget found = QosTargetFor(xnaddr, {ad});
  CHECK(found.reachable && found.data == std::vector<uint8_t>({0x0a, 0x0b}) && found.rtt_ms == kUnmeasuredRttMs);
  WriteXnAddr(xnaddr, VirtualXuid("SOMEONE-ELSE"), SyntheticAddress(1));
  CHECK(!QosTargetFor(xnaddr, {ad}).reachable);
}

DlcInfo Pack(content::DlcPack pack, bool verified, uint32_t capabilities = 0) {
  DlcInfo info;
  info.pack = pack;
  info.verified = verified;
  info.capabilities = capabilities;
  return info;
}

void TestContentMask() {
  using content::DlcPack;
  using content::GuestBuild;
  CHECK(OnlineContentMask({}, GuestBuild::kBase, true) == 0);
  CHECK(OnlineContentMask({Pack(DlcPack::kFourPlay, false)}, GuestBuild::kBase, true) == online::kContentUnverified);
  CHECK(OnlineContentMask({Pack(DlcPack::kFourPlay, true)}, GuestBuild::kBase, true) == online::kContentFourPlay);
  const uint32_t ffa = online::kContentFreeForAll | online::kContentKeysToTheCity;
  const DlcInfo free_for_all = Pack(DlcPack::kFreeForAll, true, content::kGettingBusyCapability);
  CHECK(OnlineContentMask({free_for_all}, GuestBuild::kBase, true) == ffa);
  CHECK(OnlineContentMask({free_for_all}, GuestBuild::kTitleUpdate6, true) == (ffa | online::kContentGettingBusy));
  CHECK(OnlineContentMask({free_for_all}, GuestBuild::kTitleUpdate6, false) == ffa);
  CHECK(OnlineContentMask({Pack(DlcPack::kFreeForAll, true)}, GuestBuild::kTitleUpdate6, true) == ffa);
  CHECK(std::string(OnlineGuest(GuestBuild::kBase)) == online::kGuestBase);
  CHECK(std::string(OnlineGuest(GuestBuild::kTitleUpdate6)) == online::kGuestTu6);
}

void TestSelectMixed() {
  // Handles 1 and 2 are the shim's, 9 is a real socket.
  uint32_t clock = 0;
  int pauses = 0;
  int real_calls = 0;
  const auto owned = [](uint32_t h) { return h < 5; };
  const auto ready = [](uint32_t h) { return ShimReadiness{h == 2, h == 1, false}; };
  const auto real = [&real_calls](FdSets& sets) {
    ++real_calls;
    sets.write.clear();
    return int(sets.read.size());
  };
  const auto now = [&clock] { return clock; };
  const auto pause = [&clock, &pauses] {
    ++pauses;
    clock += 10;
  };
  FdSets requested;
  requested.read = {1, 2, 9};
  requested.write = {1, 9};
  const SelectOutcome got = SelectMixed(requested, owned, ready, real, {false, 0}, now, pause);
  CHECK(got.count == 3);
  CHECK((got.ready.read == std::vector<uint32_t>{2, 9}));
  CHECK((got.ready.write == std::vector<uint32_t>{1}));
  CHECK(pauses == 0 && real_calls == 1);

  // Nothing ready: a finite wait ends at its limit, an infinite one at the cap so the caller can pump.
  FdSets idle;
  idle.read = {1};
  const auto never = [](uint32_t) { return ShimReadiness{}; };
  CHECK(SelectMixed(idle, owned, never, real, {false, 30}, now, pause).count == 0);
  CHECK(pauses == 3);
  pauses = 0;
  CHECK(SelectMixed(idle, owned, never, real, {true, 0}, now, pause, 50).count == 0);
  CHECK(pauses == 5);
  const auto failing = [](FdSets&) { return -1; };
  FdSets mixed;
  mixed.read = {9};
  CHECK(SelectMixed(mixed, owned, never, failing, {false, 0}, now, pause).count == -1);
}

void TestWaitSlices() {
  CHECK(NextWaitSlice(kInfiniteWait, 1000) == kWaitSliceMilliseconds);
  CHECK(NextWaitSlice(12, 0) == kWaitSliceMilliseconds);
  CHECK(NextWaitSlice(12, 10) == 2);
  CHECK(NextWaitSlice(12, 20) == 0);
  uint32_t elapsed = 0;
  int pumps = 0;
  const uint32_t status = WaitInSlices(
      12, [&pumps] { ++pumps; },
      [&elapsed](uint32_t slice) {
        elapsed += slice;
        return kWaitSliceTimedOut;
      },
      [&elapsed] { return elapsed; });
  CHECK(status == kWaitSliceTimedOut && elapsed == 12 && pumps == 4);
  elapsed = 0;
  CHECK(WaitInSlices(kInfiniteWait, [] {}, [](uint32_t) { return 0u; }, [&elapsed] { return elapsed; }) == 0);
}

void TestSocketTraceIsBounded() {
  SocketTrace trace;
  CHECK(!trace.Close(1));
  for (uint32_t i = 1; i <= SocketTrace::kLoggedTransfers; ++i) CHECK(trace.Note(1, true, 10) == i);
  CHECK(!trace.Note(1, true, 10));
  CHECK(trace.Note(1, false, 3) == 1u);
  const auto totals = trace.Close(1);
  CHECK(totals && totals->sends == SocketTrace::kLoggedTransfers + 1 && totals->receives == 1);
  CHECK(totals && totals->sent_bytes == 10 * (SocketTrace::kLoggedTransfers + 1) && totals->received_bytes == 3);
  CHECK(trace.Note(1, true, 1) == 1u);  // a reused handle starts over
  for (uint32_t handle = 2; handle < 2 + 2 * SocketTrace::kMostSockets; ++handle) trace.Note(handle, true, 1);
  CHECK(!trace.Close(2));
}

void TestOnlineTabs() {
  CHECK((OnlinePageSections(false, OnlineTab::kLobby, 3) == std::vector<OnlineSection>{OnlineSection::kOnlinePlay}));
  const std::vector<OnlineSection> friends = OnlinePageSections(true, OnlineTab::kFriends, 1);
  CHECK(friends.size() == 4 && friends[2] == OnlineSection::kFriendRequests && friends[3] == OnlineSection::kFriends);
  CHECK(OnlineTabTitle("Friends", OnlineTab::kFriends, 2) == "Friends (2)###tab");
  CHECK(OnlineTabTitle("Lobby", OnlineTab::kLobby, 2) == "Lobby###tab");
  OnlineTabSelection tabs;
  tabs.Select(OnlineTab::kLobby);
  tabs.TrackOnlinePlay(true);
  CHECK(tabs.selected() == OnlineTab::kSettings);
  tabs.Select(OnlineTab::kLobby);
  tabs.TrackOnlinePlay(true);
  CHECK(tabs.selected() == OnlineTab::kLobby);
}

void TestPortugueseMessages() {
  SetActiveLanguage("pt-BR");
  CHECK(std::string(Tr("Decline")) == "Recusar");
  CHECK(std::string(Tr("Online play")) == "Jogo online");
  CHECK(TrMessage("Could not connect to Ana.") == "N\xC3\xA3o foi poss\xC3\xADvel conectar a Ana.");
  CHECK(TrMessage("The connection to Bia was lost.") == "A conex\xC3\xA3o com Bia foi perdida.");
  // A known word inside a longer name is not a phrase of its own.
  CHECK(TrMessage("Connected with Decliner.") == "Conectado com Decliner.");
  CHECK(TrFormat("%s/%s players", {"1", "2"}) == "1/2 jogadores");
  SetActiveLanguage("en-US");
  CHECK(TrMessage("Could not connect to Ana.") == "Could not connect to Ana.");
  CHECK(std::string(Tr("Decline")) == "Decline");
}

void TestLiveAnnouncements() {
  LiveAnnouncer announcer;
  CHECK(!announcer.Update(false, true, 0));
  CHECK(announcer.Update(true, true, 1) == true);
  CHECK(!announcer.Update(true, true, 2));
  // A reconnect inside the grace period says nothing, and the period starts again at the next loss.
  CHECK(!announcer.Update(false, true, 3));
  CHECK(!announcer.Update(true, true, 3 + kLiveLossGraceSeconds - 1));
  CHECK(!announcer.Update(false, true, 100));
  CHECK(!announcer.Update(false, true, 100 + kLiveLossGraceSeconds - 0.5));
  CHECK(announcer.Update(false, true, 100 + kLiveLossGraceSeconds) == false);
  CHECK(!announcer.Update(false, true, 500));
  CHECK(announcer.Update(true, true, 501) == true);
  CHECK(announcer.Update(false, false, 502) == false);
  CHECK(!announcer.Update(false, false, 503));
}

}  // namespace

int main() {
  TestVirtualXuid();
  TestSessionId();
  TestNetKey();
  TestSessionInfo();
  TestSearchResults();
  TestSessionValues();
  TestSearchResultValues();
  TestSessionMatches();
  TestJoinRefusal();
  TestInviteInfo();
  TestPrivacyAndProfile();
  TestSyntheticAddresses();
  TestXnAddr();
  TestRoutes();
  TestQos();
  TestContentMask();
  TestSelectMixed();
  TestWaitSlices();
  TestOnlineTabs();
  TestPortugueseMessages();
  TestLiveAnnouncements();
  TestSocketTraceIsBounded();
  return check::Finish("online_player_match_tests");
}

// Marketplace counts, friend enumeration and game invitations in the register and structure layout the game uses.
#include <chrono>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "be_bytes.h"
#include "check.h"
#include "live_calls.h"
#include "online/invite_refusal.h"

using namespace crackdown;

namespace {

constexpr uint32_t kBase = 0x70170000;
constexpr uint32_t kBytes = 0x10000;
constexpr uint32_t kSize = kBase + 0x10;
constexpr uint32_t kHandleOut = kBase + 0x20;
constexpr uint32_t kItems = kBase + 0x30;
constexpr uint32_t kOverlapped = kBase + 0x40;
constexpr uint32_t kResults = kBase + 0x80;
constexpr uint32_t kBuffer = kBase + 0x1000;

struct Guest {
  std::vector<uint8_t> bytes = std::vector<uint8_t>(kBytes, 0xCD);
  std::vector<StorageTransfer> completed;
  uint32_t next_handle = 0xF8000100;
  FriendEnumerators enumerators;

  uint8_t* At(uint32_t address) { return bytes.data() + (address - kBase); }

  GuestView View() {
    return [this](uint32_t address, uint32_t length, bool) -> uint8_t* {
      const uint64_t end = uint64_t(address) + length;
      return length && address >= kBase && end <= uint64_t(kBase) + kBytes ? At(address) : nullptr;
    };
  }

  StorageCompletion Complete() {
    return [this](uint32_t, const StorageTransfer& transfer) { completed.push_back(transfer); };
  }

  PPCContext Registers(uint32_t r3, uint32_t r4, uint32_t r5, uint32_t r6, uint32_t r7) {
    PPCContext ctx{};
    ctx.r3.u64 = r3;
    ctx.r4.u64 = r4;
    ctx.r5.u64 = r5;
    ctx.r6.u64 = r6;
    ctx.r7.u64 = r7;
    return ctx;
  }

  uint32_t Create(const std::vector<LiveFriend>& friends, uint32_t first, uint32_t count) {
    PPCContext ctx = Registers(0, first, count, kSize, kHandleOut);
    return enumerators.Create(ctx, View(), friends, [this](uint32_t out) {
      StoreBE32(At(out), 0, next_handle++);
      return true;
    });
  }

  uint32_t Handle() { return LoadBE32(At(kHandleOut), 0); }
};

std::vector<LiveFriend> Friends(uint32_t count) {
  std::vector<LiveFriend> friends;
  for (uint32_t i = 0; i < count; ++i) friends.push_back({0x0009000000000001ull + i, "Friend" + std::to_string(i), i % 2 == 0});
  return friends;
}

void TestMarketplaceCounts() {
  Guest guest;
  PPCContext ctx = guest.Registers(0, 0xFFFFFFFF, 8, kResults, kOverlapped);
  CHECK(MarketplaceCountsCall(ctx, guest.View(), guest.Complete()).result == 0);
  CHECK(ctx.r3.u32 == 997);
  CHECK(LoadBE64(guest.At(kResults), 0) == 0);
  CHECK(guest.completed.size() == 1 && guest.completed[0].result == 0);

  ctx = guest.Registers(0, 1, 8, kResults, 0);
  MarketplaceCountsCall(ctx, guest.View(), guest.Complete());
  CHECK(ctx.r3.u32 == 0);

  ctx = guest.Registers(0, 1, 7, kResults, kOverlapped);
  MarketplaceCountsCall(ctx, guest.View(), guest.Complete());
  CHECK(ctx.r3.u32 == 122);
  ctx = guest.Registers(0, 1, 8, 0, kOverlapped);
  MarketplaceCountsCall(ctx, guest.View(), guest.Complete());
  CHECK(ctx.r3.u32 == 87);
  CHECK(guest.completed.size() == 1);
}

void TestMuteListQueryMutesNobody() {
  Guest guest;
  StoreBE32(guest.At(kResults), 0, 0xCCCCCCCC);
  PPCContext ctx = guest.Registers(0, 0x4321, kResults, 0, 0);
  MuteListQueryCall(ctx, guest.View());
  CHECK(ctx.r3.u32 == 0);
  CHECK(LoadBE32(guest.At(kResults), 0) == 0);
  ctx = guest.Registers(0, 0x4321, 0, 0, 0);
  MuteListQueryCall(ctx, guest.View());
  CHECK(ctx.r3.u32 == 87);
}

void TestFriendRecords() {
  Guest guest;
  CHECK(guest.Create({{0x0009000000000007, "ABCDEFGHIJKLMNOPQRS", true}, {0x0009000000000008, "Bo", false}}, 0, 100) == 0);
  CHECK(LoadBE32(guest.At(kSize), 0) == 100 * kLiveFriendBytes);
  PPCContext ctx = guest.Registers(guest.Handle(), kBuffer, 100 * kLiveFriendBytes, 0, kOverlapped);
  const auto page = guest.enumerators.Read(ctx, guest.View(), guest.Complete());
  CHECK(page && page->result == 0 && page->bytes == 2);
  CHECK(ctx.r3.u32 == 997);
  const uint8_t* first = guest.At(kBuffer);
  CHECK(LoadBE64(first, 0) == 0x0009000000000007);
  CHECK(std::string(reinterpret_cast<const char*>(first + 8)) == "ABCDEFGHIJKLMNO");
  CHECK(LoadBE32(first, 24) == kLiveFriendOnline);
  CHECK(LoadBE32(first + kLiveFriendBytes, 24) == 0);
}

void TestEmptyPageAndPaging() {
  Guest guest;
  CHECK(guest.Create({}, 0, 100) == 0);
  PPCContext ctx = guest.Registers(guest.Handle(), kBuffer, 100 * kLiveFriendBytes, 0, kOverlapped);
  auto page = guest.enumerators.Read(ctx, guest.View(), guest.Complete());
  CHECK(page && page->result == 1627 && page->extended == 0x80070012 && page->bytes == 0);

  CHECK(guest.Create(Friends(5), 3, 2) == 0);
  ctx = guest.Registers(guest.Handle(), kBuffer, 2 * kLiveFriendBytes, kItems, 0);
  page = guest.enumerators.Read(ctx, guest.View(), guest.Complete());
  CHECK(page && ctx.r3.u32 == 0 && LoadBE32(guest.At(kItems), 0) == 2);
  CHECK(LoadBE64(guest.At(kBuffer), 0) == 0x0009000000000004);

  CHECK(guest.Create(Friends(5), 5, 100) == 0);
  ctx = guest.Registers(guest.Handle(), kBuffer, 100 * kLiveFriendBytes, kItems, 0);
  CHECK(guest.enumerators.Read(ctx, guest.View(), guest.Complete()).has_value());
  CHECK(ctx.r3.u32 == 18 && LoadBE32(guest.At(kItems), 0) == 0);
}

void TestOnlyOwnHandlesAreServed() {
  Guest guest;
  PPCContext ctx = guest.Registers(0xF8000100, kBuffer, kLiveFriendBytes, kItems, 0);
  CHECK(!guest.enumerators.Read(ctx, guest.View(), guest.Complete()));
  CHECK(ctx.r3.u32 == 0xF8000100);

  CHECK(guest.Create(Friends(1), 0, 100) == 0);
  const uint32_t handle = guest.Handle();
  ctx = guest.Registers(handle, kBuffer, 100 * kLiveFriendBytes, kItems, 0);
  CHECK(guest.enumerators.Read(ctx, guest.View(), guest.Complete()).has_value());
  // Read once: the title closes it, and the kernel may give the value to another object.
  ctx = guest.Registers(handle, kBuffer, 100 * kLiveFriendBytes, kItems, 0);
  CHECK(!guest.enumerators.Read(ctx, guest.View(), guest.Complete()));
}

void TestRefusals() {
  Guest guest;
  CHECK(guest.Create(Friends(1), 0, 0) == 87);
  CHECK(guest.Create(Friends(1), 0, 101) == 87);
  PPCContext ctx = guest.Registers(0, 0, 100, 0, kHandleOut);
  CHECK(guest.enumerators.Create(ctx, guest.View(), Friends(1), [](uint32_t) { return true; }) == 87);
  ctx = guest.Registers(0, 0, 100, kSize, kHandleOut);
  CHECK(guest.enumerators.Create(ctx, guest.View(), Friends(1), [](uint32_t) { return false; }) == 1627);

  CHECK(guest.Create(Friends(2), 0, 100) == 0);
  ctx = guest.Registers(guest.Handle(), kBuffer, kLiveFriendBytes - 1, 0, kOverlapped);
  CHECK(guest.enumerators.Read(ctx, guest.View(), guest.Complete()).has_value());
  CHECK(ctx.r3.u32 == 122);
  CHECK(guest.completed.empty());
}

void TestUnreadEnumeratorsAreBounded() {
  Guest guest;
  CHECK(guest.Create(Friends(1), 0, 100) == 0);
  const uint32_t oldest = guest.Handle();
  for (int i = 0; i < 8; ++i) CHECK(guest.Create(Friends(1), 0, 100) == 0);
  PPCContext ctx = guest.Registers(oldest, kBuffer, 100 * kLiveFriendBytes, kItems, 0);
  CHECK(!guest.enumerators.Read(ctx, guest.View(), guest.Complete()));
}

void TestInviteArguments() {
  Guest guest;
  StoreBE64(guest.At(kResults), 0, 0x0009000000000007);
  StoreBE64(guest.At(kResults), 8, 0x0009000000000008);
  PPCContext ctx = guest.Registers(0, 2, kResults, 0, kOverlapped);
  auto call = ReadInviteCall(ctx, guest.View());
  CHECK(call && call->overlapped == kOverlapped);
  CHECK(call && (call->xuids == std::vector<uint64_t>{0x0009000000000007, 0x0009000000000008}));
  const auto refused = [&guest](uint32_t count, uint32_t xuids, uint32_t overlapped) {
    PPCContext bad = guest.Registers(0, count, xuids, 0, overlapped);
    return !ReadInviteCall(bad, guest.View()) && bad.r3.u32 == 87;
  };
  CHECK(refused(0, kResults, kOverlapped));
  CHECK(refused(101, kResults, kOverlapped));
  CHECK(refused(1, 0, kOverlapped));
  CHECK(refused(1, kResults, kBase + kBytes));
}

struct Service {
  bool session = true;
  bool accepts = true;
  std::map<std::string, online::InviteDelivery> delivery;
  std::map<std::string, std::string> reasons;
  std::vector<std::string> sent;

  InviteRoutes Routes() {
    return {[this] { return session; },
            [this](const std::string& player) {
              sent.push_back(player);
              if (accepts) delivery[player] = online::InviteDelivery::kPending;
              return accepts;
            },
            [this](const std::string& player) { return delivery[player]; },
            [this](const std::string& player) { return reasons[player]; }};
  }
};

void TestInviteWaitsForSessionAndService() {
  const std::chrono::steady_clock::time_point start{};
  Service service;
  service.session = false;
  InviteDispatch dispatch({"A", "B"}, service.Routes(), start);
  CHECK(!dispatch.Ready(start) && service.sent.empty());
  service.session = true;
  CHECK(!dispatch.Ready(start));  // sent, not answered
  CHECK(!dispatch.Ready(start));
  CHECK((service.sent == std::vector<std::string>{"A", "B"}));
  service.delivery["A"] = online::InviteDelivery::kSent;
  CHECK(!dispatch.Ready(start));
  service.delivery["B"] = online::InviteDelivery::kSent;
  CHECK(dispatch.Ready(start) && dispatch.Result() == 0);
}

void TestInviteFailuresAreDelayed() {
  const std::chrono::steady_clock::time_point start{};
  const auto soon = start + InviteDispatch::kFailureDelay - std::chrono::milliseconds(1);
  const auto later = start + InviteDispatch::kFailureDelay;

  Service refused;
  InviteDispatch by_service({"A"}, refused.Routes(), start);
  CHECK(!by_service.Ready(start));
  refused.delivery["A"] = online::InviteDelivery::kFailed;
  CHECK(!by_service.Ready(soon));
  CHECK(by_service.Ready(later) && by_service.Result() == 1627);

  Service closed;
  closed.accepts = false;
  InviteDispatch not_sent({"A"}, closed.Routes(), start);
  CHECK(!not_sent.Ready(soon));
  CHECK(not_sent.Ready(later) && not_sent.Result() == 1627);
  CHECK(closed.sent.size() == 1);

  Service stranger;
  InviteDispatch not_a_friend({""}, stranger.Routes(), start);
  CHECK(not_a_friend.Ready(start) && not_a_friend.Result() == 1627);
  CHECK(stranger.sent.empty());

  Service mismatch;
  InviteDispatch refused_for_build({"A", "B"}, mismatch.Routes(), start);
  CHECK(!refused_for_build.Ready(start));
  mismatch.delivery["A"] = online::InviteDelivery::kSent;
  mismatch.delivery["B"] = online::InviteDelivery::kFailed;
  mismatch.reasons["B"] = "version_mismatch";
  CHECK(refused_for_build.Ready(start) && refused_for_build.Result() == 1627);
  CHECK(refused_for_build.FailureReason() == "version_mismatch");
  CHECK(not_a_friend.FailureReason() == "not_friends");

  Service silent;
  InviteDispatch unexplained({"A"}, silent.Routes(), start);
  CHECK(!unexplained.Ready(start));
  silent.delivery["A"] = online::InviteDelivery::kFailed;
  CHECK(unexplained.Ready(later) && unexplained.FailureReason() == "unreachable");

  Service never;
  never.session = false;
  InviteDispatch no_session({"A"}, never.Routes(), start);
  CHECK(!no_session.Ready(later));
  CHECK(no_session.Result() == 1627);  // what the caller reports when its time limit ends
}

void TestFriendListWatch() {
  const auto list = [](bool ana_online) {
    return std::vector<LiveFriend>{{0x9000000000000001ull, "Ana", ana_online}, {0x9000000000000002ull, "Bo", false}};
  };
  FriendListWatch watch;
  CHECK(watch.Changed(list(true)) == 0);  // the title has read no list yet
  watch.Handed(list(false));
  CHECK(watch.Changed(list(false)) == 0);
  CHECK(watch.Changed(list(true)) == kFriendsPresenceNotification);
  CHECK(watch.Changed(list(true)) == 0);  // announced once

  std::vector<LiveFriend> more = list(true);
  more.push_back({0x9000000000000003ull, "Cy", true});
  CHECK(watch.Changed(more) == kFriendAddedNotification);
  CHECK(watch.Changed(list(true)) == kFriendRemovedNotification);

  std::vector<LiveFriend> renamed = list(true);
  renamed[1].name = "Bob";
  CHECK(watch.Changed(renamed) == kFriendsPresenceNotification);
  watch.Handed(list(true));  // the title read a list: that is what it has now
  CHECK(watch.Changed(list(true)) == 0);
}

}  // namespace

void TestPermanentRefusalsCompleteAtOnceWithoutAnErrorTheTitleRetries() {
  const std::chrono::steady_clock::time_point start{};
  const auto later = start + InviteDispatch::kFailureDelay;
  for (const char* reason : {"version_mismatch", "content_missing", "content_mismatch", "getting_busy_mismatch",
                             "content_unknown", "content_unverified", "not_in_game", "not_friends"}) {
    CHECK(online::IsPermanentInviteRefusal(reason));
    Service service;
    InviteDispatch dispatch({"A"}, service.Routes(), start);
    CHECK(!dispatch.Ready(start));
    service.delivery["A"] = online::InviteDelivery::kFailed;
    service.reasons["A"] = reason;
    CHECK(dispatch.Ready(start));
    const InviteAnswer answer = dispatch.Answer();
    CHECK(answer.result == 1627 && answer.extended == 0);
    CHECK(service.sent.size() == 1);
  }
  for (const char* reason : {"unreachable", "busy", "party_full", "timeout", "rate_limited", "relay_unavailable", ""}) {
    CHECK(!online::IsPermanentInviteRefusal(reason));
    Service service;
    InviteDispatch dispatch({"A"}, service.Routes(), start);
    CHECK(!dispatch.Ready(start));
    service.delivery["A"] = online::InviteDelivery::kFailed;
    service.reasons["A"] = reason;
    CHECK(!dispatch.Ready(start) && dispatch.Ready(later));
    const InviteAnswer answer = dispatch.Answer();
    CHECK(answer.result == 1627 && answer.extended == 1627);
  }
  Service sent;
  InviteDispatch accepted({"A"}, sent.Routes(), start);
  CHECK(!accepted.Ready(start));
  sent.delivery["A"] = online::InviteDelivery::kSent;
  CHECK(accepted.Ready(start));
  const InviteAnswer ok = accepted.Answer();
  CHECK(ok.result == 0 && ok.extended == 0);
}

void TestFriendRecordsCarryWhyTheyCannotBeInvited() {
  Guest guest;
  CHECK(guest.Create({{0x0009000000000007, "Ana", true, "Game versions do not match"}, {0x0009000000000008, "Bo", true}}, 0, 100) == 0);
  PPCContext ctx = guest.Registers(guest.Handle(), kBuffer, 100 * kLiveFriendBytes, 0, kOverlapped);
  CHECK(guest.enumerators.Read(ctx, guest.View(), guest.Complete()).has_value());
  const uint8_t* first = guest.At(kBuffer);
  const std::string expected = "Game versions do not match";
  CHECK(LoadBE32(first, 64) == expected.size());
  std::string text;
  for (size_t i = 0; i < expected.size(); ++i) {
    CHECK(first[68 + i * 2] == 0);
    text += char(first[68 + i * 2 + 1]);
  }
  CHECK(text == expected && first[68 + expected.size() * 2] == 0 && first[68 + expected.size() * 2 + 1] == 0);
  CHECK(LoadBE32(first + kLiveFriendBytes, 64) == 0);

  guest.completed.clear();
  CHECK(guest.Create({{0x0009000000000007, std::string("Ana"), true, std::string(200, 'x')}}, 0, 100) == 0);
  ctx = guest.Registers(guest.Handle(), kBuffer, 100 * kLiveFriendBytes, 0, kOverlapped);
  CHECK(guest.enumerators.Read(ctx, guest.View(), guest.Complete()).has_value());
  CHECK(LoadBE32(guest.At(kBuffer), 64) == kLiveFriendPresenceChars - 1);
}

void TestFriendListWatchSeesAChangedStatus() {
  const auto list = [](const char* status) {
    return std::vector<LiveFriend>{{0x0009000000000001ull, "Ana", true, status}};
  };
  FriendListWatch watch;
  watch.Handed(list(""));
  CHECK(watch.Changed(list("")) == 0);
  CHECK(watch.Changed(list("In the launcher")) == kFriendsPresenceNotification);
  CHECK(watch.Changed(list("In the launcher")) == 0);
}

int main() {
  TestMarketplaceCounts();
  TestMuteListQueryMutesNobody();
  TestFriendRecords();
  TestEmptyPageAndPaging();
  TestOnlyOwnHandlesAreServed();
  TestRefusals();
  TestUnreadEnumeratorsAreBounded();
  TestInviteArguments();
  TestInviteWaitsForSessionAndService();
  TestInviteFailuresAreDelayed();
  TestFriendListWatch();
  TestPermanentRefusalsCompleteAtOnceWithoutAnErrorTheTitleRetries();
  TestFriendRecordsCarryWhyTheyCannotBeInvited();
  TestFriendListWatchSeesAChangedStatus();
  return check::Finish("online_live_calls_tests");
}

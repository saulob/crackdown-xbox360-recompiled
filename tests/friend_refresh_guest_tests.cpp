// Executes the title's own friend-list state machine (tests/guest/friends_*.guest): after it has read the list it reads
// it again only on an XN_FRIENDS notification or on a timer, so the notifications the port broadcasts decide whether a
// friend who comes online is ever shown.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <vector>

#include "be_bytes.h"
#include "check.h"
#include "guest/guest_world.h"
#include "live_calls.h"
#include "player_match.h"

using namespace crackdown;
using namespace guest_test;

namespace {

constexpr uint32_t kObject = kHeap + 0x1000;
constexpr uint32_t kProfiles = kHeap + 0x4000;
constexpr uint32_t kListener = 0x7001;
constexpr uint32_t kStateAt = kObject + 4;
constexpr uint32_t kListenerAt = kObject + 8;
constexpr uint32_t kListReadAt = kObject + 96;
constexpr uint32_t kIdle = 0;
constexpr uint32_t kReading = 1;

struct World {
  uint8_t* base = nullptr;
  std::deque<uint32_t> notifications;
  int enumerations = 0;

  uint8_t* At(uint32_t address) const { return base + address; }
};

World g;

void Reset(bool list_already_read) {
  uint8_t* base = g.base;
  std::memset(base + kHeap, 0, 0x10000);
  g = World{};
  g.base = base;
  StoreBE32(g.At(kStateAt), 0, kIdle);
  StoreBE32(g.At(kListenerAt), 0, kListener);
  g.At(kListReadAt)[0] = list_already_read ? 1 : 0;
}

uint32_t State() { return LoadBE32(g.At(kStateAt), 0); }

void Step(int times = 1) {
  for (int i = 0; i < times; ++i) {
    PPCContext ctx = Registers(kObject);
    step(ctx, g.base);
  }
}

void TestListAlreadyReadIsNotReadAgainWithoutANotification() {
  Reset(true);
  Step(5);
  CHECK(State() == kIdle && g.enumerations == 0);
}

void TestEveryFriendsNotificationMakesTheTitleReadTheListAgain() {
  for (const uint32_t id : {kFriendsPresenceNotification, kFriendAddedNotification, kFriendRemovedNotification}) {
    Reset(true);
    g.notifications.push_back(id);
    Step();
    CHECK(State() == kReading && g.enumerations == 0);
    Step();
    CHECK(g.enumerations == 1);
  }
}

void TestOtherNotificationsLeaveTheListAlone() {
  Reset(true);
  g.notifications = {kInviteAcceptedNotification, kLiveConnectionNotification, 0x04000004};
  Step(3);
  CHECK(State() == kIdle && g.enumerations == 0);
}

void TestTitleThatHasNotReadTheListReadsItWithoutANotification() {
  Reset(false);
  Step(2);
  CHECK(g.enumerations == 1);
}

// The port's own change detection feeds the title the notification it polls for.
void TestAFriendComingOnlineReachesTheTitle() {
  FriendListWatch watch;
  const std::vector<LiveFriend> before{{0x9000000000000001ull, "Ana", false}};
  watch.Handed(before);
  Reset(true);
  const std::vector<LiveFriend> after{{0x9000000000000001ull, "Ana", true}};
  const uint32_t id = watch.Changed(after);
  CHECK(id != 0);
  g.notifications.push_back(id);
  Step(2);
  CHECK(g.enumerations == 1);
  CHECK(watch.Changed(after) == 0);
}

}  // namespace

REX_EXTERN(profile_manager) {
  StoreBE32(g.At(kProfiles), 16, 0);
  ctx.r3.u64 = kProfiles;
}
REX_EXTERN(profile_state) { ctx.r3.u64 = 2; }
REX_EXTERN(notify_next) {
  if (ctx.r3.u32 != kListener || g.notifications.empty() || g.notifications.front() != ctx.r4.u32) {
    ctx.r3.u64 = 0;
    return;
  }
  g.notifications.pop_front();
  ctx.r3.u64 = 1;
}
REX_EXTERN(clock) { StoreBE64(g.At(ctx.r3.u32), 0, 1000); }
REX_EXTERN(elapsed) { ctx.f1.f64 = 0.0; }
REX_EXTERN(timer_reset) {}
REX_EXTERN(timer_arm) {}
REX_EXTERN(singleton) { ctx.r3.u64 = kProfiles; }
REX_EXTERN(enumerate) {
  ++g.enumerations;
  ctx.r3.u64 = 0;
}

void GuestUnexpected(const char* symbol) {
  std::fprintf(stderr, "FAIL: the guest took a path the test does not provide: %s\n", symbol);
  std::exit(1);
}

void GuestIndirectCall(PPCContext&, u8*, u32 target) {
  std::fprintf(stderr, "FAIL: unexpected virtual call %08X\n", target);
  std::exit(1);
}

int main() {
  g.base = ReserveGuestMemory();
  if (!g.base) {
    std::fprintf(stderr, "FAIL: no guest address space\n");
    return 1;
  }
  TestListAlreadyReadIsNotReadAgainWithoutANotification();
  TestEveryFriendsNotificationMakesTheTitleReadTheListAgain();
  TestOtherNotificationsLeaveTheListAlone();
  TestTitleThatHasNotReadTheListReadsItWithoutANotification();
  TestAFriendComingOnlineReachesTheTitle();
  return check::Finish("friend_refresh_guest_tests");
}

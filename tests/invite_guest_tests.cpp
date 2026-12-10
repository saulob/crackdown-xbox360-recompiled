// Executes the title's own loop that reads accepted-invite info (tests/guest/invite_*.guest) against the production
// one-shot answer. The title reads until the call fails, so an answer that never runs out spins the game thread
// without a frame.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>

#include "be_bytes.h"
#include "check.h"
#include "guest/guest_world.h"
#include "online/protocol.h"
#include "player_match.h"

using namespace crackdown;
using namespace guest_test;

namespace {

constexpr uint32_t kObject = kHeap + 0x1000;
constexpr uint32_t kProfiles = kHeap + 0x4000;
constexpr uint32_t kPollFlag = kObject - 132;
constexpr uint32_t kHandlerFlag = kObject - 131;
constexpr uint32_t kHandler = kObject - 40;
constexpr uint32_t kVtable = kHeap + 0x5000;
constexpr uint32_t kHandleInvite = 0x40;  // stand-in vtable entry of the title's invite handler
constexpr uint32_t kMostReads = 50;
constexpr uint64_t kSelf = 0x0009000000001234;
const std::string kSession = "e1b141fc780e6e45";

struct RunawayRead {};

struct World {
  uint8_t* base = nullptr;
  std::optional<online::AcceptedInvite> accepted;
  bool answer_every_time = false;  // the answer before the fix
  int notifications = 0;
  int reads = 0;
  int handled = 0;
  uint64_t handled_session = 0;
  uint32_t handled_title = 0;

  uint8_t* At(uint32_t address) const { return base + address; }
};

World g;

online::AcceptedInvite Ready() {
  online::AcceptedInvite invite;
  invite.generation = 1;
  invite.session = kSession;
  invite.host = "HOST-1234";
  invite.ready = true;
  invite.joined = true;
  return invite;
}

void Reset(uint8_t poll_flag) {
  uint8_t* base = g.base;
  std::memset(base + kHeap, 0, 0x10000);
  g = World{};
  g.base = base;
  g.At(kPollFlag)[0] = poll_flag;
  StoreBE32(g.At(kHandler), 0, kVtable);
  StoreBE32(g.At(kVtable), 4, kHandleInvite);
}

void RunDrain() {
  PPCContext ctx = Registers(kObject);
  drain(ctx, g.base);
}

// The title is told once and keeps nothing it needs from the service: the handler gets a copy of the info.
void TestNotifiedTitleReadsTheInfoOnceAndStops() {
  Reset(0);
  g.accepted = Ready();
  g.notifications = 1;
  RunDrain();
  CHECK(g.reads == 1 && g.handled == 1);
  CHECK(g.handled_title == kCrackdownTitleId && g.handled_session == SessionIdValue(kSession));
  CHECK(g.accepted && g.accepted->info_taken);  // the join still reads the invite itself
  CHECK(g.At(kPollFlag)[0] == 0 && g.At(kHandlerFlag)[0] == 1);
}

// The poll flag set (the title checks for an invitation it was started from) ends when the read finally fails.
void TestPollingTitleStopsWhenTheInviteWasHandedOver() {
  Reset(1);
  g.accepted = Ready();
  RunDrain();
  CHECK(g.reads == 2 && g.handled == 1);
  CHECK(g.At(kPollFlag)[0] == 0);
}

void TestPollingTitleWithNothingToHandOverStopsAtOnce() {
  Reset(1);
  RunDrain();
  CHECK(g.reads == 1 && g.handled == 0 && g.At(kPollFlag)[0] == 0);
  Reset(1);
  g.accepted = Ready();
  g.accepted->ready = false;  // the host's advertisement is not read yet
  RunDrain();
  CHECK(g.reads == 1 && g.handled == 0);
}

void TestNextAcceptedInviteIsHandedOverAgain() {
  Reset(1);
  g.accepted = Ready();
  RunDrain();
  CHECK(g.handled == 1);
  online::AcceptedInvite next = Ready();
  next.generation = 2;
  next.session = "0011223344556677";
  g.accepted = next;
  g.At(kPollFlag)[0] = 1;
  RunDrain();
  CHECK(g.handled == 2 && g.handled_session == SessionIdValue("0011223344556677"));
}

// The answer before the fix: an invite that stays ready and is handed over on every read never lets the loop end.
void TestAnswerThatNeverRunsOutSpinsTheTitle() {
  Reset(1);
  g.accepted = Ready();
  g.answer_every_time = true;
  bool spun = false;
  try {
    RunDrain();
  } catch (const RunawayRead&) {
    spun = true;
  }
  CHECK(spun && g.reads > int(kMostReads));
}

}  // namespace

REX_EXTERN(profile_manager) {
  StoreBE32(g.At(kProfiles), 16, 0);
  ctx.r3.u64 = kProfiles;
}
REX_EXTERN(profile_state) { ctx.r3.u64 = 2; }
REX_EXTERN(notify_next) {
  if (g.notifications <= 0) {
    ctx.r3.u64 = 0;
    return;
  }
  --g.notifications;
  ctx.r3.u64 = 1;
}

REX_EXTERN(invite_info) {
  if (++g.reads > int(kMostReads)) throw RunawayRead{};
  const std::optional<online::AcceptedInvite> invite =
      g.answer_every_time ? g.accepted : online::TakeInviteInfo(g.accepted);
  if (!invite) {
    ctx.r3.u64 = 0x80004005;
    return;
  }
  WriteInviteInfo(g.At(ctx.r4.u32), kSelf, VirtualXuid(invite->host), 0, invite->session);
  ctx.r3.u64 = 0;
}

void GuestUnexpected(const char* symbol) {
  std::fprintf(stderr, "FAIL: the guest took a path the test does not provide: %s\n", symbol);
  std::exit(1);
}

void GuestIndirectCall(PPCContext& ctx, u8*, u32 target) {
  if (target != kHandleInvite) {
    std::fprintf(stderr, "FAIL: unexpected virtual call %08X\n", target);
    std::exit(1);
  }
  ++g.handled;
  const uint8_t* info = g.At(ctx.r4.u32);
  g.handled_title = LoadBE32(info, 16);
  g.handled_session = LoadBE64(info, 20);
}

int main() {
  g.base = ReserveGuestMemory();
  if (!g.base) {
    std::fprintf(stderr, "FAIL: no guest address space\n");
    return 1;
  }
  TestNotifiedTitleReadsTheInfoOnceAndStops();
  TestPollingTitleStopsWhenTheInviteWasHandedOver();
  TestPollingTitleWithNothingToHandOverStopsAtOnce();
  TestNextAcceptedInviteIsHandedOverAgain();
  TestAnswerThatNeverRunsOutSpinsTheTitle();
  return check::Finish("invite_guest_tests");
}

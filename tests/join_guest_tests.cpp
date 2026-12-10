// Executes the game's own QoS probe poll on what the production code gives an invited guest (the search-by-ID answer
// for the accepted invite, then the QoS lookup of the host address in it), and the game's keystroke wrapper behind the
// production overlay input gate.
// The functions named `host` in tests/guest/join_*.guest, XamInputGetKeystrokeEx among them, are stand-ins, and so is the
// achievements overlay's gate.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

#include "achievements_input.h"
#include "be_bytes.h"
#include "cheat_menu_input.h"
#include "check.h"
#include "guest/guest_world.h"
#include "guest_hooks.h"
#include "online/protocol.h"
#include "player_match.h"
#include "player_match_net.h"

using namespace crackdown;
using namespace guest_test;

namespace {

constexpr uint32_t kEntry = kHeap + 0x1000;
constexpr uint32_t kSearchResult = kHeap + 0x2000;
constexpr uint32_t kQos = kHeap + 0x4000;
constexpr uint32_t kKeystroke = kHeap + 0x6000;
constexpr uint32_t kBlocks = kHeap + 0x100000;
constexpr uint32_t kAllocate = 0x20;  // stand-in vtable entry of the title's block allocator
constexpr uint32_t kSessionInfoBytes = 60;
constexpr uint32_t kEntryInfoOffset = 76;
constexpr uint32_t kXnAddrInInfo = 8;
constexpr uint32_t kHostState = 1;
constexpr uint64_t kHostXuid = 0x0009000000004321;
const std::string kHostCode = "HOST-1234";
const std::string kSession = "a42764b306872588";

struct Keystroke {
  uint16_t key;
  uint16_t flags;
};

constexpr uint16_t kPadA = 0x5800;
constexpr uint16_t kPadB = 0x5801;
constexpr uint16_t kPadDown = 0x5811;
constexpr uint16_t kKeyDown = 0x1;
constexpr uint16_t kKeyUp = 0x2;
constexpr uint32_t kErrorEmpty = 0x10D2;

struct World {
  uint8_t* base = nullptr;
  std::deque<Keystroke> keystrokes;  // the runtime's queue
  bool achievements_held = false;
  uint32_t next_block = kBlocks;
  uint32_t reader_errors = 0;

  uint8_t* At(uint32_t address) const { return base + address; }
  uint32_t Load(uint32_t address) const { return LoadBE32(At(address), 0); }
  void Store(uint32_t address, uint32_t value) const { StoreBE32(At(address), 0, value); }
  uint32_t Allocate(uint32_t bytes) {
    const uint32_t block = next_block;
    next_block += (bytes + 31) & ~15u;
    CHECK(next_block < kHeap + kHeapBytes);
    std::memset(At(block), 0, bytes);
    return block;
  }
};

World g;

void Put32(std::vector<uint8_t>& out, uint32_t value) {
  for (int shift = 24; shift >= 0; shift -= 8) out.push_back(uint8_t(value >> shift));
}

// QoS listen data laid out as the host's own writer leaves it: one chunk of type 23 holding the build, the host's
// session state, its name and its XUID.
std::vector<uint8_t> HostListenData() {
  std::vector<uint8_t> payload;
  Put32(payload, 0x08000001);
  Put32(payload, kHostState);
  const std::string name = "Host";
  payload.push_back(0);
  payload.push_back(uint8_t(name.size()));
  for (const char c : name) {
    payload.push_back(0);
    payload.push_back(uint8_t(c));
  }
  Put32(payload, uint32_t(kHostXuid >> 32));
  Put32(payload, uint32_t(kHostXuid));
  uint8_t sum = 0;
  for (const uint8_t b : payload) sum ^= b;
  std::vector<uint8_t> data;
  Put32(data, 0x4352414B);
  Put32(data, 4);
  Put32(data, 23);
  Put32(data, sum);
  Put32(data, uint32_t(payload.size()));
  data.insert(data.end(), payload.begin(), payload.end());
  return data;
}

online::AcceptedInvite Invite(bool with_host_data) {
  online::AcceptedInvite invite;
  invite.generation = 1;
  invite.session = kSession;
  invite.host = kHostCode;
  invite.host_name = "Host";
  invite.ready = true;
  invite.joined = true;
  if (with_host_data) invite.qos = online::HexOf(HostListenData());
  return invite;
}

// What the title holds once its search-by-ID and QoS lookup for the invite returned: the result's session info copied
// into a probe entry whose lookup is under way.
void ProbeInvite(const online::AcceptedInvite& invite) {
  uint8_t* base = g.base;
  std::memset(base + kHeap, 0, kHeapBytes);
  g = World{};
  g.base = base;
#ifndef block_take
  g.Store(qos_allocator + 8, kAllocate);
#endif
  const online::PlayerMatchAd ad = online::InviteAd(invite);
  CHECK(WriteSearchByIdResult(g.At(kSearchResult), kSearchResult, kSearchByIdBytes, ad));
  CHECK(g.Load(kSearchResult) == 1u);
  std::memcpy(g.At(kEntry + kEntryInfoOffset), g.At(g.Load(kSearchResult + 4)), kSessionInfoBytes);
  const uint8_t* xnaddr = g.At(kEntry + kEntryInfoOffset + kXnAddrInInfo);
  CHECK(XnAddrXuid(xnaddr) == VirtualXuid(kHostCode));
  const std::vector<QosTarget> targets{QosTargetFor(xnaddr, {ad})};
  WriteQosResult(g.At(kQos), kQos, targets);
  g.Store(kEntry + 148, kQos);
  g.Store(kEntry + 12, 1);
  g.At(kEntry)[152] = 1;
  PPCContext ctx = Registers(kEntry);
  qos_poll(ctx, g.base);
}

void TestInvitedHostPassesTheTitlesProbe() {
  ProbeInvite(Invite(true));
  CHECK(g.At(kEntry)[16] == 1);
  CHECK(g.At(kEntry)[17] == 0);
  CHECK(g.Load(kEntry + 12) == 2u);
  CHECK(g.Load(kEntry + 56) == kHostState);
  CHECK(LoadBE64(g.At(kEntry), 64) == kHostXuid);
  CHECK(g.reader_errors == 0u);
}

// The invite as it reached the game before: the probe fails, so the title's search-by-ID starts again and never joins.
void TestInviteWithoutHostDataFailsTheTitlesProbe() {
  ProbeInvite(Invite(false));
  CHECK(g.At(kEntry)[16] == 0);
  CHECK(g.At(kEntry)[17] == 1);
  CHECK(g.Load(kEntry + 12) == 0u);
}

// ---- The game's keystroke reads behind an overlay ----

uint32_t GameReadsKeystroke() {
  std::memset(g.At(kKeystroke), 0xCC, 8);
  PPCContext ctx = Registers(0, 0, kKeystroke);
  keystroke(ctx, g.base);
  return ctx.r3.u32;
}

uint16_t ReadKey() { return LoadBE16(g.At(kKeystroke), 0); }

void TestKeystrokesReachTheGameWithoutAnOverlay() {
  g.keystrokes = {{kPadA, kKeyDown}};
  CHECK(GameReadsKeystroke() == 0 && ReadKey() == kPadA);
  CHECK(GameReadsKeystroke() == kErrorEmpty);
}

// What is pressed in the Guide or the cheat menu (A to accept, B, the D-pad, keyboard keys mapped to the pad) is taken
// while it is up and never replays into the menu behind it.
void TestOverlayTakesEveryKeystrokeUntilItReleasesTheController() {
  cheats::SetMenuInputOpen(true);
  g.keystrokes = {{kPadDown, kKeyDown}, {kPadDown, kKeyUp}, {kPadA, kKeyDown}, {kPadA, kKeyUp}, {kPadB, kKeyDown}};
  CHECK(GameReadsKeystroke() == kErrorEmpty && ReadKey() == 0);
  CHECK(g.keystrokes.empty());
  g.keystrokes = {{kPadA, kKeyUp}};  // released while the Guide closes
  CHECK(GameReadsKeystroke() == kErrorEmpty && g.keystrokes.empty());
  cheats::SetMenuInputOpen(false);
  CHECK(GameReadsKeystroke() == kErrorEmpty);
  g.keystrokes = {{kPadB, kKeyDown}};
  CHECK(GameReadsKeystroke() == 0 && ReadKey() == kPadB);
}

void TestAchievementsOverlayAlsoHoldsKeystrokes() {
  g.achievements_held = true;
  g.keystrokes = {{kPadB, kKeyDown}};
  CHECK(GameReadsKeystroke() == kErrorEmpty && g.keystrokes.empty());
  g.achievements_held = false;
  g.keystrokes = {{kPadA, kKeyDown}};
  CHECK(GameReadsKeystroke() == 0 && ReadKey() == kPadA);
}

}  // namespace

bool crackdown::AchievementsHoldInput() { return g.achievements_held; }

REX_EXTERN(keystroke) { crackdown::hooks::FilterKeystroke(ctx, base, keystroke_original); }
REX_EXTERN(keystroke_ex) {
  if (g.keystrokes.empty()) {
    ctx.r3.u64 = kErrorEmpty;
    return;
  }
  const Keystroke next = g.keystrokes.front();
  g.keystrokes.pop_front();
  uint8_t* out = g.At(ctx.r5.u32);
  std::memset(out, 0, 8);
  StoreBE16(out, 0, next.key);
  StoreBE16(out, 4, next.flags);
  ctx.r3.u64 = 0;
}

void GuestUnexpected(const char* symbol) {
  std::fprintf(stderr, "FAIL: the guest took a path the test does not provide: %s\n", symbol);
  std::exit(1);
}

// Base allocates the reader's copy through its allocator object, then takes the block from the answer.
void GuestIndirectCall(PPCContext& ctx, u8*, u32 target) {
  if (target != kAllocate) {
    std::fprintf(stderr, "FAIL: unexpected virtual call %08X\n", target);
    std::exit(1);
  }
  ctx.r3.u64 = 1;
}

REX_EXTERN(trace) {}
REX_EXTERN(qos_budget) { ctx.r3.u64 = 0; }
REX_EXTERN(guest_time) { StoreBE64(g.At(ctx.r3.u32), 0, 1); }
REX_EXTERN(string_clear) {}
REX_EXTERN(string_push) {}
REX_EXTERN(string_init) {}
#ifdef block_take
REX_EXTERN(block_take) { ctx.r3.u64 = g.Allocate(ctx.r3.u32 + 64); }
#else
REX_EXTERN(block_take_a) { g.Store(ctx.r3.u32, g.Allocate(0x1000)); }
REX_EXTERN(block_take_b) { g.Store(ctx.r3.u32, g.Allocate(0x1000)); }
#endif
REX_EXTERN(delete_a) {}
REX_EXTERN(delete_b) {}
REX_EXTERN(reader_base_close) {}
REX_EXTERN(error_a) {
  ++g.reader_errors;
  ctx.r3.u64 = g.Allocate(64);
}
REX_EXTERN(error_b) { ctx.r3.u64 = g.Allocate(64); }
REX_EXTERN(error_c) { ctx.r3.u64 = g.Allocate(64); }
REX_EXTERN(error_release) {}

int main() {
  g.base = ReserveGuestMemory();
  if (!g.base) {
    std::fprintf(stderr, "FAIL: no guest address space\n");
    return 1;
  }
  TestInvitedHostPassesTheTitlesProbe();
  TestInviteWithoutHostDataFailsTheTitlesProbe();
  TestKeystrokesReachTheGameWithoutAnOverlay();
  TestOverlayTakesEveryKeystrokeUntilItReleasesTheController();
  TestAchievementsOverlayAlsoHoldsKeystrokes();
  return check::Finish("join_guest_tests");
}

// Executes the game's own invitation queue, XInviteSend wrapper, search result parser and session network step against
// the production code.
// The functions named `host` in tests/guest/coop_*.guest and the kernel imports are stand-ins.
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <new>
#include <optional>
#include <string>
#include <vector>

#include "be_bytes.h"
#include "check.h"
#include "guest/guest_world.h"
#include "live_calls.h"
#include "netplay/guest_sockets.h"
#include "player_match.h"

using namespace crackdown;
using namespace guest_test;
using std::chrono::milliseconds;
namespace np = crackdown::netplay;

namespace {

constexpr uint32_t kInvites = kHeap + 0x1000;
constexpr uint32_t kQueueMap = kHeap + 0x1200;
constexpr uint32_t kEntry = kHeap + 0x1400;
constexpr uint32_t kProfiles = kHeap + 0x1600;
constexpr uint32_t kSearch = kHeap + 0x2000;
constexpr uint32_t kSearchBuffer = kHeap + 0x10000;
constexpr uint32_t kSearchCapacity = 0x8000;
constexpr uint32_t kBlocks = kHeap + 0x100000;
constexpr uint32_t kTitleWorkspaceBytes = 0x80000;  // the title's XEX header
constexpr uint64_t kFriendXuid = 0x0009000000001234;
constexpr uint32_t kFrameMs = 33;

// Stand-in vtable entries of the search fields.
constexpr uint32_t kSayYes = 0x10;
constexpr uint32_t kSayNo = 0x14;
constexpr uint32_t kReadInt32 = 0x18;
constexpr uint32_t kReadInt64 = 0x1C;

struct Field {
  uint32_t id;
  uint32_t object;
};

struct World {
  uint8_t* base = nullptr;
  uint32_t next_block = kBlocks;
  std::chrono::steady_clock::time_point now{};

  bool production = true;
  bool session_known = true;
  online::InviteDelivery answer = online::InviteDelivery::kSent;
  std::string reason;
  std::unique_ptr<InviteDispatch> dispatch;
  uint32_t overlapped = 0;
  std::vector<std::string> sent;
  uint32_t sends_requested = 0;
  uint32_t io_requests = 0;
  uint32_t xam_failures = 0;
  uint32_t xam_bytes = 0;
  std::map<uint32_t, uint32_t> xam_blocks;
  uint32_t popped = 0;

  std::vector<uint32_t> field_ids;
  std::vector<std::vector<Field>> results;
  std::vector<uint32_t> released;
  uint32_t current = 0;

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

void ResetWorld() {
  uint8_t* base = g.base;
  std::memset(base + kHeap, 0, kHeapBytes);
  g.~World();
  new (&g) World();
  g.base = base;
}

GuestView View() {
  return [](uint32_t address, uint32_t bytes, bool) -> uint8_t* {
    const uint64_t end = uint64_t(address) + bytes;
    return address >= kHeap && end <= uint64_t(kHeap) + kHeapCommit ? g.At(address) : nullptr;
  };
}

void Complete(uint32_t overlapped, uint32_t result, uint32_t extended) {
  g.Store(overlapped + 24, extended);
  g.Store(overlapped, result);
}

void Complete(uint32_t overlapped, uint32_t result) { Complete(overlapped, result, result); }

void Call(PPCFunc* function, PPCContext ctx) { function(ctx, g.base); }

// ---- The invitation queue ----

// One queued invitation, as the title's invite button leaves it.
void QueueInvite() {
  ResetWorld();
  g.Store(kProfiles + 16, 0);
  g.Store(kInvites + 16, kQueueMap);
  g.Store(kInvites + 20, 4);
  g.Store(kInvites + 24, 0);
  g.Store(kInvites + 28, 1);
  g.Store(kQueueMap, kEntry);
  StoreBE64(g.At(kEntry), 0, kFriendXuid);
  g.Store(kEntry + 28, 0);  // empty message
  g.Store(kEntry + 32, 7);  // held inside the string
}

uint32_t QueueState() { return g.Load(kInvites + 8); }
uint32_t Queued() { return g.Load(kInvites + 28); }

// One frame: the title's send or completion step, then the runtime's pending completions.
void InviteFrame() {
  if (QueueState() == 0) {
    Call(invite_send_step, Registers(kInvites));
  } else if (QueueState() == 1) {
    Call(invite_result_step, Registers(kInvites));
  }
  g.now += milliseconds(kFrameMs);
  if (g.dispatch && g.dispatch->Ready(g.now)) {
    const InviteAnswer answer = g.dispatch->Answer();
    Complete(g.overlapped, answer.result, answer.extended);
    g.dispatch.reset();
  }
}

void Frames(uint32_t count) {
  for (uint32_t i = 0; i < count; ++i) InviteFrame();
}

// Base puts a failed invitation back in its queue and resends it; TU6 drops it and pauses.
#ifdef queue_push
constexpr bool kTitleRetries = true;
#else
constexpr bool kTitleRetries = false;
#endif

void TestOriginalWrapperExhaustsTheTitleWorkspace() {
  QueueInvite();
  g.production = false;
  Frames(400);
  const uint32_t fit = kTitleWorkspaceBytes / 0xE82C;
  CHECK(fit == 8);
  CHECK(g.xam_blocks.size() == (kTitleRetries ? fit : 1));
  CHECK(g.io_requests == (kTitleRetries ? fit : 1));
  if (kTitleRetries) {
    CHECK(g.xam_failures >= 180);  // every later frame asks again
    CHECK(Queued() == 1);
  } else {
    CHECK(g.xam_failures == 0);
    CHECK(Queued() == 0);
  }
}

void TestInvitationIsSentOnce() {
  QueueInvite();
  g.session_known = false;
  Frames(20);
  CHECK(g.sent.empty());
  CHECK(QueueState() == 1);  // still pending, not failed
  g.session_known = true;
  Frames(4);
  CHECK((g.sent == std::vector<std::string>{"FRIEND"}));
  CHECK(Queued() == 0);
  CHECK(g.sends_requested == 1);
  CHECK(g.xam_blocks.empty() && g.xam_failures == 0 && g.io_requests == 0);
}

void TestRefusedInvitationIsNotRepeatedEveryFrame() {
  QueueInvite();
  g.answer = online::InviteDelivery::kFailed;
  const uint32_t frames = uint32_t(30'000 / kFrameMs);
  Frames(frames);
  const uint32_t most = uint32_t(30 / InviteDispatch::kFailureDelay.count()) + 1;
  CHECK(g.sends_requested >= 1 && g.sends_requested <= most);
  CHECK(Queued() == (kTitleRetries ? 1u : 0u));
  CHECK(g.xam_blocks.empty() && g.xam_failures == 0);
}

void RunUntilSettled(uint32_t seconds) { Frames(uint32_t(seconds * 1000 / kFrameMs)); }

// A refusal retrying cannot change completes at once and leaves the queue: the title never resends it.
void TestPermanentRefusalsTerminateTheInvitation() {
  for (const char* reason : {"version_mismatch", "content_missing", "content_mismatch", "getting_busy_mismatch",
                             "content_unknown", "content_unverified", "not_in_game", "not_friends"}) {
    QueueInvite();
    g.answer = online::InviteDelivery::kFailed;
    g.reason = reason;
    Frames(4);
    CHECK(g.sends_requested == 1);
    CHECK(Queued() == 0);
    CHECK(g.Load(kInvites + 48) != 997 && g.Load(kInvites + 48) != 0);
    CHECK(g.Load(kInvites + 48 + 24) == 0);
    RunUntilSettled(30);
    CHECK(g.sends_requested == 1 && Queued() == 0);
    CHECK(g.xam_blocks.empty() && g.xam_failures == 0);
  }
}

void TestATransientFailureKeepsTheTitlesOwnRetry() {
  for (const char* reason : {"unreachable", "busy", "party_full", "timeout"}) {
    QueueInvite();
    g.answer = online::InviteDelivery::kFailed;
    g.reason = reason;
    Frames(4);
    CHECK(g.Load(kInvites + 48) == 997);
    RunUntilSettled(30);
    const uint32_t most = uint32_t(30 / InviteDispatch::kFailureDelay.count()) + 1;
    CHECK(g.sends_requested >= 2 || !kTitleRetries);
    CHECK(g.sends_requested <= most);
    CHECK(Queued() == (kTitleRetries ? 1u : 0u));
  }
}

void TestAnExplicitRetryAfterTheCompatibilityChangesIsSent() {
  QueueInvite();
  g.answer = online::InviteDelivery::kFailed;
  g.reason = "version_mismatch";
  Frames(4);
  CHECK(Queued() == 0 && g.sent.size() == 1);

  g.answer = online::InviteDelivery::kSent;
  g.reason.clear();
  g.Store(kInvites + 8, 0);
  g.Store(kInvites + 24, 0);
  g.Store(kInvites + 28, 1);
  g.Store(kQueueMap, kEntry);
  Frames(4);
  CHECK(g.sends_requested == 2 && g.sent.size() == 2 && Queued() == 0);
  CHECK(g.Load(kInvites + 48) == 0 && g.Load(kInvites + 48 + 24) == 0);
}

void TestARefusedInvitationLeavesTheNextOneInTheQueue() {
  QueueInvite();
  g.Store(kQueueMap + 4, kEntry + 0x100);
  StoreBE64(g.At(kEntry + 0x100), 0, kFriendXuid + 1);
  g.Store(kEntry + 0x100 + 28, 0);
  g.Store(kEntry + 0x100 + 32, 7);
  g.Store(kInvites + 28, 2);
  g.answer = online::InviteDelivery::kFailed;
  g.reason = "content_missing";
  Frames(2);
  CHECK(g.sends_requested == 1 && Queued() == 1);
  if (kTitleRetries) {
    Frames(4);
    CHECK(g.sends_requested == 2 && Queued() == 0);
  }
}

void TestRepeatedInvitationsDoNotGrow() {
  QueueInvite();
  for (uint32_t i = 0; i < 100; ++i) {
    g.Store(kInvites + 8, 0);
    g.Store(kInvites + 24, 0);
    g.Store(kInvites + 28, 1);
    Frames(3);
    CHECK(Queued() == 0);
  }
  CHECK(g.sends_requested == 100);
  CHECK(g.xam_blocks.empty() && g.xam_bytes == 0);
}

// ---- The search results ----

// Every context and property the title's search result keeps a field for.
const std::vector<SessionValue>& HostValues() {
  static const std::vector<SessionValue> values = {
      {0x00000008, 1},          {0x00000009, 2},          {0x0000000A, 3},          {0x0000000B, 1},
      {0x0000000C, 4},          {0x0000000D, 2},          {0x0000000E, 0},          {0x0000000F, 5},
      {0x00000012, 1},          {0x00000013, 6},          {0x0000800A, 1},          {0x0000800B, 1},
      {0x1000000F, 7},          {0x10000010, 0x00A1B2C3}, {0x1000022F, 3},          {0x10000230, 4},
      {0x10000231, 2},          {0x10000232, 1},          {0x10000233, 5},          {0x2000022E, 0x1122334455667788},
      {0x20000047, 0x0054006500730074}, {0x20000048, 0x002D006100000000}};
  return values;
}

void BuildSearch(uint32_t result_count) {
  ResetWorld();
  std::vector<online::PlayerMatchAd> ads(result_count);
  for (uint32_t i = 0; i < result_count; ++i) {
    SessionValues values;
    for (const SessionValue& v : HostValues()) StoreSessionValue(values, v.id, v.value + (v.id == 0x1000022F ? i : 0));
    ads[i].session = "00112233445566" + std::string(1, char('7' + i)) + "7";
    ads[i].player = "PLAYER" + std::to_string(i);
    ads[i].name = "Host";
    ads[i].attributes = EncodeSessionValues(values);
  }
  for (const SessionValue& v : HostValues()) g.field_ids.push_back(v.id);
  CHECK(WriteSearchResults(g.At(kSearchBuffer), kSearchBuffer, kSearchCapacity, 8, ads) == result_count);
  g.Store(kSearch + 16, kSearchBuffer);
  g.Store(kSearch + 24, 0);
}

void CheckResultFields(const std::vector<Field>& fields, uint32_t index) {
  CHECK(fields.size() == HostValues().size());
  for (size_t i = 0; i < fields.size() && i < HostValues().size(); ++i) {
    const SessionValue expected = HostValues()[i];
    const uint32_t object = fields[i].object;
    const uint64_t value = expected.value + (expected.id == 0x1000022F ? index : 0);
    if (SessionContext(expected.id)) {
      CHECK(g.At(object)[16] == 1);
      CHECK(g.Load(object + 8) == expected.id);
      CHECK(g.Load(object + 12) == uint32_t(value));
    } else {
      CHECK(g.At(object)[8] == 1);
      CHECK(g.Load(object + 12) == expected.id);
      if (SessionValueBytes(expected.id) == 8) {
        CHECK(LoadBE64(g.At(object + 16), 0) == value);
      } else {
        CHECK(g.Load(object + 16) == uint32_t(value));
      }
    }
  }
}

void TestTitleReadsEveryHostValue() {
  BuildSearch(3);
  Call(search_step, Registers(kSearch));
  CHECK(g.results.size() == 3);
  for (uint32_t i = 0; i < g.results.size(); ++i) {
    CheckResultFields(g.results[i], i);
    // The title copies XSESSION_INFO into its result.
    const uint32_t info = kSearchBuffer + kSearchHeaderBytes + i * kSearchResultBytes;
    CHECK(i < g.released.size() &&
          std::memcmp(g.At(g.released[i] + 8), g.At(info), kSessionInfoBytes) == 0);
  }
  CHECK(g.Load(kSearch + 12) == 2);
}

void TestTitleReadsAHostWithoutValues() {
  BuildSearch(1);
  std::vector<online::PlayerMatchAd> ads(1);
  ads[0].session = "0011223344556677";
  ads[0].player = "PLAYER";
  CHECK(WriteSearchResults(g.At(kSearchBuffer), kSearchBuffer, kSearchCapacity, 8, ads) == 1);
  Call(search_step, Registers(kSearch));
  CHECK(g.results.size() == 1);
  for (const Field& field : g.results.empty() ? std::vector<Field>() : g.results[0]) {
    CHECK(g.At(field.object)[SessionContext(field.id) ? 16 : 8] == 0);
  }
}

// ---- The session's network step ----

constexpr uint32_t kNetObject = kHeap + 0x3000;
constexpr uint32_t kNetConnection = kHeap + 0x3100;
constexpr uint32_t kNetResult = kHeap + 0x3200;
constexpr uint32_t kStreamEvent = 0xE0000001;
constexpr uint32_t kDatagramEvent = 0xE0000002;
constexpr uint32_t kHostAddress = 0x0A530101;
constexpr uint32_t kGuestAddress = 0x0A530202;

class Link final : public np::PeerLink {
 public:
  Link(std::deque<np::LobbyDatagram>& out, std::deque<np::LobbyDatagram>& in, int peer_slot)
      : out_(out), in_(in), peer_slot_(peer_slot) {}
  bool Send(int, const np::LobbyDatagram& datagram) override {
    out_.push_back(datagram);
    return true;
  }
  bool Take(int& slot, np::LobbyDatagram& datagram) override {
    if (in_.empty()) return false;
    slot = peer_slot_;
    datagram = std::move(in_.front());
    in_.pop_front();
    return true;
  }

 private:
  std::deque<np::LobbyDatagram>& out_;
  std::deque<np::LobbyDatagram>& in_;
  int peer_slot_;
};

// A hosting and a joining console over an in-memory link; the host's socket layer is the production one.
struct Consoles {
  std::deque<np::LobbyDatagram> to_host, to_guest;
  Link host_link{to_guest, to_host, 2};
  Link guest_link{to_host, to_guest, 1};
  np::GuestSockets host{100};
  np::GuestSockets guest{100};
  std::vector<np::NetRoute> host_routes{{2, kGuestAddress}};
  std::vector<np::NetRoute> guest_routes{{1, kHostAddress}};
  double now = 0;

  uint32_t client = 0, server = 0, host_vdp = 0, guest_vdp = 0;
  std::map<uint32_t, bool> events;
  bool runtime_patched = true;
  std::string stream_read, datagram_read;
  uint32_t ticks = 0;

  void Apply(const np::EventLevel& level) { events[level.event] = level.signaled; }
  void Pump() {
    now += 0.01;
    host.Pump(now, host_routes, host_link);
    guest.Pump(now, guest_routes, guest_link);
    for (const np::EventLevel& level : host.EventLevels()) Apply(level);
  }
};

std::unique_ptr<Consoles> net;

// As the title connects: the guest's stream to the host's port 1002, and VDP on port 1000 on both.
void ConnectConsoles(bool runtime_patched) {
  ResetWorld();
  net = std::make_unique<Consoles>();
  net->runtime_patched = runtime_patched;
  const uint32_t listener = net->host.Create(true);
  CHECK(net->host.Bind(listener, 1002) == 0 && net->host.Listen(listener) == 0);
  net->client = net->guest.Create(true);
  CHECK(net->guest.Bind(net->client, 1000) == 0);
  CHECK(net->guest.Connect(net->client, kHostAddress, 1002, 0, net->guest_routes) == np::kWsaWouldBlock);
  uint32_t error = 0;
  for (int i = 0; i < 500 && !net->server; ++i) {
    net->Pump();
    if (const auto accepted = net->host.Accept(listener, net->host_routes, error)) net->server = accepted->handle;
  }
  for (int i = 0; i < 500 && !net->guest.Ready(net->client).writable; ++i) net->Pump();
  CHECK(net->server && net->guest.Ready(net->client).writable);
  net->host_vdp = net->host.Create(false);
  net->guest_vdp = net->guest.Create(false);
  CHECK(net->host.Bind(net->host_vdp, 1000) == 0 && net->guest.Bind(net->guest_vdp, 1000) == 0);
  g.Store(net_events, kStreamEvent);
  g.Store(net_events + 4, kDatagramEvent);
  g.Store(kNetObject + 136, kNetConnection);
  g.Store(kNetConnection + 8, net->server);
  g.Store(kNetConnection + 12, net->host_vdp);
}

void HostSteps(uint32_t count) {
  for (uint32_t i = 0; i < count; ++i) {
    net->Pump();
    Call(net_step, Registers(kNetResult, kNetObject));
  }
}

void GuestSendsStream(const std::string& text) {
  uint32_t error = 0;
  CHECK(net->guest.Send(net->client, reinterpret_cast<const uint8_t*>(text.data()), text.size(), net->guest_routes,
                        net->guest_link, error) == int64_t(text.size()));
}

void GuestSendsDatagram(const std::string& text) {
  uint32_t error = 0;
  CHECK(net->guest.SendTo(net->guest_vdp, kHostAddress, 1000, reinterpret_cast<const uint8_t*>(text.data()), text.size(),
                          net->guest_routes, net->guest_link, error) == int64_t(text.size()));
}

// The runtime passed "wait all" on as the kernel's wait type, where 0 means all: the host never read the joiner.
void TestHostNeverReadsTheJoinerWithTheRuntimeWaitInverted() {
  ConnectConsoles(false);
  GuestSendsStream("join request");
  HostSteps(300);
  CHECK(net->stream_read.empty() && net->datagram_read.empty());
  CHECK(net->ticks == 300);
}

void TestHostReadsStreamAndDatagramsWithTheRuntimeFixed() {
  ConnectConsoles(true);
  GuestSendsStream("join request");
  HostSteps(20);
  CHECK(net->stream_read == "join request");
  CHECK(net->datagram_read.empty());
  GuestSendsDatagram("voice");
  HostSteps(20);
  CHECK(net->datagram_read == "voice");
  GuestSendsStream(" and more");
  HostSteps(20);
  CHECK(net->stream_read == "join request and more");
}

}  // namespace

REX_EXTERN(net_event_select) {
  net->Apply(net->host.EventSelect(ctx.r3.u32, ctx.r4.u32, ctx.r5.u32));
  ctx.r3.u64 = 0;
}
// The runtime's WSAWaitForMultipleEvents over the kernel, whose wait type 0 waits for all and 1 for any. The patched
// line is restated here; sdk_patch_guards_tests holds the patch itself.
REX_EXTERN(net_wait) {
  const uint32_t count = ctx.r3.u32;
  const uint32_t wait_all = ctx.r5.u32;
  CHECK(count == 2 && wait_all == 0);  // the title waits for either socket
  const uint32_t wait_type = net->runtime_patched ? (wait_all ? 0u : 1u) : wait_all;
  uint32_t signaled = 0, first = 0;
  for (uint32_t i = 0; i < count; ++i) {
    if (!net->events[g.Load(ctx.r4.u32 + i * 4)]) continue;
    if (!signaled++) first = i;
  }
  const bool satisfied = wait_type == 0 ? signaled == count : signaled > 0;
  ctx.r3.u64 = satisfied ? (wait_type == 0 ? 0 : first) : 258;
}
REX_EXTERN(net_recv_stream) {
  char buffer[256];
  uint32_t error = 0;
  const int64_t n = net->host.Recv(g.Load(ctx.r4.u32 + 8), reinterpret_cast<uint8_t*>(buffer), sizeof buffer, error);
  if (n > 0) net->stream_read.append(buffer, size_t(n));
  for (const np::EventLevel& level : net->host.EventLevels()) net->Apply(level);
  g.Store(ctx.r3.u32, 0);
}
REX_EXTERN(net_recv_from) {
  uint32_t error = 0;
  np::GuestSockets::Received from;
  const int64_t n = net->host.Recv(ctx.r3.u32, g.At(ctx.r4.u32), ctx.r5.u32, error, &from);
  CHECK(n > 0 && from.address == kGuestAddress);
  for (const np::EventLevel& level : net->host.EventLevels()) net->Apply(level);
  ctx.r3.u64 = uint32_t(n);
}
REX_EXTERN(net_dispatch_datagram) {
  net->datagram_read.append(reinterpret_cast<const char*>(g.At(ctx.r5.u32)), ctx.r6.u32);
}
REX_EXTERN(net_tick) { ++net->ticks; }

void GuestUnexpected(const char* symbol) {
  std::fprintf(stderr, "FAIL: the guest took a path the test does not provide: %s\n", symbol);
  std::exit(1);
}

void GuestIndirectCall(PPCContext& ctx, u8* base, u32 target) {
  if (target == kReadInt32) {
    field_read_int32(ctx, base);
  } else if (target == kReadInt64) {
    field_read_int64(ctx, base);
  } else if (target == kSayYes || target == kSayNo) {
    ctx.r3.u64 = target == kSayYes;
  } else {
    std::fprintf(stderr, "FAIL: unexpected virtual call %08X\n", target);
    std::exit(1);
  }
}

// ---- Stand-ins for the invitation queue ----

REX_EXTERN(profile_manager) { ctx.r3.u64 = kProfiles; }
REX_EXTERN(new_block) { ctx.r3.u64 = g.Allocate(ctx.r3.u32); }
REX_EXTERN(delete_a) {}
REX_EXTERN(delete_b) {}
REX_EXTERN(string_reset) {}
REX_EXTERN(string_assign) {}
REX_EXTERN(queue_pop) {
  g.popped = g.Load(kQueueMap + g.Load(kInvites + 24) * 4);
  g.Store(kInvites + 28, g.Load(kInvites + 28) - 1);
}
#ifdef queue_push
REX_EXTERN(queue_push) {
  g.Store(kQueueMap + g.Load(kInvites + 24) * 4, g.popped);
  g.Store(kInvites + 28, g.Load(kInvites + 28) + 1);
}
#endif
#ifdef guest_time
REX_EXTERN(guest_time) { StoreBE64(g.At(ctx.r3.u32), 0, 1); }
#endif

// The production hook's steps, with the service answered by the test.
REX_EXTERN(invite_send) {
  ++g.sends_requested;
  if (!g.production) {
    invite_send_original(ctx, base);
    return;
  }
  const std::optional<InviteCall> call = ReadInviteCall(ctx, View());
  CHECK(call.has_value() && call->overlapped);
  if (!call) return;
  std::vector<std::string> players;
  for (const uint64_t xuid : call->xuids) players.push_back(xuid == kFriendXuid ? "FRIEND" : "");
  InviteRoutes routes{[] { return g.session_known; },
                      [](const std::string& player) {
                        g.sent.push_back(player);
                        return true;
                      },
                      [](const std::string&) { return g.answer; },
                      [](const std::string&) { return g.reason; }};
  g.dispatch = std::make_unique<InviteDispatch>(std::move(players), std::move(routes), g.now);
  g.overlapped = call->overlapped;
  Complete(g.overlapped, 997);
  ctx.r3.u64 = 997;
}

// The schema marshalling inside the title's wrapper: only the size it asks XAM for and the request pointer matter.
REX_EXTERN(schema_index) {
  g.Store(ctx.r4.u32, 1);
  ctx.r3.u64 = 0;
}
REX_EXTERN(schema_size) {
  g.Store(ctx.r7.u32, 0xE82C);
  ctx.r3.u64 = 0;
}
REX_EXTERN(schema_build) {
  g.Store(g.Load(ctx.r1.u32 + 116), ctx.r7.u32);
  ctx.r3.u64 = 0;
}
REX_EXTERN(schema_encode) { ctx.r3.u64 = 0; }
REX_EXTERN(xam_alloc) {
  const uint32_t bytes = ctx.r4.u32;
  if (g.xam_bytes + bytes > kTitleWorkspaceBytes) {
    ++g.xam_failures;
    ctx.r3.u64 = 0x8007000E;
    return;
  }
  const uint32_t block = g.Allocate(bytes);
  g.xam_blocks[block] = bytes;
  g.xam_bytes += bytes;
  g.Store(ctx.r5.u32, block);
  ctx.r3.u64 = 0;
}
REX_EXTERN(xam_free) {
  const auto found = g.xam_blocks.find(ctx.r3.u32);
  CHECK(found != g.xam_blocks.end());
  if (found == g.xam_blocks.end()) return;
  g.xam_bytes -= found->second;
  g.xam_blocks.erase(found);
}
// The runtime for a message it does not implement: completes the request with an error and answers "pending".
REX_EXTERN(start_io) {
  ++g.io_requests;
  CHECK(ctx.r3.u32 == 252);
  CHECK((ctx.r4.u32 >> 16) == 5);  // the low half is the schema index, which is a stand-in here
  Complete(ctx.r5.u32, 0x80004005);
  ctx.r3.u64 = 997;
}

// ---- Stand-ins for the search results ----

// A result with one field object per id the test publishes, laid out as the title's field classes are.
REX_EXTERN(result_construct) {
  g.current = ctx.r3.u32;
  const uint32_t list = g.Allocate(uint32_t(g.field_ids.size()) * 8);
  std::vector<Field> fields;
  for (size_t i = 0; i < g.field_ids.size(); ++i) {
    const uint32_t id = g.field_ids[i];
    const uint32_t object = g.Allocate(32);
    const uint32_t vtable = g.Allocate(48);
    g.Store(vtable + 4, SessionContext(id) ? kSayNo : kSayYes);
    g.Store(vtable + 8, SessionContext(id) ? kSayYes : kSayNo);
    g.Store(vtable + 28, kSayNo);
    g.Store(vtable + 36, SessionValueBytes(id) == 8 ? kReadInt64 : kReadInt32);
    g.Store(object, vtable);
    g.Store(object + (SessionContext(id) ? 8 : 12), id);
    g.Store(list + uint32_t(i) * 8 + 4, object);
    fields.push_back({id, object});
  }
  g.Store(g.current + 72, list);
  g.Store(g.current + 76, list + uint32_t(g.field_ids.size()) * 8);
  // TU6 asks two more fields whether they hold a value before it names the session; neither does here.
  g.Store(g.current + 248, fields.front().object);
  g.Store(g.current + 256, fields.front().object);
  g.results.push_back(fields);
  ctx.r3.u64 = g.current;
}
REX_EXTERN(result_release) {
  if (g.released.empty() || g.released.back() != g.current) g.released.push_back(g.current);
}
REX_EXTERN(trace) {}
REX_EXTERN(search_done) {}
REX_EXTERN(result_sort) {}
#ifdef result_matches
REX_EXTERN(result_matches) { ctx.r3.u64 = 1; }
REX_EXTERN(session_options) { ctx.r3.u64 = 0; }
REX_EXTERN(name_build) { g.Store(ctx.r3.u32 + 4, 0); }
REX_EXTERN(name_release) {}
REX_EXTERN(result_push) {}
#endif

int main() {
  g.base = ReserveGuestMemory();
  if (!g.base) {
    std::fprintf(stderr, "FAIL: no guest address space\n");
    return 1;
  }
  TestOriginalWrapperExhaustsTheTitleWorkspace();
  TestInvitationIsSentOnce();
  TestRefusedInvitationIsNotRepeatedEveryFrame();
  TestPermanentRefusalsTerminateTheInvitation();
  TestATransientFailureKeepsTheTitlesOwnRetry();
  TestAnExplicitRetryAfterTheCompatibilityChangesIsSent();
  TestARefusedInvitationLeavesTheNextOneInTheQueue();
  TestRepeatedInvitationsDoNotGrow();
  TestTitleReadsEveryHostValue();
  TestTitleReadsAHostWithoutValues();
  TestHostNeverReadsTheJoinerWithTheRuntimeWaitInverted();
  TestHostReadsStreamAndDatagramsWithTheRuntimeFixed();
  return check::Finish("coop_guest_tests");
}

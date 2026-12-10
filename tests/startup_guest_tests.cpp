// Executes the guest's own startup routines, copied from the generated code, against the production LIVE call logic.
// The functions named `host` in tests/guest/*.guest and the kernel imports are stand-ins; everything else runs as the
// game's code, and any call nobody listed fails the test.
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>
#include <vector>

#include "be_bytes.h"
#include "check.h"
#include "guest/guest_world.h"
#include "live_calls.h"

using namespace crackdown;
using namespace guest_test;

namespace {

constexpr uint32_t kScreen = kHeap + 0x1000;
constexpr uint32_t kCounts = kHeap + 0x2000;
constexpr uint32_t kManager = kHeap + 0x3000;
constexpr uint32_t kFriends = kHeap + 0x4000;
constexpr uint32_t kSaveComponent = kHeap + 0x5000;
constexpr uint32_t kSaveManager = kHeap + 0x5100;
constexpr uint32_t kSaveObject = kHeap + 0x5200;
constexpr uint32_t kSaveFlags = kHeap + 0x5600;
constexpr uint32_t kSaveTasks = kHeap + 0x5700;
constexpr uint32_t kScratch = kHeap + 0x8000;
constexpr uint32_t kAllocations = kHeap + 0x100000;
constexpr uint32_t kFriendHandle = 0xF8000123;

struct World {
  uint8_t* base = nullptr;
  uint32_t profile_state = 2;
  bool fixed = true;
  uint32_t signin_answers = 0;
  uint32_t counts_results = 0;
  uint32_t message_boxes = 0;
  uint32_t next_block = kAllocations;
  std::vector<LiveFriend> friends;
  FriendEnumerators enumerators;
  uint32_t creates = 0;
  uint32_t closes = 0;
  uint32_t save_begins = 0;
  uint32_t save_closes = 0;
  uint32_t save_finishes = 0;
  uint32_t now_ms = 0;
  uint32_t write_status = 0;
  uint32_t failure_status = 0;
  uint32_t last_error = 0;

  uint8_t* At(uint32_t address) const { return base + address; }
  uint32_t Load(uint32_t address) const { return LoadBE32(At(address), 0); }
  void Store(uint32_t address, uint32_t value) const { StoreBE32(At(address), 0, value); }
};

World g;

GuestView View() {
  return [](uint32_t address, uint32_t bytes, bool) -> uint8_t* {
    const uint64_t end = uint64_t(address) + bytes;
    return address >= kHeap && end <= uint64_t(kHeap) + kHeapCommit ? g.At(address) : nullptr;
  };
}

// XOVERLAPPED: result, length, ..., extended error at 24.
void CompleteGuestOverlapped(uint32_t overlapped, const StorageTransfer& transfer) {
  g.Store(overlapped, transfer.result);
  g.Store(overlapped + 4, transfer.bytes);
  g.Store(overlapped + 24, transfer.extended);
}

void Call(PPCFunc* function, PPCContext ctx) { function(ctx, g.base); }

uint32_t Result(PPCFunc* function, PPCContext ctx) {
  function(ctx, g.base);
  return ctx.r3.u32;
}

void ResetWorld() {
  uint8_t* base = g.base;
  std::memset(base + kHeap, 0, kHeapBytes);
  g.~World();
  new (&g) World();
  g.base = base;
  g.Store(kManager + 16, 0);  // user index
}

// ---- The sign-in screen ----

void Frame() {
  Call(counts_update, Registers(kCounts + 148));
  Call(screen_machine, Registers(kScreen + 4));
}

uint32_t ScreenStateAfter(uint32_t frames) {
  g.Store(kScreen + 12, check_state);
  g.At(kCounts)[24] = 1;  // as its constructor leaves it
  g.Store(kCounts + 96, 1);
  for (uint32_t i = 0; i < frames && g.Load(kScreen + 12) == check_state; ++i) Frame();
  return g.Load(kScreen + 12);
}

void TestSignInScreenHangsWithoutTheFix() {
  ResetWorld();
  g.fixed = false;
  CHECK(ScreenStateAfter(600) == check_state);
  CHECK(g.signin_answers >= 600);      // the library asked the runtime, which says signed in locally
  CHECK(g.counts_results == 1245);     // ERROR_NOT_LOGGED_ON
  CHECK(g.At(kCounts)[24] == 1);       // and the screen's wait flag never clears
}

void TestSignInScreenPassesWithTheFix() {
  ResetWorld();
  CHECK(ScreenStateAfter(10) == passed_state);
  CHECK(g.counts_results == 997);
  CHECK(g.At(kCounts)[16] == 0);  // nothing new in a marketplace
  CHECK(g.message_boxes == 0);
}

void TestSignInScreenWithoutLive() {
  ResetWorld();
  g.fixed = false;
  g.profile_state = 1;
  CHECK(ScreenStateAfter(1) == passed_state);
  CHECK(g.signin_answers == 0);
}

// ---- The friend list ----

uint32_t RunFriends(uint32_t frames) {
  uint32_t state = 0;
  for (uint32_t i = 0; i < frames; ++i) {
    Call(friends_update, Registers(kFriends + 4));
    state = g.Load(kFriends + 8);
    if (state >= 4) break;
  }
  return state;
}

// The guest keeps 212-byte entries with the XONLINE_FRIEND at +6.
std::vector<uint64_t> GuestFriendXuids() {
  std::vector<uint64_t> xuids;
  for (uint32_t entry = g.Load(kFriends + 88); entry && entry < g.Load(kFriends + 92); entry += 212) {
    xuids.push_back(LoadBE64(g.At(entry + 6), 0));
  }
  return xuids;
}

void TestGuestReadsTheFriendList() {
  ResetWorld();
  g.friends = {{0x0009000000000001, "Ana", true}, {0x0009000000000002, "Bruno", false}, {0x0009000000000003, "Carol", true}};
  CHECK(RunFriends(20) >= 4);
  CHECK((GuestFriendXuids() == std::vector<uint64_t>{0x0009000000000001, 0x0009000000000002, 0x0009000000000003}));
  CHECK(g.creates == 1);
  CHECK(g.closes == 1);
}

// With no friends the page is published at once and the next read waits for its timer.
void TestGuestAcceptsAnEmptyFriendList() {
  ResetWorld();
  CHECK(RunFriends(100) == 0);
  CHECK(GuestFriendXuids().empty());
  CHECK(g.creates == 1);
  CHECK(g.closes == 1);
}

// ---- The new save ----

uint32_t SaveState() {
  Call(save_step, Registers(kSaveComponent));
  return g.Load(kSaveComponent + 8);
}

void TestSaveStepsFollowTheWriteAndClose() {
  ResetWorld();
  g.Store(kSaveManager + 4, kSaveObject);
  CHECK(SaveState() == 1);
  CHECK(g.save_begins == 1);
  CHECK(SaveState() == 1);  // the write is still running
  g.At(kSaveObject)[save_writing] = 0;
  CHECK(SaveState() == 2);
  CHECK(g.save_closes == 1);
  g.now_ms = 5000;
  CHECK(SaveState() == 2);  // the close task is still queued
  g.Store(kSaveTasks + 44, 0);
  g.now_ms = 2999;
  CHECK(SaveState() == 2);
  g.now_ms = 3000;
  CHECK(SaveState() == 3);
  CHECK(g.save_finishes == 1);
}

// The runtime's NtWriteFile on an asynchronous handle: a finished status block and STATUS_PENDING.
void TestOverlappedSaveWrite() {
  ResetWorld();
  constexpr uint32_t kOverlapped = kScratch;
  constexpr uint32_t kWritten = kScratch + 0x40;
  CHECK(Result(write_file, Registers(0x1234, kScratch + 0x100, 20, kWritten, kOverlapped)) == 0);
  CHECK(g.failure_status == 0x103);  // the wrapper turns this into ERROR_IO_PENDING
  CHECK(g.Load(kOverlapped) == 0);
  CHECK(Result(overlapped_wait, Registers(0x1234, kOverlapped, kWritten, 1)) == 1);
  CHECK(g.Load(kWritten) == 20);
}

// The header the game wrote for a new save, read back by the game's own reader.
void TestNewSaveHeaderIsRead() {
  ResetWorld();
  constexpr uint32_t kReader = kScratch;
  constexpr uint32_t kData = kScratch + 0x100;
  constexpr std::array<uint32_t, 5> kHeader = {0x4352414B, 4, 1, 0, 0};
  for (size_t i = 0; i < kHeader.size(); ++i) g.Store(kData + uint32_t(i) * 4, kHeader[i]);
  const auto open = [&] {
    g.At(kReader)[reader_ready] = 1;
    g.Store(kReader + reader_size, 20);
    g.Store(kReader + reader_data, kData);
    g.Store(kReader + reader_end, 20);
    g.Store(kReader + reader_position, 0);
    if (reader_ready == 36) {  // TU6 also holds the range of versions it reads
      g.Store(kReader + 28, 4);
      g.Store(kReader + 32, 4);
    }
  };
  open();
  CHECK(Result(save_header, Registers(kReader)) == 1);
  g.Store(kData, 0);
  open();
  CHECK(Result(save_header, Registers(kReader)) == 0);
}

}  // namespace

void GuestUnexpected(const char* symbol) {
  std::fprintf(stderr, "FAIL: the guest took a path the test does not provide: %s\n", symbol);
  std::exit(1);
}

// Only allocator probes and readiness queries are virtual here; both answer yes.
void GuestIndirectCall(PPCContext& ctx, u8*, u32) { ctx.r3.u64 = 1; }

// ---- Stand-ins for the sign-in screen ----

REX_EXTERN(profile_manager) { ctx.r3.u64 = kManager; }
REX_EXTERN(profile_state) { ctx.r3.u64 = g.profile_state; }
REX_EXTERN(counts_object) { ctx.r3.u64 = kCounts; }
REX_EXTERN(message_box) { ++g.message_boxes; }
REX_EXTERN(wait_object) { ctx.r3.u64 = 0; }
REX_EXTERN(set_error) {}
REX_EXTERN(notify_next) { ctx.r3.u64 = 0; }
REX_EXTERN(signin_state) {
  ++g.signin_answers;
  ctx.r3.u64 = 1;  // what the runtime answers for every profile
}
REX_EXTERN(marketplace_counts) {
  if (g.fixed) {
    MarketplaceCountsCall(ctx, View(), CompleteGuestOverlapped);
  } else {
    marketplace_counts_original(ctx, base);
  }
  g.counts_results = ctx.r3.u32;
}

// ---- Stand-ins for the friend list ----

REX_EXTERN(friends_create) {
  ++g.creates;
  g.enumerators.Create(ctx, View(), g.friends, [](uint32_t handle_out) {
    g.Store(handle_out, kFriendHandle);
    return true;
  });
}
REX_EXTERN(enumerate) {
  if (!g.enumerators.Read(ctx, View(), CompleteGuestOverlapped)) enumerate_original(ctx, base);
}
REX_EXTERN(friends_ban_check) {}
REX_EXTERN(close_handle) {
  g.closes += ctx.r3.u32 == kFriendHandle;
  ctx.r3.u64 = 1;
}
REX_EXTERN(time_now) { StoreBE64(g.At(ctx.r3.u32), 0, 1); }
REX_EXTERN(trace) {}

namespace {

// The allocation request: the block pointer comes back at +0, the size is at +12; the caller's data starts 24 in.
void Allocate(PPCContext& ctx) {
  const uint32_t size = g.Load(ctx.r3.u32 + 12);
  g.Store(ctx.r3.u32, g.next_block);
  g.next_block += (size + 24 + 15) & ~15u;
}

}  // namespace

REX_EXTERN(alloc_a) { Allocate(ctx); }
REX_EXTERN(alloc_b) { Allocate(ctx); }
REX_EXTERN(free_a) {}
REX_EXTERN(free_b) {}

// ---- Stand-ins for the save ----

REX_EXTERN(save_manager) { ctx.r3.u64 = kSaveManager; }
REX_EXTERN(save_flags) { ctx.r3.u64 = kSaveFlags; }
REX_EXTERN(save_tasks) { ctx.r3.u64 = kSaveTasks; }
REX_EXTERN(save_begin) {
  ++g.save_begins;
  g.At(kSaveObject)[save_writing] = 1;
}
REX_EXTERN(save_close) {
  ++g.save_closes;
  g.Store(kSaveTasks + 44, 1);
}
REX_EXTERN(save_release) {}
REX_EXTERN(save_dialog) { ctx.r3.u64 = kSaveFlags; }
REX_EXTERN(save_abort) {}
REX_EXTERN(save_finish) { ++g.save_finishes; }
REX_EXTERN(clock_ms) { ctx.r3.u64 = g.now_ms; }
REX_EXTERN(io_failure) { g.failure_status = ctx.r3.u32; }
REX_EXTERN(last_error) { g.last_error = ctx.r3.u32; }
REX_EXTERN(nt_write) {
  g.Store(ctx.r7.u32, 0);
  g.Store(ctx.r7.u32 + 4, ctx.r9.u32);
  ctx.r3.u64 = 0x103;
}
REX_EXTERN(nt_wait) { ctx.r3.u64 = 0; }

int main() {
  g.base = ReserveGuestMemory();
  if (!g.base) {
    std::fprintf(stderr, "FAIL: no guest address space\n");
    return 1;
  }
  TestSignInScreenHangsWithoutTheFix();
  TestSignInScreenPassesWithTheFix();
  TestSignInScreenWithoutLive();
  TestGuestReadsTheFriendList();
  TestGuestAcceptsAnEmptyFriendList();
  TestSaveStepsFollowTheWriteAndClose();
  TestOverlappedSaveWrite();
  TestNewSaveHeaderIsRead();
  return check::Finish("startup_guest_tests");
}

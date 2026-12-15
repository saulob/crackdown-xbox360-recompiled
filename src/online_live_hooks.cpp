// The title's own Xbox LIVE wrappers while Online play is on: a title-local LIVE profile for the player, the title
// storage and marketplace calls its sign-in waits on, its friend list, and the XSession calls that create, find, join
// and leave a session.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <format>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include <rex/kernel/heap.h>
#include <rex/kernel/object/notification_broadcaster.h>
#include <rex/kernel/title_runtime.h>
#include <rex/ppc/hook.h>

#include "be_bytes.h"
#include "guest_checked_memory.h"
#include "guest_hooks.h"
#include "guest_image.h"
#include "guest_memory.h"
#include "invite_ui.h"
#include "launcher_l10n.h"
#include "live_calls.h"
#include "online_bridge.h"
#include "online_log.h"
#include "notice_overlay.h"
#include "online/invite_refusal.h"
#include "online_refusal_text.h"
#include "online_runtime.h"
#include "system_link.h"
#include "player_match.h"
#include "player_match_net.h"
#include "search_ticket.h"
#include "title_storage.h"

REX_EXTERN(__imp__NtCreateEvent);

namespace crackdown {
namespace {

using hooks::GuestFunction;

constexpr uint32_t kIoPending = 997;
constexpr uint32_t kInsufficientBuffer = 122;
constexpr std::chrono::milliseconds kSearchWaitLimit(7000);
// Below the time after which the title's join gives up on the call.
constexpr std::chrono::milliseconds kJoinWaitLimit(7000);
// Room for the service to open the hosted session and then answer the invitation.
constexpr std::chrono::milliseconds kInviteWaitLimit(10000);
// A cached answer still completes after a few frames, so the title's wait overlay is shown before its result.
constexpr std::chrono::milliseconds kSearchLatencyFloor(250);

uint8_t* Host(uint8_t* base, uint32_t address) { return base + address; }

uint64_t RandomU64() {
  std::random_device entropy;
  return (uint64_t(entropy()) << 32) | entropy();
}

// The game's privacy choice for the session it creates, read with its own option getters.
uint32_t PrivacyOption(PPCContext& ctx, uint8_t* base) {
  const hooks::GuestCalls* calls = SelectedGuest().calls;
  const PPCContext saved = ctx;
  calls->session_options(ctx, base);
  const uint32_t options = ctx.r3.u32;
  uint32_t option = 2;
  if (options) {
    ctx.r3.u64 = LoadBE32(Host(base, options), 92);
    if (ctx.r3.u32) {
      calls->option_value(ctx, base);
      option = ctx.r3.u32;
    }
  }
  ctx = saved;
  return option;
}

bool DlcCovers(PPCContext& ctx, uint8_t* base, uint32_t features, uint32_t in_use, uint32_t resources) {
  ctx.r3.u64 = features;
  ctx.r4.u64 = in_use;
  ctx.r5.u64 = resources;
  ctx.r6.u64 = 0;
  ctx.r7.u64 = 0;
  SelectedGuest().calls->dlc_covers(ctx, base);
  return (ctx.r3.u32 & 0xFF) != 0;
}

enum class DlcMatch { kCompatible, kJoinerLacks, kHostLacks };

// The title's own capability rule on top of the content comparison: it runs on every join, as the title does not run it
// while connecting to an invitation.
DlcMatch CheckDlcMatch(PPCContext& ctx, uint8_t* base, const std::string& session) {
  const hooks::GuestCalls* calls = SelectedGuest().calls;
  std::optional<DlcUse> host;
  for (const online::PlayerMatchAd& ad : Online().PlayerMatchResults()) {
    if (ad.session == session) host = SessionDlcUse(DecodeSessionValues(ad.attributes));
  }
  if (!calls->dlc_features || !host) return DlcMatch::kCompatible;
  const PPCContext saved = ctx;
  calls->dlc_features(ctx, base);
  const uint32_t features = ctx.r3.u32;
  DlcMatch match = DlcMatch::kCompatible;
  if (features) {
    const DlcUse local{LoadBE32(Host(base, features), 4), LoadBE32(Host(base, features), 16)};
    if (!DlcCovers(ctx, base, features, host->features, local.resources)) {
      match = DlcMatch::kJoinerLacks;
    } else if (!DlcCovers(ctx, base, features, local.features, host->resources)) {
      match = DlcMatch::kHostLacks;
    }
  }
  ctx = saved;
  return match;
}

void LogSearchCriteria(const PPCContext& ctx, uint8_t* base) {
  constexpr uint32_t kMostLogged = 16;
  std::string text = std::format("search procedure={}", ctx.r3.u32);
  for (uint32_t i = 0; ctx.r10.u32 && i < std::min(ctx.r8.u32, kMostLogged); ++i) {
    const uint8_t* entry = Host(base, ctx.r10.u32 + i * 8);
    text += std::format(" context {:X}={}", LoadBE32(entry, 0), LoadBE32(entry, 4));
  }
  for (uint32_t i = 0; ctx.r9.u32 && i < std::min(ctx.r7.u32, kMostLogged); ++i) {
    const uint8_t* entry = Host(base, ctx.r9.u32 + i * 24);
    text += std::format(" property {:X} type={} data={:08X}:{:08X}", LoadBE32(entry, 0), entry[8], LoadBE32(entry, 16),
                        LoadBE32(entry, 20));
  }
  CRACKDOWN_ONLINE_LOG("[XSESSION]", "{}", text);
}

void Finish(PPCContext& ctx, uint32_t overlapped, uint32_t result) {
  if (overlapped) {
    CompleteOverlapped(overlapped, result);
    ctx.r3.u64 = kIoPending;
  } else {
    ctx.r3.u64 = result;
  }
}

GuestView CheckedView() {
  return [memory = guest::CheckedMemory::ForGuestThread()](uint32_t address, uint32_t bytes, bool write) {
    return memory.View(address, bytes, write);
  };
}

void CompleteTransfer(uint32_t overlapped, const StorageTransfer& transfer) {
  MarkOverlappedPending(overlapped);
  CompleteOverlapped(overlapped, transfer.result, transfer.extended, transfer.bytes);
}

bool AnswerStoragePath(PPCContext& ctx, uint64_t xuid) {
  const uint32_t facility = ctx.r4.u32;
  const std::optional<uint32_t> result = OnlineRunning() ? StoragePathCall(ctx, CheckedView(), xuid) : std::nullopt;
  if (result) CRACKDOWN_ONLINE_LOG("[XSTORAGE]", "server path facility={} result={}", facility, *result);
  return result.has_value();
}

OnlineSessionOwner g_session;

void EndOnlineSession(const char* reason) {
  g_session.Release();
  CloseLiveSession(reason);
  Online().CancelPlayerMatch();
  Online().LeaveFinishedMatch();
}

std::optional<online::AcceptedInvite> CurrentInvite() {
  if (!OnlineRunning()) return std::nullopt;
  return Online().AcceptedInviteInfo();
}

// The presence context follows the player's activity, not the session being advertised.
constexpr uint32_t kPresenceContext = 0x8001;

std::mutex g_values_mutex;
SessionValues g_session_values;

void PublishSessionValue(uint32_t id, uint64_t value) {
  std::lock_guard<std::mutex> lock(g_values_mutex);
  StoreSessionValue(g_session_values, id, value);
  Online().SetPlayerMatchAttributes(EncodeSessionValues(g_session_values));
}

// The contexts and properties of the title's XSessionSearchEx.
SessionValues SearchQuery(const PPCContext& ctx, uint8_t* base) {
  SessionValues query;
  for (uint32_t i = 0; ctx.r10.u32 && i < std::min<uint32_t>(ctx.r8.u32, kMostSessionValues); ++i) {
    const uint8_t* entry = Host(base, ctx.r10.u32 + i * 8);
    StoreSessionValue(query, LoadBE32(entry, 0), LoadBE32(entry, 4));
  }
  for (uint32_t i = 0; ctx.r9.u32 && i < std::min<uint32_t>(ctx.r7.u32, kMostSessionValues); ++i) {
    const uint8_t* entry = Host(base, ctx.r9.u32 + i * 24);
    const uint32_t id = LoadBE32(entry, 0);
    StoreSessionValue(query, id, SessionValueBytes(id) == 8 ? LoadBE64(entry, 16) : LoadBE32(entry, 16));
  }
  return query;
}

SearchTickets g_search_tickets;
FriendEnumerators g_friend_enumerators;
FriendListWatch g_friend_watch;

std::vector<LiveFriend> OnlineFriends() {
  std::vector<LiveFriend> friends;
  for (const online::Friend& known : Online().Friends()) {
    const std::string status = !known.online ? std::string() : !known.compatible ? "Game versions do not match"
                               : !known.game_open ? "In the launcher" : std::string();
    friends.push_back({VirtualXuid(known.player), known.name, known.online, status});
  }
  return friends;
}

// Logs a startup state machine's state (object +8) when it changes. Read before the step, which can destroy the object.
void StepAndReport(PPCContext& ctx, uint8_t* base, GuestFunction original, const char* machine,
                   std::atomic<uint32_t>& reported) {
  const std::optional<uint32_t> state = guest::CheckedMemory::ForGuestThread().Load32(ctx.r3.u32 + 8);
  original(ctx, base);
  if (state && reported.exchange(*state) != *state) CRACKDOWN_ONLINE_EVENT("[STARTUP]", "{} state={}", machine, *state);
}

}  // namespace

void hooks::LiveSigninState(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  if (LiveProfileUser(ctx.r3.u32, LiveNow())) {
    ctx.r3.u64 = kSignedInToLive;
    return;
  }
  original(ctx, base);
}

// (profile): the title's own sign-in state, 2 only once it has verified the LIVE profile.
void hooks::LiveProfileState(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  original(ctx, base);
  static std::atomic<uint32_t> reported{0};
  if (OnlineRunning() && reported.exchange(ctx.r3.u32) != ctx.r3.u32) {
    CRACKDOWN_ONLINE_EVENT("[SIGNIN]", "title profile state={}", ctx.r3.u32);
  }
}

// XStorageBuildServerPath(user, facility, info, info size, item, WCHAR* path, DWORD* length): XLIVEBASE 0x00058035,
// which the runtime fails.
void hooks::LiveStoragePath(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  if (ctx.r3.u32 != kOnlineUser || !AnswerStoragePath(ctx, CurrentLive().xuid)) original(ctx, base);
}

// The same message for a named player: (XUID by value, facility, ...).
void hooks::LiveStoragePathByXuid(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  if (!AnswerStoragePath(ctx, ctx.r3.u64)) original(ctx, base);
}

// XStorageDownloadToMemory
void hooks::LiveStorageDownload(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const std::optional<StorageTransfer> transfer =
      OnlineRunning() ? StorageDownloadCall(ctx, CheckedView(), CompleteTransfer) : std::nullopt;
  if (!transfer) {
    original(ctx, base);
    return;
  }
  CRACKDOWN_ONLINE_LOG("[XSTORAGE]", "download completed result={} extended={:08X} bytes={}", transfer->result,
                       transfer->extended, transfer->bytes);
}

// XStorageUploadFromMemory
void hooks::LiveStorageUpload(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const std::optional<StorageTransfer> transfer =
      OnlineRunning() ? StorageUploadCall(ctx, CheckedView(), CompleteTransfer) : std::nullopt;
  if (!transfer) {
    original(ctx, base);
    return;
  }
  CRACKDOWN_ONLINE_LOG("[XSTORAGE]", "upload unsupported result={}", transfer->result);
}

// (user, categories, results size, results*, overlapped*)
void hooks::LiveMarketplaceCounts(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  if (!OnlineRunning() || ctx.r3.u32 != kOnlineUser) {
    original(ctx, base);
    return;
  }
  const StorageTransfer answer = MarketplaceCountsCall(ctx, CheckedView(), CompleteTransfer);
  static std::atomic<uint32_t> reported{~0u};
  if (reported.exchange(answer.result) != answer.result) {
    CRACKDOWN_ONLINE_EVENT("[STARTUP]", "marketplace counts result={}", answer.result);
  }
}

// XFriendsCreateEnumerator(user, first, count, DWORD* buffer size, HANDLE* handle)
void hooks::LiveFriendsEnumerator(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  if (ctx.r3.u32 != kOnlineUser || !LiveNow()) {
    original(ctx, base);
    return;
  }
  const uint32_t first = ctx.r4.u32;
  const std::vector<LiveFriend> friends = OnlineFriends();
  const PPCContext caller = ctx;
  const uint32_t result = g_friend_enumerators.Create(ctx, CheckedView(), friends, [&caller, base](uint32_t handle_out) {
    PPCContext call = caller;
    call.r3.u64 = handle_out;
    call.r4.u64 = 0;
    call.r5.u64 = 1;
    call.r6.u64 = 0;
    __imp__NtCreateEvent(call, base);
    return call.r3.u32 == 0;
  });
  if (!first && result == 0) g_friend_watch.Handed(friends);
  static std::atomic<uint64_t> reported{~0ull};
  const uint64_t summary = (uint64_t(friends.size()) << 32) | result;
  if (!first && reported.exchange(summary) != summary) {
    CRACKDOWN_ONLINE_EVENT("[XFRIENDS]", "enumerator friends={} result={}", friends.size(), result);
  }
}

// XamEnumerate(handle, buffer, size, DWORD* items, overlapped*)
void hooks::LiveEnumerate(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const std::optional<StorageTransfer> page = g_friend_enumerators.Read(ctx, CheckedView(), CompleteTransfer);
  if (!page) {
    original(ctx, base);
    return;
  }
  static std::atomic<uint64_t> reported{~0ull};
  const uint64_t summary = (uint64_t(page->result) << 32) | page->bytes;
  if (reported.exchange(summary) != summary) {
    CRACKDOWN_ONLINE_EVENT("[XFRIENDS]", "page completed result={} records={}", page->result, page->bytes);
  }
}

void hooks::StartupScreenStep(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  static std::atomic<uint32_t> reported{0};
  StepAndReport(ctx, base, original, "initial screen", reported);
}

// The new save's write, close and settle steps: 1 writing, 2 closing, 3 done.
void hooks::StartupSaveStep(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  static std::atomic<uint32_t> reported{0};
  StepAndReport(ctx, base, original, "save", reported);
}

void hooks::LiveMuteListQuery(PPCContext& ctx, uint8_t*) {
  MuteListQueryCall(ctx, CheckedView());
}

// (user, privilege, BOOL* result)
void hooks::LiveCheckPrivilege(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const uint32_t result = ctx.r5.u32;
  if (result && LivePrivilegeUser(ctx.r3.u32, LiveNow())) {
    StoreBE32(Host(base, result), 0, 1);
    ctx.r3.u64 = 0;
    return;
  }
  original(ctx, base);
}

// (user, XUID*)
void hooks::LiveGetXuid(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const uint32_t out = ctx.r4.u32;
  // The runtime gives every PC the same XUID, so two copies on System Link need their own.
  if (const uint64_t local = ctx.r3.u32 == kOnlineUser && out ? SystemLinkXuid() : 0) {
    StoreBE64(Host(base, out), 0, local);
    ctx.r3.u64 = 0;
    return;
  }
  const LiveProfile live = ctx.r3.u32 == kOnlineUser && out ? CurrentLive() : LiveProfile{};
  if (!live.available) {
    original(ctx, base);
    return;
  }
  StoreBE64(Host(base, out), 0, live.xuid);
  ctx.r3.u64 = 0;
}

// (user, char* buffer, size)
void hooks::LiveGetName(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const uint32_t buffer = ctx.r4.u32;
  const uint32_t size = ctx.r5.u32;
  const LiveProfile live = ctx.r3.u32 == kOnlineUser && buffer && size ? CurrentLive() : LiveProfile{};
  if (!live.available || live.name.empty()) {
    original(ctx, base);
    return;
  }
  const uint32_t capacity = std::min<uint32_t>(size, 16);
  std::memset(Host(base, buffer), 0, capacity);
  std::memcpy(Host(base, buffer), live.name.data(), std::min<size_t>(live.name.size(), capacity - 1));
  ctx.r3.u64 = 0;
}

// (flags, user, public slots, private slots, u64* nonce, XSESSION_INFO*, overlapped, HANDLE*)
void hooks::LiveSessionCreate(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const LiveProfile live = CurrentLive();
  const uint32_t flags = ctx.r3.u32;
  const uint32_t public_slots = ctx.r5.u32;
  const uint32_t private_slots = ctx.r6.u32;
  const uint32_t nonce = ctx.r7.u32;
  const uint32_t info = ctx.r8.u32;
  const uint32_t overlapped = ctx.r9.u32;
  const uint32_t handle_out = ctx.r10.u32;
  if (!live.available || !info || !nonce || !OnlineSessionOwner::Claims(flags)) {
    if (live.available) CRACKDOWN_ONLINE_LOG("[XSESSION]", "local session left to the runtime flags={:08X}", flags);
    original(ctx, base);
    return;
  }
  const bool host = (flags & kSessionCreateHost) != 0;
  const std::string join_session = host ? std::string() : SessionIdText(Host(base, info));
  const uint32_t privacy = host ? PrivacyOption(ctx, base) : 0;
  const DlcMatch dlc = host ? DlcMatch::kCompatible : CheckDlcMatch(ctx, base, join_session);
  const bool compatible = dlc == DlcMatch::kCompatible;
  // The runtime makes the session handle; answered synchronously, the overlapped stays this hook's to complete.
  ctx.r9.u64 = 0;
  original(ctx, base);
  if (ctx.r3.u32 != 0) {
    CRACKDOWN_ONLINE_EVENT("[XSESSION]", "create refused by runtime result={:08X}", ctx.r3.u32);
    return;
  }
  StoreBE64(Host(base, nonce), 0, RandomU64());
  const uint32_t generation = g_session.Take(LoadBE32(Host(base, handle_out), 0));
  OpenLiveSession(host);
  if (host) {
    uint8_t id[kXnkidBytes];
    MakeNetKey(RandomU64(), id, Host(base, info) + kXnkeyInfoOffset);
    std::memcpy(Host(base, info), id, sizeof id);
    WriteXnAddr(Host(base, info) + kXnAddrInfoOffset, live.xuid, ActiveSyntheticAddress(live.xuid));
    online::SessionOptions options;
    options.privacy = PrivacyOfOption(privacy);
    const int slots = int(std::clamp<uint32_t>(std::max(public_slots, private_slots), 2, online::kMaxParty));
    Online().HostPlayerMatch({}, slots, options);
    if (Online().ContentUnverified()) ShowOnlineRefusal("content_unverified");
    CRACKDOWN_ONLINE_LOG("[XSESSION]", "host flags={:08X} slots={} privacy={} option={}", flags, slots,
                         options.privacy, privacy);
    Finish(ctx, overlapped, 0);
    return;
  }
  const bool started = compatible && Online().JoinPlayerMatch(join_session);
  const std::string rule_refusal = dlc == DlcMatch::kHostLacks ? "content_mismatch" : "content_missing";
  if (!compatible) Online().RefuseJoin(join_session, rule_refusal);
  CRACKDOWN_ONLINE_LOG("[XSESSION]", "join session={} started={}", join_session, started);
  const auto ready = [generation, compatible] {
    return !compatible || !g_session.Current(generation) || !Online().JoinAnswer().pending;
  };
  const auto result = [join_session, generation, compatible, rule_refusal] {
    // Deleted while joining: the answer is no longer about this session and must not end a later one.
    if (!g_session.Current(generation)) return JoinRefusalResult("link_lost");
    const online::OnlineService::PlayerMatchJoinAnswer answer =
        compatible ? Online().JoinAnswer() : online::OnlineService::PlayerMatchJoinAnswer{false, rule_refusal};
    const uint32_t code = JoinRefusalResult(answer.pending ? std::string("link_lost") : answer.refused);
    if (code) {
      CRACKDOWN_ONLINE_EVENT("[XSESSION]", "join failed result={:08X} code={}", code,
                             answer.pending ? "timeout" : answer.refused);
      if (!answer.pending) ShowOnlineRefusal(answer.refused);
      EndOnlineSession("join_refused");
    }
    return code;
  };
  if (overlapped) {
    CompleteOverlappedWhen(overlapped, kJoinWaitLimit, ready, result);
    ctx.r3.u64 = kIoPending;
    return;
  }
  const auto limit = std::chrono::steady_clock::now() + kJoinWaitLimit;
  while (!ready() && std::chrono::steady_clock::now() < limit) PumpWhileWaiting();
  ctx.r3.u64 = result() ? 1627 : 0;
}

// (session, overlapped)
void hooks::LiveSessionDelete(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const bool ours = g_session.Owns(ctx.r3.u32);
  // The title reuses a session's one overlapped for its delete, so nothing still waiting on it may write it.
  if (ours) ForgetOverlappedWait(ctx.r4.u32);
  original(ctx, base);
  if (ours) EndOnlineSession("deleted");
}

// The runtime fails the XGI leave message, so the game would never see a player leave; membership lives in the service.
// (session, count, indexes or XUIDs, overlapped)
void hooks::LiveSessionLeave(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  if (!g_session.Owns(ctx.r3.u32)) {
    original(ctx, base);
    return;
  }
  Finish(ctx, ctx.r6.u32, 0);
}

void hooks::LiveSessionStart(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const bool ours = g_session.Owns(ctx.r3.u32);
  original(ctx, base);
  if (ours) {
    Online().NoteGameStart();
    CRACKDOWN_ONLINE_LOG("[XSESSION]", "start");
  }
}

void hooks::LiveSessionEnd(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const bool ours = g_session.Owns(ctx.r3.u32);
  original(ctx, base);
  if (ours) {
    Online().NoteGameEnd();
    CRACKDOWN_ONLINE_LOG("[XSESSION]", "end");
  }
}

// (procedure, user, results, users, properties, contexts, property*, context*, [84] DWORD* size, [92] results,
// [100] overlapped). The search stays pending until the service has answered, so an empty cache is never "no session".
void hooks::LiveSessionSearch(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const uint32_t max_results = ctx.r5.u32;
  const uint32_t stack = ctx.r1.u32;
  const uint32_t size_ptr = LoadBE32(Host(base, stack), 84);
  const uint32_t header = LoadBE32(Host(base, stack), 92);
  const uint32_t overlapped = LoadBE32(Host(base, stack), 100);
  if (!LiveNow() || !header || !size_ptr || !max_results || max_results > 64 ||
      LoadBE32(Host(base, size_ptr), 0) < kSearchHeaderBytes + max_results * kSearchBytesPerResult) {
    original(ctx, base);
    return;
  }
  LogSearchCriteria(ctx, base);
  const online::OnlineService::PlayerMatchSearchWait search = Online().AskPlayerMatchSearch();
  StoreBE32(Host(base, header), 0, 0);
  StoreBE32(Host(base, header), 4, 0);
  const uint32_t ticket = g_search_tickets.Begin();
  const auto started = std::chrono::steady_clock::now();
  const uint32_t epoch = search.epoch;
  const auto ready = [epoch, ticket, started] {
    const bool floor = std::chrono::steady_clock::now() >= started + kSearchLatencyFloor;
    return floor && (!Online().PlayerMatchSearchPending(epoch) || !g_search_tickets.Owns(ticket));
  };
  const auto result = [epoch, ticket, header, size_ptr, max_results, query = SearchQuery(ctx, base)] {
    if (!g_search_tickets.Complete(ticket)) return 0u;
    uint8_t* membase = guest::Membase();
    if (!membase) return 0u;
    std::vector<online::PlayerMatchAd> ads = Online().PlayerMatchResults(epoch);
    std::erase_if(ads, [&query](const online::PlayerMatchAd& ad) {
      return !SessionMatches(DecodeSessionValues(ad.attributes), query);
    });
    const uint32_t written = WriteSearchResults(membase + header, header, LoadBE32(membase + size_ptr, 0), max_results, ads);
    CRACKDOWN_ONLINE_LOG("[XSESSION]", "search results={}", written);
    return 0u;
  };
  if (overlapped) {
    CompleteOverlappedWhen(overlapped, kSearchWaitLimit, ready, result);
    ctx.r3.u64 = kIoPending;
    return;
  }
  const auto limit = std::chrono::steady_clock::now() + kSearchWaitLimit;
  while (!ready() && std::chrono::steady_clock::now() < limit) PumpWhileWaiting();
  ctx.r3.u64 = result();
}

// (XNKID by value, user, DWORD* size, results, overlapped): a session the service knows (an accepted invite, a Lobby
// row or a search result) is answered from it; anything else goes to the title's own call.
void hooks::LiveSessionSearchById(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const uint64_t id = ctx.r3.u64;
  const uint32_t size_ptr = ctx.r5.u32;
  const uint32_t header = ctx.r6.u32;
  const uint32_t overlapped = ctx.r7.u32;
  std::optional<online::PlayerMatchAd> found;
  if (size_ptr && LiveNow()) {
    if (const std::optional<online::AcceptedInvite> invite = CurrentInvite(); invite && SessionIdValue(invite->session) == id) {
      found = online::InviteAd(*invite);
    }
    for (const online::PlayerMatchAd& ad : found ? std::vector<online::PlayerMatchAd>{} : Online().PlayerMatchResults()) {
      if (SessionIdValue(ad.session) == id) found = ad;
    }
  }
  if (!found) {
    original(ctx, base);
    return;
  }
  const uint32_t capacity = LoadBE32(Host(base, size_ptr), 0);
  if (capacity < kSearchByIdBytes || !header) {
    StoreBE32(Host(base, size_ptr), 0, kSearchByIdBytes);
    ctx.r3.u64 = kInsufficientBuffer;
    return;
  }
  WriteSearchByIdResult(Host(base, header), header, capacity, *found);
  CRACKDOWN_ONLINE_LOG("[XSESSION]", "search by id session={} host_qos_bytes={}", found->session, found->qos.size() / 2);
  Finish(ctx, overlapped, 0);
}

// XUserSetContext(user, id, value, overlapped*)
void hooks::LiveSetContext(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const uint32_t id = ctx.r4.u32;
  if (OnlineRunning() && ctx.r3.u32 == kOnlineUser && SessionContext(id) && id != kPresenceContext) {
    PublishSessionValue(id, ctx.r5.u32);
  }
  original(ctx, base);
}

// XUserSetProperty(user, id, bytes, value*, overlapped*)
void hooks::LiveSetProperty(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const uint32_t id = ctx.r4.u32;
  const uint32_t bytes = SessionValueBytes(id);
  if (OnlineRunning() && ctx.r3.u32 == kOnlineUser && !SessionContext(id) && bytes && ctx.r5.u32 == bytes) {
    if (const uint8_t* value = CheckedView()(ctx.r6.u32, bytes, false)) {
      PublishSessionValue(id, bytes == 8 ? LoadBE64(value, 0) : LoadBE32(value, 0));
    }
  }
  original(ctx, base);
}

// (user, count, XUID*, text, overlapped*). The runtime fails this message and never frees the title's 59 KiB argument
// block, so the title's own wrapper must not run.
void hooks::LiveInviteSend(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  if (!OnlineRunning() || ctx.r3.u32 != kOnlineUser) {
    original(ctx, base);
    return;
  }
  const std::optional<InviteCall> call = ReadInviteCall(ctx, CheckedView());
  if (!call) return;
  const std::vector<online::Friend> friends = Online().snapshot().friends;
  std::vector<std::string> players;
  for (const uint64_t xuid : call->xuids) {
    const auto found = std::find_if(friends.begin(), friends.end(),
                                    [xuid](const online::Friend& known) { return VirtualXuid(known.player) == xuid; });
    players.push_back(found == friends.end() ? std::string() : found->player);
  }
  InviteRoutes routes{[] { return Online().CanInvite(); },
                      [](const std::string& player) { return Online().InviteToParty(player); },
                      [](const std::string& player) { return Online().InviteStatus(player); },
                      [](const std::string& player) { return Online().InviteFailureReason(player); }};
  const auto dispatch =
      std::make_shared<InviteDispatch>(std::move(players), std::move(routes), std::chrono::steady_clock::now());
  const auto ready = [dispatch] { return dispatch->Ready(std::chrono::steady_clock::now()); };
  const auto result = [dispatch]() -> OverlappedAnswer {
    const InviteAnswer answer = dispatch->Answer();
    const uint32_t code = answer.result;
    const std::string reason = code ? dispatch->FailureReason() : std::string();
    static std::mutex reported_mutex;
    static std::string reported_line;
    const std::string line = std::format("result={} reason={}", code, reason.empty() ? "none" : reason);
    {
      std::lock_guard<std::mutex> lock(reported_mutex);
      if (std::exchange(reported_line, line) != line || online::IsPermanentInviteRefusal(reason)) CRACKDOWN_ONLINE_EVENT("[XSESSION]", "invite send {}", line);
    }
    if (code && reason == "unreachable") ShowInviteRefusal({}, reason);
    return {code, answer.extended};
  };
  if (call->overlapped) {
    CompleteOverlappedWhen(call->overlapped, kInviteWaitLimit, ready, result);
    ctx.r3.u64 = kIoPending;
    return;
  }
  const auto limit = std::chrono::steady_clock::now() + kInviteWaitLimit;
  while (!ready() && std::chrono::steady_clock::now() < limit) PumpWhileWaiting();
  ctx.r3.u64 = result().result;
}

// (user, XINVITE_INFO*): what the title's XN_LIVE_INVITE_ACCEPTED handler joins. The console hands an accepted
// invite over once and the title reads until the call fails, so a repeated answer is a loop with no exit.
void hooks::LiveInviteAcceptedInfo(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const uint32_t out = ctx.r4.u32;
  const LiveProfile live = ctx.r3.u32 == kOnlineUser && out ? CurrentLive() : LiveProfile{};
  const std::optional<online::AcceptedInvite> invite =
      live.available && OnlineRunning() ? Online().TakeAcceptedInviteInfo() : std::nullopt;
  if (!invite) {
    original(ctx, base);
    return;
  }
  const uint64_t host = VirtualXuid(invite->host);
  WriteInviteInfo(Host(base, out), live.xuid, host, ActiveSyntheticAddress(host), invite->session);
  CRACKDOWN_ONLINE_LOG("[XSESSION]", "invite info session={}", invite->session);
  ctx.r3.u64 = 0;
}

// XamShowFriendsUI(user): the Invite Friend button opens the Xbox Guide, which this port does not have; the service's
// friend list opens instead.
void hooks::LiveShowFriends(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  if (ctx.r3.u32 == kOnlineUser && LiveNow() && OpenInvitePicker()) {
    ctx.r3.u64 = 0;
    return;
  }
  original(ctx, base);
}

// XamShowGamerCardUIForXUID(user, XUID by value): View Gamercard. The Guide shows what the service knows.
void hooks::LiveShowGamercard(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  if (ctx.r3.u32 == kOnlineUser && LiveNow() && OpenGamercard(ctx.r4.u64)) {
    ctx.r3.u64 = 0;
    return;
  }
  original(ctx, base);
}

void AnnounceLiveSignIn(bool signed_in) {
  CRACKDOWN_ONLINE_EVENT("[SIGNIN]", "title notified live={}", signed_in ? "signed in" : "signed out");
  if (rex::kernel::TitleRuntime* runtime = REX_RUNTIME()) {
    auto& broadcaster = runtime->GetNotificationBroadcaster();
    broadcaster.BroadcastNotification(kLiveConnectionNotification,
                                      signed_in ? kLiveConnectionEstablished : kLiveConnectionLost);
    broadcaster.BroadcastNotification(kSigninChangedNotification, 1u << kOnlineUser);
  }
}

void AnnounceFriendListChange() {
  const uint32_t id = g_friend_watch.Changed(OnlineFriends());
  if (!id) return;
  CRACKDOWN_ONLINE_LOG("[XFRIENDS]", "list changed notification={:08X}", id);
  if (rex::kernel::TitleRuntime* runtime = REX_RUNTIME()) {
    runtime->GetNotificationBroadcaster().BroadcastNotification(id, kOnlineUser);
  }
}

void DeliverAcceptedInvite(const online::AcceptedInvite& invite) {
  CRACKDOWN_ONLINE_LOG("[XSESSION]", "invite delivered generation={} session={}", invite.generation, invite.session);
  if (rex::kernel::TitleRuntime* runtime = REX_RUNTIME()) {
    runtime->GetNotificationBroadcaster().BroadcastNotification(kInviteAcceptedNotification, kOnlineUser);
  }
}

}  // namespace crackdown

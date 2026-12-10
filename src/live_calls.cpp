#include "live_calls.h"

#include <algorithm>
#include <cstring>

#include "be_bytes.h"
#include "online/invite_refusal.h"

namespace crackdown {
namespace {

constexpr uint32_t kIoPending = 997;
constexpr uint32_t kOverlappedBytes = 28;
constexpr uint32_t kInvalidParameter = 87;
constexpr uint32_t kInsufficientBuffer = 122;
constexpr uint32_t kNoMoreFiles = 18;
constexpr uint32_t kFunctionFailed = 1627;
constexpr uint32_t kNoMoreFilesExtended = 0x80070000u | kNoMoreFiles;
constexpr uint32_t kMarketplaceCountsBytes = 8;
constexpr size_t kMostPages = 8;
constexpr uint32_t kGamertagOffset = 8;
constexpr uint32_t kGamertagBytes = 16;
constexpr uint32_t kFriendStateOffset = 24;
constexpr uint32_t kPresenceCountOffset = 64;
constexpr uint32_t kPresenceTextOffset = 68;

StorageTransfer Refuse(PPCContext& ctx, uint32_t error) {
  ctx.r3.u64 = error;
  return StorageTransfer{error, 0, 0};
}

StorageTransfer Complete(PPCContext& ctx, const GuestView& view, uint32_t overlapped, const StorageTransfer& transfer,
                         const StorageCompletion& complete) {
  if (!view(overlapped, kOverlappedBytes, true)) return Refuse(ctx, kInvalidParameter);
  complete(overlapped, transfer);
  ctx.r3.u64 = kIoPending;
  return transfer;
}

void WriteFriend(uint8_t* record, const LiveFriend& buddy) {
  std::memset(record, 0, kLiveFriendBytes);
  StoreBE64(record, 0, buddy.xuid);
  std::memcpy(record + kGamertagOffset, buddy.name.data(), std::min<size_t>(buddy.name.size(), kGamertagBytes - 1));
  StoreBE32(record, kFriendStateOffset, buddy.online ? kLiveFriendOnline : 0);
  uint32_t chars = 0;
  for (const char c : buddy.status) {
    if (chars + 1 >= kLiveFriendPresenceChars || static_cast<unsigned char>(c) >= 0x80) break;
    record[kPresenceTextOffset + chars * 2 + 1] = uint8_t(c);
    ++chars;
  }
  StoreBE32(record, kPresenceCountOffset, chars);
}

}  // namespace

void MuteListQueryCall(PPCContext& ctx, const GuestView& view) {
  uint8_t* muted = view(ctx.r5.u32, 4, true);
  if (!muted) {
    ctx.r3.u64 = kInvalidParameter;
    return;
  }
  StoreBE32(muted, 0, 0);
  ctx.r3.u64 = 0;
}

std::optional<InviteCall> ReadInviteCall(PPCContext& ctx, const GuestView& view) {
  const uint32_t count = ctx.r4.u32;
  const uint32_t overlapped = ctx.r7.u32;
  const uint8_t* xuids = count && count <= kLiveFriendsPerPage ? view(ctx.r5.u32, count * 8, false) : nullptr;
  if (!xuids || (overlapped && !view(overlapped, kOverlappedBytes, true))) {
    ctx.r3.u64 = kInvalidParameter;
    return std::nullopt;
  }
  InviteCall call{{}, overlapped};
  for (uint32_t i = 0; i < count; ++i) call.xuids.push_back(LoadBE64(xuids, i * 8));
  return call;
}

InviteDispatch::InviteDispatch(std::vector<std::string> players, InviteRoutes routes,
                               std::chrono::steady_clock::time_point now)
    : players_(std::move(players)), routes_(std::move(routes)), started_(now) {
  failed_ = std::any_of(players_.begin(), players_.end(), [](const std::string& player) { return player.empty(); });
}

bool InviteDispatch::Ready(std::chrono::steady_clock::time_point now) {
  if (!failed_ && !sent_) {
    if (!routes_.can_invite()) return false;
    sent_ = true;
    for (const std::string& player : players_) failed_ |= !routes_.send(player);
  }
  if (!failed_) {
    for (const std::string& player : players_) {
      const online::InviteDelivery state = routes_.status(player);
      if (state == online::InviteDelivery::kPending) return false;
      failed_ |= state != online::InviteDelivery::kSent;
    }
  }
  return !failed_ || Permanent() || now >= started_ + kFailureDelay;
}

uint32_t InviteDispatch::Result() const {
  if (failed_ || !sent_) return kFunctionFailed;
  const bool all = std::all_of(players_.begin(), players_.end(), [this](const std::string& player) {
    return routes_.status(player) == online::InviteDelivery::kSent;
  });
  return all ? 0 : kFunctionFailed;
}

InviteAnswer InviteDispatch::Answer() const {
  const uint32_t result = Result();
  return {result, result && Permanent() ? 0 : result};
}

bool InviteDispatch::Permanent() const { return failed_ && online::IsPermanentInviteRefusal(FailureReason()); }

std::string InviteDispatch::FailureReason() const {
  for (const std::string& player : players_) {
    if (player.empty()) return "not_friends";
    if (routes_.status(player) == online::InviteDelivery::kSent) continue;
    const std::string reason = routes_.reason ? routes_.reason(player) : std::string();
    return reason.empty() ? "unreachable" : reason;
  }
  return {};
}

StorageTransfer MarketplaceCountsCall(PPCContext& ctx, const GuestView& view, const StorageCompletion& complete) {
  if (ctx.r5.u32 < kMarketplaceCountsBytes) return Refuse(ctx, kInsufficientBuffer);
  uint8_t* results = view(ctx.r6.u32, kMarketplaceCountsBytes, true);
  if (!results) return Refuse(ctx, kInvalidParameter);
  std::memset(results, 0, kMarketplaceCountsBytes);
  if (ctx.r7.u32) return Complete(ctx, view, ctx.r7.u32, {}, complete);
  ctx.r3.u64 = 0;
  return StorageTransfer{};
}

void FriendListWatch::Handed(const std::vector<LiveFriend>& friends) {
  std::lock_guard<std::mutex> lock(mutex_);
  known_ = friends;
}

uint32_t FriendListWatch::Changed(const std::vector<LiveFriend>& friends) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!known_) return 0;
  const auto has = [](const std::vector<LiveFriend>& list, uint64_t xuid) {
    return std::any_of(list.begin(), list.end(), [xuid](const LiveFriend& f) { return f.xuid == xuid; });
  };
  const bool same = friends.size() == known_->size() &&
                    std::equal(friends.begin(), friends.end(), known_->begin(), [](const LiveFriend& a, const LiveFriend& b) {
                      return a.xuid == b.xuid && a.online == b.online && a.name == b.name && a.status == b.status;
                    });
  if (same) return 0;
  const bool added = std::any_of(friends.begin(), friends.end(), [&](const LiveFriend& f) { return !has(*known_, f.xuid); });
  const bool removed = std::any_of(known_->begin(), known_->end(), [&](const LiveFriend& f) { return !has(friends, f.xuid); });
  known_ = friends;
  return added ? kFriendAddedNotification : removed ? kFriendRemovedNotification : kFriendsPresenceNotification;
}

uint32_t FriendEnumerators::Create(PPCContext& ctx, const GuestView& view, const std::vector<LiveFriend>& friends,
                                   const MakeHandle& make_handle) {
  const size_t first = ctx.r4.u32;
  const uint32_t count = ctx.r5.u32;
  const uint32_t handle_out = ctx.r7.u32;
  uint8_t* size = view(ctx.r6.u32, 4, true);
  const uint8_t* handle = view(handle_out, 4, true);
  uint32_t result = 0;
  if (!count || count > kLiveFriendsPerPage || !size || !handle) {
    result = kInvalidParameter;
  } else if (!make_handle(handle_out)) {
    result = kFunctionFailed;
  } else {
    Page page{LoadBE32(handle, 0), {}};
    for (size_t i = first; i < friends.size() && page.friends.size() < count; ++i) page.friends.push_back(friends[i]);
    StoreBE32(size, 0, count * kLiveFriendBytes);
    std::lock_guard<std::mutex> lock(mutex_);
    std::erase_if(pages_, [&page](const Page& old) { return old.handle == page.handle; });
    if (pages_.size() == kMostPages) pages_.erase(pages_.begin());
    pages_.push_back(std::move(page));
  }
  ctx.r3.u64 = result;
  return result;
}

std::optional<StorageTransfer> FriendEnumerators::Read(PPCContext& ctx, const GuestView& view,
                                                       const StorageCompletion& complete) {
  const uint32_t handle = ctx.r3.u32;
  Page page;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto found = std::find_if(pages_.begin(), pages_.end(), [handle](const Page& p) { return p.handle == handle; });
    if (found == pages_.end()) return std::nullopt;
    page = std::move(*found);
    pages_.erase(found);
  }
  const uint32_t overlapped = ctx.r7.u32;
  const uint32_t records = std::min<uint32_t>(uint32_t(page.friends.size()), ctx.r5.u32 / kLiveFriendBytes);
  if (!page.friends.empty() && !records) return Refuse(ctx, kInsufficientBuffer);
  if (records) {
    uint8_t* out = view(ctx.r4.u32, records * kLiveFriendBytes, true);
    if (!out) return Refuse(ctx, kInvalidParameter);
    for (uint32_t i = 0; i < records; ++i) WriteFriend(out + size_t(i) * kLiveFriendBytes, page.friends[i]);
  }
  const StorageTransfer transfer =
      records ? StorageTransfer{0, 0, records} : StorageTransfer{kFunctionFailed, kNoMoreFilesExtended, 0};
  if (overlapped) return Complete(ctx, view, overlapped, transfer, complete);
  if (uint8_t* items = view(ctx.r6.u32, 4, true)) StoreBE32(items, 0, records);
  ctx.r3.u64 = records ? 0 : kNoMoreFiles;
  return transfer;
}

}  // namespace crackdown

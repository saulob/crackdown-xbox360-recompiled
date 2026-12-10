#pragma once

#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include <rex/ppc/context.h>

#include "online/match_types.h"
#include "title_storage.h"

namespace crackdown {

// Xbox LIVE library calls the runtime cannot answer for the title-local LIVE profile. Each takes the title's register
// layout, sets r3 and says what it answered.

// XContentGetMarketplaceCounts(user, categories, results size, results*, overlapped*). The port sells nothing, so both
// counts are zero. The title's sign-in screen waits for this call to succeed.
StorageTransfer MarketplaceCountsCall(PPCContext& ctx, const GuestView& view, const StorageCompletion& complete);

// XUserMuteListQuery(user, XUID, BOOL* muted): XLIVEBASE 0x0005800E. The port has no mute list, so nobody is muted; the
// runtime does not implement the message and would leave the title's BOOL unwritten.
void MuteListQueryCall(PPCContext& ctx, const GuestView& view);

// XInviteSend(user, count, const XUID*, const WCHAR* text, overlapped*): XLIVEBASE 0x00050002.
struct InviteCall {
  std::vector<uint64_t> xuids;
  uint32_t overlapped = 0;
};
// Nothing, with the error in r3, for arguments that cannot be served.
std::optional<InviteCall> ReadInviteCall(PPCContext& ctx, const GuestView& view);

struct InviteRoutes {
  std::function<bool()> can_invite;
  std::function<bool(const std::string& player)> send;
  std::function<online::InviteDelivery(const std::string& player)> status;
  // The service's code for why this player was not invited.
  std::function<std::string(const std::string& player)> reason;
};

// How the title's overlapped is completed. The title's queue reads only `extended`: non-zero puts the invitation back in
// the queue (Base) or pauses the queue (TU6); zero finishes the entry. `result` always says what happened.
struct InviteAnswer {
  uint32_t result = 0;
  uint32_t extended = 0;
};

// One XInviteSend: waits for the hosted session, sends, and succeeds only once the service accepted every invitation.
class InviteDispatch {
 public:
  // The Base title resends an invitation completed with an error on its next frame, so a transient failure is not
  // reported sooner than this. A permanent refusal is completed at once, without an error the title would retry.
  static constexpr std::chrono::seconds kFailureDelay{5};

  // An empty player is a recipient that is not a friend on the service.
  InviteDispatch(std::vector<std::string> players, InviteRoutes routes, std::chrono::steady_clock::time_point now);
  bool Ready(std::chrono::steady_clock::time_point now);
  uint32_t Result() const;
  InviteAnswer Answer() const;
  // The code for the first recipient that was not invited; empty when none failed.
  std::string FailureReason() const;

 private:
  std::vector<std::string> players_;
  InviteRoutes routes_;
  std::chrono::steady_clock::time_point started_;
  bool Permanent() const;

  bool sent_ = false;
  bool failed_ = false;
};

// XONLINE_FRIEND
inline constexpr uint32_t kLiveFriendBytes = 196;
inline constexpr uint32_t kLiveFriendsPerPage = 100;
inline constexpr uint32_t kLiveFriendOnline = 1;
inline constexpr uint32_t kLiveFriendPresenceChars = 64;

struct LiveFriend {
  uint64_t xuid = 0;
  std::string name;
  bool online = false;
  // Why the friend cannot be invited, written as the record's presence text; empty when they can.
  std::string status = {};
};

// What the title hears when its friend list changes. The title reads the list again on any of these and otherwise only
// on a timer, so a friend who comes online is missed without one.
inline constexpr uint32_t kFriendsPresenceNotification = 0x04000001;  // XN_FRIENDS_PRESENCE_CHANGED
inline constexpr uint32_t kFriendAddedNotification = 0x04000002;      // XN_FRIENDS_FRIEND_ADDED
inline constexpr uint32_t kFriendRemovedNotification = 0x04000003;     // XN_FRIENDS_FRIEND_REMOVED

// The list the title last read, to announce when what it would read now differs.
class FriendListWatch {
 public:
  // The title read this list.
  void Handed(const std::vector<LiveFriend>& friends);
  // The notification to send for `now`, or 0 when the title already has it or has not read a list yet. A change is
  // announced once.
  uint32_t Changed(const std::vector<LiveFriend>& friends);

 private:
  std::mutex mutex_;
  std::optional<std::vector<LiveFriend>> known_;
};

// The friends enumerators the title has created and not yet read.
class FriendEnumerators {
 public:
  // Writes a new kernel handle at the guest address, so the title's own CloseHandle succeeds.
  using MakeHandle = std::function<bool(uint32_t handle_out)>;

  // XFriendsCreateEnumerator(user, first, count, DWORD* buffer size, HANDLE* handle)
  uint32_t Create(PPCContext& ctx, const GuestView& view, const std::vector<LiveFriend>& friends,
                  const MakeHandle& make_handle);
  // XamEnumerate(handle, buffer, size, DWORD* items, overlapped*). Nothing for a handle not made here.
  std::optional<StorageTransfer> Read(PPCContext& ctx, const GuestView& view, const StorageCompletion& complete);

 private:
  struct Page {
    uint32_t handle = 0;
    std::vector<LiveFriend> friends;
  };

  std::mutex mutex_;
  std::vector<Page> pages_;
};

}  // namespace crackdown

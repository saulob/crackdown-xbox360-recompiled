#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "online/protocol.h"

namespace crackdown {

// The one local player of a console owns the title-local LIVE profile while Online play has signed it in.
inline constexpr uint32_t kOnlineUser = 0;
// XUserCheckPrivilege may also ask for any signed-in user.
inline constexpr uint32_t kAnyUser = 0xFF;
constexpr bool LiveProfileUser(uint32_t user, bool live) { return live && user == kOnlineUser; }
constexpr bool LivePrivilegeUser(uint32_t user, bool live) { return live && (user == kOnlineUser || user == kAnyUser); }

// XUserGetSigninState: 2 = signed in to LIVE.
inline constexpr uint32_t kSignedInToLive = 2;

// A stable online-style XUID (0x0009 prefix) derived only from a public id, never from the token.
uint64_t VirtualXuid(std::string_view friend_code);
// The XUID a search row's host is known by: its friend code, or for a stranger's public session, the session.
uint64_t AdXuid(const online::PlayerMatchAd& ad);

// One XUSER_CONTEXT or fixed-size XUSER_PROPERTY of a session, by the title's own id.
struct SessionValue {
  uint32_t id = 0;
  uint64_t value = 0;
};
using SessionValues = std::vector<SessionValue>;
inline constexpr size_t kMostSessionValues = 32;

constexpr bool SessionContext(uint32_t id) { return (id >> 28) == 0; }
// The value's size from the id's type nibble; 0 for strings and binary data.
uint32_t SessionValueBytes(uint32_t id);
void StoreSessionValue(SessionValues& values, uint32_t id, uint64_t value);
std::string EncodeSessionValues(const SessionValues& values);
SessionValues DecodeSessionValues(std::string_view hex);
// The title's own match rule: a queried context (or its build stamp) excludes a session that published another value,
// unless either side holds that filter's "any" value.
bool SessionMatches(const SessionValues& session, const SessionValues& query);

// What a Title Update 6 host publishes about its downloadable content: the features in use and the installed packs'
// capabilities.
inline constexpr uint32_t kDlcFeaturesProperty = 0x10000234;
inline constexpr uint32_t kDlcResourcesProperty = 0x10000235;
struct DlcUse {
  uint32_t features = 0;
  uint32_t resources = 0;
};
// Empty unless both are published; the base game publishes neither.
std::optional<DlcUse> SessionDlcUse(const SessionValues& session);

// XSessionCreate flags.
inline constexpr uint32_t kSessionCreateHost = 0x1;
inline constexpr uint32_t kSessionCreatePeerNetwork = 0x20;

// The title's online session. Only one on a peer network belongs to the service (System Link's does not), and later
// calls name theirs by handle, so one for an earlier session leaves the current one alone.
class OnlineSessionOwner {
 public:
  static constexpr bool Claims(uint32_t flags) { return (flags & kSessionCreatePeerNetwork) != 0; }
  // Returns the new session's generation.
  uint32_t Take(uint32_t handle) {
    handle_ = handle;
    return ++generation_;
  }
  bool Owns(uint32_t handle) const { return handle != 0 && handle_ == handle; }
  bool Current(uint32_t generation) const { return handle_ != 0 && generation_ == generation; }
  void Release() { handle_ = 0; }

 private:
  std::atomic<uint32_t> handle_{0};
  std::atomic<uint32_t> generation_{0};
};

// XSESSION_INFO: XNKID (8), XNADDR (36), XNKEY (16).
inline constexpr uint32_t kSessionInfoBytes = 60;
inline constexpr uint32_t kXnkidBytes = 8;
inline constexpr uint32_t kXnAddrInfoOffset = 8;
inline constexpr uint32_t kXnkeyInfoOffset = 44;
inline constexpr uint32_t kXnkeyBytes = 16;
// XSESSION_SEARCHRESULT_HEADER, then results: XSESSION_INFO, four slot counts and the property and context arrays,
// which follow the last result.
inline constexpr uint32_t kSearchHeaderBytes = 8;
inline constexpr uint32_t kSearchResultBytes = 92;
// What the title's XSessionSearchEx wrapper requires per requested result.
inline constexpr uint32_t kSearchBytesPerResult = 1326;
// XSessionSearchByID: the wrapper requires 8 + 1326 bytes and one result in the usual search layout.
inline constexpr uint32_t kSearchByIdBytes = 1334;

// The 8-byte session id from the service's 16 hex digits; zeros when malformed.
std::vector<uint8_t> SessionIdBytes(std::string_view session);
std::string SessionIdText(const uint8_t* bytes);
uint64_t SessionIdValue(std::string_view session);

// XNKID and XNKEY as XNetCreateKey makes them. The same entropy always gives the same pair.
void MakeNetKey(uint64_t entropy, uint8_t* id, uint8_t* key);

// A complete XSESSION_INFO for `session`, hosted by `host_xuid` at the synthetic `host_address`.
void WriteSessionInfo(uint8_t* info, std::string_view session, uint64_t host_xuid, uint32_t host_address);

// Writes an XSESSION_SEARCHRESULT_HEADER and its results at guest address `header_address` (host view `header`), at
// most `max_results` of `ads`, each with its open public slot. Returns the results written; nothing is written when
// `capacity` cannot hold them.
uint32_t WriteSearchResults(uint8_t* header, uint32_t header_address, uint32_t capacity, uint32_t max_results,
                            const std::vector<online::PlayerMatchAd>& ads);
bool WriteSearchByIdResult(uint8_t* header, uint32_t header_address, uint32_t capacity, const online::PlayerMatchAd& ad);

// XSessionCreate's overlapped result for a join the service answered with `code` (empty: accepted). The title turns
// these XONLINE errors into its session full, session gone and unable to connect dialogs.
uint32_t JoinRefusalResult(const std::string& code);

// XN_LIVE_INVITE_ACCEPTED: its parameter is the user index that accepted.
inline constexpr uint32_t kInviteAcceptedNotification = 0x02000002;
// XINVITE_INFO: invitee XUID, inviter XUID, title id, the host's XSESSION_INFO, fFromGameInvite.
inline constexpr uint32_t kInviteInfoBytes = 84;
inline constexpr uint32_t kCrackdownTitleId = 0x4D5307DC;
void WriteInviteInfo(uint8_t* info, uint64_t invitee, uint64_t inviter, uint32_t host_address, std::string_view session);

// The game's privacy option (Play with anyone, Friends only, Only people I invite) as the service names it. Anything
// unknown stays invitation-only, so a session is never listed by mistake.
const char* PrivacyOfOption(uint32_t option);

// Called by the online service once an accepted invite's party is joined; tells the game to read the invite.
void DeliverAcceptedInvite(const online::AcceptedInvite& invite);

// What the title hears when its LIVE sign-in comes or goes. It re-reads its sign-in state only on these.
inline constexpr uint32_t kSigninChangedNotification = 0x0000000A;   // XN_SYS_SIGNINCHANGED
inline constexpr uint32_t kLiveConnectionNotification = 0x02000001;  // XN_LIVE_CONNECTIONCHANGED
inline constexpr uint32_t kLiveConnectionEstablished = 0x001510F0;   // XONLINE_S_LOGON_CONNECTION_ESTABLISHED
inline constexpr uint32_t kLiveConnectionLost = 0x80151802;          // the runtime's no-network answer
inline constexpr double kLiveLossGraceSeconds = 10.0;

// A reconnect shorter than the grace period is not reported, so it does not end a game that is still connected to its
// peers; switching Online play off is reported at once.
class LiveAnnouncer {
 public:
  // The new state to announce, if any.
  std::optional<bool> Update(bool signed_in, bool enabled, double now);

 private:
  bool announced_ = false;
  std::optional<double> lost_since_;
};
void AnnounceLiveSignIn(bool signed_in);
// Tells the title when the friend list it read no longer matches the service's.
void AnnounceFriendListChange();

}  // namespace crackdown

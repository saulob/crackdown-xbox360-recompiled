#include "player_match.h"

#include <algorithm>
#include <cstring>
#include <optional>

#include "be_bytes.h"
#include "player_match_net.h"

namespace crackdown {
namespace {

constexpr uint64_t kOnlineXuidPrefix = 0x0009000000000000ull;
constexpr uint64_t kXuidBits = 0x0000FFFFFFFFFFFFull;
constexpr uint32_t kSessionIdBytes = 8;

uint64_t Fnv1a64(std::string_view text) {
  uint64_t hash = 0xCBF29CE484222325ull;
  for (const char c : text) {
    hash ^= static_cast<unsigned char>(c);
    hash *= 0x100000001B3ull;
  }
  return hash;
}

int HexDigit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

// The title's XUSER_PROPERTY for its build; the one property its queries compare exactly.
constexpr uint32_t kBuildStampProperty = 0x10000010;
constexpr uint32_t kContextBytes = 8;
constexpr uint32_t kPropertyBytes = 24;
constexpr uint32_t kPropertyTypeOffset = 8;
constexpr uint32_t kPropertyDataOffset = 16;

std::optional<uint32_t> AnyValue(uint32_t id) {
  switch (id) {
    case 0x9:
    case 0xD: return 5;
    case 0xA: return 3;
    case 0xB: return 2;
    default: return std::nullopt;
  }
}

}  // namespace

uint32_t SessionValueBytes(uint32_t id) {
  switch (id >> 28) {
    case 0:
    case 1:
    case 5: return 4;
    case 2:
    case 3:
    case 7: return 8;
    default: return 0;
  }
}

void StoreSessionValue(SessionValues& values, uint32_t id, uint64_t value) {
  for (SessionValue& known : values) {
    if (known.id != id) continue;
    known.value = value;
    return;
  }
  if (values.size() < kMostSessionValues && SessionValueBytes(id)) values.push_back({id, value});
}

std::string EncodeSessionValues(const SessionValues& values) {
  static constexpr char kHex[] = "0123456789abcdef";
  std::string text;
  const auto append = [&text](uint64_t value, uint32_t bytes) {
    for (uint32_t i = bytes; i-- > 0;) {
      const uint8_t byte = uint8_t(value >> (i * 8));
      text += kHex[byte >> 4];
      text += kHex[byte & 0xF];
    }
  };
  for (const SessionValue& v : values) {
    append(v.id, 4);
    append(v.value, SessionValueBytes(v.id));
  }
  return text;
}

SessionValues DecodeSessionValues(std::string_view hex) {
  size_t at = 0;
  const auto take = [&hex, &at](uint32_t bytes) -> std::optional<uint64_t> {
    if (hex.size() - at < size_t(bytes) * 2) return std::nullopt;
    uint64_t value = 0;
    for (uint32_t i = 0; i < bytes * 2; ++i) {
      const int digit = HexDigit(hex[at++]);
      if (digit < 0) return std::nullopt;
      value = value << 4 | uint64_t(digit);
    }
    return value;
  };
  SessionValues values;
  while (at < hex.size()) {
    const std::optional<uint64_t> id = take(4);
    const uint32_t bytes = id ? SessionValueBytes(uint32_t(*id)) : 0;
    const std::optional<uint64_t> value = bytes ? take(bytes) : std::nullopt;
    if (!value || values.size() == kMostSessionValues) return {};
    values.push_back({uint32_t(*id), *value});
  }
  return values;
}

bool SessionMatches(const SessionValues& session, const SessionValues& query) {
  for (const SessionValue& wanted : query) {
    if (!SessionContext(wanted.id) && wanted.id != kBuildStampProperty) continue;
    const auto found = std::find_if(session.begin(), session.end(),
                                    [&wanted](const SessionValue& v) { return v.id == wanted.id; });
    if (found == session.end() || found->value == wanted.value) continue;
    const std::optional<uint32_t> any = AnyValue(wanted.id);
    if (!any || (wanted.value != *any && found->value != *any)) return false;
  }
  return true;
}

std::optional<DlcUse> SessionDlcUse(const SessionValues& session) {
  std::optional<uint32_t> features, resources;
  for (const SessionValue& v : session) {
    if (v.id == kDlcFeaturesProperty) features = uint32_t(v.value);
    if (v.id == kDlcResourcesProperty) resources = uint32_t(v.value);
  }
  if (!features || !resources) return std::nullopt;
  return DlcUse{*features, *resources};
}

uint64_t VirtualXuid(std::string_view friend_code) {
  const uint64_t bits = Fnv1a64(std::string("crackdown-xuid:") + std::string(friend_code)) & kXuidBits;
  return kOnlineXuidPrefix | (bits ? bits : 1);
}

uint64_t AdXuid(const online::PlayerMatchAd& ad) {
  return ad.player.empty() ? VirtualXuid("session:" + ad.session) : VirtualXuid(ad.player);
}

std::vector<uint8_t> SessionIdBytes(std::string_view session) {
  std::vector<uint8_t> bytes(kSessionIdBytes, 0);
  if (session.size() != kSessionIdBytes * 2) return bytes;
  for (uint32_t i = 0; i < kSessionIdBytes; ++i) {
    const int hi = HexDigit(session[i * 2]);
    const int lo = HexDigit(session[i * 2 + 1]);
    if (hi < 0 || lo < 0) return std::vector<uint8_t>(kSessionIdBytes, 0);
    bytes[i] = uint8_t(hi << 4 | lo);
  }
  return bytes;
}

std::string SessionIdText(const uint8_t* bytes) {
  static constexpr char kHex[] = "0123456789abcdef";
  std::string text;
  for (uint32_t i = 0; i < kSessionIdBytes; ++i) {
    text += kHex[bytes[i] >> 4];
    text += kHex[bytes[i] & 0xF];
  }
  return text;
}

uint64_t SessionIdValue(std::string_view session) {
  uint64_t value = 0;
  for (const uint8_t byte : SessionIdBytes(session)) value = value << 8 | byte;
  return value;
}

void MakeNetKey(uint64_t entropy, uint8_t* id, uint8_t* key) {
  uint64_t state = entropy;
  const auto next = [&state] {
    state += 0x9E3779B97F4A7C15ull;
    uint64_t z = state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
  };
  const uint64_t a = next(), b = next(), c = next();
  for (uint32_t i = 0; i < kXnkidBytes; ++i) id[i] = uint8_t(a >> (i * 8));
  id[0] &= 0x0F;
  for (uint32_t i = 0; i < 8; ++i) {
    key[i] = uint8_t(b >> (i * 8));
    key[8 + i] = uint8_t(c >> (i * 8));
  }
}

void WriteSessionInfo(uint8_t* info, std::string_view session, uint64_t host_xuid, uint32_t host_address) {
  std::memset(info, 0, kSessionInfoBytes);
  const std::vector<uint8_t> id = SessionIdBytes(session);
  std::memcpy(info, id.data(), id.size());
  WriteXnAddr(info + kXnAddrInfoOffset, host_xuid, host_address);
  uint8_t unused_id[kXnkidBytes];
  MakeNetKey(SessionIdValue(session), unused_id, info + kXnkeyInfoOffset);
}

uint32_t WriteSearchResults(uint8_t* header, uint32_t header_address, uint32_t capacity, uint32_t max_results,
                            const std::vector<online::PlayerMatchAd>& ads) {
  const uint32_t count = std::min<uint32_t>(max_results, uint32_t(ads.size()));
  std::vector<SessionValues> values;
  uint32_t needed = kSearchHeaderBytes + count * kSearchResultBytes;
  for (uint32_t i = 0; i < count; ++i) {
    values.push_back(DecodeSessionValues(ads[i].attributes));
    needed += 8;
    for (const SessionValue& v : values[i]) needed += SessionContext(v.id) ? kContextBytes : kPropertyBytes;
  }
  if (capacity < needed) return 0;
  StoreBE32(header, 0, count);
  StoreBE32(header, 4, count ? header_address + kSearchHeaderBytes : 0);
  uint32_t at = kSearchHeaderBytes + count * kSearchResultBytes;
  for (uint32_t i = 0; i < count; ++i) {
    uint8_t* result = header + kSearchHeaderBytes + i * kSearchResultBytes;
    std::memset(result, 0, kSearchResultBytes);
    const uint64_t host = AdXuid(ads[i]);
    WriteSessionInfo(result, ads[i].session, host, SyntheticAddress(host));
    const uint32_t slots = uint32_t(std::clamp(ads[i].slots, 2, online::kMaxParty));
    StoreBE32(result, kSessionInfoBytes + 0, slots - 1);  // open public slots
    StoreBE32(result, kSessionInfoBytes + 8, 1);          // filled public slots: the host
    at += (8 - (header_address + at) % 8) % 8;
    uint32_t properties = 0;
    const uint32_t property_array = at;
    for (const SessionValue& v : values[i]) {
      if (SessionContext(v.id)) continue;
      uint8_t* property = header + at;
      std::memset(property, 0, kPropertyBytes);
      StoreBE32(property, 0, v.id);
      property[kPropertyTypeOffset] = uint8_t(v.id >> 28);
      if (SessionValueBytes(v.id) == 8) {
        StoreBE64(property, kPropertyDataOffset, v.value);
      } else {
        StoreBE32(property, kPropertyDataOffset, uint32_t(v.value));
      }
      at += kPropertyBytes;
      ++properties;
    }
    uint32_t contexts = 0;
    const uint32_t context_array = at;
    for (const SessionValue& v : values[i]) {
      if (!SessionContext(v.id)) continue;
      StoreBE32(header + at, 0, v.id);
      StoreBE32(header + at, 4, uint32_t(v.value));
      at += kContextBytes;
      ++contexts;
    }
    StoreBE32(result, kSessionInfoBytes + 16, properties);
    StoreBE32(result, kSessionInfoBytes + 20, contexts);
    StoreBE32(result, kSessionInfoBytes + 24, properties ? header_address + property_array : 0);
    StoreBE32(result, kSessionInfoBytes + 28, contexts ? header_address + context_array : 0);
  }
  return count;
}

bool WriteSearchByIdResult(uint8_t* header, uint32_t header_address, uint32_t capacity, const online::PlayerMatchAd& ad) {
  std::memset(header, 0, std::min(capacity, kSearchByIdBytes));
  return WriteSearchResults(header, header_address, capacity, 1, {ad}) == 1;
}

uint32_t JoinRefusalResult(const std::string& code) {
  constexpr uint32_t kSessionNotFound = 0x80155200;
  constexpr uint32_t kSessionFull = 0x80155202;
  constexpr uint32_t kServiceUnavailable = 0x80151100;
  constexpr uint32_t kFailed = 0x80004005;
  if (code.empty()) return 0;
  if (code == "party_full") return kSessionFull;
  if (code == "not_found" || code == "offline" || code == "host_left" || code == "expired") return kSessionNotFound;
  if (code == "link_lost" || code == "limit" || code == "rate_limit") return kServiceUnavailable;
  return kFailed;
}

void WriteInviteInfo(uint8_t* info, uint64_t invitee, uint64_t inviter, uint32_t host_address, std::string_view session) {
  std::memset(info, 0, kInviteInfoBytes);
  StoreBE64(info, 0, invitee);
  StoreBE64(info, 8, inviter);
  StoreBE32(info, 16, kCrackdownTitleId);
  WriteSessionInfo(info + 20, session, inviter, host_address);
  StoreBE32(info, 80, 1);
}

const char* PrivacyOfOption(uint32_t option) {
  if (option == 0) return online::kPrivacyPublic;
  if (option == 1) return online::kPrivacyFriends;
  return online::kPrivacyPrivate;
}

std::optional<bool> LiveAnnouncer::Update(bool signed_in, bool enabled, double now) {
  if (signed_in) {
    lost_since_.reset();
    if (announced_) return std::nullopt;
    announced_ = true;
    return true;
  }
  if (!announced_) return std::nullopt;
  if (!lost_since_) lost_since_ = now;
  if (enabled && now - *lost_since_ < kLiveLossGraceSeconds) return std::nullopt;
  announced_ = false;
  lost_since_.reset();
  return false;
}

}  // namespace crackdown

#pragma once

#include <cstdint>
#include <string_view>

#include "online/protocol.h"

namespace crackdown::online {

// Set on the local content mask when an installed marketplace folder failed verification. The game still reads such a
// folder, so the content this machine plays with is unknown and the machine neither hosts nor joins. Never sent.
inline constexpr uint32_t kContentUnverified = 0x10;

enum class ContentVerdict {
  kCompatible,
  kJoinerLacks,     // the session runs with content this machine does not have
  kHostLacks,       // this machine has content the session does not run with
  kGettingBusyOnly,  // only the Getting Busy setting differs
  kHostUnstated,    // the advertisement does not say what content the session runs with
  kUnverified,      // this machine's own content could not be verified
};

// Both machines simulate both players and the guest negotiates nothing but the capability rule, so a session and every
// player in it must run with exactly the same content. Getting Busy is a per-machine license the guest never exchanges.
constexpr ContentVerdict CompareContent(uint32_t local, bool host_stated, uint32_t host) {
  if ((local & kContentUnverified) != 0) return ContentVerdict::kUnverified;
  if (!host_stated) return ContentVerdict::kHostUnstated;
  const uint32_t mine = local & kContentMask;
  const uint32_t theirs = host & kContentMask;
  const uint32_t pack_bits = ~kContentGettingBusy;
  if ((theirs & ~mine & pack_bits) != 0) return ContentVerdict::kJoinerLacks;
  if ((mine & ~theirs & pack_bits) != 0) return ContentVerdict::kHostLacks;
  return mine == theirs ? ContentVerdict::kCompatible : ContentVerdict::kGettingBusyOnly;
}

// The reason code of a verdict, shared with the service; empty when compatible.
constexpr std::string_view ContentReasonCode(ContentVerdict verdict) {
  switch (verdict) {
    case ContentVerdict::kCompatible: return {};
    case ContentVerdict::kJoinerLacks: return "content_missing";
    case ContentVerdict::kHostLacks: return "content_mismatch";
    case ContentVerdict::kGettingBusyOnly: return "getting_busy_mismatch";
    case ContentVerdict::kHostUnstated: return "content_unknown";
    case ContentVerdict::kUnverified: return "content_unverified";
  }
  return {};
}

}  // namespace crackdown::online

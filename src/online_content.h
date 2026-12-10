#pragma once

#include <cstdint>
#include <vector>

#include "content_catalog.h"
#include "dlc.h"
#include "online/content_match.h"
#include "online/protocol.h"

namespace crackdown {

// Base and Title Update 6 serialize different game objects, so each plays only with its own pool.
constexpr const char* OnlineGuest(content::GuestBuild build) {
  return build == content::GuestBuild::kTitleUpdate6 ? online::kGuestTu6 : online::kGuestBase;
}

// The downloadable content this console plays with, as hello `content` carries it. Keys to the City is a mode of
// Free-For-All. Getting Busy counts only when the running guest has it switched on. The guest reads every installed
// folder, so one that fails verification leaves the content unknown: kContentUnverified, which is never sent.
inline uint32_t OnlineContentMask(const std::vector<DlcInfo>& installed, content::GuestBuild build,
                                  bool getting_busy_enabled) {
  uint32_t mask = 0;
  for (const DlcInfo& info : installed) {
    if (!info.verified) {
      mask |= online::kContentUnverified;
      continue;
    }
    if (info.pack == content::DlcPack::kFourPlay) mask |= online::kContentFourPlay;
    if (info.pack == content::DlcPack::kFreeForAll) {
      mask |= online::kContentFreeForAll | online::kContentKeysToTheCity;
      if (build == content::GuestBuild::kTitleUpdate6 && getting_busy_enabled &&
          (info.capabilities & content::kGettingBusyCapability) != 0) {
        mask |= online::kContentGettingBusy;
      }
    }
  }
  return mask;
}

}  // namespace crackdown

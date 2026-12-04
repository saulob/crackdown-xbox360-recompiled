#pragma once

#include <cstdint>
#include <string>

namespace crackdown {

// The runtime refuses guest commits past this many MiB. Title Update 6 with both packs mounted reaches the stock 480 MiB
// during campaign start, and the title's allocator then returns null into code that writes through it. 0 removes the cap.
inline constexpr uint32_t kTitleMemoryCapMb = 0;

inline std::string DescribeTitleMemoryCap(uint32_t megabytes) {
  return megabytes == 0 ? "unlimited" : std::to_string(megabytes) + " MiB";
}

}  // namespace crackdown

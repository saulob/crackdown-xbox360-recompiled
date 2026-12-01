#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace crackdown {

// Destination ownership validation so the Crackdown installer can never replace another game's
// files. A directory name is never trusted: ownership comes from a title-specific marker written
// after a verified install, a recognized Crackdown executable, or is reported as ambiguous.

enum class OwnershipStatus {
  kEmpty,      // nothing there yet: safe to install
  kOwned,      // a Crackdown install (marker or recognized executable)
  kForeign,    // another game's content or a foreign ownership marker
  kAmbiguous,  // non-empty but ownership cannot be determined: refuse destructive replacement
  kUnsafe,     // the destination is a link or otherwise unsafe
};

struct OwnershipResult {
  OwnershipStatus status = OwnershipStatus::kEmpty;
  std::string detail;
  bool can_replace() const { return status == OwnershipStatus::kEmpty || status == OwnershipStatus::kOwned; }
};

// Written into an installed game folder only after a successful verified install.
inline constexpr char kOwnershipMarkerFile[] = ".crackdown-install";

OwnershipResult ValidateDestinationOwnership(const std::filesystem::path& destination,
                                             uint32_t expected_title_id);

// Writes the ownership marker after a verified install. Returns false on failure.
bool WriteOwnershipMarker(const std::filesystem::path& destination, uint32_t title_id);

}  // namespace crackdown

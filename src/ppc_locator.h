#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace crackdown::ppc {

// Read-only PowerPC locator scanning for unknown-build diagnostics. It never patches, installs or
// enables anything: it only reports whether a production hook site is present in a decoded image.
//
// A "decoded image" is the loaded PowerPC guest image (big-endian instructions). On-disk retail XEX
// data is compressed/encrypted and must not be scanned as if it were instructions; callers pass a
// verified decoded buffer.

uint32_t LoadInstruction(const uint8_t* data);

enum class SiteStatus {
  kExact,              // exactly one instruction-exact match
  kUniqueCandidate,    // exactly one masked match that still needs verification
  kAmbiguous,          // more than one match; no candidate is selected
  kMissing,            // no match
  kImportMissing,      // a required import library is not present
  kSectionUnavailable, // the scan range could not be read
  kNoSignature,        // the descriptor has no verified pattern; skipped, never fabricated
};

struct LocatorDescriptor {
  std::string feature;  // player-facing feature name
  std::string hook;     // production hook name (see guest_hooks.h)
  std::string build;    // "Base" or "Title Update 6"
  std::string module;   // module the site lives in, when known
  uint32_t guest_address = 0;  // verified guest VA of the site in the supported build
  std::vector<uint32_t> pattern;  // instructions to match, in order
  std::vector<uint32_t> mask;     // per-instruction AND mask; empty means exact for all
  std::vector<std::string> required_imports;  // import library names that must be present
  int branch_index = -1;          // pattern index of a branch to validate, or -1
  uint32_t expected_branch_target = 0;
  size_t max_candidates = 8;
};

struct SiteMatch {
  std::string feature;
  std::string hook;
  SiteStatus status = SiteStatus::kMissing;
  size_t match_count = 0;                    // full count, even when candidates are truncated
  std::vector<uint32_t> candidate_addresses;  // guest virtual addresses, bounded
  std::string detail;
};

struct ScanRange {
  uint32_t guest_base = 0;  // guest virtual address of the first byte
  const uint8_t* data = nullptr;
  size_t size = 0;
  bool readable = true;
};

SiteMatch ScanSite(const ScanRange& range, const LocatorDescriptor& site,
                   const std::vector<std::string>& imported_libraries);

std::vector<SiteMatch> ScanSites(const ScanRange& range, const std::vector<LocatorDescriptor>& sites,
                                 const std::vector<std::string>& imported_libraries);

// The production hook inventory: real hook names and the build they belong to. Each site carries a
// verified big-endian instruction pattern read read-only from the supported Base or Title Update 6
// image, so the supported builds yield exactly one exact match. A site with no verified pattern is
// reported as kNoSignature instead of inventing a match, keeping the diagnostic honest and the hook
// names shared with the guest hooks.
std::vector<LocatorDescriptor> BaseLocatorInventory();
std::vector<LocatorDescriptor> Tu6LocatorInventory();
std::vector<LocatorDescriptor> ProductionLocatorInventory();

}  // namespace crackdown::ppc

#include "ppc_locator.h"

#include <algorithm>
#include <string>

namespace crackdown::ppc {
namespace {

bool IsBranch(uint32_t instruction, uint32_t& target, uint32_t address) {
  const uint32_t opcode = instruction >> 26;
  if (opcode == 18) {  // b / bl (I-form)
    int32_t li = int32_t(instruction & 0x03FFFFFCu);
    if (li & 0x02000000) {
      li |= ~int32_t(0x03FFFFFCu);
    }
    const bool absolute = (instruction >> 1) & 1u;
    target = absolute ? uint32_t(li) : address + uint32_t(li);
    return true;
  }
  if (opcode == 16) {  // bc / bcl (B-form)
    int32_t bd = int32_t(instruction & 0x0000FFFCu);
    if (bd & 0x00008000) {
      bd |= ~int32_t(0x0000FFFCu);
    }
    const bool absolute = (instruction >> 1) & 1u;
    target = absolute ? uint32_t(bd) : address + uint32_t(bd);
    return true;
  }
  return false;
}

bool MaskedMatch(uint32_t instruction, uint32_t expected, uint32_t mask) {
  return (instruction & mask) == (expected & mask);
}

}  // namespace

uint32_t LoadInstruction(const uint8_t* data) {
  return uint32_t(data[0]) << 24 | uint32_t(data[1]) << 16 | uint32_t(data[2]) << 8 | data[3];
}

SiteMatch ScanSite(const ScanRange& range, const LocatorDescriptor& site,
                   const std::vector<std::string>& imported_libraries) {
  SiteMatch match;
  match.feature = site.feature;
  match.hook = site.hook;

  if (site.pattern.empty()) {
    match.status = SiteStatus::kNoSignature;
    match.detail = "no verified signature for this hook yet";
    return match;
  }
  if (!range.readable || range.data == nullptr || range.size < site.pattern.size() * 4) {
    match.status = SiteStatus::kSectionUnavailable;
    match.detail = "the executable section could not be read";
    return match;
  }
  for (const std::string& required : site.required_imports) {
    if (std::find(imported_libraries.begin(), imported_libraries.end(), required) == imported_libraries.end()) {
      match.status = SiteStatus::kImportMissing;
      match.detail = "required import '" + required + "' is not present";
      return match;
    }
  }

  const bool masked = !site.mask.empty() &&
                      (site.mask.size() != site.pattern.size() ||
                       std::any_of(site.mask.begin(), site.mask.end(), [](uint32_t m) { return m != 0xFFFFFFFFu; }));
  const size_t step = 4;
  const size_t last = range.size - site.pattern.size() * 4;
  for (size_t offset = 0; offset <= last; offset += step) {
    bool matched = true;
    for (size_t i = 0; i < site.pattern.size() && matched; ++i) {
      const uint32_t instruction = LoadInstruction(range.data + offset + i * 4);
      const uint32_t mask = site.mask.empty() ? 0xFFFFFFFFu : site.mask[i];
      matched = MaskedMatch(instruction, site.pattern[i], mask);
    }
    if (!matched) {
      continue;
    }
    if (site.branch_index >= 0 && site.branch_index < int(site.pattern.size())) {
      const uint32_t branch_address = range.guest_base + uint32_t(offset + size_t(site.branch_index) * 4);
      uint32_t target = 0;
      if (!IsBranch(LoadInstruction(range.data + offset + size_t(site.branch_index) * 4), target, branch_address) ||
          target != site.expected_branch_target) {
        continue;
      }
    }
    ++match.match_count;
    if (match.candidate_addresses.size() < site.max_candidates) {
      match.candidate_addresses.push_back(range.guest_base + uint32_t(offset));
    }
  }

  if (match.match_count == 0) {
    match.status = SiteStatus::kMissing;
    match.detail = "no matching instruction sequence";
  } else if (match.match_count == 1) {
    match.status = masked ? SiteStatus::kUniqueCandidate : SiteStatus::kExact;
    match.detail = masked ? "one masked match; verification required" : "one exact match";
  } else {
    match.status = SiteStatus::kAmbiguous;
    match.detail = std::to_string(match.match_count) + " matches; no candidate selected";
  }
  return match;
}

std::vector<SiteMatch> ScanSites(const ScanRange& range, const std::vector<LocatorDescriptor>& sites,
                                 const std::vector<std::string>& imported_libraries) {
  std::vector<SiteMatch> results;
  results.reserve(sites.size());
  for (const LocatorDescriptor& site : sites) {
    results.push_back(ScanSite(range, site, imported_libraries));
  }
  return results;
}

std::vector<LocatorDescriptor> ProductionLocatorInventory() {
  std::vector<LocatorDescriptor> inventory = BaseLocatorInventory();
  const std::vector<LocatorDescriptor> tu6 = Tu6LocatorInventory();
  inventory.insert(inventory.end(), tu6.begin(), tu6.end());
  return inventory;
}

}  // namespace crackdown::ppc

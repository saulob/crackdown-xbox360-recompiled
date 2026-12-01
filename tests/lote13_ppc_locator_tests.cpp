// Lote 13: PowerPC locator engine. Exercises the production big-endian decoder and masked scan with
// synthetic instruction buffers. No guest execution, no real executable, read-only.

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "check.h"
#include "ppc_locator.h"
#include "test_isolation.h"

using namespace crackdown;

namespace {

void PutBe(std::vector<uint8_t>& b, uint32_t instruction) {
  b.push_back(uint8_t(instruction >> 24));
  b.push_back(uint8_t(instruction >> 16));
  b.push_back(uint8_t(instruction >> 8));
  b.push_back(uint8_t(instruction));
}

ppc::LocatorDescriptor ExactSite(const std::vector<uint32_t>& pattern) {
  ppc::LocatorDescriptor site;
  site.feature = "Test";
  site.hook = "TestHook";
  site.build = "Base";
  site.pattern = pattern;
  return site;
}

void TestBigEndianDecode() {
  const uint8_t bytes[] = {0x38, 0x21, 0x00, 0x10};
  CHECK(ppc::LoadInstruction(bytes) == 0x38210010u);
}

void TestExactMatch() {
  std::vector<uint8_t> image;
  PutBe(image, 0x38210010u);  // addi r1, r1, 16
  PutBe(image, 0x4E800020u);  // blr
  ppc::ScanRange range{0x10000u, image.data(), image.size(), true};
  const ppc::SiteMatch match = ppc::ScanSite(range, ExactSite({0x38210010u, 0x4E800020u}), {});
  CHECK(match.status == ppc::SiteStatus::kExact);
  CHECK(match.match_count == 1);
  CHECK(match.candidate_addresses.size() == 1);
  CHECK(match.candidate_addresses[0] == 0x10000u);
}

void TestMaskedMatch() {
  std::vector<uint8_t> image;
  PutBe(image, 0x38210099u);  // low bits differ, opcode/field the same
  ppc::ScanRange range{0x2000u, image.data(), image.size(), true};
  ppc::LocatorDescriptor site = ExactSite({0x38210010u});
  site.mask = {0xFFFF0000u};
  const ppc::SiteMatch match = ppc::ScanSite(range, site, {});
  CHECK(match.status == ppc::SiteStatus::kUniqueCandidate);
  CHECK(match.match_count == 1);
  CHECK(match.candidate_addresses[0] == 0x2000u);
}

void TestAmbiguousMatch() {
  std::vector<uint8_t> image;
  for (int i = 0; i < 3; ++i) {
    PutBe(image, 0x38210010u);
  }
  ppc::ScanRange range{0x4000u, image.data(), image.size(), true};
  ppc::LocatorDescriptor site = ExactSite({0x38210010u});
  site.max_candidates = 2;
  const ppc::SiteMatch match = ppc::ScanSite(range, site, {});
  CHECK(match.status == ppc::SiteStatus::kAmbiguous);
  CHECK(match.match_count == 3);           // full count reported
  CHECK(match.candidate_addresses.size() == 2);  // bounded list
}

void TestMissingMatch() {
  std::vector<uint8_t> image;
  PutBe(image, 0x38210010u);
  ppc::ScanRange range{0u, image.data(), image.size(), true};
  const ppc::SiteMatch match = ppc::ScanSite(range, ExactSite({0x7C0802A6u}), {});
  CHECK(match.status == ppc::SiteStatus::kMissing);
  CHECK(match.match_count == 0);
}

void TestImportMissing() {
  std::vector<uint8_t> image;
  PutBe(image, 0x38210010u);
  ppc::ScanRange range{0u, image.data(), image.size(), true};
  ppc::LocatorDescriptor site = ExactSite({0x38210010u});
  site.required_imports = {"xboxkrnl.exe"};
  const ppc::SiteMatch match = ppc::ScanSite(range, site, {"xam.xex"});
  CHECK(match.status == ppc::SiteStatus::kImportMissing);
}

void TestSectionUnavailable() {
  std::vector<uint8_t> image;
  PutBe(image, 0x38210010u);
  ppc::ScanRange range{0u, image.data(), image.size(), false};
  const ppc::SiteMatch match = ppc::ScanSite(range, ExactSite({0x38210010u}), {});
  CHECK(match.status == ppc::SiteStatus::kSectionUnavailable);
}

void TestNoSignature() {
  std::vector<uint8_t> image;
  PutBe(image, 0x38210010u);
  ppc::ScanRange range{0u, image.data(), image.size(), true};
  const ppc::SiteMatch match = ppc::ScanSite(range, ExactSite({}), {});
  CHECK(match.status == ppc::SiteStatus::kNoSignature);
}

void TestBranchTargetValidation() {
  std::vector<uint8_t> image;
  PutBe(image, 0x48000008u);  // b +8
  ppc::ScanRange range{0x10000u, image.data(), image.size(), true};
  ppc::LocatorDescriptor site = ExactSite({0x48000008u});
  site.branch_index = 0;
  site.expected_branch_target = 0x10008u;
  ppc::SiteMatch match = ppc::ScanSite(range, site, {});
  CHECK(match.status == ppc::SiteStatus::kExact);
  CHECK(match.match_count == 1);

  site.expected_branch_target = 0x10010u;  // wrong target
  match = ppc::ScanSite(range, site, {});
  CHECK(match.status == ppc::SiteStatus::kMissing);
}

void TestProductionInventoryIsPopulated() {
  const std::vector<ppc::LocatorDescriptor> inventory = ppc::ProductionLocatorInventory();
  CHECK(!inventory.empty());
  for (const ppc::LocatorDescriptor& site : inventory) {
    CHECK(!site.feature.empty());
    CHECK(!site.hook.empty());
    CHECK(!site.build.empty());
    CHECK(site.guest_address != 0u);              // every production site has a verified VA
    CHECK(!site.pattern.empty());                 // real signatures, never fabricated
    CHECK(site.pattern.size() % 4 == 0);          // whole big-endian instructions
  }
}

void TestScanSitesInventory() {
  std::vector<uint8_t> image;
  PutBe(image, 0x38210010u);
  ppc::ScanRange range{0u, image.data(), image.size(), true};
  const std::vector<ppc::LocatorDescriptor> inventory = ppc::ProductionLocatorInventory();
  const std::vector<ppc::SiteMatch> results = ppc::ScanSites(range, inventory, {});
  CHECK(results.size() == inventory.size());
  // The 4-byte probe is smaller than every 8-instruction pattern, so each site is honestly reported
  // as unreadable rather than fabricated as a match or skipped as no-signature.
  for (const ppc::SiteMatch& match : results) {
    CHECK(match.status != ppc::SiteStatus::kNoSignature);
    CHECK(match.status == ppc::SiteStatus::kSectionUnavailable);
  }
}

void TestProductionSignatureExactMatch() {
  const std::vector<ppc::LocatorDescriptor> inventory = ppc::ProductionLocatorInventory();
  const ppc::LocatorDescriptor site = inventory.front();  // Base EngineMovie
  std::vector<uint8_t> image;
  for (const uint32_t instruction : site.pattern) {
    PutBe(image, instruction);
  }
  ppc::ScanRange range{site.guest_address, image.data(), image.size(), true};
  const ppc::SiteMatch match = ppc::ScanSite(range, site, {});
  CHECK(match.status == ppc::SiteStatus::kExact);
  CHECK(match.match_count == 1);
  CHECK(match.candidate_addresses.size() == 1);
  CHECK(match.candidate_addresses[0] == site.guest_address);
}

std::vector<uint8_t> LoadFile(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

void ExpectBuildExact(const std::vector<uint8_t>& image, uint32_t guest_base, const char* build) {
  const std::vector<ppc::LocatorDescriptor> inventory = ppc::ProductionLocatorInventory();
  const ppc::ScanRange range{guest_base, image.data(), image.size(), true};
  size_t sites = 0;
  for (const ppc::LocatorDescriptor& site : inventory) {
    if (site.build != build) {
      continue;
    }
    ++sites;
    const ppc::SiteMatch match = ppc::ScanSite(range, site, {});
    CHECK(match.status == ppc::SiteStatus::kExact);
    CHECK(match.match_count == 1);
    CHECK(!match.candidate_addresses.empty() && match.candidate_addresses[0] == site.guest_address);
  }
  CHECK(sites > 0);
}

void TestProductionSignaturesAgainstRealImages() {
  const std::filesystem::path repo = test_isolation::RepoRootFromSrcDir();
  const std::filesystem::path base_path = repo / "out" / "tu6" / "tu0_image.bin";
  const std::filesystem::path tu6_path = repo / "out" / "tu6" / "default_image.bin";
  std::error_code ec;
  if (!std::filesystem::is_regular_file(base_path, ec) || !std::filesystem::is_regular_file(tu6_path, ec)) {
    std::printf("skip: real decoded images not present under out/tu6\n");
    return;
  }
  const std::vector<uint8_t> base = LoadFile(base_path);
  const std::vector<uint8_t> tu6 = LoadFile(tu6_path);
  ExpectBuildExact(base, 0x82000000u, "Base");
  ExpectBuildExact(tu6, 0x82000000u, "Title Update 6");
}

void TestModifiedImageMissingSignature() {
  const std::filesystem::path repo = test_isolation::RepoRootFromSrcDir();
  const std::filesystem::path base_path = repo / "out" / "tu6" / "tu0_image.bin";
  std::error_code ec;
  if (!std::filesystem::is_regular_file(base_path, ec)) {
    std::printf("skip: real decoded image not present under out/tu6\n");
    return;
  }
  test_isolation::IsolatedTempDir temp = test_isolation::IsolatedTempDir::Create("crackdown_lote13_mod");
  if (!temp.ok()) {
    std::printf("skip: isolated temp directory unavailable\n");
    return;
  }
  std::vector<uint8_t> image = LoadFile(base_path);
  const std::vector<ppc::LocatorDescriptor> inventory = ppc::ProductionLocatorInventory();
  const ppc::LocatorDescriptor target = inventory.front();  // Base EngineMovie
  const uint32_t offset = target.guest_address - 0x82000000u;
  image[offset] ^= 0xFFu;  // corrupt the first instruction of one real pattern
  const std::filesystem::path modified = temp.path() / "modified.bin";
  {
    std::ofstream out(modified, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(image.data()), std::streamsize(image.size()));
  }
  const std::vector<uint8_t> reloaded = LoadFile(modified);
  ppc::ScanRange range{0x82000000u, reloaded.data(), reloaded.size(), true};
  const ppc::SiteMatch broken = ppc::ScanSite(range, target, {});
  CHECK(broken.status == ppc::SiteStatus::kMissing);
  CHECK(broken.match_count == 0);
  CHECK(temp.SafeCleanup());
}

}  // namespace

int main() {
  TestBigEndianDecode();
  TestExactMatch();
  TestMaskedMatch();
  TestAmbiguousMatch();
  TestMissingMatch();
  TestImportMissing();
  TestSectionUnavailable();
  TestNoSignature();
  TestBranchTargetValidation();
  TestProductionInventoryIsPopulated();
  TestScanSitesInventory();
  TestProductionSignatureExactMatch();
  TestProductionSignaturesAgainstRealImages();
  TestModifiedImageMissingSignature();
  return check::Finish("lote13_ppc_locator_tests");
}
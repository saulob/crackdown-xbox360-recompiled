// Lote 13: read-only unknown-build diagnostics. Exercises the production classifier, XEX metadata
// reader, execution id, PE section parser, import reader and the report formatter with synthetic
// executables. No game files, no guest execution, no source mutation.

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "build_diagnostics.h"
#include "check.h"
#include "content_catalog.h"
#include "sha256.h"
#include "stfs_builder.h"
#include "test_isolation.h"

namespace fs = std::filesystem;
using namespace crackdown;

namespace {

void Put32(std::vector<uint8_t>& b, size_t at, uint32_t v) {
  b[at] = uint8_t(v >> 24);
  b[at + 1] = uint8_t(v >> 16);
  b[at + 2] = uint8_t(v >> 8);
  b[at + 3] = uint8_t(v);
}

void Put16(std::vector<uint8_t>& b, size_t at, uint16_t v) {
  b[at] = uint8_t(v >> 8);
  b[at + 1] = uint8_t(v);
}

// A small but well-formed XEX2 with an Execution ID, an original PE name and, optionally, an
// uncompressed PE image with one section.
std::vector<uint8_t> BuildXex(uint32_t title_id, uint32_t media_id, uint32_t version, uint32_t base_version,
                              bool include_pe, uint16_t machine) {
  const size_t header = 0x18;
  const size_t opt_count = 2;
  size_t exec_off = header + opt_count * 8;
  exec_off = (exec_off + 0xF) & ~size_t(0xF);
  const std::string pe_name = "default.exe";
  size_t pe_name_off = exec_off + 28;
  pe_name_off = (pe_name_off + 0xF) & ~size_t(0xF);
  size_t pe_off = pe_name_off + pe_name.size() + 1;
  pe_off = (pe_off + 0xF) & ~size_t(0xF);
  const size_t pe_size = include_pe ? 0x200 : 0;
  std::vector<uint8_t> b(pe_off + pe_size, 0);

  std::memcpy(b.data(), "XEX2", 4);
  Put32(b, 0x04, 0);
  Put32(b, 0x08, uint32_t(pe_off));
  Put32(b, 0x0C, 0);
  Put32(b, 0x10, 0);
  Put32(b, 0x14, uint32_t(opt_count));
  Put32(b, header + 0, 0x00040006u);  // Execution ID (real XEX2 key)
  Put32(b, header + 4, uint32_t(exec_off));
  Put32(b, header + 8, 0x000183FFu);  // Original PE name (real XEX2 key)
  Put32(b, header + 12, uint32_t(pe_name_off));

  Put32(b, exec_off + 0, media_id);
  Put32(b, exec_off + 4, version);
  Put32(b, exec_off + 8, base_version);
  Put32(b, exec_off + 12, title_id);
  b[exec_off + 16] = 1;
  b[exec_off + 17] = 1;
  b[exec_off + 18] = 1;
  b[exec_off + 19] = 1;

  std::memcpy(b.data() + pe_name_off, pe_name.data(), pe_name.size());

  if (include_pe) {
    b[pe_off] = 0x4D;
    b[pe_off + 1] = 0x5A;
    Put32(b, pe_off + 0x3C, 0x40);
    const size_t pe = pe_off + 0x40;
    std::memcpy(b.data() + pe, "PE\0\0", 4);
    Put16(b, pe + 4, machine);
    Put16(b, pe + 6, 1);
    Put16(b, pe + 20, 0);
    const size_t sh = pe + 24;
    std::memcpy(b.data() + sh, ".text", 5);
    Put32(b, sh + 8, 0x100);
    Put32(b, sh + 12, 0x1000);
    Put32(b, sh + 16, 0x200);
    Put32(b, sh + 36, 0x60000020);
  }
  return b;
}

GameDescriptor DescriptorFor(const std::vector<uint8_t>& bytes) {
  GameDescriptor game;
  game.xex_name = "default.xex";
  game.xex_size = bytes.size();
  Sha256 sha;
  sha.Update(bytes.data(), bytes.size());
  game.xex_sha256 = sha.Finish();
  return game;
}

void WriteFile(const fs::path& path, const std::vector<uint8_t>& bytes) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
}

void Put32Le(std::vector<uint8_t>& b, size_t at, uint32_t v) {
  b[at] = uint8_t(v);
  b[at + 1] = uint8_t(v >> 8);
  b[at + 2] = uint8_t(v >> 16);
  b[at + 3] = uint8_t(v >> 24);
}

void Put16Le(std::vector<uint8_t>& b, size_t at, uint16_t v) {
  b[at] = uint8_t(v);
  b[at + 1] = uint8_t(v >> 8);
}

// A minimal little-endian PE32 image as produced by a tool-mode decoder: one section, a real entry
// point, image base and size. `guest_base` is the VA the image is loaded at.
std::vector<uint8_t> BuildLePe(uint16_t machine, uint32_t entry_rva, uint32_t image_base,
                               uint32_t image_size) {
  const size_t pe = 0x40;
  const size_t opt = pe + 24;
  const size_t opt_size = 0xE0;
  const size_t table = opt + opt_size;
  const size_t total = table + 40;
  std::vector<uint8_t> b(total, 0);
  b[0] = 0x4D;
  b[1] = 0x5A;
  Put32Le(b, 0x3C, uint32_t(pe));
  std::memcpy(b.data() + pe, "PE\0\0", 4);
  Put16Le(b, pe + 4, machine);
  Put16Le(b, pe + 6, 1);  // one section
  Put16Le(b, pe + 20, uint16_t(opt_size));
  Put32Le(b, opt + 16, entry_rva);
  Put32Le(b, opt + 28, image_base);
  Put32Le(b, opt + 56, image_size);
  std::memcpy(b.data() + table, ".text", 5);
  Put32Le(b, table + 8, 0x1000);   // virtual size
  Put32Le(b, table + 12, 0x1000);  // virtual address
  Put32Le(b, table + 16, 0x200);   // raw size
  Put32Le(b, table + 36, 0x60000020);
  return b;
}

// A little-endian PE32 with one import library imported by ordinal and by name, so the decoded import
// parser can be exercised without any real executable.
std::vector<uint8_t> BuildLePeWithImports() {
  std::vector<uint8_t> b = BuildLePe(0x01F2, 0x1000, 0x82000000u, 0x3000u);
  b.resize(0x2400, 0);
  const size_t pe = 0x40;
  const size_t opt = pe + 24;
  Put32Le(b, opt + 96 + 8, 0x2000);  // import data directory RVA
  // Import descriptor: OriginalFirstThunk, time, forwarder, name RVA, FirstThunk.
  Put32Le(b, 0x2000, 0x2100);
  Put32Le(b, 0x2000 + 12, 0x2200);
  Put32Le(b, 0x2000 + 16, 0x2100);
  // Thunks: ordinal 7, then a name RVA, then terminator.
  Put32Le(b, 0x2100, 0x80000007u);
  Put32Le(b, 0x2100 + 4, 0x2300);
  Put32Le(b, 0x2100 + 8, 0);
  const std::string dll = "KERNEL32.dll";
  std::memcpy(b.data() + 0x2200, dll.data(), dll.size());
  b[0x2300] = 0;  // hint
  b[0x2301] = 0;
  const std::string fn = "CreateFileW";
  std::memcpy(b.data() + 0x2302, fn.data(), fn.size());
  return b;
}

test_isolation::IsolatedTempDir MakeTemp(const std::string& tag) {
  return test_isolation::IsolatedTempDir::Create("crackdown_lote13_" + tag);
}

void TestSupportedBuild() {
  auto iso = MakeTemp("supported");
  CHECK(iso.ok());
  if (!iso.ok()) return;
  const fs::path dir = iso.path();
  const std::vector<uint8_t> xex = BuildXex(content::kTitleId, content::kMediaId, content::kBaseVersion,
                                            content::kBaseVersion, true, 0x01F1);
  WriteFile(dir / "default.xex", xex);
  const GameDescriptor game = DescriptorFor(xex);

  CHECK(ClassifySource(dir, game) == BuildClass::kLikelySupported);
  const BuildDiagnostics diag = DiagnoseBuild(dir, game);
  CHECK(diag.classification == BuildClass::kLikelySupported);
  CHECK(diag.xex.present);
  CHECK(diag.xex.execution_id.present);
  CHECK(diag.xex.execution_id.title_id == content::kTitleId);
  CHECK(diag.xex.execution_id.media_id == content::kMediaId);
  // The retail PE image is compressed/encrypted, so on-disk parsing yields no section table; that is
  // covered separately by TestAnalyzeDecodedImage on a decoded image.
  CHECK(!diag.xex.pe_available);
  CHECK(diag.xex.original_pe_name == "default.exe");
  CHECK(diag.comparison.xex_sha256_match);
  CHECK(!diag.xex_sha256.empty());
  CHECK(iso.SafeCleanup());
}

void TestUnknownCrackdownMatchingSize() {
  auto iso = MakeTemp("unknown_size");
  CHECK(iso.ok());
  if (!iso.ok()) return;
  const fs::path dir = iso.path();
  const std::vector<uint8_t> xex = BuildXex(content::kTitleId, content::kMediaId, 0x00000602,
                                            content::kBaseVersion, false, 0);
  WriteFile(dir / "default.xex", xex);
  GameDescriptor game = DescriptorFor(xex);
  game.xex_sha256 = {};  // a different fingerprint, same size

  const BuildDiagnostics diag = DiagnoseBuild(dir, game);
  CHECK(diag.classification == BuildClass::kUnknownCrackdown);
  CHECK(diag.comparison.title_id_match);
  CHECK(diag.comparison.xex_size_match);
  CHECK(!diag.comparison.xex_sha256_match);
  CHECK(iso.SafeCleanup());
}

void TestUnknownCrackdownWrongSize() {
  auto iso = MakeTemp("unknown_wrongsize");
  CHECK(iso.ok());
  if (!iso.ok()) return;
  const fs::path dir = iso.path();
  const std::vector<uint8_t> xex = BuildXex(content::kTitleId, content::kMediaId, 0x00000602,
                                            content::kBaseVersion, false, 0);
  WriteFile(dir / "default.xex", xex);
  GameDescriptor game = DescriptorFor(xex);
  game.xex_size += 1;  // size no longer matches

  CHECK(ClassifySource(dir, game) == BuildClass::kUnknownCrackdown);
  const BuildDiagnostics diag = DiagnoseBuild(dir, game);
  CHECK(diag.classification == BuildClass::kUnknownCrackdown);
  CHECK(!diag.comparison.xex_size_match);
  CHECK(iso.SafeCleanup());
}

void TestDifferentGame() {
  auto iso = MakeTemp("different");
  CHECK(iso.ok());
  if (!iso.ok()) return;
  const fs::path dir = iso.path();
  const std::vector<uint8_t> xex = BuildXex(0x11223344, 0xDEADBEEF, 1, 1, true, 0x01F1);
  WriteFile(dir / "default.xex", xex);
  const GameDescriptor game = DescriptorFor(xex);

  const BuildDiagnostics diag = DiagnoseBuild(dir, game);
  CHECK(diag.classification == BuildClass::kDifferentGame);
  CHECK(!diag.comparison.title_id_match);
  CHECK(iso.SafeCleanup());
}

void TestCorruptTruncated() {
  auto iso = MakeTemp("corrupt");
  CHECK(iso.ok());
  if (!iso.ok()) return;
  const fs::path dir = iso.path();
  const std::vector<uint8_t> full = BuildXex(content::kTitleId, content::kMediaId, 1, 1, true, 0x01F1);
  const std::vector<uint8_t> truncated(full.begin(), full.begin() + 4);  // "XEX2" only
  WriteFile(dir / "default.xex", truncated);
  const GameDescriptor game = DescriptorFor(full);

  const BuildDiagnostics diag = DiagnoseBuild(dir, game);
  CHECK(diag.classification == BuildClass::kCorrupt);
  CHECK(iso.SafeCleanup());
}

void TestNotAnExecutable() {
  auto iso = MakeTemp("notxex");
  CHECK(iso.ok());
  if (!iso.ok()) return;
  const fs::path dir = iso.path();
  const std::vector<uint8_t> junk = {'N', 'O', 'T', 'E', 'X', 'E', 'C', 0};
  WriteFile(dir / "default.xex", junk);
  const GameDescriptor game = DescriptorFor(junk);

  const BuildDiagnostics diag = DiagnoseBuild(dir, game);
  CHECK(diag.classification == BuildClass::kUnsupportedFormat);
  CHECK(iso.SafeCleanup());
}

void TestMissingExecutable() {
  auto iso = MakeTemp("missing");
  CHECK(iso.ok());
  if (!iso.ok()) return;
  const fs::path dir = iso.path();
  const GameDescriptor game = DescriptorFor(BuildXex(content::kTitleId, content::kMediaId, 1, 1, true, 0));

  CHECK(ClassifySource(dir, game) == BuildClass::kUnsupportedFormat);
  const BuildDiagnostics diag = DiagnoseBuild(dir, game);
  CHECK(diag.classification == BuildClass::kUnsupportedFormat);
  CHECK(iso.SafeCleanup());
}

void TestMixedCaseExecutableName() {
  auto iso = MakeTemp("casing");
  CHECK(iso.ok());
  if (!iso.ok()) return;
  const fs::path dir = iso.path();
  const std::vector<uint8_t> xex = BuildXex(content::kTitleId, content::kMediaId, 1, 1, true, 0x01F1);
  WriteFile(dir / "Default.xex", xex);  // different case
  const GameDescriptor game = DescriptorFor(xex);

  CHECK(ClassifySource(dir, game) == BuildClass::kLikelySupported);
  CHECK(iso.SafeCleanup());
}

void TestPackageClassification() {
  auto iso = MakeTemp("package");
  CHECK(iso.ok());
  if (!iso.ok()) return;
  const fs::path dir = iso.path();
  stfs_test::BuildOptions options;
  options.title = content::kTitleId;
  options.content_type = content::kMarketplaceContentType;
  const std::vector<stfs_test::Item> items = {stfs_test::File("Digest2.txt", -1, stfs_test::Pattern(16, 7))};
  WriteFile(dir / "package.stfs", stfs_test::BuildPackage(items, options));

  const fs::path package = dir / "package.stfs";
  CHECK(ClassifySource(package) == BuildClass::kNotGameSource);
  const BuildDiagnostics diag = DiagnoseBuild(package);
  CHECK(diag.classification == BuildClass::kNotGameSource);
  CHECK(diag.package_present);
  CHECK(diag.package_title_id == content::kTitleId);
  CHECK(diag.package_content_type == content::kMarketplaceContentType);
  CHECK(iso.SafeCleanup());
}

void TestUnsupportedPath() {
  const BuildDiagnostics diag = DiagnoseBuild(fs::path("Z:/does/not/exist/crackdown.iso"));
  CHECK(diag.classification == BuildClass::kUnsupportedFormat);
  CHECK(diag.source_format == SourceFormat::kUnknown);
}

void TestReportIsBoundedAndFilenameOnly() {
  auto iso = MakeTemp("report");
  CHECK(iso.ok());
  if (!iso.ok()) return;
  const fs::path dir = iso.path();
  const std::vector<uint8_t> xex = BuildXex(0x4D5307DC, 0x596F9615, 2, 1, true, 0x01F1);
  WriteFile(dir / "default.xex", xex);
  GameDescriptor game = DescriptorFor(xex);
  game.xex_sha256 = {};

  const BuildDiagnostics diag = DiagnoseBuild(dir, game);
  const std::string md = FormatDiagnosticsMarkdown(diag);
  CHECK(!md.empty());
  CHECK(md.find("unknown-crackdown") != std::string::npos);
  CHECK(md.find("SHA-256") != std::string::npos);
  // The full source path must not appear; only the file name is reported.
  CHECK(md.find(dir.generic_string()) == std::string::npos);
  CHECK(md.find("default.xex") != std::string::npos);
  CHECK(md.size() < 16384);
  CHECK(iso.SafeCleanup());
}

void TestAnalyzeDecodedImage() {
  const uint32_t guest_base = 0x82000000u;
  const std::vector<uint8_t> pe = BuildLePe(0x01F2, 0x745DA8u, guest_base, 0x1811200u);
  BuildDiagnostics diag;
  AnalyzeDecodedImage(pe.data(), pe.size(), guest_base, diag);
  CHECK(diag.xex.pe_available);
  CHECK(diag.xex.pe_machine == 0x01F2u);
  CHECK(diag.xex.entry_point == guest_base + 0x745DA8u);
  CHECK(diag.xex.image_base == guest_base);
  CHECK(diag.xex.image_size == 0x1811200u);
  CHECK(diag.xex.sections.size() == 1);
  CHECK(diag.xex.sections[0].name == ".text");
  CHECK(diag.xex.sections[0].virtual_address == 0x1000u);

  // A buffer with no MZ header is reported, never fabricated.
  BuildDiagnostics bad;
  const std::vector<uint8_t> junk = {'N', 'O', 'P', 'E'};
  AnalyzeDecodedImage(junk.data(), junk.size(), guest_base, bad);
  CHECK(!bad.xex.pe_available);
}

void TestExtractLatestDiagnosticBlock() {
  const std::string text = std::string("noise\n") + kDiagnosticBegin + "\nfirst block\n" + kDiagnosticEnd +
                           "\nmiddle\n" + kDiagnosticBegin + "\nsecond block\n" + kDiagnosticEnd + "\ntail\n";
  const std::string block = ExtractLatestDiagnosticBlock(text);
  CHECK(block.find("second block") != std::string::npos);
  CHECK(block.find("first block") == std::string::npos);
  CHECK(block.find(kDiagnosticBegin) == 0);
  CHECK(ExtractLatestDiagnosticBlock("no markers here").empty());
}

void TestAnalyzeDecodedImageImports() {
  const std::vector<uint8_t> pe = BuildLePeWithImports();
  BuildDiagnostics diag;
  AnalyzeDecodedImage(pe.data(), pe.size(), 0x82000000u, diag);
  CHECK(diag.xex.pe_available);
  CHECK(diag.xex.decoded_imports.size() == 1);
  const XexImportLibrary& lib = diag.xex.decoded_imports[0];
  CHECK(lib.name == "KERNEL32.dll");
  CHECK(lib.thunks.size() == 2);
  CHECK(lib.ordinals.size() == 1 && lib.ordinals[0] == 7);
  CHECK(lib.function_names.size() == 1 && lib.function_names[0] == "CreateFileW");
}

void TestEnrichWithDecodedImageFile() {
  auto iso = MakeTemp("enrich");
  CHECK(iso.ok());
  if (!iso.ok()) return;
  const fs::path path = iso.path() / "decoded.bin";
  WriteFile(path, BuildLePeWithImports());
  BuildDiagnostics diag;
  CHECK(EnrichWithDecodedImageFile(path, 0, diag));
  CHECK(diag.xex.pe_available);
  CHECK(diag.xex.entry_point == 0x82001000u);
  CHECK(diag.xex.image_base == 0x82000000u);
  CHECK(diag.xex.decoded_imports.size() == 1);

  BuildDiagnostics bad;
  CHECK(!EnrichWithDecodedImageFile(iso.path() / "missing.bin", 0, bad));
  CHECK(iso.SafeCleanup());
}

void TestDecodedRealImageMetadata() {
  const fs::path repo = test_isolation::RepoRootFromSrcDir();
  const fs::path base_path = repo / "out" / "tu6" / "tu0_image.bin";
  std::error_code ec;
  if (!fs::is_regular_file(base_path, ec)) {
    std::printf("skip: real decoded image not present under out/tu6\n");
    return;
  }
  BuildDiagnostics diag;
  CHECK(EnrichWithDecodedImageFile(base_path, 0, diag));
  CHECK(diag.xex.pe_available);
  CHECK(diag.xex.pe_machine == 0x01F2u);
  CHECK(diag.xex.image_base == 0x82000000u);
  CHECK(diag.xex.entry_point == 0x82745DA8u);
  CHECK(diag.xex.image_size == 0x01811200u);
  CHECK(diag.xex.sections.size() == 13);
  CHECK(!diag.xex.decoded_imports.empty());
}

}  // namespace

int main() {
  TestSupportedBuild();
  TestUnknownCrackdownMatchingSize();
  TestUnknownCrackdownWrongSize();
  TestDifferentGame();
  TestCorruptTruncated();
  TestNotAnExecutable();
  TestMissingExecutable();
  TestMixedCaseExecutableName();
  TestPackageClassification();
  TestUnsupportedPath();
  TestReportIsBoundedAndFilenameOnly();
  TestAnalyzeDecodedImage();
  TestExtractLatestDiagnosticBlock();
  TestAnalyzeDecodedImageImports();
  TestEnrichWithDecodedImageFile();
  TestDecodedRealImageMetadata();
  return check::Finish("lote13_build_diagnostics_tests");
}
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "game_files.h"

namespace crackdown {

// Read-only diagnostics for a game source the installer was pointed at. The goal is one useful log
// for an unsupported Crackdown build: enough metadata to start investigating a new version without
// running the guest, extracting the whole disc or asking the player to use external tools.
//
// Nothing here mutates the source, starts guest code or changes what is installed.

enum class BuildClass {
  kLikelySupported,   // the cheap pre-check matched the supported executable size; InstallGame confirms
  kUnknownCrackdown,  // a Crackdown executable (known Title ID) with an unsupported fingerprint
  kDifferentGame,     // a different Xbox 360 title
  kNotGameSource,     // a content package (DLC / Title Update) or otherwise not a base-game source
  kUnsupportedFormat, // not a folder, disc image or package, or unreadable
  kCorrupt,           // truncated or malformed
};

enum class SourceFormat { kFolder, kIso, kStfs, kUnknown };

struct XexExecutionId {
  bool present = false;
  uint32_t media_id = 0;
  uint32_t version = 0;
  uint32_t base_version = 0;
  uint32_t title_id = 0;
  uint8_t platform = 0;
  uint8_t executable_type = 0;
  uint8_t disc_number = 0;
  uint8_t disc_count = 0;
};

struct XexImportLibrary {
  std::string name;
  uint32_t import_table_size = 0;
  std::vector<uint32_t> thunks;  // bounded; import thunk guest addresses
  std::vector<uint32_t> ordinals;  // bounded; import ordinals (when imported by ordinal)
  std::vector<std::string> function_names;  // bounded; resolved import names (when available)
};

struct XexOptionalHeader {
  uint32_t key = 0;
  uint64_t value = 0;
};

struct XexSection {
  std::string name;
  uint32_t virtual_address = 0;
  uint32_t virtual_size = 0;
  uint32_t raw_size = 0;
  uint32_t characteristics = 0;
};

struct XexInfo {
  bool present = false;
  uint32_t magic = 0;            // 'XEX2' when read
  uint32_t module_flags = 0;
  uint64_t pe_data_offset = 0;
  uint32_t optional_header_count = 0;
  std::vector<XexOptionalHeader> optional_headers;  // bounded
  XexExecutionId execution_id;
  std::string original_pe_name;
  std::vector<XexImportLibrary> imports;  // bounded
  std::vector<XexImportLibrary> decoded_imports;  // bounded; parsed from a decoded PE import table
  uint32_t entry_point = 0;       // guest VA from the XEX entry-point optional header
  uint32_t image_base = 0;        // guest VA from the XEX image-base optional header
  uint32_t image_size = 0;        // decoded image size, when known
  uint32_t compression_info = 0;  // raw XEX file-compression-info optional header value
  std::string compression_type;   // decoded from the file-format-info optional header, when readable
  std::string encryption_type;    // decoded from the file-format-info optional header, when readable
  uint32_t xexp_descriptor = 0;   // file offset of a delta-patch descriptor, when present
  bool xexp_present = false;      // an external Default.xexp (Title Update) sits beside the source
  std::string xexp_sha256;        // SHA-256 of that external Default.xexp, when present
  std::string region;             // only from actual region metadata; never inferred from disc counts
  bool pe_available = false;      // a decoded little-endian PE image was parsed
  uint16_t pe_machine = 0;
  std::vector<XexSection> sections;  // bounded
  std::vector<std::string> abi_notes;  // bounded; observable ABI differences vs the supported build
  bool truncated = false;
  std::string error;
};

struct ModuleInfo {
  std::string name;
  uint64_t size = 0;
  std::string sha256;
  bool present = false;
};

struct GameFileInfo {
  std::string path;
  uint64_t expected_size = 0;
  uint64_t actual_size = 0;
  bool present = false;
};

struct BuildComparison {
  bool title_id_match = false;
  bool media_id_match = false;
  bool xex_size_match = false;
  bool xex_sha256_match = false;
  bool base_version_match = false;
  std::string supported_build;  // the closest supported configuration, for context only
};

struct BuildDiagnostics {
  std::string format_version = "crackdown-build-diagnostics 1";
  BuildClass classification = BuildClass::kUnsupportedFormat;
  SourceFormat source_format = SourceFormat::kUnknown;
  std::string source_name;  // filename only, never a full personal path
  uint64_t source_size = 0;

  bool package_present = false;  // STFS metadata, when the source is a package
  uint32_t package_title_id = 0;
  uint32_t package_content_type = 0;
  uint32_t package_media_id = 0;
  std::string package_content_id;
  std::string package_display_name;

  bool image_present = false;  // XDVDFS metadata, when the source is a disc image
  uint64_t image_size = 0;
  uint64_t image_partition_offset = 0;

  std::string xex_name;
  uint64_t xex_size = 0;
  std::string xex_sha256;
  XexInfo xex;

  std::vector<ModuleInfo> modules;       // bounded
  std::vector<GameFileInfo> important_files;  // bounded
  BuildComparison comparison;

  bool locator_present = false;             // a decoded image was scanned for production hook sites
  std::string locator_summary;              // one-line exact/unique/missing/ambiguous counts
  std::vector<std::string> locator_results;  // bounded; one line per hook (feature/build/status/address)

  std::string detail;              // one-line reason for the classification
  std::vector<std::string> notes;  // bounded, technical
};

// Cheap classification that reads only enough metadata (file sizes, package header, disc directory)
// to decide whether the expensive install path should run. Never extracts the game.
BuildClass ClassifySource(const std::filesystem::path& source, const GameDescriptor& game = CrackdownGame());

// Full read-only diagnostics. Reads the executable header, execution id, imports and hashes the
// executable, bounded at every step. Safe on truncated or malformed input.
BuildDiagnostics DiagnoseBuild(const std::filesystem::path& source, const GameDescriptor& game = CrackdownGame());

// A bounded, structured, privacy-safe Markdown report. Source paths are reduced to file names before
// formatting; callers should still pass the text through the launcher's sanitizer for the Bug Report.
std::string FormatDiagnosticsMarkdown(const BuildDiagnostics& diag);

// Parses a decoded little-endian PowerPC PE image (as produced by the ReXGlue tool-mode decoder) and
// fills the PE section table, entry point, image base and size on `diag`. Read-only; never runs guest code.
void AnalyzeDecodedImage(const uint8_t* data, size_t size, uint32_t guest_base, BuildDiagnostics& diag);

// Reads a decoded PE image file (bounded) and folds it into `diag` via AnalyzeDecodedImage. Returns
// false and adds a note when the file cannot be read; never runs guest code or mutates the source.
bool EnrichWithDecodedImageFile(const std::filesystem::path& decoded_path, uint32_t guest_base,
                                BuildDiagnostics& diag);

// Markers that delimit one complete diagnostic block inside the session log.
inline constexpr char kDiagnosticBegin[] = "=== BEGIN BUILD DIAGNOSTIC ===";
inline constexpr char kDiagnosticEnd[] = "=== END BUILD DIAGNOSTIC ===";

// Returns the last complete diagnostic block (markers included) found in `log_text`, or empty.
std::string ExtractLatestDiagnosticBlock(const std::string& log_text);

}  // namespace crackdown

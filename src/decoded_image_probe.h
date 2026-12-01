#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace crackdown {

// Runs the existing ReXGlue tool-mode decoder (crackdown_dump_image) as a short-lived, headless child
// process to produce a decoded little-endian PowerPC PE image for read-only diagnostics. The decoder
// never runs guest code, opens a window, plays audio or mutates the source XEX/XEXP; it only reads the
// image and writes the decoded bytes to `temp_dir`. The caller owns and deletes the returned file.

struct DecodeProbeResult {
  bool ok = false;
  std::filesystem::path decoded_path;  // valid only when ok; caller deletes it
  uint32_t guest_base = 0;             // image base read from the decoded PE
  std::string error;
};

// Locates the standalone decoder executable. Honours CRACKDOWN_DUMP_IMAGE, then searches beside the
// launcher and the repository build output directories. Returns an empty path when not found.
std::filesystem::path FindDecoderExecutable();

// Decodes `xex_name` under `game_root` (optionally applying `update_root`'s Default.xexp) into a new
// file inside `temp_dir`. Returns ok=false with a technical reason on any failure; never throws.
DecodeProbeResult DecodeXexForDiagnostics(const std::filesystem::path& game_root,
                                          const std::string& xex_name,
                                          const std::filesystem::path& update_root,
                                          const std::filesystem::path& temp_dir);

}  // namespace crackdown

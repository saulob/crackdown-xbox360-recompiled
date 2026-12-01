#include "build_diagnostics.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <functional>
#include <utility>

#include "content_catalog.h"
#include "sha256.h"
#include "stfs.h"
#include "xdvdfs.h"

namespace crackdown {
namespace {

namespace fs = std::filesystem;

// Bounds derived from the real Crackdown content and the reference diagnostics. They reject malformed
// input without rejecting any known supported release.
constexpr size_t kMaxOptionalHeaders = 256;
constexpr size_t kMaxImportLibraries = 64;
constexpr size_t kMaxImportsPerLibrary = 4096;
constexpr size_t kMaxSections = 96;
constexpr size_t kMaxImportantFiles = 24;
constexpr size_t kMaxModules = 16;
constexpr size_t kMaxNotes = 24;
constexpr uint64_t kMaxExecutableBytes = 512ull << 20;  // a base xex is ~14 MB
constexpr size_t kHashChunk = 64u << 10;

// A bounded reader over either a folder file or a disc image file.
class Reader {
 public:
  bool ok() const { return ok_; }
  uint64_t size() const { return size_; }

  bool ReadAt(uint64_t offset, void* out, size_t length) {
    if (!ok_ || length == 0) {
      return length == 0;
    }
    if (offset > size_ || length > size_ - offset) {
      return false;
    }
    return impl_(offset, out, length);
  }

  bool ReadU32(uint64_t offset, uint32_t& out) {
    unsigned char b[4];
    if (!ReadAt(offset, b, sizeof(b))) {
      return false;
    }
    out = uint32_t(b[0]) << 24 | uint32_t(b[1]) << 16 | uint32_t(b[2]) << 8 | b[3];
    return true;
  }

  template <typename Fn>
  static Reader FromFile(const fs::path& path, Fn impl) {
    Reader r;
    std::error_code ec;
    const uintmax_t sz = fs::file_size(path, ec);
    if (ec) {
      return r;
    }
    r.size_ = uint64_t(sz);
    r.impl_ = std::move(impl);
    r.ok_ = true;
    return r;
  }

  static Reader FromImage(xdvdfs::Image& image) {
    Reader r;
    r.size_ = image.image_size();
    r.impl_ = [&image](uint64_t offset, void* out, size_t length) { return image.ReadAt(offset, out, length); };
    r.ok_ = true;
    return r;
  }

 private:
  std::function<bool(uint64_t, void*, size_t)> impl_;
  uint64_t size_ = 0;
  bool ok_ = false;
};

std::string Hex32(uint32_t value) {
  static constexpr char kDigits[] = "0123456789ABCDEF";
  std::string out(8, '0');
  for (int i = 0; i < 8; ++i) {
    out[size_t(7 - i)] = kDigits[value & 0xF];
    value >>= 4;
  }
  return out;
}

bool ReadString(Reader& reader, uint64_t offset, size_t max_bytes, std::string& out) {
  out.clear();
  if (offset > reader.size()) {
    return false;
  }
  const size_t available = size_t(std::min<uint64_t>(max_bytes, reader.size() - offset));
  std::string buffer(available, '\0');
  if (available > 0 && !reader.ReadAt(offset, buffer.data(), available)) {
    return false;
  }
  const size_t end = buffer.find('\0');
  out = buffer.substr(0, end == std::string::npos ? buffer.size() : end);
  return true;
}

void AddNote(BuildDiagnostics& diag, std::string note) {
  if (diag.notes.size() < kMaxNotes) {
    diag.notes.push_back(std::move(note));
  }
}

SourceFormat DetectFormat(const fs::path& source) {
  std::error_code ec;
  if (fs::is_directory(source, ec)) {
    return SourceFormat::kFolder;
  }
  if (!fs::is_regular_file(source, ec)) {
    return SourceFormat::kUnknown;
  }
  std::ifstream in(source, std::ios::binary);
  unsigned char header[4] = {};
  in.read(reinterpret_cast<char*>(header), sizeof(header));
  if (in.gcount() == 4 && (std::memcmp(header, "LIVE", 4) == 0 || std::memcmp(header, "PIRS", 4) == 0 ||
                           std::memcmp(header, "CON ", 4) == 0)) {
    return SourceFormat::kStfs;
  }
  // A disc image is detected by the XDVDFS reader, not by a fixed offset; treat other regular files
  // as a possible image and let the reader decide.
  return SourceFormat::kIso;
}

// Case-insensitive lookup of a single root-level file name, mirroring the installer's behaviour on
// case-sensitive file systems without normalising the whole path.
fs::path FindRootFile(const fs::path& dir, std::string_view name) {
  std::error_code ec;
  fs::path direct = dir / fs::path(std::string(name));
  if (fs::is_regular_file(direct, ec) && !ec) {
    return direct;
  }
  std::string lower(name);
  std::transform(lower.begin(), lower.end(), lower.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  for (const auto& entry : fs::directory_iterator(dir, ec)) {
    if (ec || !entry.is_regular_file(ec)) {
      continue;
    }
    std::string entry_name = entry.path().filename().string();
    std::transform(entry_name.begin(), entry_name.end(), entry_name.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (entry_name == lower) {
      return entry.path();
    }
  }
  return {};
}

bool MatchesSupportedSize(uint64_t size, const GameDescriptor& game) { return size == game.xex_size; }

size_t BoundedLength(const char* data, size_t max_bytes) {
  size_t length = 0;
  while (length < max_bytes && data[length] != '\0') {
    ++length;
  }
  return length;
}

std::string Utf8FromU16(const std::u16string& text) {
  std::string out;
  for (const char16_t ch : text) {
    const uint32_t cp = ch;
    if (cp < 0x80) {
      out.push_back(char(cp));
    } else if (cp < 0x800) {
      out.push_back(char(0xC0 | (cp >> 6)));
      out.push_back(char(0x80 | (cp & 0x3F)));
    } else {
      out.push_back(char(0xE0 | (cp >> 12)));
      out.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
      out.push_back(char(0x80 | (cp & 0x3F)));
    }
  }
  return out;
}

// Parses the XEX header, optional headers, execution id, original PE name and import libraries.
XexInfo ParseXex(Reader& reader) {
  XexInfo info;
  uint32_t magic = 0;
  if (!reader.ReadU32(0, magic)) {
    info.error = "cannot read XEX magic";
    return info;
  }
  info.magic = magic;
  if (magic != 0x58455832u /* 'XEX2' */) {
    info.error = "not an XEX2 executable";
    return info;
  }
  info.present = true;
  uint32_t module_flags = 0, pe_offset = 0, reserved = 0, security = 0, header_count = 0;
  if (!reader.ReadU32(0x04, module_flags) || !reader.ReadU32(0x08, pe_offset) ||
      !reader.ReadU32(0x0C, reserved) || !reader.ReadU32(0x10, security) || !reader.ReadU32(0x14, header_count)) {
    info.error = "truncated XEX header";
    info.truncated = true;
    return info;
  }
  (void)reserved;
  (void)security;
  info.module_flags = module_flags;
  info.pe_data_offset = pe_offset;
  info.optional_header_count = header_count;

  const uint64_t header_table = 0x18;
  const uint64_t count = std::min<uint64_t>(header_count, kMaxOptionalHeaders);
  uint64_t exec_id_offset = 0;
  bool have_exec_id = false;
  uint64_t pe_name_offset = 0;
  bool have_pe_name = false;
  uint64_t import_offset = 0;
  bool have_imports = false;
  uint64_t file_format_offset = 0;
  bool have_file_format = false;
  for (uint64_t i = 0; i < count; ++i) {
    const uint64_t entry = header_table + i * 8;
    uint32_t key = 0, value = 0;
    if (!reader.ReadU32(entry, key) || !reader.ReadU32(entry + 4, value)) {
      info.truncated = true;
      break;
    }
    info.optional_headers.push_back({key, value});
    // XEX2 optional-header keys (rex/system/util/xex2_info.h xex2_header_keys).
    if (key == 0x00040006u) {
      exec_id_offset = value;
      have_exec_id = true;
    } else if (key == 0x000183FFu) {
      pe_name_offset = value;
      have_pe_name = true;
    } else if (key == 0x000103FFu) {
      import_offset = value;
      have_imports = true;
    } else if (key == 0x00010100u) {
      info.entry_point = value;
    } else if (key == 0x00010201u) {
      info.image_base = value;
    } else if (key == 0x000003FFu) {
      file_format_offset = value;
      have_file_format = true;
    } else if (key == 0x000005FFu) {
      info.xexp_descriptor = value;
    }
  }

  if (have_file_format && file_format_offset != 0) {
    // xex2_opt_file_format_info: u32 info_size, u16 encryption_type, u16 compression_type (big-endian).
    unsigned char tail[8] = {};
    if (reader.ReadAt(file_format_offset, tail, sizeof(tail))) {
      info.compression_info = uint32_t(tail[6]) << 8 | tail[7];
      const uint16_t encryption = uint16_t(tail[4]) << 8 | tail[5];
      const uint16_t compression = info.compression_info;
      info.encryption_type = encryption == 0 ? "none" : (encryption == 1 ? "normal" : "unknown(" + std::to_string(encryption) + ")");
      info.compression_type =
          compression == 0 ? "none"
          : compression == 1 ? "basic"
          : compression == 2 ? "normal"
          : compression == 3 ? "delta"
          : "unknown(" + std::to_string(compression) + ")";
    }
  }

  if (have_exec_id) {
    XexExecutionId id;
    uint32_t media = 0, version = 0, base = 0, title = 0;
    unsigned char tail[8] = {};
    if (reader.ReadU32(exec_id_offset, media) && reader.ReadU32(exec_id_offset + 4, version) &&
        reader.ReadU32(exec_id_offset + 8, base) && reader.ReadU32(exec_id_offset + 12, title) &&
        reader.ReadAt(exec_id_offset + 16, tail, sizeof(tail))) {
      id.present = true;
      id.media_id = media;
      id.version = version;
      id.base_version = base;
      id.title_id = title;
      id.platform = tail[0];
      id.executable_type = tail[1];
      id.disc_number = tail[2];
      id.disc_count = tail[3];
      info.execution_id = id;
    } else {
      info.truncated = true;
    }
  }

  if (have_pe_name) {
    std::string name;
    if (ReadString(reader, pe_name_offset, 32, name)) {
      info.original_pe_name = name;
    }
  }

  if (have_imports) {
    uint64_t base = import_offset;
    for (uint64_t lib = 0; lib < kMaxImportLibraries && base != 0; ++lib) {
      uint32_t next = 0, table_size = 0;
      unsigned char name_bytes[24] = {};
      if (!reader.ReadU32(base, next) || !reader.ReadU32(base + 4, table_size) ||
          !reader.ReadAt(base + 0x0C, name_bytes, sizeof(name_bytes))) {
        info.truncated = true;
        break;
      }
      XexImportLibrary library;
      library.name.assign(reinterpret_cast<char*>(name_bytes), BoundedLength(reinterpret_cast<char*>(name_bytes), 24));
      library.import_table_size = table_size;
      const uint64_t table = base + 0x20;
      const uint64_t entries = std::min<uint64_t>(table_size / 8, kMaxImportsPerLibrary);
      for (uint64_t e = 0; e < entries; ++e) {
        uint32_t thunk = 0, value = 0;
        if (!reader.ReadU32(table + e * 8, thunk) || !reader.ReadU32(table + e * 8 + 4, value)) {
          break;
        }
        if (thunk == 0 && value == 0) {
          break;
        }
        library.thunks.push_back(thunk);
        if (value & 0x80000000u) {
          library.ordinals.push_back(value & 0xFFFFu);
        } else if (library.function_names.size() < kMaxImportsPerLibrary && value != 0) {
          std::string name;
          if (ReadString(reader, table + value, 64, name) && !name.empty()) {
            library.function_names.push_back(std::move(name));
          }
        }
      }
      info.imports.push_back(std::move(library));
      if (next == 0) {
        break;
      }
      base = import_offset + next;
    }
  }

  // A retail XEX stores the PE image compressed or encrypted, so the section table is not read
  // from disk; AnalyzeDecodedImage fills it from a tool-mode decoded image instead.
  (void)pe_offset;
  return info;
}

std::string HashReader(Reader& reader, bool& ok) {
  Sha256 sha;
  unsigned char buffer[kHashChunk];
  uint64_t offset = 0;
  ok = true;
  while (offset < reader.size()) {
    const size_t chunk = size_t(std::min<uint64_t>(kHashChunk, reader.size() - offset));
    if (!reader.ReadAt(offset, buffer, chunk)) {
      ok = false;
      return {};
    }
    sha.Update(buffer, chunk);
    offset += chunk;
  }
  return ToHex(sha.Finish());
}

void FillImportantFiles(BuildDiagnostics& diag, const fs::path& source, SourceFormat format,
                        const GameDescriptor& game, const xdvdfs::Image* image) {
  const size_t total = game.required_files.size();
  const size_t limit = std::min<size_t>(total, kMaxImportantFiles);
  for (size_t i = 0; i < limit; ++i) {
    const GameDescriptor::File& required = game.required_files[i];
    GameFileInfo info;
    info.path = required.path;
    info.expected_size = required.size;
    if (format == SourceFormat::kFolder) {
      const fs::path file = source / fs::path(std::string(required.path));
      std::error_code ec;
      if (fs::is_regular_file(file, ec) && !ec) {
        info.present = true;
        info.actual_size = uint64_t(fs::file_size(file, ec));
      }
    } else if (format == SourceFormat::kIso && image != nullptr) {
      const xdvdfs::File* file = image->Find(required.path);
      if (file != nullptr) {
        info.present = true;
        info.actual_size = file->size;
      }
    }
    diag.important_files.push_back(std::move(info));
  }
  if (total > limit) {
    AddNote(diag, "important file list truncated to " + std::to_string(limit) + " of " + std::to_string(total));
  }
}

void FillComparison(BuildDiagnostics& diag, const GameDescriptor& game) {
  BuildComparison& cmp = diag.comparison;
  const XexExecutionId& id = diag.xex.execution_id;
  cmp.title_id_match = id.present && id.title_id == content::kTitleId;
  cmp.media_id_match = id.present && id.media_id == content::kMediaId;
  cmp.xex_size_match = diag.xex_size == game.xex_size;
  cmp.xex_sha256_match = !diag.xex_sha256.empty() && diag.xex_sha256 == ToHex(game.xex_sha256);
  cmp.base_version_match = id.present && id.base_version == content::kBaseVersion;
  cmp.supported_build = "Crackdown Base (4D5307DC, Media 596F9615, default.xex "
                        "SHA-256 " + ToHex(game.xex_sha256) + ")";
}

void FillExternalXexp(const fs::path& source, BuildDiagnostics& diag) {
  const fs::path xexp = FindRootFile(source, "Default.xexp");
  if (xexp.empty()) {
    return;
  }
  std::error_code ec;
  const uintmax_t sz = fs::file_size(xexp, ec);
  if (ec) {
    return;
  }
  std::ifstream in(xexp, std::ios::binary);
  if (!in) {
    return;
  }
  Sha256 sha;
  std::vector<char> buffer(kHashChunk);
  while (in) {
    in.read(buffer.data(), std::streamsize(buffer.size()));
    const std::streamsize got = in.gcount();
    if (got > 0) {
      sha.Update(buffer.data(), size_t(got));
    }
  }
  diag.xex.xexp_present = true;
  diag.xex.xexp_sha256 = ToHex(sha.Finish());
  (void)sz;
}

}  // namespace

void AnalyzeDecodedImage(const uint8_t* data, size_t size, uint32_t guest_base, BuildDiagnostics& diag) {
  if (data == nullptr || size < 0x40) {
    return;
  }
  auto le16 = [data](size_t at) { return uint16_t(data[at]) | uint16_t(data[at + 1]) << 8; };
  auto le32 = [data](size_t at) {
    return uint32_t(data[at]) | uint32_t(data[at + 1]) << 8 | uint32_t(data[at + 2]) << 16 | uint32_t(data[at + 3]) << 24;
  };
  if (data[0] != 0x4D || data[1] != 0x5A) {
    AddNote(diag, "decoded image has no PE 'MZ' header");
    return;
  }
  const size_t pe = le32(0x3C);
  if (pe + 24 > size || std::memcmp(data + pe, "PE\0\0", 4) != 0) {
    AddNote(diag, "decoded image has no PE signature");
    return;
  }
  const uint16_t machine = le16(pe + 4);
  const uint16_t sections = le16(pe + 6);
  const uint16_t opt_size = le16(pe + 20);
  const size_t opt = pe + 24;
  if (opt + opt_size > size) {
    AddNote(diag, "decoded PE optional header is truncated");
    return;
  }
  diag.xex.pe_available = true;
  diag.xex.pe_machine = machine;
  const uint16_t opt_magic = opt + 2 <= size ? le16(opt) : 0;
  const size_t thunk_step = opt_magic == 0x20B ? 8 : 4;  // PE32+ uses 64-bit thunks, PE32 uses 32-bit
  if (opt + 32 <= size) {
    diag.xex.entry_point = guest_base + le32(opt + 16);
    diag.xex.image_base = le32(opt + 28);
    diag.xex.image_size = le32(opt + 56);
  }
  const size_t table = opt + opt_size;
  const size_t n = std::min<size_t>(sections, kMaxSections);
  bool complete = true;
  for (size_t s = 0; s < n; ++s) {
    const size_t sh = table + s * 40;
    if (sh + 40 > size) {
      complete = false;
      break;
    }
    XexSection section;
    section.name.assign(reinterpret_cast<const char*>(data + sh),
                        BoundedLength(reinterpret_cast<const char*>(data + sh), 8));
    section.virtual_size = le32(sh + 8);
    section.virtual_address = le32(sh + 12);
    section.raw_size = le32(sh + 16);
    section.characteristics = le32(sh + 36);
    diag.xex.sections.push_back(std::move(section));
  }
  if (!complete || sections > kMaxSections) {
    AddNote(diag, "decoded PE section table is truncated");
  }

  // The decoded buffer is the mapped image, so an RVA maps to a buffer offset (plus any load slide).
  const int64_t slide = int64_t(guest_base) - int64_t(diag.xex.image_base);
  auto rva_off = [size, slide](uint32_t rva, uint64_t& out) {
    const int64_t off = int64_t(rva) + slide;
    if (off < 0 || uint64_t(off) >= size) {
      return false;
    }
    out = uint64_t(off);
    return true;
  };
  auto read_str = [data, size](uint64_t at, size_t max_bytes, std::string& out) {
    out.clear();
    if (at >= size) {
      return;
    }
    const size_t avail = size_t(std::min<uint64_t>(max_bytes, size - at));
    size_t len = 0;
    while (len < avail && data[at + len] != 0) {
      ++len;
    }
    out.assign(reinterpret_cast<const char*>(data + at), len);
  };

  uint64_t import_off = 0;
  const uint32_t import_rva = le32(opt + 96 + 8);  // data directory 1 (import table)
  if (import_rva != 0 && rva_off(import_rva, import_off)) {
    for (uint64_t d = 0; d < kMaxImportLibraries; ++d) {
      const uint64_t e = import_off + d * 20;
      if (e + 20 > size) {
        break;
      }
      const uint32_t oft = le32(e);
      const uint32_t name_rva = le32(e + 12);
      const uint32_t ft = le32(e + 16);
      if (oft == 0 && name_rva == 0 && ft == 0) {
        break;
      }
      XexImportLibrary lib;
      uint64_t name_off = 0;
      if (rva_off(name_rva, name_off)) {
        read_str(name_off, 64, lib.name);
      }
      const uint32_t table_rva = oft != 0 ? oft : ft;
      uint64_t table_off = 0;
      if (rva_off(table_rva, table_off)) {
        for (uint64_t k = 0; k < kMaxImportsPerLibrary; ++k) {
          const uint64_t te = table_off + k * thunk_step;
          if (te + 4 > size) {
            break;
          }
          const uint32_t thunk = le32(te);
          const uint32_t value = thunk_step == 8 ? (te + 8 <= size ? le32(te + 4) : 0) : thunk;
          if (thunk == 0 && value == 0) {
            break;
          }
          lib.thunks.push_back(thunk);
          if (value & 0x80000000u) {
            lib.ordinals.push_back(value & 0xFFFFu);
          } else if (thunk != 0 && lib.function_names.size() < kMaxImportsPerLibrary) {
            uint64_t fn_off = 0;
            if (rva_off(thunk + 2, fn_off)) {
              std::string fn;
              read_str(fn_off, 64, fn);
              if (!fn.empty()) {
                lib.function_names.push_back(std::move(fn));
              }
            }
          }
        }
      }
      if (!lib.name.empty() || !lib.thunks.empty()) {
        diag.xex.decoded_imports.push_back(std::move(lib));
      }
    }
  }
}

bool EnrichWithDecodedImageFile(const fs::path& decoded_path, uint32_t guest_base, BuildDiagnostics& diag) {
  std::error_code ec;
  const uintmax_t sz = fs::file_size(decoded_path, ec);
  if (ec || sz == 0) {
    AddNote(diag, "decoded image could not be read");
    return false;
  }
  if (sz > kMaxExecutableBytes) {
    AddNote(diag, "decoded image exceeds the diagnostic limit");
    return false;
  }
  std::ifstream in(decoded_path, std::ios::binary);
  if (!in) {
    AddNote(diag, "decoded image could not be opened");
    return false;
  }
  std::vector<uint8_t> buffer;
  buffer.resize(size_t(sz));
  in.read(reinterpret_cast<char*>(buffer.data()), std::streamsize(buffer.size()));
  if (size_t(in.gcount()) != buffer.size()) {
    AddNote(diag, "decoded image was truncated while reading");
    return false;
  }
  if (guest_base == 0 && buffer.size() >= 0x40 && buffer[0] == 0x4D && buffer[1] == 0x5A) {
    const size_t pe = size_t(buffer[0x3C]) | size_t(buffer[0x3D]) << 8 | size_t(buffer[0x3E]) << 16 |
                      size_t(buffer[0x3F]) << 24;
    if (pe + 60 <= buffer.size()) {
      const size_t opt = pe + 24;
      guest_base = uint32_t(buffer[opt + 28]) | uint32_t(buffer[opt + 29]) << 8 |
                   uint32_t(buffer[opt + 30]) << 16 | uint32_t(buffer[opt + 31]) << 24;
    }
  }
  AnalyzeDecodedImage(buffer.data(), buffer.size(), guest_base, diag);
  return diag.xex.pe_available;
}

BuildClass ClassifySource(const fs::path& source, const GameDescriptor& game) {
  std::error_code ec;
  const SourceFormat format = DetectFormat(source);
  switch (format) {
    case SourceFormat::kFolder: {
      const fs::path xex = FindRootFile(source, game.xex_name);
      if (xex.empty()) {
        return BuildClass::kUnsupportedFormat;
      }
      const uintmax_t size = fs::file_size(xex, ec);
      if (ec) {
        return BuildClass::kCorrupt;
      }
      return MatchesSupportedSize(uint64_t(size), game) ? BuildClass::kLikelySupported
                                                        : BuildClass::kUnknownCrackdown;
    }
    case SourceFormat::kIso: {
      xdvdfs::Image image;
      const xdvdfs::Result opened = image.Open(source);
      if (!opened.ok()) {
        return opened.status == xdvdfs::Status::kNotAnImage ? BuildClass::kUnsupportedFormat
                                                            : BuildClass::kCorrupt;
      }
      const xdvdfs::File* xex = image.Find(game.xex_name);
      if (xex == nullptr) {
        return BuildClass::kUnsupportedFormat;
      }
      return MatchesSupportedSize(xex->size, game) ? BuildClass::kLikelySupported : BuildClass::kUnknownCrackdown;
    }
    case SourceFormat::kStfs: {
      stfs::Package package;
      const stfs::Result opened = package.Open(source);
      if (!opened.ok()) {
        return BuildClass::kCorrupt;
      }
      // A content package is never a base-game source for the game installer.
      return BuildClass::kNotGameSource;
    }
    case SourceFormat::kUnknown:
      break;
  }
  return BuildClass::kUnsupportedFormat;
}

BuildDiagnostics DiagnoseBuild(const fs::path& source, const GameDescriptor& game) {
  BuildDiagnostics diag;
  diag.source_name = source.filename().string();
  diag.source_format = DetectFormat(source);

  std::error_code ec;
  if (fs::exists(source, ec) && !ec) {
    diag.source_size = uint64_t(fs::file_size(source, ec));
  }

  Reader reader;
  const xdvdfs::Image* image_ptr = nullptr;
  xdvdfs::Image image;

  switch (diag.source_format) {
    case SourceFormat::kFolder: {
      const fs::path xex = FindRootFile(source, game.xex_name);
      if (xex.empty()) {
        diag.classification = BuildClass::kUnsupportedFormat;
        diag.detail = "no " + game.xex_name + " in the selected folder";
        return diag;
      }
      diag.xex_name = xex.filename().string();
      reader = Reader::FromFile(xex, [xex](uint64_t offset, void* out, size_t length) {
        std::ifstream in(xex, std::ios::binary);
        in.seekg(std::streamoff(offset), std::ios::beg);
        in.read(reinterpret_cast<char*>(out), std::streamsize(length));
        return size_t(in.gcount()) == length;
      });
      FillExternalXexp(source, diag);
      break;
    }
    case SourceFormat::kIso: {
      const xdvdfs::Result opened = image.Open(source);
      if (!opened.ok()) {
        diag.classification = opened.status == xdvdfs::Status::kNotAnImage ? BuildClass::kUnsupportedFormat
                                                                          : BuildClass::kCorrupt;
        diag.detail = opened.detail;
        return diag;
      }
      image_ptr = &image;
      diag.image_present = true;
      diag.image_size = image.image_size();
      diag.image_partition_offset = image.partition_offset();
      const xdvdfs::File* xex = image.Find(game.xex_name);
      if (xex == nullptr) {
        diag.classification = BuildClass::kUnsupportedFormat;
        diag.detail = "the disc image has no " + game.xex_name;
        return diag;
      }
      diag.xex_name = game.xex_name;
      reader = Reader::FromImage(image);
      // The executable is the first file the reader must expose for hashing; Find already located it.
      break;
    }
    case SourceFormat::kStfs: {
      stfs::Package package;
      const stfs::Result opened = package.Open(source);
      diag.package_present = opened.ok();
      if (opened.ok()) {
        diag.package_title_id = package.title_id();
        diag.package_content_type = package.content_type();
        diag.package_media_id = package.media_id();
        diag.package_content_id = package.content_id_hex();
        diag.package_display_name = Utf8FromU16(package.display_name());
      }
      diag.classification = BuildClass::kNotGameSource;
      diag.detail = "the selected file is an Xbox 360 content package, not a base-game source";
      return diag;
    }
    case SourceFormat::kUnknown:
      diag.classification = BuildClass::kUnsupportedFormat;
      diag.detail = "the selected path is not a folder, disc image or package";
      return diag;
  }

  if (!reader.ok()) {
    diag.classification = BuildClass::kCorrupt;
    diag.detail = "the executable could not be read";
    return diag;
  }

  diag.xex_size = reader.size();
  if (diag.xex_size > kMaxExecutableBytes) {
    diag.classification = BuildClass::kCorrupt;
    diag.detail = "the executable is larger than the diagnostic limit";
    AddNote(diag, "executable exceeds " + std::to_string(kMaxExecutableBytes) + " bytes");
    return diag;
  }

  diag.xex = ParseXex(reader);
  if (!diag.xex.present) {
    diag.classification = diag.xex.truncated ? BuildClass::kCorrupt : BuildClass::kUnknownCrackdown;
    diag.detail = diag.xex.error;
  }

  bool hash_ok = false;
  diag.xex_sha256 = HashReader(reader, hash_ok);
  if (!hash_ok) {
    AddNote(diag, "executable SHA-256 could not be computed (read failed)");
  }

  if (diag.xex_size > 0) {
    ModuleInfo module;
    module.name = diag.xex_name;
    module.size = diag.xex_size;
    module.sha256 = diag.xex_sha256;
    module.present = true;
    if (diag.modules.size() < kMaxModules) {
      diag.modules.push_back(std::move(module));
    }
  }

  FillImportantFiles(diag, source, diag.source_format, game, image_ptr);
  FillComparison(diag, game);

  const XexExecutionId& id = diag.xex.execution_id;
  const bool known_title = id.present && id.title_id == content::kTitleId;
  if (!diag.xex.present) {
    diag.classification = diag.xex.truncated ? BuildClass::kCorrupt : BuildClass::kUnsupportedFormat;
  } else if (!id.present && diag.xex.truncated) {
    diag.classification = BuildClass::kCorrupt;
    diag.detail = "the XEX header is truncated before the Execution ID";
  } else if (!known_title) {
    diag.classification = id.present ? BuildClass::kDifferentGame : BuildClass::kUnknownCrackdown;
    diag.detail = id.present ? "the executable Title ID " + Hex32(id.title_id) + " is not Crackdown"
                             : "the executable has no readable Execution ID";
  } else if (diag.comparison.xex_sha256_match && diag.comparison.xex_size_match) {
    diag.classification = BuildClass::kLikelySupported;
    diag.detail = "the executable matches the supported Crackdown build";
  } else {
    diag.classification = BuildClass::kUnknownCrackdown;
    diag.detail = "this Crackdown executable is a different, unsupported build";
  }

  if (diag.xex.truncated) {
    AddNote(diag, "the XEX header or optional headers are truncated");
  }
  if (!diag.xex.pe_available) {
    AddNote(diag, "PE sections unavailable (the image is compressed or encrypted)");
  }
  if (diag.xex.execution_id.present && !diag.comparison.media_id_match) {
    AddNote(diag, "Media ID " + Hex32(id.media_id) + " differs from the supported " + Hex32(content::kMediaId));
  }
  return diag;
}

std::string FormatDiagnosticsMarkdown(const BuildDiagnostics& diag) {
  static const char* kClassNames[] = {"likely-supported", "unknown-crackdown", "different-game",
                                      "not-game-source",   "unsupported-format", "corrupt"};
  const int class_index = static_cast<int>(diag.classification);
  const char* class_name = class_index >= 0 && class_index <= 5 ? kClassNames[class_index] : "unknown";

  std::string md;
  md += "### Build diagnostics (" + diag.format_version + ")\n";
  md += "- **Classification:** " + std::string(class_name) + "\n";
  if (!diag.detail.empty()) {
    md += "- **Reason:** " + diag.detail + "\n";
  }
  md += "- **Source:** `" + diag.source_name + "` (" + std::to_string(diag.source_size) + " bytes)\n";

  switch (diag.source_format) {
    case SourceFormat::kFolder:
      md += "- **Source format:** extracted folder\n";
      break;
    case SourceFormat::kIso:
      md += "- **Source format:** Xbox 360 disc image (XDVDFS)\n";
      break;
    case SourceFormat::kStfs:
      md += "- **Source format:** Xbox 360 content package (STFS)\n";
      break;
    case SourceFormat::kUnknown:
      md += "- **Source format:** unknown\n";
      break;
  }

  if (diag.image_present) {
    md += "- **Image size:** " + std::to_string(diag.image_size) + " bytes (partition at " +
          std::to_string(diag.image_partition_offset) + ")\n";
  }
  if (diag.package_present) {
    md += "- **Package Title ID:** " + Hex32(diag.package_title_id) + "\n";
    md += "- **Package content type:** " + Hex32(diag.package_content_type) + "\n";
    md += "- **Package Media ID:** " + Hex32(diag.package_media_id) + "\n";
    if (!diag.package_content_id.empty()) {
      md += "- **Package content ID:** " + diag.package_content_id + "\n";
    }
  }

  if (diag.xex.present || !diag.xex_name.empty()) {
    md += "- **Executable:** `" + (diag.xex_name.empty() ? std::string("default.xex") : diag.xex_name) + "`\n";
    md += "- **Executable size:** " + std::to_string(diag.xex_size) + " bytes\n";
    if (!diag.xex_sha256.empty()) {
      md += "- **Executable SHA-256:** `" + diag.xex_sha256 + "`\n";
    }
    const XexExecutionId& id = diag.xex.execution_id;
    if (id.present) {
      md += "- **Title ID:** " + Hex32(id.title_id) + "\n";
      md += "- **Media ID:** " + Hex32(id.media_id) + "\n";
      md += "- **Version:** " + Hex32(id.version) + " (base " + Hex32(id.base_version) + ")\n";
      md += "- **Platform / type:** " + std::to_string(id.platform) + " / " + std::to_string(id.executable_type) +
            "  ·  disc " + std::to_string(id.disc_number) + " of " + std::to_string(id.disc_count) + "\n";
    } else {
      md += "- **Execution ID:** unavailable\n";
    }
    if (!diag.xex.original_pe_name.empty()) {
      md += "- **Original PE name:** `" + diag.xex.original_pe_name + "`\n";
    }
    if (diag.xex.entry_point != 0 || diag.xex.image_base != 0) {
      md += "- **Entry point:** " + Hex32(diag.xex.entry_point) + "  ·  image base " + Hex32(diag.xex.image_base) +
            "  ·  image size " + std::to_string(diag.xex.image_size) + "\n";
    } else if (diag.xex.present) {
      md += "- **Entry point / image base:** unavailable (encrypted XEX; decode required)\n";
    }
    if (!diag.xex.compression_type.empty() || !diag.xex.encryption_type.empty()) {
      md += "- **Compression / encryption:** " +
            (diag.xex.compression_type.empty() ? std::string("unknown") : diag.xex.compression_type) + " / " +
            (diag.xex.encryption_type.empty() ? std::string("unknown") : diag.xex.encryption_type) + "\n";
    }
    if (diag.xex.xexp_descriptor != 0) {
      md += "- **XEXP delta-patch descriptor offset:** " + Hex32(diag.xex.xexp_descriptor) + "\n";
    }
    if (diag.xex.xexp_present) {
      md += "- **Title Update (Default.xexp):** present";
      if (!diag.xex.xexp_sha256.empty()) {
        md += "  ·  SHA-256 `" + diag.xex.xexp_sha256 + "`";
      }
      md += "\n";
    }
    if (!diag.xex.region.empty()) {
      md += "- **Region:** " + diag.xex.region + "\n";
    }
    if (diag.xex.pe_available) {
      md += "- **PE machine:** " + Hex32(diag.xex.pe_machine) + "  ·  sections: " +
            std::to_string(diag.xex.sections.size()) + "\n";
      for (const XexSection& section : diag.xex.sections) {
        md += "  - `" + section.name + "` RVA " + Hex32(section.virtual_address) + " VSize " +
              std::to_string(section.virtual_size) + " RawSize " + std::to_string(section.raw_size) + " Flags " +
              Hex32(section.characteristics) + "\n";
      }
    } else if (diag.xex.present) {
      md += "- **PE sections:** unavailable (the on-disk image is compressed or encrypted)\n";
    }
    if (!diag.xex.imports.empty()) {
      md += "- **Imports (XEX table):**\n";
      for (const XexImportLibrary& library : diag.xex.imports) {
        md += "  - `" + (library.name.empty() ? std::string("<unnamed>") : library.name) + "` thunks: " +
              std::to_string(library.thunks.size());
        if (!library.ordinals.empty()) {
          md += "  ordinals: " + std::to_string(library.ordinals.size());
        }
        if (!library.function_names.empty()) {
          md += "  names:";
          size_t shown = 0;
          for (const std::string& name : library.function_names) {
            if (shown++ >= 8) {
              md += " …";
              break;
            }
            md += " " + name;
          }
        }
        md += "\n";
      }
    }
    if (!diag.xex.decoded_imports.empty()) {
      md += "- **Imports (decoded PE):**\n";
      for (const XexImportLibrary& library : diag.xex.decoded_imports) {
        md += "  - `" + (library.name.empty() ? std::string("<unnamed>") : library.name) + "` thunks: " +
              std::to_string(library.thunks.size());
        if (!library.ordinals.empty()) {
          md += "  ordinals: " + std::to_string(library.ordinals.size());
        }
        if (!library.function_names.empty()) {
          md += "  names:";
          size_t shown = 0;
          for (const std::string& name : library.function_names) {
            if (shown++ >= 8) {
              md += " …";
              break;
            }
            md += " " + name;
          }
        }
        md += "\n";
      }
    }
    if (!diag.xex.abi_notes.empty()) {
      md += "- **ABI notes:**\n";
      for (const std::string& note : diag.xex.abi_notes) {
        md += "  - " + note + "\n";
      }
    }
  }

  if (diag.locator_present) {
    md += "- **Production hook locators:**";
    md += diag.locator_summary.empty() ? std::string(" scanned") : " " + diag.locator_summary;
    md += "\n";
    for (const std::string& line : diag.locator_results) {
      md += "  - " + line + "\n";
    }
  }

  if (!diag.important_files.empty()) {
    size_t missing = 0;
    for (const GameFileInfo& file : diag.important_files) {
      if (!file.present) {
        ++missing;
      }
    }
    md += "- **Important game files:** " + std::to_string(diag.important_files.size() - missing) + "/" +
          std::to_string(diag.important_files.size()) + " present";
    if (missing > 0) {
      md += " (missing:";
      for (const GameFileInfo& file : diag.important_files) {
        if (!file.present) {
          md += " `" + file.path + "`";
        }
      }
      md += ")";
    }
    md += "\n";
  }

  md += "- **Supported build match:**";
  md += diag.comparison.title_id_match ? " Title ID" : "";
  md += diag.comparison.media_id_match ? " Media ID" : "";
  md += diag.comparison.xex_size_match ? " size" : "";
  md += diag.comparison.xex_sha256_match ? " SHA-256" : "";
  if (!diag.comparison.title_id_match && !diag.comparison.xex_sha256_match) {
    md += " none";
  }
  md += "\n";

  if (!diag.notes.empty()) {
    md += "- **Notes:**\n";
    for (const std::string& note : diag.notes) {
      md += "  - " + note + "\n";
    }
  }
  return md;
}

std::string ExtractLatestDiagnosticBlock(const std::string& log_text) {
  const std::string begin = kDiagnosticBegin;
  const std::string end = kDiagnosticEnd;
  size_t search_from = 0;
  std::string last;
  while (true) {
    const size_t b = log_text.find(begin, search_from);
    if (b == std::string::npos) {
      break;
    }
    const size_t e = log_text.find(end, b + begin.size());
    if (e == std::string::npos) {
      break;
    }
    last = log_text.substr(b, e + end.size() - b);
    search_from = e + end.size();
  }
  return last;
}

}  // namespace crackdown

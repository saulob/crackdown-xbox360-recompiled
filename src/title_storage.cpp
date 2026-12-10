#include "title_storage.h"

#include <cstring>
#include <string>
#include <string_view>

#include "be_bytes.h"

namespace crackdown {
namespace {

constexpr uint32_t kIoPending = 997;
constexpr uint32_t kOverlappedBytes = 28;
constexpr uint32_t kFunctionFailed = 1627;
constexpr uint32_t kInvalidParameter = 87;
constexpr uint32_t kInsufficientBuffer = 122;
constexpr uint32_t kLongestText = 256;

constexpr std::u16string_view kScheme = u"crackdown:";
constexpr std::u16string_view kTitleFolder = u"crackdown:title/";
constexpr std::u16string_view kUserFolder = u"crackdown:user/";
constexpr std::u16string_view kBanListName = u"banner";

constexpr uint32_t HResult(uint32_t win32) { return 0x80070000u | win32; }

std::optional<std::u16string> ReadText(const GuestView& view, uint32_t address) {
  std::u16string text;
  while (address && text.size() < kLongestText) {
    const uint8_t* at = view(address + uint32_t(text.size() * 2), 2, false);
    if (!at) break;
    const char16_t unit = char16_t(LoadBE16(at, 0));
    if (!unit) return text;
    text.push_back(unit);
  }
  return std::nullopt;
}

std::u16string Folder(uint32_t facility, uint64_t xuid) {
  if (facility == kStorageFacilityPerTitle) return std::u16string(kTitleFolder);
  std::u16string folder(kUserFolder);
  for (int shift = 60; shift >= 0; shift -= 4) folder.push_back(u"0123456789ABCDEF"[(xuid >> shift) & 0xF]);
  folder.push_back(u'/');
  return folder;
}

std::optional<uint32_t> BanListFile(std::u16string_view path) {
  if (!path.starts_with(kTitleFolder)) return std::nullopt;
  path.remove_prefix(kTitleFolder.size());
  if (path.size() != kBanListName.size() + 2 || !path.starts_with(kBanListName)) return std::nullopt;
  path.remove_prefix(kBanListName.size());
  if (path[0] < u'0' || path[0] > u'9' || path[1] < u'0' || path[1] > u'9') return std::nullopt;
  const uint32_t file = uint32_t(path[0] - u'0') * 10 + uint32_t(path[1] - u'0');
  return file < kBanListFiles ? std::optional<uint32_t>(file) : std::nullopt;
}

constexpr StorageTransfer Refused(uint32_t win32) { return {win32, HResult(win32), 0}; }

uint32_t BuildStoragePath(const GuestView& view, uint32_t facility, uint64_t xuid, uint32_t item, uint32_t path,
                          uint32_t length) {
  const bool known = facility == kStorageFacilityPerTitle || xuid != 0;
  const std::optional<std::u16string> name = ReadText(view, item);
  const uint8_t* room = view(length, 4, false);
  if (!known || !name || name->empty() || !room) return kInvalidParameter;
  const std::u16string text = Folder(facility, xuid) + *name;
  const uint32_t bytes = uint32_t((text.size() + 1) * 2);
  // The title's callers allocate `length` bytes, so the path must fit in that however the unit is read.
  if (bytes > LoadBE32(room, 0)) return kInsufficientBuffer;
  uint8_t* out = view(path, bytes, true);
  if (!out) return kInvalidParameter;
  std::memset(out, 0, bytes);
  for (size_t i = 0; i < text.size(); ++i) StoreBE16(out, i * 2, uint16_t(text[i]));
  return 0;
}

std::optional<StorageTransfer> Download(const GuestView& view, uint32_t path, uint32_t buffer, uint32_t buffer_bytes,
                                        uint32_t results, uint32_t results_bytes) {
  const std::optional<std::u16string> text = ReadText(view, path);
  if (!text || !text->starts_with(kScheme)) return std::nullopt;
  uint8_t* out = results_bytes >= kStorageResultsBytes ? view(results, kStorageResultsBytes, true) : nullptr;
  if (!out) return Refused(kInvalidParameter);
  std::memset(out, 0, kStorageResultsBytes);
  const std::optional<uint32_t> file = BanListFile(*text);
  if (!file) return StorageTransfer{kFunctionFailed, kStorageFileNotFound, 0};
  if (buffer_bytes < kBanListBytes) return Refused(kInsufficientBuffer);
  uint8_t* data = view(buffer, kBanListBytes, true);
  if (!data) return Refused(kInvalidParameter);
  StoreBE32(data, 0, kBanListMagic);
  StoreBE32(data, 4, *file);
  StoreBE32(data, 8, 0);
  StoreBE32(out, 0, kBanListBytes);
  return StorageTransfer{0, 0, kBanListBytes};
}

bool OurPath(const GuestView& view, uint32_t path) {
  const std::optional<std::u16string> text = ReadText(view, path);
  return text && text->starts_with(kScheme);
}

// The data is already in guest memory; only the completion is deferred.
StorageTransfer Finish(PPCContext& ctx, const GuestView& view, uint32_t overlapped, const StorageTransfer& transfer,
                       const StorageCompletion& complete) {
  if (!overlapped) {
    ctx.r3.u64 = transfer.result;
  } else if (view(overlapped, kOverlappedBytes, true)) {
    complete(overlapped, transfer);
    ctx.r3.u64 = kIoPending;
  } else {
    ctx.r3.u64 = kInvalidParameter;
    return Refused(kInvalidParameter);
  }
  return transfer;
}

}  // namespace

std::optional<uint32_t> StoragePathCall(PPCContext& ctx, const GuestView& view, uint64_t xuid) {
  const uint32_t facility = ctx.r4.u32;
  if (facility != kStorageFacilityPerTitle && facility != kStorageFacilityPerUser) return std::nullopt;
  const uint32_t result = BuildStoragePath(view, facility, xuid, ctx.r7.u32, ctx.r8.u32, ctx.r9.u32);
  ctx.r3.u64 = result;
  return result;
}

std::optional<StorageTransfer> StorageDownloadCall(PPCContext& ctx, const GuestView& view,
                                                   const StorageCompletion& complete) {
  const std::optional<StorageTransfer> transfer =
      Download(view, ctx.r4.u32, ctx.r6.u32, ctx.r5.u32, ctx.r8.u32, ctx.r7.u32);
  if (!transfer) return std::nullopt;
  return Finish(ctx, view, ctx.r9.u32, *transfer, complete);
}

std::optional<StorageTransfer> StorageUploadCall(PPCContext& ctx, const GuestView& view,
                                                 const StorageCompletion& complete) {
  if (!OurPath(view, ctx.r4.u32)) return std::nullopt;
  return Finish(ctx, view, ctx.r7.u32, Refused(kFunctionFailed), complete);
}

}  // namespace crackdown

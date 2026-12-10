#pragma once

#include <cstdint>
#include <functional>
#include <optional>

#include <rex/ppc/context.h>

namespace crackdown {

// Xbox LIVE title storage as far as the title needs it to finish signing in. Its LIVE sign-in stays pending until its
// XUID ban list has downloaded and parsed; the port stores no files, so that list is empty and nothing else exists.

// A host view of a whole guest range, or null when any of it does not allow the access.
using GuestView = std::function<uint8_t*(uint32_t address, uint32_t bytes, bool write)>;

inline constexpr uint32_t kStorageFacilityPerTitle = 2;
inline constexpr uint32_t kStorageFacilityPerUser = 3;
// XSTORAGE_DOWNLOAD_TO_MEMORY_RESULTS: byte count, owner XUID, creation time, packed to 4.
inline constexpr uint32_t kStorageResultsBytes = 20;
inline constexpr uint32_t kStorageFileNotFound = 0x8015C004;  // XONLINE_E_STORAGE_FILE_NOT_FOUND
// The title's list: magic, its file number, entry count, then 9-byte entries.
inline constexpr uint32_t kBanListMagic = 0xFEED0001;
inline constexpr uint32_t kBanListBytes = 12;
inline constexpr uint32_t kBanListFiles = 32;

// What a transfer's overlapped completes with.
struct StorageTransfer {
  uint32_t result = 0;
  uint32_t extended = 0;
  uint32_t bytes = 0;
};

using StorageCompletion = std::function<void(uint32_t overlapped, const StorageTransfer&)>;

// The title's library calls in their own register layout. Each sets r3 and says what it answered, or returns nothing
// and leaves the context for the title's own code.

// XStorageBuildServerPath, both forms: (user or XUID, r4 facility, r5 info, r6 info size, r7 UTF-16BE item,
// r8 WCHAR* path, r9 DWORD* room). Answers 0, 87 or 122.
std::optional<uint32_t> StoragePathCall(PPCContext& ctx, const GuestView& view, uint64_t xuid);
// XStorageDownloadToMemory(user, path, buffer size, buffer, results size, results*, overlapped*)
std::optional<StorageTransfer> StorageDownloadCall(PPCContext& ctx, const GuestView& view,
                                                   const StorageCompletion& complete);
// XStorageUploadFromMemory(user, path, buffer size, buffer, overlapped*). Nothing is stored, so it fails.
std::optional<StorageTransfer> StorageUploadCall(PPCContext& ctx, const GuestView& view,
                                                 const StorageCompletion& complete);

}  // namespace crackdown

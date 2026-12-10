// The title storage calls the game's LIVE sign-in waits on, in the register and structure layout the game uses.
#include <cstdint>
#include <string>
#include <vector>

#include "be_bytes.h"
#include "check.h"
#include "title_storage.h"

using namespace crackdown;

namespace {

constexpr uint32_t kBase = 0x70170000;
constexpr uint32_t kBytes = 0x20000;
constexpr uint32_t kReadOnly = kBase + 0x1F000;
constexpr uint32_t kItem = kBase + 0x100;
constexpr uint32_t kPath = kBase + 0x400;
constexpr uint32_t kRoom = kBase + 0xC00;
constexpr uint32_t kResults = kBase + 0xD00;
constexpr uint32_t kOverlapped = kBase + 0xE00;
constexpr uint32_t kBuffer = kBase + 0x1000;
constexpr uint32_t kLoaderBuffer = 55252;
constexpr uint32_t kUntouched = 0x5A5A5A5A;

struct Completion {
  uint32_t overlapped;
  StorageTransfer transfer;
};

struct Guest {
  std::vector<uint8_t> bytes = std::vector<uint8_t>(kBytes, 0xCD);
  std::vector<Completion> completed;

  uint8_t* At(uint32_t address) { return bytes.data() + (address - kBase); }

  GuestView View() {
    return [this](uint32_t address, uint32_t length, bool write) -> uint8_t* {
      const uint64_t end = uint64_t(address) + length;
      if (!length || address < kBase || end > uint64_t(kBase) + kBytes) return nullptr;
      return write && end > kReadOnly ? nullptr : At(address);
    };
  }

  StorageCompletion Complete() {
    return [this](uint32_t overlapped, const StorageTransfer& transfer) { completed.push_back({overlapped, transfer}); };
  }

  void Wide(uint32_t address, const std::u16string& text) {
    for (size_t i = 0; i <= text.size(); ++i) StoreBE16(At(address), i * 2, i < text.size() ? uint16_t(text[i]) : 0);
  }

  std::u16string Text(uint32_t address) {
    std::u16string text;
    for (uint32_t i = 0; LoadBE16(At(address), i * 2); ++i) text.push_back(char16_t(LoadBE16(At(address), i * 2)));
    return text;
  }

  // As sub_8292B8D8 and sub_8292B990 receive them.
  PPCContext PathRegisters(uint64_t first, uint32_t facility, const std::u16string& item, uint32_t room) {
    Wide(kItem, item);
    StoreBE32(At(kRoom), 0, room);
    PPCContext ctx{};
    ctx.r3.u64 = first;
    ctx.r4.u64 = facility;
    ctx.r7.u64 = kItem;
    ctx.r8.u64 = kPath;
    ctx.r9.u64 = kRoom;
    return ctx;
  }

  PPCContext DownloadRegisters(uint32_t buffer_bytes, uint32_t overlapped, uint32_t results_bytes = 20) {
    PPCContext ctx{};
    ctx.r3.u64 = 0;
    ctx.r4.u64 = kPath;
    ctx.r5.u64 = buffer_bytes;
    ctx.r6.u64 = kBuffer;
    ctx.r7.u64 = results_bytes;
    ctx.r8.u64 = kResults;
    ctx.r9.u64 = overlapped;
    return ctx;
  }

  void BuildTitlePath(const std::u16string& item) {
    PPCContext ctx = PathRegisters(0, kStorageFacilityPerTitle, item, 1024);
    CHECK(StoragePathCall(ctx, View(), 1) == 0u);
  }
};

// The checks sub_827184D8 makes before it records a queried XUID as clean.
bool TitleAcceptsAsClean(Guest& guest, uint32_t file) {
  return LoadBE32(guest.At(kResults), 0) > 0 && LoadBE32(guest.At(kBuffer), 0) == kBanListMagic &&
         LoadBE32(guest.At(kBuffer), 8) == 0 && LoadBE32(guest.At(kBuffer), 4) == file;
}

void TestServerPath() {
  Guest guest;
  PPCContext ctx = guest.PathRegisters(0, kStorageFacilityPerTitle, u"banner07", 1024);
  CHECK(StoragePathCall(ctx, guest.View(), 5) == 0u);
  CHECK(ctx.r3.u32 == 0);
  CHECK(guest.Text(kPath) == u"crackdown:title/banner07");
  CHECK(LoadBE32(guest.At(kRoom), 0) == 1024);

  ctx = guest.PathRegisters(0x0009123456789ABCull, kStorageFacilityPerUser, u"profile", 256);
  CHECK(StoragePathCall(ctx, guest.View(), ctx.r3.u64) == 0u);
  CHECK(guest.Text(kPath) == u"crackdown:user/0009123456789ABC/profile");
}

void TestServerPathRefusals() {
  Guest guest;
  const uint32_t exact = uint32_t(std::u16string(u"crackdown:title/banner07").size() + 1) * 2;
  PPCContext ctx = guest.PathRegisters(0, kStorageFacilityPerTitle, u"banner07", exact - 1);
  CHECK(StoragePathCall(ctx, guest.View(), 5) == 122u);
  CHECK(guest.At(kPath)[0] == 0xCD);
  ctx = guest.PathRegisters(0, kStorageFacilityPerTitle, u"banner07", exact);
  CHECK(StoragePathCall(ctx, guest.View(), 5) == 0u);
  CHECK(guest.At(kPath + exact)[0] == 0xCD);

  ctx = guest.PathRegisters(kUntouched, 1, u"clip", 1024);
  CHECK(!StoragePathCall(ctx, guest.View(), 5));
  CHECK(ctx.r3.u32 == kUntouched);
  ctx = guest.PathRegisters(0, kStorageFacilityPerUser, u"profile", 1024);
  CHECK(StoragePathCall(ctx, guest.View(), 0) == 87u);
  ctx = guest.PathRegisters(0, kStorageFacilityPerTitle, u"", 1024);
  CHECK(StoragePathCall(ctx, guest.View(), 5) == 87u);
  ctx = guest.PathRegisters(0, kStorageFacilityPerTitle, u"banner07", 1024);
  ctx.r7.u64 = 0;
  CHECK(StoragePathCall(ctx, guest.View(), 5) == 87u);
  ctx = guest.PathRegisters(0, kStorageFacilityPerTitle, u"banner07", 1024);
  ctx.r8.u64 = kReadOnly;
  CHECK(StoragePathCall(ctx, guest.View(), 5) == 87u);
  // A name that runs off mapped memory without a terminator.
  ctx = guest.PathRegisters(0, kStorageFacilityPerTitle, u"banner07", 1024);
  ctx.r7.u64 = kBase + kBytes - 4;
  CHECK(StoragePathCall(ctx, guest.View(), 5) == 87u);
}

void TestBanListDownload() {
  for (uint32_t file = 0; file < kBanListFiles; ++file) {
    Guest guest;
    std::u16string item = u"banner";
    item += char16_t(u'0' + file / 10);
    item += char16_t(u'0' + file % 10);
    guest.BuildTitlePath(item);
    PPCContext ctx = guest.DownloadRegisters(kLoaderBuffer, kOverlapped);
    const auto transfer = StorageDownloadCall(ctx, guest.View(), guest.Complete());
    CHECK(transfer.has_value());
    CHECK(ctx.r3.u32 == 997);
    CHECK(guest.completed.size() == 1);
    CHECK(guest.completed[0].overlapped == kOverlapped);
    CHECK(guest.completed[0].transfer.result == 0 && guest.completed[0].transfer.extended == 0);
    CHECK(guest.completed[0].transfer.bytes == kBanListBytes);
    CHECK(LoadBE32(guest.At(kResults), 0) == kBanListBytes);
    CHECK(LoadBE64(guest.At(kResults), 4) == 0 && LoadBE64(guest.At(kResults), 12) == 0);
    CHECK(guest.At(kResults + kStorageResultsBytes)[0] == 0xCD);
    CHECK(guest.At(kBuffer + kBanListBytes)[0] == 0xCD);
    CHECK(TitleAcceptsAsClean(guest, file));
  }
}

void TestOtherFilesDoNotExist() {
  for (const char16_t* item : {u"rtKey1", u"banner32", u"banner7", u"banner007", u"bannerxx"}) {
    Guest guest;
    guest.BuildTitlePath(item);
    PPCContext ctx = guest.DownloadRegisters(kLoaderBuffer, kOverlapped);
    CHECK(StorageDownloadCall(ctx, guest.View(), guest.Complete()).has_value());
    CHECK(ctx.r3.u32 == 997);
    CHECK(guest.completed.size() == 1);
    CHECK(guest.completed[0].transfer.result == 1627);
    CHECK(guest.completed[0].transfer.extended == kStorageFileNotFound);
    CHECK(guest.completed[0].transfer.bytes == 0);
    CHECK(LoadBE32(guest.At(kResults), 0) == 0);
    CHECK(guest.At(kBuffer)[0] == 0xCD);
  }
  // Without an overlapped the answer is the return value.
  Guest guest;
  guest.BuildTitlePath(u"rtKey2");
  PPCContext ctx = guest.DownloadRegisters(52, 0);
  CHECK(StorageDownloadCall(ctx, guest.View(), guest.Complete()).has_value());
  CHECK(ctx.r3.u32 == 1627);
  CHECK(guest.completed.empty());

  // A player's own storage holds no ban list.
  PPCContext path = guest.PathRegisters(7, kStorageFacilityPerUser, u"banner00", 1024);
  CHECK(StoragePathCall(path, guest.View(), 7) == 0u);
  ctx = guest.DownloadRegisters(kLoaderBuffer, kOverlapped);
  CHECK(StorageDownloadCall(ctx, guest.View(), guest.Complete())->extended == kStorageFileNotFound);
}

void TestDownloadRefusals() {
  Guest guest;
  guest.BuildTitlePath(u"banner00");
  PPCContext ctx = guest.DownloadRegisters(kBanListBytes - 1, kOverlapped);
  auto transfer = StorageDownloadCall(ctx, guest.View(), guest.Complete());
  CHECK(transfer->result == 122 && transfer->extended == 0x8007007A);
  ctx = guest.DownloadRegisters(kLoaderBuffer, kOverlapped, 19);
  CHECK(StorageDownloadCall(ctx, guest.View(), guest.Complete())->result == 87);
  ctx = guest.DownloadRegisters(kLoaderBuffer, kOverlapped);
  ctx.r6.u64 = kReadOnly;
  CHECK(StorageDownloadCall(ctx, guest.View(), guest.Complete())->result == 87);

  guest.completed.clear();
  ctx = guest.DownloadRegisters(kLoaderBuffer, kReadOnly);
  CHECK(StorageDownloadCall(ctx, guest.View(), guest.Complete())->result == 87);
  CHECK(ctx.r3.u32 == 87);
  CHECK(guest.completed.empty());

  // A path the port did not build stays with the title's own call.
  guest.Wide(kPath, u"//title:4D5307DC/banner00");
  ctx = guest.DownloadRegisters(kLoaderBuffer, kOverlapped);
  ctx.r3.u64 = kUntouched;
  CHECK(!StorageDownloadCall(ctx, guest.View(), guest.Complete()));
  CHECK(ctx.r3.u32 == kUntouched);
  CHECK(guest.completed.empty());
}

void TestUpload() {
  Guest guest;
  PPCContext path = guest.PathRegisters(7, kStorageFacilityPerUser, u"profile", 1024);
  CHECK(StoragePathCall(path, guest.View(), 7) == 0u);
  PPCContext ctx{};
  ctx.r4.u64 = kPath;
  ctx.r5.u64 = 64;
  ctx.r6.u64 = kBuffer;
  ctx.r7.u64 = kOverlapped;
  CHECK(StorageUploadCall(ctx, guest.View(), guest.Complete()).has_value());
  CHECK(ctx.r3.u32 == 997);
  CHECK(guest.completed.size() == 1);
  CHECK(guest.completed[0].transfer.result == 1627 && guest.completed[0].transfer.extended == 0x8007065B);
  ctx.r7.u64 = 0;
  CHECK(StorageUploadCall(ctx, guest.View(), guest.Complete()).has_value());
  CHECK(ctx.r3.u32 == 1627);

  guest.Wide(kPath, u"elsewhere");
  ctx.r3.u64 = kUntouched;
  CHECK(!StorageUploadCall(ctx, guest.View(), guest.Complete()));
  CHECK(ctx.r3.u32 == kUntouched);
}

}  // namespace

int main() {
  TestServerPath();
  TestServerPathRefusals();
  TestBanListDownload();
  TestOtherFilesDoNotExist();
  TestDownloadRefusals();
  TestUpload();
  return check::Finish("online_title_storage_tests");
}

#include <bit>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "check.h"
#include "sync_checksum_dump.h"

using namespace crackdown;

namespace {

// Big-endian guest memory with explicit readable bytes.
struct FakeGuest {
  std::map<uint32_t, uint8_t> bytes;

  void Put32(uint32_t address, uint32_t value) {
    for (int i = 0; i < 4; ++i) bytes[address + i] = uint8_t(value >> (24 - 8 * i));
  }
  void Put64(uint32_t address, uint64_t value) {
    Put32(address, uint32_t(value >> 32));
    Put32(address + 4, uint32_t(value));
  }
  void PutObject(uint32_t object, uint32_t vtable, double value, bool counted) {
    Put32(object, vtable);
    Put64(object + kSyncObjectValue, std::bit_cast<uint64_t>(value));
    bytes[object + kSyncObjectCounted] = counted ? 1 : 0;
  }
  GuestBytes Reader() const {
    return [this](uint32_t address, uint32_t length, uint8_t* out) {
      for (uint32_t i = 0; i < length; ++i) {
        const auto it = bytes.find(address + i);
        if (it == bytes.end()) return false;
        out[i] = it->second;
      }
      return true;
    };
  }
};

constexpr uint32_t kManager = 0x82C3F4D8;
constexpr uint32_t kVector = 0x40001000;
constexpr uint32_t kNodes = 0x40002000;

// A manager whose vector lists `objects` through one node each.
FakeGuest World(const std::vector<uint32_t>& objects, double sum) {
  FakeGuest g;
  g.Put32(kManager + kSyncVectorBegin, kVector);
  g.Put32(kManager + kSyncVectorEnd, kVector + 4 * uint32_t(objects.size()));
  g.Put64(kManager + kSyncSum, std::bit_cast<uint64_t>(sum));
  for (size_t i = 0; i < objects.size(); ++i) {
    g.Put32(kVector + 4 * uint32_t(i), kNodes + 16 * uint32_t(i));
    g.Put32(kNodes + 16 * uint32_t(i), objects[i]);
  }
  return g;
}

bool Has(const std::vector<std::string>& lines, const std::string& text) {
  for (const std::string& line : lines) {
    if (line.find(text) != std::string::npos) return true;
  }
  return false;
}

void TestClassesSumCountedObjects() {
  std::printf("counted objects are grouped by class, uncounted ones are listed but not summed\n");
  FakeGuest g = World({0x50000000, 0x50000100, 0x50000200}, 6.5);
  g.PutObject(0x50000000, 0x82090448, 2.0, true);
  g.PutObject(0x50000100, 0x82090448, 4.5, true);
  g.PutObject(0x50000200, 0x82090500, 100.0, false);
  const SyncChecksumDump dump = ReadSyncChecksum(kManager, g.Reader(), 256);
  CHECK(dump.readable && dump.entries == 3 && dump.unreadable == 0 && dump.objects.size() == 3);
  CHECK(dump.classes.size() == 1 && dump.classes.at(0x82090448).objects == 2 && dump.classes.at(0x82090448).sum == 6.5);
  const auto lines = FormatSyncChecksum(dump, 2);
  CHECK(Has(lines, std::format("sum={:016X}", std::bit_cast<uint64_t>(6.5))));
  CHECK(Has(lines, "class vtable=82090448 objects=2"));
  CHECK(Has(lines, "50000200/82090500-="));
  CHECK(lines.size() == 1 + 1 + 2);
}

void TestBoundsAndUnreadableEntries() {
  std::printf("a bad node is counted as unreadable, the listing stops at the limit, a broken manager is refused\n");
  FakeGuest g = World({0x50000000, 0x50000100, 0x50000200}, 0.0);
  g.PutObject(0x50000000, 0x82090448, 1.0, true);
  g.PutObject(0x50000200, 0x82090448, 1.0, true);
  const SyncChecksumDump dump = ReadSyncChecksum(kManager, g.Reader(), 1);
  CHECK(dump.readable && dump.unreadable == 1 && dump.objects.size() == 1 && dump.classes.at(0x82090448).objects == 2);

  FakeGuest reversed = World({}, 0.0);
  reversed.Put32(kManager + kSyncVectorEnd, kVector - 4);
  CHECK(!ReadSyncChecksum(kManager, reversed.Reader(), 8).readable);
  FakeGuest huge = World({}, 0.0);
  huge.Put32(kManager + kSyncVectorEnd, kVector + 4 * 70000);
  CHECK(!ReadSyncChecksum(kManager, huge.Reader(), 8).readable);
  CHECK(!ReadSyncChecksum(0, g.Reader(), 8).readable);
  CHECK(FormatSyncChecksum(ReadSyncChecksum(0x1000, FakeGuest().Reader(), 8), 8).size() == 1);
}

}  // namespace

int main() {
  TestClassesSumCountedObjects();
  TestBoundsAndUnreadableEntries();
  return check::Finish("sync_checksum_dump_tests");
}

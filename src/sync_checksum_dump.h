#pragma once

#include <bit>
#include <cstdint>
#include <cstring>
#include <format>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace crackdown {

// The game's co-op sync check (network error type 8) compares a sum of per-object doubles between the players. The
// checksum manager (Base sub_8231B8E8, TU6 sub_8234F5B8) holds a vector of node pointers at +16..+20; each node's first
// word is the object, whose byte +77 includes its double at +56 in the sum. Dumping it on both players at the error
// names the object classes that diverged.
inline constexpr uint32_t kSyncVectorBegin = 16;
inline constexpr uint32_t kSyncVectorEnd = 20;
inline constexpr uint32_t kSyncSum = 56;
inline constexpr uint32_t kSyncObjectValue = 56;
inline constexpr uint32_t kSyncObjectCounted = 77;

struct SyncChecksumObject {
  uint32_t object = 0;
  uint32_t vtable = 0;
  bool counted = false;
  uint64_t value_bits = 0;
};

struct SyncChecksumClass {
  uint32_t objects = 0;
  double sum = 0.0;
};

struct SyncChecksumDump {
  bool readable = false;
  uint64_t sum_bits = 0;
  uint32_t entries = 0;
  uint32_t unreadable = 0;
  std::vector<SyncChecksumObject> objects;  // the first `limit` entries, in the game's order
  std::map<uint32_t, SyncChecksumClass> classes;  // every counted object, by vtable
};

// Reads `length` guest bytes at `address` as stored (big-endian); false when the range is not readable.
using GuestBytes = std::function<bool(uint32_t address, uint32_t length, uint8_t* out)>;

namespace sync_checksum_detail {
inline bool Load32(const GuestBytes& read, uint32_t address, uint32_t& value) {
  uint8_t bytes[4];
  if (!read(address, 4, bytes)) return false;
  value = uint32_t(bytes[0]) << 24 | uint32_t(bytes[1]) << 16 | uint32_t(bytes[2]) << 8 | bytes[3];
  return true;
}
inline bool Load64(const GuestBytes& read, uint32_t address, uint64_t& value) {
  uint32_t high = 0, low = 0;
  if (!Load32(read, address, high) || !Load32(read, address + 4, low)) return false;
  value = uint64_t(high) << 32 | low;
  return true;
}
}  // namespace sync_checksum_detail

inline SyncChecksumDump ReadSyncChecksum(uint32_t manager, const GuestBytes& read, size_t limit,
                                         uint32_t max_entries = 65536) {
  using namespace sync_checksum_detail;
  SyncChecksumDump dump;
  uint32_t begin = 0, end = 0;
  if (!manager || !Load32(read, manager + kSyncVectorBegin, begin) || !Load32(read, manager + kSyncVectorEnd, end) ||
      !Load64(read, manager + kSyncSum, dump.sum_bits) || end < begin || ((end - begin) & 3) != 0 ||
      (end - begin) / 4 > max_entries) {
    return dump;
  }
  dump.readable = true;
  dump.entries = (end - begin) / 4;
  for (uint32_t slot = begin; slot < end; slot += 4) {
    SyncChecksumObject entry;
    uint32_t node = 0;
    uint8_t counted = 0;
    if (!Load32(read, slot, node) || !Load32(read, node, entry.object) || !Load32(read, entry.object, entry.vtable) ||
        !Load64(read, entry.object + kSyncObjectValue, entry.value_bits) ||
        !read(entry.object + kSyncObjectCounted, 1, &counted)) {
      ++dump.unreadable;
      continue;
    }
    entry.counted = counted != 0;
    if (entry.counted) {
      SyncChecksumClass& group = dump.classes[entry.vtable];
      ++group.objects;
      group.sum += std::bit_cast<double>(entry.value_bits);
    }
    if (dump.objects.size() < limit) dump.objects.push_back(entry);
  }
  return dump;
}

// Log lines for one dump: a summary, one line per class, then the listed objects `per_line` to a line. Values are
// the exact bits of the doubles, so two players' lines compare as text.
inline std::vector<std::string> FormatSyncChecksum(const SyncChecksumDump& dump, size_t per_line) {
  std::vector<std::string> lines;
  if (!dump.readable) {
    lines.push_back("sync checksum: the checksum manager is not readable");
    return lines;
  }
  lines.push_back(std::format("sync checksum sum={:016X} ({}) entries={} unreadable={} classes={}", dump.sum_bits,
                              std::bit_cast<double>(dump.sum_bits), dump.entries, dump.unreadable,
                              dump.classes.size()));
  for (const auto& [vtable, group] : dump.classes) {
    lines.push_back(std::format("sync checksum class vtable={:08X} objects={} sum={:016X} ({})", vtable, group.objects,
                                std::bit_cast<uint64_t>(group.sum), group.sum));
  }
  per_line = per_line ? per_line : 1;
  for (size_t first = 0; first < dump.objects.size(); first += per_line) {
    std::string line = std::format("sync checksum objects {}:", first);
    for (size_t i = first; i < dump.objects.size() && i < first + per_line; ++i) {
      const SyncChecksumObject& o = dump.objects[i];
      line += std::format(" {:08X}/{:08X}{}={:016X}", o.object, o.vtable, o.counted ? "" : "-", o.value_bits);
    }
    lines.push_back(std::move(line));
  }
  return lines;
}

}  // namespace crackdown

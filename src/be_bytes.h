#pragma once

#include <cstddef>
#include <cstdint>

namespace crackdown {

// Big-endian fields of guest structures, read and written through a host view of them.
inline uint16_t LoadBE16(const uint8_t* at, size_t offset) {
  return uint16_t(at[offset] << 8 | at[offset + 1]);
}

inline uint32_t LoadBE32(const uint8_t* at, size_t offset) {
  return uint32_t(at[offset]) << 24 | uint32_t(at[offset + 1]) << 16 | uint32_t(at[offset + 2]) << 8 | at[offset + 3];
}

inline uint64_t LoadBE64(const uint8_t* at, size_t offset) {
  return uint64_t(LoadBE32(at, offset)) << 32 | LoadBE32(at, offset + 4);
}

inline void StoreBE16(uint8_t* at, size_t offset, uint16_t value) {
  at[offset] = uint8_t(value >> 8);
  at[offset + 1] = uint8_t(value);
}

inline void StoreBE32(uint8_t* at, size_t offset, uint32_t value) {
  for (int i = 0; i < 4; ++i) at[offset + i] = uint8_t(value >> (24 - 8 * i));
}

inline void StoreBE64(uint8_t* at, size_t offset, uint64_t value) {
  StoreBE32(at, offset, uint32_t(value >> 32));
  StoreBE32(at, offset + 4, uint32_t(value));
}

}  // namespace crackdown

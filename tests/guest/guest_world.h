// The address space and register setup shared by the tests that execute the game's own guest functions.
#pragma once

#include <cstddef>
#include <cstdint>

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#endif

#include "guest_functions.h"

namespace guest_test {

inline constexpr uint32_t kHeap = 0x40000000;
inline constexpr uint32_t kHeapBytes = 0x00800000;
inline constexpr uint32_t kHeapCommit = 0x01000000;
inline constexpr uint32_t kStackTop = 0x40FF0000;
inline constexpr uint32_t kImage = 0x82000000;
inline constexpr uint32_t kImageBytes = 0x02000000;

// 4 GiB reserved; the heap, the image range and the page standing for the null object some globals hold are committed.
inline uint8_t* ReserveGuestMemory() {
#ifdef _WIN32
  auto* base = static_cast<uint8_t*>(VirtualAlloc(nullptr, size_t(1) << 32, MEM_RESERVE, PAGE_NOACCESS));
  if (!base) return nullptr;
  const auto commit = [base](uint32_t at, uint32_t bytes) {
    return VirtualAlloc(base + at, bytes, MEM_COMMIT, PAGE_READWRITE) != nullptr;
  };
#else
  void* mapped = mmap(nullptr, size_t(1) << 32, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
  if (mapped == MAP_FAILED) return nullptr;
  auto* base = static_cast<uint8_t*>(mapped);
  const auto commit = [base](uint32_t at, uint32_t bytes) {
    return mprotect(base + at, bytes, PROT_READ | PROT_WRITE) == 0;
  };
#endif
  const bool ready = commit(0, 0x10000) && commit(kHeap, kHeapCommit) && commit(kImage, kImageBytes);
  return ready ? base : nullptr;
}

inline PPCContext Registers(uint32_t r3, uint32_t r4 = 0, uint32_t r5 = 0, uint32_t r6 = 0, uint32_t r7 = 0) {
  PPCContext ctx{};
  ctx.r1.u64 = kStackTop;
  ctx.r3.u64 = r3;
  ctx.r4.u64 = r4;
  ctx.r5.u64 = r5;
  ctx.r6.u64 = r6;
  ctx.r7.u64 = r7;
  return ctx;
}

}  // namespace guest_test

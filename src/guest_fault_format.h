#pragma once

#include <cstddef>
#include <cstdint>

#include <rex/ppc/context.h>

namespace crackdown {

// Packs one PowerPC CR field (LT, GT, EQ, SO from MSB to LSB) independently of host endianness.
inline uint32_t PackCrField(const rex::ppc::CRRegister& cr) noexcept {
  return ((cr.lt ? 1u : 0u) << 3) | ((cr.gt ? 1u : 0u) << 2) |
         ((cr.eq ? 1u : 0u) << 1) | (cr.so ? 1u : 0u);
}

// Reconstructs the 32-bit PowerPC Condition Register (CR0 in bits 31..28 through CR7 in bits 3..0).
inline uint32_t PackGuestCr(const ::PPCContext& ctx) noexcept {
  const uint32_t fields[8] = {
      PackCrField(ctx.cr0), PackCrField(ctx.cr1), PackCrField(ctx.cr2), PackCrField(ctx.cr3),
      PackCrField(ctx.cr4), PackCrField(ctx.cr5), PackCrField(ctx.cr6), PackCrField(ctx.cr7),
  };
  uint32_t cr = 0;
  for (int i = 0; i < 8; ++i) {
    cr |= (fields[i] & 0xFu) << ((7 - i) * 4);
  }
  return cr;
}

inline uint32_t PackGuestXer(const ::PPCContext& ctx) noexcept {
  uint32_t xer = 0;
  if (ctx.xer.so) xer |= 0x80000000u;
  if (ctx.xer.ov) xer |= 0x40000000u;
  if (ctx.xer.ca) xer |= 0x20000000u;
  return xer;
}

// Bounded, allocation-free C-string copy with guaranteed NUL termination.
inline size_t CopyBoundedCString(char* dst, size_t dst_size, const char* src) noexcept {
  if (!dst || dst_size == 0) {
    return 0;
  }
  size_t i = 0;
  if (src) {
    for (; i + 1 < dst_size && src[i] != '\0'; ++i) {
      dst[i] = src[i];
    }
  }
  dst[i] = '\0';
  return i;
}

}  // namespace crackdown

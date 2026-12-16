#pragma once

#include <cstddef>
#include <cstdint>

#include <rex/ppc/context.h>

#include "crash_report.h"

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

inline void FillGuestCrashRegisters(const ::PPCContext& ctx, CrashGuestContext* out) noexcept {
  out->lr = ctx.lr;
  out->ctr = ctx.ctr.u64;
  out->cr = PackGuestCr(ctx);
  out->xer = PackGuestXer(ctx);
  out->r1 = ctx.r1.u32;
  out->r3 = ctx.r3.u32;
  out->r4 = ctx.r4.u32;
  out->r5 = ctx.r5.u32;
  out->r6 = ctx.r6.u32;
  out->r7 = ctx.r7.u32;
  out->r8 = ctx.r8.u32;
  out->r9 = ctx.r9.u32;
  out->r10 = ctx.r10.u32;
  out->r11 = ctx.r11.u32;
  out->r12 = ctx.r12.u32;
  const PPCRegister* const nonvolatile[kCrashGuestNonvolatileGprs] = {
      &ctx.r13, &ctx.r14, &ctx.r15, &ctx.r16, &ctx.r17, &ctx.r18, &ctx.r19, &ctx.r20, &ctx.r21, &ctx.r22,
      &ctx.r23, &ctx.r24, &ctx.r25, &ctx.r26, &ctx.r27, &ctx.r28, &ctx.r29, &ctx.r30, &ctx.r31};
  for (size_t i = 0; i < kCrashGuestNonvolatileGprs; ++i) {
    out->nonvolatile[i] = nonvolatile[i]->u32;
  }
  out->last_indirect_target = ctx.last_indirect_target;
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

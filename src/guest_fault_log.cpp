#include "guest_fault_log.h"

#include <atomic>
#include <cstdint>

#include <rex/kernel/thread_state.h>
#include <rex/logging/log_category.h>
#include <rex/ppc/context.h>
#include <rex/ppc/recompiled_code.h>

#include "crash_report.h"
#include "guest_fault_format.h"
#include "guest_image.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace crackdown {
namespace {

#if defined(_WIN32)
constexpr int kCrashLogLimit = 4;
constexpr uintptr_t kGuestSpan = uintptr_t(1) << 32;
constexpr uintptr_t kMaxFunctionSpan = 0x8000;

uintptr_t g_membase = 0;
std::atomic<int> g_logged{0};

// The generated function that starts closest below the host address.
bool GuestFunctionAt(uintptr_t host, uint32_t& guest, uintptr_t& start) {
  bool found = false;
  for (const PPCFuncMapping* m = SelectedGuest().image->func_mappings; m->address != 0; ++m) {
    const uintptr_t candidate = reinterpret_cast<uintptr_t>(m->host);
    if (candidate <= host && host - candidate < kMaxFunctionSpan && (!found || candidate > start)) {
      found = true;
      start = candidate;
      guest = uint32_t(m->address);
    }
  }
  return found;
}

const char* GuestAddressBand(uint32_t guest_address) {
  if (guest_address < 0x00010000u) return "null_guard";
  if (guest_address >= 0x70000000u && guest_address < 0x80000000u) return "guest_stack_range";
  if (guest_address >= 0x82000000u && guest_address < 0x88000000u) return "xex_image";
  if (guest_address >= 0xA0000000u) return "physical_range";
  return "virtual_range";
}

bool CaptureGuestCrashContext(uint64_t host_rip, uint64_t fault_address, CrashGuestContext* out) {
  if (!out) {
    return false;
  }
  const rex::kernel::ThreadState* thread = rex::kernel::ThreadState::Get();
  if (!thread || !thread->GetContext()) {
    return false;
  }
  const ::PPCContext& ctx = *thread->GetContext();
  out->valid = true;
  out->guest_thread_id = thread->GetThreadID();
  uint32_t fn = 0;
  uintptr_t start = 0;
  if (GuestFunctionAt(static_cast<uintptr_t>(host_rip), fn, start)) {
    out->guest_function_address = fn;
  }
  if (g_membase != 0 && fault_address >= g_membase && fault_address - g_membase < kGuestSpan) {
    out->is_guest_fault = true;
    out->guest_fault_address = static_cast<uint32_t>(fault_address - g_membase);
    CopyBoundedCString(out->guest_fault_region, sizeof(out->guest_fault_region),
                       GuestAddressBand(out->guest_fault_address));
  }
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
  return true;
}

const char* AccessViolationKind(ULONG_PTR code) {
  switch (code) {
    case 0:
      return "read";
    case 1:
      return "write";
    case 8:
      return "execute";
    default:
      return "unknown";
  }
}

LONG CALLBACK OnAccessViolation(EXCEPTION_POINTERS* info) {
  const EXCEPTION_RECORD* record = info->ExceptionRecord;
  if (record->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || record->NumberParameters < 2) {
    return EXCEPTION_CONTINUE_SEARCH;
  }
  const uintptr_t host = record->ExceptionInformation[1];
  if (g_membase == 0 || host < g_membase || host - g_membase >= kGuestSpan || g_logged.load() >= kCrashLogLimit) {
    return EXCEPTION_CONTINUE_SEARCH;
  }
  if (g_logged.fetch_add(1) >= kCrashLogLimit) {
    return EXCEPTION_CONTINUE_SEARCH;
  }
  const uint32_t guest_address = uint32_t(host - g_membase);
  const uintptr_t rip = info->ContextRecord->Rip;
  uint32_t function = 0;
  uintptr_t start = 0;
  const bool located = GuestFunctionAt(rip, function, start);
  const char* kind = AccessViolationKind(record->ExceptionInformation[0]);
  const char* band = GuestAddressBand(guest_address);
  if (const rex::kernel::ThreadState* thread = rex::kernel::ThreadState::Get(); thread && thread->GetContext()) {
    const ::PPCContext& ctx = *thread->GetContext();
    REXLOG_ERROR(
        "[GUEST_FAULT] Unhandled {} of guest 0x{:08X} ({}) rip=0x{:X} function=0x{:08X}{} thread=0x{:X} host_thread={} "
        "lr=0x{:08X} ctr=0x{:08X} cr=0x{:08X} xer=0x{:08X} r1=0x{:08X} "
        "r3=0x{:08X} r4=0x{:08X} r5=0x{:08X} r6=0x{:08X} r7=0x{:08X} r8=0x{:08X} r9=0x{:08X} r10=0x{:08X} "
        "r11=0x{:08X} r12=0x{:08X}",
        kind, guest_address, band, rip, function, located ? "" : " (unknown)", thread->GetThreadID(),
        GetCurrentThreadId(), uint32_t(ctx.lr), ctx.ctr.u32, PackGuestCr(ctx), PackGuestXer(ctx),
        ctx.r1.u32, ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32, ctx.r9.u32,
        ctx.r10.u32, ctx.r11.u32, ctx.r12.u32);
  } else {
    REXLOG_ERROR("[GUEST_FAULT] Unhandled {} of guest 0x{:08X} ({}) rip=0x{:X} function=0x{:08X} no guest thread state",
                 kind, guest_address, band, rip, function);
  }
  return EXCEPTION_CONTINUE_SEARCH;
}
#endif

}  // namespace

void InstallCrashDiagnostics(const uint8_t* membase) {
#if defined(_WIN32)
  g_membase = reinterpret_cast<uintptr_t>(membase);
  SetCrashGuestContextProvider(&CaptureGuestCrashContext);
  // Registered last, so it runs only for faults the runtime's own handler declined.
  AddVectoredExceptionHandler(0, OnAccessViolation);
#else
  (void)membase;
#endif
}

}  // namespace crackdown

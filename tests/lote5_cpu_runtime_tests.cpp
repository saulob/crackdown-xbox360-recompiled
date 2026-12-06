// Pure-logic regression tests for Lote 5:
// - PowerPC instruction semantics (upstream ab61f2e6 vcmpbfp, 02a002f8 srad/sraw, c9f19382 fctid/fctidz)
// - WAIT_REG_MEM comparison and mask semantics
// - Lote 5 SDK patch contracts (0124-0128) and preservation of earlier CPU/sync patches

#include <bit>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <limits>
#include <string>

#include <rex/ppc/context.h>

#include "check.h"

namespace {

// Exercises the exact emitted SIMDe sequence from patch 0129 (ab61f2e6) on real PPCVRegister/PPCCRRegister.
void EvalVcmpbfp(const float vA[4], const float vB[4], uint32_t vD[4], bool record_form, PPCCRRegister& cr6) {
  PPCVRegister va{}, vb{}, vd{}, vtemp{};
  std::memcpy(va.f32, vA, sizeof(va.f32));
  std::memcpy(vb.f32, vB, sizeof(vb.f32));
  simde_mm_store_ps(vtemp.f32, simde_mm_andnot_ps(simde_mm_cmple_ps(simde_mm_load_ps(va.f32),
      simde_mm_load_ps(vb.f32)), simde_mm_castsi128_ps(simde_mm_set1_epi32(int(0x80000000)))));
  simde_mm_store_ps(vd.f32, simde_mm_andnot_ps(simde_mm_cmpge_ps(simde_mm_load_ps(va.f32),
      simde_mm_xor_ps(simde_mm_load_ps(vb.f32),
      simde_mm_castsi128_ps(simde_mm_set1_epi32(int(0x80000000))))),
      simde_mm_castsi128_ps(simde_mm_set1_epi32(int(0x40000000)))));
  simde_mm_store_ps(vd.f32, simde_mm_or_ps(simde_mm_load_ps(vtemp.f32), simde_mm_load_ps(vd.f32)));
  if (record_form) {
    cr6.SetFromMask(simde_mm_castsi128_ps(simde_mm_or_si128(
        simde_mm_load_si128((simde__m128i*)vd.f32),
        simde_mm_slli_epi32(simde_mm_load_si128((simde__m128i*)vd.f32), 1))), 0xF);
    cr6.lt = 0;
  }
  std::memcpy(vD, vd.u32, sizeof(vd.u32));
}

// Exercises the exact emitted sequence from patch 0130 (02a002f8) on real PPCRegister/PPCXERRegister.
int64_t EvalSrad(int64_t rs, uint64_t rb, PPCXERRegister& xer) {
  PPCRegister r_s{}, r_b{}, r_d{}, temp{};
  r_s.s64 = rs;
  r_b.u64 = rb;
  temp.u64 = r_b.u64 & 0x7F;
  if (temp.u64 > 0x3F) temp.u64 = 0x3F;
  xer.ca = (r_s.s64 < 0) & (((r_s.s64 >> temp.u64) << temp.u64) != r_s.s64);
  if (r_b.u8 & 0x40) xer.ca = r_s.s64 < 0;
  r_d.s64 = r_s.s64 >> temp.u64;
  return r_d.s64;
}

int64_t EvalSraw(int32_t rs, uint32_t rb, PPCXERRegister& xer) {
  PPCRegister r_s{}, r_b{}, r_d{}, temp{};
  r_s.s32 = rs;
  r_b.u32 = rb;
  temp.u32 = r_b.u32 & 0x3F;
  if (temp.u32 > 0x1F) temp.u32 = 0x1F;
  xer.ca = (r_s.s32 < 0) & (((r_s.s32 >> temp.u32) << temp.u32) != r_s.s32);
  if (r_b.u8 & 0x20) xer.ca = r_s.s32 < 0;
  r_d.s64 = r_s.s32 >> temp.u32;
  return r_d.s64;
}

// Exercises the exact emitted SIMDe sequence from patch 0131 (c9f19382) on real PPCRegister.
int64_t EvalFctid(double v, bool truncate) {
  PPCRegister f_s{}, f_d{};
  f_s.f64 = v;
  if (truncate) {
    f_d.s64 = std::isnan(f_s.f64) ? int64_t(0x8000000000000000ULL)
            : (f_s.f64 >= 0x1p63) ? LLONG_MAX
                                  : simde_mm_cvttsd_si64(simde_mm_load_sd(&f_s.f64));
  } else {
    f_d.s64 = std::isnan(f_s.f64) ? int64_t(0x8000000000000000ULL)
            : (f_s.f64 >= 0x1p63) ? LLONG_MAX
                                  : simde_mm_cvtsd_si64(simde_mm_load_sd(&f_s.f64));
  }
  return f_d.s64;
}

bool EvalWaitRegMem(uint32_t wait_info, uint32_t value, uint32_t mask, uint32_t ref) {
  const uint32_t masked = value & mask;
  switch (wait_info & 0x7u) {
    case 0x0u: return false;
    case 0x1u: return masked < ref;
    case 0x2u: return masked <= ref;
    case 0x3u: return masked == ref;
    case 0x4u: return masked != ref;
    case 0x5u: return masked >= ref;
    case 0x6u: return masked > ref;
    case 0x7u: return true;
  }
  return false;
}

void TestVcmpbfpSemantics() {
  const float qnan = std::numeric_limits<float>::quiet_NaN();
  const float inf = std::numeric_limits<float>::infinity();
  uint32_t out[4] = {};
  PPCCRRegister cr6{};
  cr6.lt = 1;
  cr6.gt = 1;
  cr6.eq = 0;
  cr6.so = 1;

  // Lane 0: in-bounds, Lane 1: > vB, Lane 2: < -vB, Lane 3: NaN in vA
  const float a1[4] = {1.0f, 2.5f, -3.0f, qnan};
  const float b1[4] = {2.0f, 2.0f, 2.0f, 1.0f};
  EvalVcmpbfp(a1, b1, out, true, cr6);
  CHECK(out[0] == 0x00000000u);
  CHECK(out[1] == 0x80000000u);
  CHECK(out[2] == 0x40000000u);
  CHECK(out[3] == 0xC0000000u);
  CHECK(cr6.lt == 0);
  CHECK(cr6.eq == 0);

  // NaN in vB, negative vB, +inf/-inf, +/-0 boundary equality
  const float a2[4] = {0.0f, 0.0f, inf, -0.0f};
  const float b2[4] = {qnan, -1.0f, inf, 0.0f};
  EvalVcmpbfp(a2, b2, out, true, cr6);
  CHECK(out[0] == 0xC0000000u);  // NaN in vB
  CHECK(out[1] == 0xC0000000u);  // 0 > -1 and 0 < 1
  CHECK(out[2] == 0x00000000u);  // +inf <= +inf and +inf >= -inf
  CHECK(out[3] == 0x00000000u);  // -0.0 <= 0.0 and -0.0 >= -0.0
  CHECK(cr6.lt == 0);
  CHECK(cr6.eq == 0);

  // All 4 lanes out of bounds: CR6.lt MUST remain 0 (ab61f2e6 fix)
  const float a3[4] = {5.0f, -5.0f, qnan, inf};
  const float b3[4] = {1.0f, 1.0f, 1.0f, 1.0f};
  cr6 = {};
  cr6.lt = 1;
  cr6.eq = 1;
  EvalVcmpbfp(a3, b3, out, true, cr6);
  CHECK(out[0] == 0x80000000u);
  CHECK(out[1] == 0x40000000u);
  CHECK(out[2] == 0xC0000000u);
  CHECK(out[3] == 0x80000000u);
  CHECK(cr6.lt == 0);
  CHECK(cr6.eq == 0);

  // All 4 lanes in bounds (including exact boundary equality): CR6.eq == 1, CR6.lt == 0
  const float a4[4] = {2.0f, -2.0f, 0.0f, -0.0f};
  const float b4[4] = {2.0f, 2.0f, 0.0f, 0.0f};
  EvalVcmpbfp(a4, b4, out, true, cr6);
  CHECK(out[0] == 0u && out[1] == 0u && out[2] == 0u && out[3] == 0u);
  CHECK(cr6.lt == 0);
  CHECK(cr6.eq == 1);
}

void TestSradAndSrawCarrySemantics() {
  PPCXERRegister xer{};
  xer.so = 1;
  xer.ov = 1;
  xer.ca = 0;

  // srad: shift 0 -> CA = 0, SO/OV untouched
  CHECK(EvalSrad(-1, 0, xer) == -1);
  CHECK(xer.ca == 0 && xer.so == 1 && xer.ov == 1);

  // srad: negative with zero discarded bits (-4 >> 2 = -1, CA = 0)
  CHECK(EvalSrad(-4, 2, xer) == -1);
  CHECK(xer.ca == 0);

  // srad: negative with non-zero discarded bits (-4 >> 3 = -1, CA = 1)
  CHECK(EvalSrad(-4, 3, xer) == -1);
  CHECK(xer.ca == 1);

  // srad: INT64_MIN shifted by 63 -> -1, CA = 0 (only zeros shifted out!)
  const int64_t i64_min = static_cast<int64_t>(0x8000000000000000ULL);
  CHECK(EvalSrad(i64_min, 63, xer) == -1);
  CHECK(xer.ca == 0);

  // srad: INT64_MIN shifted by 64 (02a002f8 fix) -> -1, CA = 1 (sign bit shifted out!)
  CHECK(EvalSrad(i64_min, 64, xer) == -1);
  CHECK(xer.ca == 1);
  CHECK(EvalSrad(i64_min, 127, xer) == -1);
  CHECK(xer.ca == 1);

  // srad: positive shifted by 64 -> 0, CA = 0
  CHECK(EvalSrad(0x7FFFFFFFFFFFFFFFLL, 64, xer) == 0);
  CHECK(xer.ca == 0);

  // sraw: shift 0 -> CA = 0
  CHECK(EvalSraw(-1, 0, xer) == -1);
  CHECK(xer.ca == 0);

  // sraw: INT32_MIN shifted by 31 -> -1, CA = 0
  const int32_t i32_min = static_cast<int32_t>(0x80000000U);
  CHECK(EvalSraw(i32_min, 31, xer) == -1);
  CHECK(xer.ca == 0);

  // sraw: INT32_MIN shifted by 32 (02a002f8 fix) -> -1, CA = 1
  CHECK(EvalSraw(i32_min, 32, xer) == -1);
  CHECK(xer.ca == 1);
  CHECK(EvalSraw(i32_min, 63, xer) == -1);
  CHECK(xer.ca == 1);

  // sraw: positive shifted by 32 -> 0, CA = 0
  CHECK(EvalSraw(0x7FFFFFFF, 32, xer) == 0);
  CHECK(xer.ca == 0);
  CHECK(xer.so == 1 && xer.ov == 1);
}

void TestFctidSaturationSemantics() {
  const int64_t i64_min = static_cast<int64_t>(0x8000000000000000ULL);
  const double two_pow_63 = 0x1p63;
  const double below_two_pow_63 = std::nextafter(two_pow_63, 0.0);

  // Exact 2^63 must saturate to LLONG_MAX, not INT64_MIN (c9f19382 fix)
  CHECK(EvalFctid(two_pow_63, false) == LLONG_MAX);
  CHECK(EvalFctid(two_pow_63, true) == LLONG_MAX);

  // Largest double strictly below 2^63 converts exactly
  CHECK(EvalFctid(below_two_pow_63, false) == 0x7FFFFFFFFFFFFC00LL);
  CHECK(EvalFctid(below_two_pow_63, true) == 0x7FFFFFFFFFFFFC00LL);

  // -2^63, underflow, +/-inf, NaN
  CHECK(EvalFctid(-two_pow_63, false) == i64_min);
  CHECK(EvalFctid(-0x1p64, true) == i64_min);
  CHECK(EvalFctid(std::numeric_limits<double>::infinity(), false) == LLONG_MAX);
  CHECK(EvalFctid(-std::numeric_limits<double>::infinity(), true) == i64_min);
  CHECK(EvalFctid(std::numeric_limits<double>::quiet_NaN(), false) == i64_min);
  CHECK(EvalFctid(std::numeric_limits<double>::quiet_NaN(), true) == i64_min);

  // Rounding vs truncation
  CHECK(EvalFctid(2.5, false) == 2);
  CHECK(EvalFctid(3.5, false) == 4);
  CHECK(EvalFctid(3.9, true) == 3);
  CHECK(EvalFctid(-3.9, true) == -3);
}

void TestWaitRegMemSemantics() {
  CHECK(!EvalWaitRegMem(0x0u, 5, 0xFF, 5));
  CHECK(EvalWaitRegMem(0x1u, 0x104u, 0xFFu, 5));
  CHECK(!EvalWaitRegMem(0x1u, 0x105u, 0xFFu, 5));
  CHECK(EvalWaitRegMem(0x2u, 0x105u, 0xFFu, 5));
  CHECK(EvalWaitRegMem(0x3u, 0x105u, 0xFFu, 5));
  CHECK(EvalWaitRegMem(0x4u, 0x106u, 0xFFu, 5));
  CHECK(EvalWaitRegMem(0x5u, 0x105u, 0xFFu, 5));
  CHECK(EvalWaitRegMem(0x6u, 0x106u, 0xFFu, 5));
  CHECK(EvalWaitRegMem(0x7u, 0, 0, 1));
}

void TestLote5PatchContracts() {
  const std::filesystem::path dir(CRACKDOWN_PATCH_DIR);
  const std::filesystem::path sdk(CRACKDOWN_SDK_SRC_DIR);
  const auto has = [](const std::string& text, const char* needle) { return text.find(needle) != std::string::npos; };

  // 0124 is upstream: the POSIX multi-wait is event driven with registrations and a set count.
  const std::string threading = check::ReadText(sdk / "src/base/threading_posix.cpp");
  CHECK(has(threading, "WaitRegistration"));
  CHECK(has(threading, "set_count_"));
  CHECK(has(threading, "NotifyWaiters"));

  const std::string p0125 = check::ReadText(dir / "0125-mmio-write-fault-callback-first.patch");
  CHECK(has(p0125, "const bool is_physical = heap->GetHeapType() == kernel::HeapType::kGuestPhysical;"));
  CHECK(has(p0125, "static_cast<PhysicalHeap*>(heap)->TriggerCallbacksLocked(virtual_address, 1, true, false)"));
  CHECK(has(p0125, "if (is_write && is_physical &&"));

  const std::string p0126 = check::ReadText(dir / "0126-write-watch-fault-poll-for-global-lock.patch");
  CHECK(has(p0126, "std::unique_lock lock(watch_mutex_, std::defer_lock);"));
  CHECK(has(p0126, "std::chrono::microseconds(20)"));
  CHECK(has(p0126, "if (!lock.owns_lock()) {"));

  const std::string p0127 = check::ReadText(dir / "0127-command-processor-wait-reg-mem-shutdown.patch");
  CHECK(has(p0127, "guest_progress_event_->Set();"));
  CHECK(has(p0127, "if (guest_progress_event_) {"));
  CHECK(has(check::ReadText(sdk / "src/gpu/xenos/command_processor.cpp"), "worker_running_"));

  const std::string p0128 = check::ReadText(dir / "0128-posix-private-guest-memory-unlink.linux.patch");
  CHECK(has(p0128, "unlink_name_after_open"));
  CHECK(has(p0128, "shm_unlink(full_path.c_str())"));

  // Earlier CPU/sync work: 0015 and 0068 are upstream, the rest stay candidates.
  CHECK(has(check::ReadText(sdk / "src/base/timer_queue.cpp"), "condition_variable_any"));
  CHECK(has(check::ReadText(sdk / "src/base/clock.cpp"), "std::atomic"));
  CHECK(std::filesystem::exists(dir / "0019-command-processor-waits.patch"));
  CHECK(std::filesystem::exists(dir / "0020-wait-reg-mem-vblank-wake.patch"));
  CHECK(std::filesystem::exists(dir / "0033-guest-fence-wake.patch"));
  CHECK(std::filesystem::exists(dir / "0069-command-processor-progress-wake.patch"));

  // Codegen 0129-0131 are upstream: the builders emit the same code.
  CHECK(has(check::ReadText(sdk / "src/codegen/builder/vector.cpp"), "cmple"));
  const std::string logical = check::ReadText(sdk / "src/codegen/builder/logical.cpp");
  CHECK(has(logical, "& 0x40"));
  CHECK(has(logical, "& 0x20"));
  CHECK(has(check::ReadText(sdk / "src/codegen/builder/floating_point.cpp"), "0x1p63"));
  CHECK(std::filesystem::exists(dir / "0132-guest-interrupt-lock-thread-state.patch"));
}

void TestRegeneratedBaseAndTu6Code() {
  const std::filesystem::path gen(CRACKDOWN_GENERATED_DIR);
  const std::string base_vcmp = check::ReadText(gen / "default/crackdown_recomp.126.cpp");
  const std::string tu6_vcmp = check::ReadText(gen / "tu6/crackdown_recomp.125.cpp");
  CHECK(base_vcmp.find("simde_mm_andnot_ps(simde_mm_cmple_ps(") != std::string::npos);
  CHECK(base_vcmp.find("simde_mm_cmpgt_ps(simde_mm_load_ps(") == std::string::npos);
  CHECK(tu6_vcmp.find("simde_mm_andnot_ps(simde_mm_cmple_ps(") != std::string::npos);
  CHECK(tu6_vcmp.find("simde_mm_cmpgt_ps(simde_mm_load_ps(") == std::string::npos);

  const std::string base_r0 = check::ReadText(gen / "default/crackdown_recomp.0.cpp");
  const std::string tu6_r0 = check::ReadText(gen / "tu6/crackdown_recomp.0.cpp");
  CHECK(base_r0.find(".f64 >= 0x1p63") != std::string::npos);
  CHECK(base_r0.find(".f64 > double(LLONG_MAX)") == std::string::npos);
  CHECK(tu6_r0.find(".f64 >= 0x1p63") != std::string::npos);
  CHECK(tu6_r0.find(".f64 > double(LLONG_MAX)") == std::string::npos);
  CHECK(base_r0.find(".u8 & 0x40)") != std::string::npos);
  CHECK(tu6_r0.find(".u8 & 0x40)") != std::string::npos);

  const std::string base_pch = check::ReadText(gen / "default/crackdown_pch.h");
  const std::string tu6_pch = check::ReadText(gen / "tu6/crackdown_pch.h");
  for (const std::string* pch : {&base_pch, &tu6_pch}) {
    CHECK(pch->find("ppc_interrupt_mutex_()") != std::string::npos);
    CHECK(pch->find("ppc_interrupt_depth_()") != std::string::npos);
    CHECK(pch->find("ppc_global_lock_depth_()") == std::string::npos);
    CHECK(pch->find("ppc_global_lock_count_()") == std::string::npos);
  }

  const std::string base_stamp = check::ReadText(gen / "codegen-inputs.stamp");
  const std::string tu6_stamp = check::ReadText(gen / "codegen-inputs-tu6.stamp");
  // Both guests come from the same patched codegen tool, which the stamp's first line names.
  const std::string base_tool = base_stamp.substr(0, base_stamp.find('\n'));
  CHECK(base_tool.find(" patched-") != std::string::npos);
  CHECK(tu6_stamp.substr(0, tu6_stamp.find('\n')) == base_tool);
}

}  // namespace

int main() {
  TestVcmpbfpSemantics();
  TestSradAndSrawCarrySemantics();
  TestFctidSaturationSemantics();
  TestWaitRegMemSemantics();
  TestLote5PatchContracts();
  TestRegeneratedBaseAndTu6Code();
  return check::Finish("lote5_cpu_runtime_tests");
}

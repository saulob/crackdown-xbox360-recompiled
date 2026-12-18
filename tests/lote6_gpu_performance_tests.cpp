// Lote 6 GPU performance and D3D12 optimization regression tests + headless microbenchmarks.
// Exercises production rex/bit.h inline bit_scan_forward, mirrors and validates Lote 6 state
// machines (index buffer view memo, per-draw vertex buffer residency, streamed dynamic pages,
// unchanged constant writes, contiguous float constant runs, wrap-split stencil tile bits,
// bulk register writes, draw state memo) and verifies Lote 6 SDK patches (0133-0142).

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <rex/bit.h>

#include "check.h"

namespace {

std::string ReadPatch(const char* name) {
  return check::ReadText(std::filesystem::path(CRACKDOWN_PATCH_DIR) / name);
}

std::string ReadSdkFile(const char* rel_path) {
  return check::ReadText(std::filesystem::path(CRACKDOWN_SDK_SRC_DIR) / rel_path);
}

bool Has(const std::string& text, const char* needle) {
  return text.find(needle) != std::string::npos;
}

// ---------------------------------------------------------------------------
// 1. Production inline rex::bit_scan_forward (patches 0097)
// ---------------------------------------------------------------------------
void TestInlineBitScanForward() {
  uint32_t idx = 123;
  CHECK(!rex::bit_scan_forward(uint32_t(0), &idx));
  CHECK(idx == UINT32_MAX);

  idx = 123;
  CHECK(!rex::bit_scan_forward(uint64_t(0), &idx));
  CHECK(idx == UINT32_MAX);

  idx = 123;
  CHECK(!rex::bit_scan_forward(int32_t(0), &idx));
  CHECK(idx == UINT32_MAX);

  for (uint32_t bit = 0; bit < 32; ++bit) {
    CHECK(rex::bit_scan_forward(uint32_t(1) << bit, &idx));
    CHECK(idx == bit);
  }
  for (uint32_t bit = 0; bit < 64; ++bit) {
    CHECK(rex::bit_scan_forward(uint64_t(1) << bit, &idx));
    CHECK(idx == bit);
  }
  CHECK(rex::bit_scan_forward(int32_t(-1), &idx));
  CHECK(idx == 0);
  CHECK(rex::bit_scan_forward(uint64_t(0x8000000000000000ULL), &idx));
  CHECK(idx == 63);
}

// ---------------------------------------------------------------------------
// 2. Unchanged constant writes (StoreSwappedRegisters) & float constant runs
// ---------------------------------------------------------------------------
bool StoreSwappedRegisters(uint32_t* __restrict dest, const uint32_t* __restrict src, uint32_t count) {
  uint32_t difference = 0;
  for (uint32_t i = 0; i < count; ++i) {
    uint32_t value = std::byteswap(src[i]);
    difference |= dest[i] ^ value;
    dest[i] = value;
  }
  return difference != 0;
}

uint8_t* CopyUsedFloatConstantsRuns(uint8_t* dest, const uint32_t* first_register, const uint64_t* bitmap) {
  for (uint32_t i = 0; i < 4; ++i) {
    uint64_t bits = bitmap[i];
    while (bits) {
      uint32_t first = uint32_t(std::countr_zero(bits));
      uint32_t run = uint32_t(std::countr_one(bits >> first));
      std::memcpy(dest, first_register + (i << 8) + (first << 2), run * 4 * sizeof(float));
      dest += run * 4 * sizeof(float);
      bits = first + run >= 64 ? 0 : bits & (~uint64_t(0) << (first + run));
    }
  }
  return dest;
}

uint8_t* CopyUsedFloatConstantsScalar(uint8_t* dest, const uint32_t* first_register, const uint64_t* bitmap) {
  for (uint32_t i = 0; i < 4; ++i) {
    uint64_t entry = bitmap[i];
    uint32_t idx = 0;
    while (rex::bit_scan_forward(entry, &idx)) {
      entry &= ~(1ull << idx);
      std::memcpy(dest, first_register + (i << 8) + (idx << 2), 4 * sizeof(float));
      dest += 4 * sizeof(float);
    }
  }
  return dest;
}

void TestConstantUploadsAndRuns() {
  std::array<uint32_t, 64> reg_file{};
  std::array<uint32_t, 64> guest_be{};
  for (uint32_t i = 0; i < 64; ++i) {
    guest_be[i] = std::byteswap(0x10000000u + i * 7u);
  }
  // Initial write must report changed.
  CHECK(StoreSwappedRegisters(reg_file.data(), guest_be.data(), 64));
  // Identical rewrite must report unchanged.
  CHECK(!StoreSwappedRegisters(reg_file.data(), guest_be.data(), 64));
  // Single dword partial update at end must report changed.
  guest_be[63] = std::byteswap(0xDEADBEEFu);
  CHECK(StoreSwappedRegisters(reg_file.data(), guest_be.data(), 64));
  CHECK(reg_file[63] == 0xDEADBEEFu);
  // Subsequent rewrite with new value is unchanged again.
  CHECK(!StoreSwappedRegisters(reg_file.data(), guest_be.data(), 64));

  // Verify CopyUsedFloatConstantsRuns matches scalar bit-scan across edge bitmaps.
  std::vector<uint32_t> regs(256 * 4);
  for (size_t i = 0; i < regs.size(); ++i) {
    regs[i] = uint32_t(0xA5000000u + i);
  }
  const std::array<std::array<uint64_t, 4>, 6> bitmaps = {{
      {0, 0, 0, 0},
      {UINT64_MAX, UINT64_MAX, UINT64_MAX, UINT64_MAX},
      {1ull, 1ull << 63, 0x0000FFFF0000FFFFull, 0xAAAAAAAAAAAAAAAAull},
      {0xFF000000000000FFull, 0x000000FFFFFF0000ull, 0x8000000000000001ull, 0x0F0F0F0F0F0F0F0Full},
      {0x00000000FFFFFFFFull, 0, 0, 0xFFFFFFFF00000000ull},
      {0x00000000000000FFull, 0x0000000000000000ull, 0x0000000000000000ull, 0x0000000000000000ull},
  }};
  std::vector<uint8_t> out_runs(256 * 16);
  std::vector<uint8_t> out_scalar(256 * 16);
  for (const auto& bm : bitmaps) {
    std::fill(out_runs.begin(), out_runs.end(), uint8_t(0xCC));
    std::fill(out_scalar.begin(), out_scalar.end(), uint8_t(0xCC));
    uint8_t* end_runs = CopyUsedFloatConstantsRuns(out_runs.data(), regs.data(), bm.data());
    uint8_t* end_scalar = CopyUsedFloatConstantsScalar(out_scalar.data(), regs.data(), bm.data());
    CHECK(end_runs - out_runs.data() == end_scalar - out_scalar.data());
    CHECK(std::memcmp(out_runs.data(), out_scalar.data(), out_runs.size()) == 0);
  }

  // Headless microbenchmark: contiguous run copy vs scalar 16-byte copy.
  const std::array<uint64_t, 4> typical_bm = {0x00000000FFFFFFFFull, 0x0000FFFF0000FFFFull, 0, 0};
  constexpr int kIters = 200000;
  auto t0 = std::chrono::steady_clock::now();
  uint64_t sink_scalar = 0;
  for (int i = 0; i < kIters; ++i) {
    uint8_t* end = CopyUsedFloatConstantsScalar(out_scalar.data(), regs.data(), typical_bm.data());
    sink_scalar += uint64_t(end - out_scalar.data()) + out_scalar[i & 255];
  }
  auto t1 = std::chrono::steady_clock::now();
  uint64_t sink_runs = 0;
  for (int i = 0; i < kIters; ++i) {
    uint8_t* end = CopyUsedFloatConstantsRuns(out_runs.data(), regs.data(), typical_bm.data());
    sink_runs += uint64_t(end - out_runs.data()) + out_runs[i & 255];
  }
  auto t2 = std::chrono::steady_clock::now();
  CHECK(sink_scalar == sink_runs);
  const double scalar_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
  const double runs_ms = std::chrono::duration<double, std::milli>(t2 - t1).count();
  std::printf("  [algo-bench] CopyUsedFloatConstants (standalone, 200k draws, 64 consts): scalar=%.2f ms, runs=%.2f ms\n",
              scalar_ms, runs_ms);
}

// ---------------------------------------------------------------------------
// 3. Index buffer view memoization (patches 0133 & 0141)
// ---------------------------------------------------------------------------
struct IndexView {
  uint64_t location = 0;
  uint32_t size_bytes = 0;
  uint32_t format = 0;  // 16 or 32
  bool operator==(const IndexView& o) const {
    return location == o.location && size_bytes == o.size_bytes && format == o.format;
  }
};

struct IndexBindResult {
  IndexView view;
  uint32_t start_index = 0;
  bool recorded_bind = false;
};

class IndexBufferMemoModel {
 public:
  static constexpr uint64_t kSharedGpuAddr = 0x100000000ULL;
  static constexpr uint32_t kSharedSize = 512u * 1024u * 1024u;

  void BeginSubmission() { current_ = {}; }

  IndexBindResult BindGuestDma(uint32_t guest_base, uint32_t index_count, uint32_t format_bits,
                               bool memexport_used, uint64_t scratch_addr = 0) {
    IndexView v{};
    v.format = format_bits;
    v.size_bytes = index_count * (format_bits == 16 ? 2u : 4u);
    uint32_t start_index = 0;
    if (memexport_used) {
      v.location = scratch_addr;
    } else {
      uint32_t log2 = format_bits == 16 ? 1u : 2u;
      if (guest_base & ((1u << log2) - 1u)) {
        v.location = kSharedGpuAddr + guest_base;
      } else {
        v.location = kSharedGpuAddr;
        v.size_bytes = kSharedSize;
        start_index = guest_base >> log2;
      }
    }
    bool recorded = !(v == current_);
    if (recorded) {
      current_ = v;
      ++binds_;
    }
    return {v, start_index, recorded};
  }

  IndexBindResult BindConverted(uint64_t converted_addr, uint32_t index_count, uint32_t format_bits) {
    IndexView v{converted_addr, index_count * (format_bits == 16 ? 2u : 4u), format_bits};
    bool recorded = !(v == current_);
    if (recorded) {
      current_ = v;
      ++binds_;
    }
    return {v, 0, recorded};
  }

  uint32_t binds() const { return binds_; }

 private:
  IndexView current_{};
  uint32_t binds_ = 0;
};

void TestIndexBufferViewMemo() {
  IndexBufferMemoModel memo;
  memo.BeginSubmission();

  // First aligned 16-bit DMA draw binds whole shared memory buffer.
  auto r1 = memo.BindGuestDma(0x2000, 120, 16, false);
  CHECK(r1.recorded_bind);
  CHECK(r1.view.location == IndexBufferMemoModel::kSharedGpuAddr);
  CHECK(r1.view.size_bytes == IndexBufferMemoModel::kSharedSize);
  CHECK(r1.start_index == 0x1000);

  // Second aligned 16-bit DMA draw at different guest address reuses binding!
  auto r2 = memo.BindGuestDma(0x8042, 300, 16, false);
  CHECK(!r2.recorded_bind);
  CHECK(r2.start_index == 0x4021);

  // Format change (16 -> 32) triggers a new bind.
  auto r3 = memo.BindGuestDma(0x4000, 64, 32, false);
  CHECK(r3.recorded_bind);
  CHECK(r3.start_index == 0x1000);

  // Another aligned 32-bit draw reuses it.
  auto r4 = memo.BindGuestDma(0x4100, 96, 32, false);
  CHECK(!r4.recorded_bind);
  CHECK(r4.start_index == 0x1040);

  // Unaligned 32-bit base keeps its own view and start_index = 0.
  auto r5 = memo.BindGuestDma(0x4102, 32, 32, false);
  CHECK(r5.recorded_bind);
  CHECK(r5.view.location == IndexBufferMemoModel::kSharedGpuAddr + 0x4102);
  CHECK(r5.view.size_bytes == 128);
  CHECK(r5.start_index == 0);

  // Memexport scratch buffer keeps its own view.
  auto r6 = memo.BindGuestDma(0x2000, 64, 16, true, 0x200000000ULL);
  CHECK(r6.recorded_bind);
  CHECK(r6.view.location == 0x200000000ULL);
  CHECK(r6.start_index == 0);

  // Converted index buffer keeps its own view, and identical repeat reuses it.
  auto r7 = memo.BindConverted(0x300000000ULL, 180, 16);
  CHECK(r7.recorded_bind);
  auto r8 = memo.BindConverted(0x300000000ULL, 180, 16);
  CHECK(!r8.recorded_bind);

  // BeginSubmission resets memoized view so next draw re-binds.
  memo.BeginSubmission();
  auto r9 = memo.BindConverted(0x300000000ULL, 180, 16);
  CHECK(r9.recorded_bind);

  // Measure binds saved across 1000 aligned 16-bit indexed draws in one submission.
  IndexBufferMemoModel bench;
  bench.BeginSubmission();
  for (uint32_t i = 0; i < 1000; ++i) {
    bench.BindGuestDma(0x10000 + i * 64, 32, 16, false);
  }
  CHECK(bench.binds() == 1);
  std::printf("  [model-sim] IndexBufferViewMemo (state-machine model, 1000 aligned DMA draws): %u bind(s) vs 1000 unmemoized (99.9%% saved)\n",
              bench.binds());
}

// ---------------------------------------------------------------------------
// 4. Streamed dynamic pages state machine (patches 0135/0136/0138)
// ---------------------------------------------------------------------------
class StreamedPagesModel {
 public:
  static constexpr uint32_t kPageSize = 4096;
  static constexpr uint32_t kNumPages = 128;
  static constexpr uint32_t kResetFrames = 600;
  static constexpr uint8_t kMaxUploadsPerFrame = 64;

  StreamedPagesModel() : guest_mem_(kNumPages * kPageSize, 0) {}

  uint8_t* PagePtr(uint32_t page) { return guest_mem_.data() + size_t(page) * kPageSize; }

  void OnFault(uint32_t page) {
    valid_[page] = false;
    if (active_) {
      faulted_[page] = true;
    }
  }

  void OnGuestFrameEnd(bool enabled) {
    if (!enabled && !active_) return;
    uploads_this_frame_.fill(0);
    if (!enabled || ++frames_ >= kResetFrames) {
      frames_ = 0;
      streamed_.fill(false);
      blocked_.fill(false);
      shadows_.clear();
    }
    if (enabled) {
      for (uint32_t p = 0; p < kNumPages; ++p) {
        if (faulted_[p] && faulted_prev_[p] && !blocked_[p]) {
          streamed_[p] = true;
        }
      }
    }
    faulted_prev_ = enabled ? faulted_ : std::array<bool, kNumPages>{};
    faulted_.fill(false);
    active_ = enabled;
  }

  // Returns true if an upload occurred.
  bool RequestRange(uint32_t page, uint32_t offset, uint32_t len, bool allow_streamed,
                    bool skip_unchanged) {
    if (valid_[page]) return false;
    bool use_streamed = allow_streamed && active_ && streamed_[page];
    if (use_streamed && skip_unchanged) {
      auto it = shadows_.find(page);
      if (it != shadows_.end() &&
          std::memcmp(PagePtr(page) + offset, it->second.get() + offset, len) == 0) {
        ++skipped_unchanged_;
        return false;
      }
    }
    // Simulate MakeRangeValid + CopyPagesForUpload.
    if (use_streamed) {
      if (uploads_this_frame_[page] >= kMaxUploadsPerFrame) {
        streamed_[page] = false;
        blocked_[page] = true;
        valid_[page] = true;
        ++protects_;
        shadows_.erase(page);
      } else {
        ++uploads_this_frame_[page];
        if (skip_unchanged) {
          auto& s = shadows_[page];
          if (!s) s = std::make_unique<uint8_t[]>(kPageSize);
          std::memcpy(s.get(), PagePtr(page), kPageSize);
        }
      }
    } else {
      valid_[page] = true;
      ++protects_;
      shadows_.erase(page);
    }
    ++uploads_;
    return true;
  }

  void MarkGpuWritten(uint32_t page) {
    shadows_.erase(page);
    valid_[page] = true;
  }

  bool is_streamed(uint32_t p) const { return streamed_[p]; }
  bool is_blocked(uint32_t p) const { return blocked_[p]; }
  bool is_valid(uint32_t p) const { return valid_[p]; }
  uint32_t uploads() const { return uploads_; }
  uint32_t protects() const { return protects_; }
  uint32_t skipped_unchanged() const { return skipped_unchanged_; }

 private:
  std::vector<uint8_t> guest_mem_;
  std::array<bool, kNumPages> valid_{};
  std::array<bool, kNumPages> streamed_{};
  std::array<bool, kNumPages> blocked_{};
  std::array<bool, kNumPages> faulted_{};
  std::array<bool, kNumPages> faulted_prev_{};
  std::array<uint8_t, kNumPages> uploads_this_frame_{};
  std::unordered_map<uint32_t, std::unique_ptr<uint8_t[]>> shadows_;
  uint32_t frames_ = 0;
  bool active_ = false;
  uint32_t uploads_ = 0;
  uint32_t protects_ = 0;
  uint32_t skipped_unchanged_ = 0;
};

void TestStreamedDynamicPages() {
  StreamedPagesModel m;
  // Disabled by default: faults do not promote pages to streamed.
  m.OnGuestFrameEnd(false);
  m.OnFault(5);
  m.OnGuestFrameEnd(false);
  m.OnFault(5);
  m.OnGuestFrameEnd(false);
  CHECK(!m.is_streamed(5));

  // Enable opt-in streaming: requires 2 consecutive frames of faults.
  m.OnGuestFrameEnd(true);
  m.OnFault(5);
  m.OnGuestFrameEnd(true);
  CHECK(!m.is_streamed(5));
  m.OnFault(5);
  m.OnGuestFrameEnd(true);
  CHECK(m.is_streamed(5));

  // First allow_streamed request uploads without write-protecting or marking valid.
  uint32_t protects_before = m.protects();
  m.PagePtr(5)[0] = 0x42;
  CHECK(m.RequestRange(5, 0, 64, true, true));
  CHECK(!m.is_valid(5));
  CHECK(m.protects() == protects_before);

  // Second request with identical bytes in [0, 64) skips upload even if byte 100 changed!
  m.PagePtr(5)[100] = 0x99;
  CHECK(!m.RequestRange(5, 0, 64, true, true));
  CHECK(m.skipped_unchanged() == 1);

  // Request covering byte 100 detects change and uploads.
  CHECK(m.RequestRange(5, 64, 64, true, true));

  // GPU write erases shadow so next CPU draw does not falsely skip.
  m.MarkGpuWritten(5);
  m.OnFault(5);
  CHECK(m.RequestRange(5, 0, 64, true, true));

  // Non-streamed request (texture/resolve/memexport) always marks valid & protects.
  CHECK(m.RequestRange(5, 0, 64, false, true));
  CHECK(m.is_valid(5));
  CHECK(m.protects() == protects_before + 1);

  // Demotion valve: >64 streamed uploads in one fresh frame blocks page back to watched.
  m.OnGuestFrameEnd(true);
  m.OnFault(5);
  for (uint32_t i = 0; i < StreamedPagesModel::kMaxUploadsPerFrame; ++i) {
    m.PagePtr(5)[0] = uint8_t(i + 1);
    CHECK(m.RequestRange(5, 0, 16, true, true));
    CHECK(m.is_streamed(5));
  }
  m.PagePtr(5)[0] = 0xFE;
  CHECK(m.RequestRange(5, 0, 16, true, true));
  CHECK(!m.is_streamed(5));
  CHECK(m.is_blocked(5));
  CHECK(m.is_valid(5));

  // Periodic reset after 600 frames clears streamed & blocked sets.
  for (uint32_t f = 0; f < StreamedPagesModel::kResetFrames; ++f) {
    m.OnGuestFrameEnd(true);
  }
  CHECK(!m.is_blocked(5));
  CHECK(!m.is_streamed(5));
}

// ---------------------------------------------------------------------------
// 5. Wrap-split stencil tile bits equivalence (patch 0101)
// ---------------------------------------------------------------------------
void TestStencilTileWrapRuns() {
  constexpr uint32_t kEdramTileCount = 2048;
  std::array<uint8_t, kEdramTileCount> tiles_a{};
  std::array<uint8_t, kEdramTileCount> tiles_b{};
  for (uint32_t i = 0; i < kEdramTileCount; ++i) {
    uint8_t v = uint8_t((i * 37u) & 0xFFu);
    tiles_a[i] = v;
    tiles_b[i] = v;
  }

  auto get_scalar = [&](uint32_t start, uint32_t len) {
    uint32_t bits = 0;
    for (uint32_t i = 0; i < len; ++i) bits |= tiles_a[(start + i) & (kEdramTileCount - 1)];
    return bits;
  };
  auto get_runs = [&](uint32_t start, uint32_t len) {
    start &= kEdramTileCount - 1;
    len = std::min(len, kEdramTileCount);
    uint32_t first_run = std::min(len, kEdramTileCount - start);
    uint8_t bits = 0;
    for (uint32_t i = 0; i < first_run; ++i) bits |= tiles_b[start + i];
    for (uint32_t i = 0; i < len - first_run; ++i) bits |= tiles_b[i];
    return uint32_t(bits);
  };
  auto add_scalar = [&](uint32_t start, uint32_t len, uint32_t bits) {
    for (uint32_t i = 0; i < len; ++i) tiles_a[(start + i) & (kEdramTileCount - 1)] |= uint8_t(bits);
  };
  auto add_runs = [&](uint32_t start, uint32_t len, uint32_t bits) {
    start &= kEdramTileCount - 1;
    len = std::min(len, kEdramTileCount);
    uint32_t first_run = std::min(len, kEdramTileCount - start);
    for (uint32_t i = 0; i < first_run; ++i) tiles_b[start + i] |= uint8_t(bits);
    for (uint32_t i = 0; i < len - first_run; ++i) tiles_b[i] |= uint8_t(bits);
  };

  const std::array<std::pair<uint32_t, uint32_t>, 6> cases = {{
      {0, 0},
      {10, 64},
      {2040, 20},    // wraps across 2048
      {2047, 1},
      {1500, 2048},  // full EDRAM
      {3000, 100},   // start >= 2048
  }};
  for (auto [start, len] : cases) {
    CHECK(get_scalar(start, len) == get_runs(start, len));
    add_scalar(start, len, 0x5Au);
    add_runs(start, len, 0x5Au);
    CHECK(tiles_a == tiles_b);
  }
}

// ---------------------------------------------------------------------------
// 6. Lote 6 SDK patch contracts, patched source verification & defaults
// ---------------------------------------------------------------------------
// A backend IssueDraw with the shared gather: no remembered residency, vertex ranges may be streamed, memexport
// ranges may not, and a refused request fails the draw instead of drawing from unbacked memory.
void CheckGatheredVertexResidency(const std::string& command_processor) {
  CHECK(Has(command_processor, "constexpr u64 kNoVertexBuffersInSync[2] = {};"));
  CHECK(Has(command_processor, "constant_map_vertex.vertex_fetch_bitmap, kNoVertexBuffersInSync,"));
  CHECK(Has(command_processor, "GetXenosSettings().allow_invalid_fetch_constants.Get(),"));
  CHECK(Has(command_processor, "shared_memory_->RequestRanges(draw_request_ranges_.data(), vertex_range_count, true)"));
  CHECK(Has(command_processor, "draw_request_ranges_.size() - vertex_range_count)) {"));
  CHECK(!Has(command_processor, "vertex_buffers_in_sync_"));
  CHECK(!Has(command_processor, "InvalidateVertexBufferResidency"));
  CHECK(!Has(command_processor, "InvalidateAllVertexBufferResidency"));
}

void TestLote6PatchesAndDefaults() {
  // Verify all 10 new Lote 6 patches exist and have expected contents.
  const std::string p133 = ReadPatch("0133-d3d12-index-buffer-view-memo.windows.patch");
  const std::string p134 = ReadPatch("0134-d3d12-per-draw-vertex-buffer-residency.windows.patch");
  const std::string p135 = ReadPatch("0135-gpu-streamed-dynamic-pages.patch");
  const std::string p136 = ReadPatch("0136-d3d12-streamed-dynamic-pages.windows.patch");
  const std::string p137 = ReadPatch("0137-vulkan-per-draw-vertex-buffer-residency.patch");
  const std::string p138 = ReadPatch("0138-vulkan-streamed-dynamic-pages.patch");
  const std::string p139 = ReadPatch("0139-vulkan-unchanged-constant-writes.patch");
  const std::string p140 = ReadPatch("0140-vulkan-float-constant-runs.patch");
  const std::string p141 = ReadPatch("0141-vulkan-index-buffer-binding-memo.patch");
  const std::string p142 = ReadPatch("0142-gpu-plugin-thinlto.linux.patch");

  CHECK(Has(p133, "current_index_buffer_view_") && Has(p133, "start_index = guest_index_base >> index_size_log2"));
  // IssueDraw gathers through GatherVertexFetchRanges and 0134/0137 hand it an empty cross-draw bitmap, so residency
  // is never remembered between draws.
  CHECK(Has(p134, "constexpr u64 kNoVertexBuffersInSync[2] = {};") &&
        Has(p137, "constexpr u64 kNoVertexBuffersInSync[2] = {};"));
  CHECK(Has(p134, "-  InvalidateAllVertexBufferResidency();") && Has(p137, "-  InvalidateAllVertexBufferResidency();"));
  for (const std::string* patch : {&p134, &p137}) {
    CHECK(Has(*patch, "-    InvalidateVertexBufferResidency(") && Has(*patch, "-    InvalidateVertexBufferResidencyRange("));
    CHECK(Has(*patch, "-  vertex_buffers_in_sync_[0] |= vfetch_gathered[0];") &&
          Has(*patch, "-  vertex_buffers_in_sync_[1] |= vfetch_gathered[1];"));
    CHECK(!Has(*patch, "+  vertex_buffers_in_sync_") && !Has(*patch, "+    vertex_buffers_in_sync_"));
  }
  CHECK(Has(p135, "REX_SETTING(bool, gpu_stream_dynamic_pages, false,") &&
        Has(p135, "REX_SETTING(bool, gpu_stream_skip_unchanged, true,"));
  CHECK(Has(p136, "CopyPagesForUpload") && Has(p136, "OnGuestFrameEnd("));
  CHECK(Has(p138, "CopyPagesForUpload") && Has(p138, "OnGuestFrameEnd("));
  CHECK(Has(p139, "gpu_skip_unchanged_constant_writes") && Has(p139, "StoreSwappedRegisters"));
  CHECK(Has(p140, "CopyUsedFloatConstants"));
  CHECK(Has(p141, "current_index_buffer_") && Has(p141, "first_index"));
  CHECK(Has(p142, "-flto=thin"));

  // The pinned patched Windows SDK source keeps the Lote 6 state and the earlier defaults.
  const std::string xenos_settings = ReadSdkFile("src/gpu/xenos/xenos_settings.h");

#if defined(_WIN32)  // The D3D12 backend patches are .windows.patch files; the Linux tree keeps the stock backend.
  const std::string d3d12_cp = ReadSdkFile("src/gpu/xenos/d3d12/command_processor.cpp");
  const std::string d3d12_settings = ReadSdkFile("src/gpu/xenos/host/d3d12/d3d12_settings.h");
  CHECK(Has(d3d12_cp, "current_index_buffer_view_ = index_buffer_view;"));
  CheckGatheredVertexResidency(d3d12_cp);
#endif
  CheckGatheredVertexResidency(ReadSdkFile("src/gpu/xenos/vulkan/command_processor.cpp"));
  CHECK(Has(xenos_settings, "REX_SETTING(bool, gpu_skip_unchanged_constant_writes, true,"));
#if defined(_WIN32)
  CHECK(Has(d3d12_settings, "REX_SETTING(bool, async_submission, true,"));
#endif
  CHECK(Has(xenos_settings, "REX_SETTING(bool, gpu_stream_dynamic_pages, false,"));
  CHECK(Has(xenos_settings, "REX_SETTING(bool, gpu_stream_skip_unchanged, true,"));
  CHECK(Has(xenos_settings, "REX_SETTING(bool, clear_memory_page_state, false,"));
  CHECK(Has(xenos_settings, "REX_SETTING(bool, gpu_draw_state_memo, true,"));
  CHECK(Has(xenos_settings, "REX_SETTING(bool, execute_unclipped_draw_vs_on_cpu, true,"));

  // Both guests come from the same patched codegen tool, which the stamp's first line names.
  const std::string base_stamp =
      check::ReadText(std::filesystem::path(CRACKDOWN_GENERATED_DIR) / "codegen-inputs.stamp");
  const std::string tu6_stamp =
      check::ReadText(std::filesystem::path(CRACKDOWN_GENERATED_DIR) / "codegen-inputs-tu6.stamp");
  const std::string base_tool = base_stamp.substr(0, base_stamp.find('\n'));
  CHECK(Has(base_tool, " patched-"));
  CHECK(tu6_stamp.substr(0, tu6_stamp.find('\n')) == base_tool);
}

}  // namespace

int main() {
  TestInlineBitScanForward();
  TestConstantUploadsAndRuns();
  TestIndexBufferViewMemo();
  TestStreamedDynamicPages();
  TestStencilTileWrapRuns();
  TestLote6PatchesAndDefaults();
  return check::Finish("lote6_gpu_performance_tests");
}

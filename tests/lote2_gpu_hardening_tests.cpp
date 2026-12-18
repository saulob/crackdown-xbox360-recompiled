#include <atomic>
#include <barrier>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include <gpu/xenos/device_loss.h>
#if __has_include(<gpu/xenos/draw_range_gather.h>)
#include <gpu/xenos/draw_range_gather.h>
#define CRACKDOWN_HAS_FETCH_GATHER 1
#endif

#include "check.h"

namespace {

using namespace rex::gpu;

std::string ReadPatch(const char* prefix) {
  for (const auto& entry : std::filesystem::directory_iterator(CRACKDOWN_PATCH_DIR)) {
    const std::string name = entry.path().filename().string();
    if (name.rfind(prefix, 0) == 0) return check::ReadText(entry.path());
  }
  return {};
}

bool Has(const std::string& text, const char* needle) {
  return text.find(needle) != std::string::npos;
}

void TestD3D12ErrorClassification() {
  CHECK(ClassifyD3D12Error(GpuFaultOperation::kQueueSubmit, gpu_codes::kHrOk, gpu_codes::kHrOk) ==
        GpuErrorSeverity::kOk);
  CHECK(ClassifyD3D12Error(GpuFaultOperation::kSwapchainPresent,
                           gpu_codes::kDxgiErrorWasStillDrawing,
                           gpu_codes::kHrOk) == GpuErrorSeverity::kRecoverable);
  CHECK(ClassifyD3D12Error(GpuFaultOperation::kResourceCreate, gpu_codes::kHrOutOfMemory,
                           gpu_codes::kHrOk) == GpuErrorSeverity::kOutOfDeviceMemory);
  CHECK(ClassifyD3D12Error(GpuFaultOperation::kCommandListClose, gpu_codes::kHrInvalidArg,
                           gpu_codes::kHrOk) == GpuErrorSeverity::kRecoverable);

  // Fatal device removal codes regardless of operation.
  CHECK(ClassifyD3D12Error(GpuFaultOperation::kSwapchainPresent,
                           gpu_codes::kDxgiErrorDeviceRemoved,
                           gpu_codes::kHrOk) == GpuErrorSeverity::kFatalDeviceLost);
  CHECK(ClassifyD3D12Error(GpuFaultOperation::kFenceWait, gpu_codes::kDxgiErrorDeviceHung,
                           gpu_codes::kHrOk) == GpuErrorSeverity::kFatalDeviceLost);
  CHECK(ClassifyD3D12Error(GpuFaultOperation::kSwapchainPresent, gpu_codes::kDxgiErrorDeviceReset,
                           gpu_codes::kHrOk) == GpuErrorSeverity::kFatalDeviceLost);
  CHECK(ClassifyD3D12Error(GpuFaultOperation::kCommandListClose,
                           gpu_codes::kDxgiErrorDriverInternalError,
                           gpu_codes::kHrOk) == GpuErrorSeverity::kFatalDeviceLost);

  // Any operation where GetDeviceRemovedReason() itself failed is fatal.
  CHECK(ClassifyD3D12Error(GpuFaultOperation::kCommandListClose, gpu_codes::kHrInvalidArg,
                           gpu_codes::kDxgiErrorDeviceHung) == GpuErrorSeverity::kFatalDeviceLost);
  CHECK(ClassifyD3D12Error(GpuFaultOperation::kFenceSignal, gpu_codes::kDxgiErrorInvalidCall,
                           gpu_codes::kHrOk) == GpuErrorSeverity::kFatalDeviceLost);
}

void TestVulkanErrorClassification() {
  CHECK(ClassifyVulkanError(GpuFaultOperation::kQueueSubmit, gpu_codes::kVkSuccess) ==
        GpuErrorSeverity::kOk);
  CHECK(ClassifyVulkanError(GpuFaultOperation::kSwapchainPresent, gpu_codes::kVkSuboptimalKhr) ==
        GpuErrorSeverity::kOk);
  CHECK(ClassifyVulkanError(GpuFaultOperation::kFenceWait, gpu_codes::kVkTimeout) ==
        GpuErrorSeverity::kOk);
  CHECK(ClassifyVulkanError(GpuFaultOperation::kSwapchainPresent,
                            gpu_codes::kVkErrorOutOfDateKhr) == GpuErrorSeverity::kRecoverable);
  CHECK(ClassifyVulkanError(GpuFaultOperation::kResourceCreate,
                            gpu_codes::kVkErrorOutOfDeviceMemory) ==
        GpuErrorSeverity::kOutOfDeviceMemory);
  CHECK(ClassifyVulkanError(GpuFaultOperation::kResourceCreate,
                            gpu_codes::kVkErrorOutOfHostMemory) ==
        GpuErrorSeverity::kOutOfHostMemory);
  CHECK(ClassifyVulkanError(GpuFaultOperation::kQueueSubmit, gpu_codes::kVkErrorDeviceLost) ==
        GpuErrorSeverity::kFatalDeviceLost);
}

void TestFirstFaultOwnershipAndDuplicateSuppression() {
  GpuDeviceLossMonitor monitor;
  CHECK(!monitor.IsLost());
  CHECK(monitor.phase() == GpuDeviceLossPhase::kHealthy);

  int diag_calls = 0;
  int shutdown_calls = 0;
  const bool first = monitor.ReportFatal(
      GpuBackend::kD3D12, GpuFaultOperation::kCommandListClose, "EndSubmission/Close",
      gpu_codes::kDxgiErrorDeviceHung, gpu_codes::kDxgiErrorDeviceHung,
      [&](const GpuFaultRecord& rec) {
        ++diag_calls;
        CHECK(rec.backend == GpuBackend::kD3D12);
        CHECK(rec.operation == GpuFaultOperation::kCommandListClose);
        CHECK(rec.error_code == gpu_codes::kDxgiErrorDeviceHung);
      },
      [&](const GpuFaultRecord&) { ++shutdown_calls; });

  CHECK(first);
  CHECK(monitor.IsLost());
  CHECK(monitor.phase() == GpuDeviceLossPhase::kShutdownRequested);
  CHECK(monitor.HasRecord());
  CHECK(diag_calls == 1);
  CHECK(shutdown_calls == 1);
  CHECK(monitor.diagnostic_attempts() == 1);
  CHECK(monitor.secondary_suppressed() == 0);
  CHECK(std::string(monitor.record().summary).find("D3D12 device lost in CommandListClose") !=
        std::string::npos);

  // Subsequent reports from the same or other operations must be suppressed and keep the first
  // root cause intact.
  const bool second = monitor.ReportFatal(
      GpuBackend::kD3D12, GpuFaultOperation::kFenceSignal, "EndSubmission/Signal",
      gpu_codes::kDxgiErrorDeviceRemoved, gpu_codes::kDxgiErrorDeviceRemoved,
      [&](const GpuFaultRecord&) { ++diag_calls; },
      [&](const GpuFaultRecord&) { ++shutdown_calls; });
  CHECK(!second);
  CHECK(diag_calls == 1);
  CHECK(shutdown_calls == 1);
  CHECK(monitor.secondary_suppressed() == 1);
  CHECK(monitor.record().operation == GpuFaultOperation::kCommandListClose);
}

void TestConcurrentFaultDetection() {
  GpuDeviceLossMonitor monitor;
  constexpr int kThreads = 16;
  std::barrier start_gate(kThreads);
  std::atomic<int> winners{0};
  std::atomic<int> diag_calls{0};
  std::atomic<int> shutdown_calls{0};

  std::vector<std::thread> workers;
  workers.reserve(kThreads);
  for (int i = 0; i < kThreads; ++i) {
    workers.emplace_back([&, i]() {
      start_gate.arrive_and_wait();
      const bool won = monitor.ReportFatal(
          GpuBackend::kVulkan, GpuFaultOperation::kQueueSubmit,
          i % 2 == 0 ? "QueueSubmit" : "FenceWait", gpu_codes::kVkErrorDeviceLost,
          gpu_codes::kVkErrorDeviceLost,
          [&](const GpuFaultRecord&) { diag_calls.fetch_add(1, std::memory_order_relaxed); },
          [&](const GpuFaultRecord&) { shutdown_calls.fetch_add(1, std::memory_order_relaxed); });
      if (won) {
        winners.fetch_add(1, std::memory_order_relaxed);
      }
    });
  }
  for (auto& t : workers) t.join();

  CHECK(winners.load() == 1);
  CHECK(diag_calls.load() == 1);
  CHECK(shutdown_calls.load() == 1);
  CHECK(monitor.diagnostic_attempts() == 1);
  CHECK(monitor.secondary_suppressed() == static_cast<uint32_t>(kThreads - 1));
  CHECK(monitor.IsLost());
}

void TestDiagnosticRecursionAndFailureSafety() {
  // Diagnostic callback triggering a nested fault and throwing an exception must not recurse or
  // prevent shutdown notification.
  GpuDeviceLossMonitor monitor;
  int nested_wins = 0;
  int shutdown_calls = 0;
  const bool won = monitor.ReportFatal(
      GpuBackend::kVulkan, GpuFaultOperation::kQueueSubmit, "vkQueueSubmit",
      gpu_codes::kVkErrorDeviceLost, gpu_codes::kVkErrorDeviceLost,
      [&](const GpuFaultRecord&) {
        if (monitor.ReportFatal(
                GpuBackend::kVulkan, GpuFaultOperation::kOther, "nested_diag",
                gpu_codes::kVkErrorDeviceLost, gpu_codes::kVkErrorDeviceLost,
                [](const GpuFaultRecord&) {}, [](const GpuFaultRecord&) {})) {
          ++nested_wins;
        }
        throw std::runtime_error("simulated diagnostic extension failure");
      },
      [&](const GpuFaultRecord&) { ++shutdown_calls; });

  CHECK(won);
  CHECK(nested_wins == 0);
  CHECK(shutdown_calls == 1);
  CHECK(monitor.phase() == GpuDeviceLossPhase::kShutdownRequested);
  CHECK(monitor.secondary_suppressed() == 1);
}

void TestDeterministicFaultInjectionAndSubmissionBlocking() {
  GpuDeviceLossMonitor monitor;
  monitor.ArmSimulatedFault(GpuFaultOperation::kCommandListClose, 3);

  // Unrelated operation never triggers.
  CHECK(!monitor.ShouldInjectFault(GpuFaultOperation::kQueueSubmit));
  CHECK(!monitor.ShouldInjectFault(GpuFaultOperation::kCommandListClose));
  CHECK(!monitor.ShouldInjectFault(GpuFaultOperation::kCommandListClose));
  CHECK(monitor.ShouldInjectFault(GpuFaultOperation::kCommandListClose));
  // Fires only once.
  CHECK(!monitor.ShouldInjectFault(GpuFaultOperation::kCommandListClose));

  // Verify submission gate blocks once terminal failure is recorded.
  int executed_submissions = 0;
  auto submit_if_healthy = [&]() -> bool {
    if (monitor.IsLost()) return false;
    ++executed_submissions;
    return true;
  };
  CHECK(submit_if_healthy());
  monitor.ReportFatal(GpuBackend::kD3D12, GpuFaultOperation::kCommandListClose, "injected",
                      gpu_codes::kDxgiErrorDeviceRemoved, gpu_codes::kDxgiErrorDeviceRemoved,
                      [](const GpuFaultRecord&) {}, [](const GpuFaultRecord&) {}, true);
  CHECK(monitor.record().simulated);
  CHECK(!submit_if_healthy());
  CHECK(executed_submissions == 1);
}

void TestVulkanVramFallbackPolicy() {
  // Types: 0 (host), 1 (device_local preferred), 2 (device_local secondary), 3 (host), 4 (disallowed).
  const uint32_t allowed = (1u << 0) | (1u << 1) | (1u << 2) | (1u << 3);
  const uint32_t device_local = (1u << 1) | (1u << 2);
  const auto order = BuildMemoryTypeFallbackOrder(allowed, 1, device_local, 5);
  CHECK(order.size() == 4);
  CHECK(order[0] == 1);
  CHECK(order[1] == 2);
  CHECK(order[2] == 0);
  CHECK(order[3] == 3);

  // OODM on device-local types falls back cleanly to host type 0 on attempt 3.
  std::vector<uint32_t> tried;
  const auto res_fallback = AllocateMemoryWithFallback(order, [&](uint32_t t) -> int32_t {
    tried.push_back(t);
    return (t == 1 || t == 2) ? gpu_codes::kVkErrorOutOfDeviceMemory : gpu_codes::kVkSuccess;
  });
  CHECK(res_fallback.vk_result == gpu_codes::kVkSuccess);
  CHECK(res_fallback.chosen_type == 0);
  CHECK(res_fallback.attempts == 3);
  CHECK(res_fallback.used_fallback);
  CHECK(tried.size() == 3);

  // Out-of-host-memory stops immediately without retrying remaining types.
  tried.clear();
  const auto res_oohm = AllocateMemoryWithFallback(order, [&](uint32_t t) -> int32_t {
    tried.push_back(t);
    return gpu_codes::kVkErrorOutOfHostMemory;
  });
  CHECK(res_oohm.vk_result == gpu_codes::kVkErrorOutOfHostMemory);
  CHECK(res_oohm.attempts == 1);
  CHECK(!res_oohm.used_fallback);
  CHECK(tried.size() == 1);

  // Device lost stops immediately without retrying.
  tried.clear();
  const auto res_lost = AllocateMemoryWithFallback(order, [&](uint32_t t) -> int32_t {
    tried.push_back(t);
    return gpu_codes::kVkErrorDeviceLost;
  });
  CHECK(res_lost.vk_result == gpu_codes::kVkErrorDeviceLost);
  CHECK(res_lost.attempts == 1);
  CHECK(tried.size() == 1);

  // All types exhausted terminates after trying each candidate exactly once.
  tried.clear();
  const auto res_all_oom = AllocateMemoryWithFallback(order, [&](uint32_t t) -> int32_t {
    tried.push_back(t);
    return gpu_codes::kVkErrorOutOfDeviceMemory;
  });
  CHECK(res_all_oom.vk_result == gpu_codes::kVkErrorOutOfDeviceMemory);
  CHECK(res_all_oom.attempts == 4);
  CHECK(tried.size() == 4);

  // Empty candidate list fails cleanly with zero attempts.
  const auto empty_order = BuildMemoryTypeFallbackOrder(0, 0, 0, 4);
  CHECK(empty_order.empty());
  const auto res_empty =
      AllocateMemoryWithFallback(empty_order, [](uint32_t) -> int32_t { return 0; });
  CHECK(res_empty.vk_result == gpu_codes::kVkErrorOutOfDeviceMemory);
  CHECK(res_empty.attempts == 0);
}

#ifdef CRACKDOWN_HAS_FETCH_GATHER
rex::xenos::VertexFetch MakeFetch(rex::xenos::FetchConstantType type, uint32_t address, uint32_t size_words) {
  rex::xenos::VertexFetch fetch{};
  fetch.type = type;
  fetch.address = address;
  fetch.size = size_words;
  return fetch;
}

struct GatherRun {
  VertexFetchGatherResult result;
  std::vector<std::pair<uint32_t, uint32_t>> ranges;
  uint64_t gathered[2] = {};
};

GatherRun GatherOne(rex::xenos::VertexFetch fetch, bool allow_invalid) {
  const uint32_t bitmap[3] = {1u << 3, 0, 0};
  const uint64_t in_sync[2] = {};
  GatherRun run;
  run.result = GatherVertexFetchRanges(
      bitmap, in_sync, allow_invalid, [&](uint32_t) { return fetch; }, run.ranges, run.gathered);
  return run;
}

// The absent stream of an admitted invalid constant keeps a 4 KiB backing, and nothing else gets one.
void TestVertexFetchBackingFallback() {
  using rex::xenos::FetchConstantType;
  const GatherRun absent = GatherOne(MakeFetch(FetchConstantType::kInvalidVertex, 0, 0), true);
  CHECK(absent.result.error == VertexFetchGatherError::kNone);
  CHECK(absent.ranges.size() == 1 && absent.ranges[0] == std::make_pair(0u, 4096u));
  CHECK(absent.gathered[0] == (1ull << 3));

  const GatherRun absent_offset = GatherOne(MakeFetch(FetchConstantType::kInvalidVertex, 0x100, 0), true);
  CHECK(absent_offset.ranges.size() == 1 && absent_offset.ranges[0] == std::make_pair(0x400u, 4096u));

  const GatherRun sized = GatherOne(MakeFetch(FetchConstantType::kInvalidVertex, 0x100, 16), true);
  CHECK(sized.ranges.size() == 1 && sized.ranges[0] == std::make_pair(0x400u, 64u));

  const GatherRun empty_valid = GatherOne(MakeFetch(FetchConstantType::kVertex, 0x100, 0), true);
  CHECK(empty_valid.result.error == VertexFetchGatherError::kNone);
  CHECK(empty_valid.ranges.size() == 1 && empty_valid.ranges[0] == std::make_pair(0x400u, 0u));

  const GatherRun largest = GatherOne(MakeFetch(FetchConstantType::kVertex, 0x3FFFFFFF, 0xFFFFFF), true);
  CHECK(largest.ranges.size() == 1 && largest.ranges[0].second == 0xFFFFFFu * 4u);

  const GatherRun refused = GatherOne(MakeFetch(FetchConstantType::kInvalidVertex, 0, 0), false);
  CHECK(refused.result.error == VertexFetchGatherError::kInvalidType && refused.result.index == 3);
  CHECK(refused.ranges.empty() && refused.gathered[0] == 0);

  const GatherRun texture = GatherOne(MakeFetch(FetchConstantType::kTexture, 0x100, 16), true);
  CHECK(texture.result.error == VertexFetchGatherError::kNotVertex);
  CHECK(texture.ranges.empty() && texture.gathered[0] == 0);
}
#endif

void TestLote2PatchStackAndAbiGuards() {
  const std::string p113 = ReadPatch("0113-");
  const std::string p114_d3d12 =
      check::ReadText(std::filesystem::path(CRACKDOWN_SDK_SRC_DIR) / "src/gpu/xenos/d3d12/pipeline_cache.cpp");
  const std::string p114_vulkan =
      check::ReadText(std::filesystem::path(CRACKDOWN_SDK_SRC_DIR) / "src/gpu/xenos/vulkan/pipeline_cache.cpp");
  const std::string p115 = ReadPatch("0115-");
  const std::string p116 = ReadPatch("0116-");
  const std::string p117 = ReadPatch("0117-");
  const std::string p118 = ReadPatch("0118-");

  CHECK(!p113.empty() && !p114_d3d12.empty() && !p114_vulkan.empty() && !p115.empty() && !p116.empty() && !p117.empty() &&
        !p118.empty());

  // 0113: idempotent CommandProcessor::Shutdown and GraphicsSystem diagnostic preservation,
  // without altering GraphicsSystem header layout (ABI preservation).
  CHECK(Has(p113, "if (write_ptr_index_event_)"));
  CHECK(Has(p113, "worker_thread_ = ScopeGuard();"));
  CHECK(Has(p113, "monitor.record().summary"));
  CHECK(!Has(p113, "include/rex/gpu/graphics_system.h"));

  // 0114 is upstream in v0.12: both pipeline caches keep the pending-flush condition.
  CHECK(Has(p114_d3d12, "if (!shader && !write_pipeline && !flush_shaders && !flush_pipelines)"));
  CHECK(Has(p114_vulkan, "if (!shader && !write_pipeline && !flush_shaders && !flush_pipelines)"));

  // 0115: D3D12 DRED cvar, Close/Reset/Signal HRESULT checks, bounded fence wait, UINT64_MAX
  // check, safe async submission shutdown, presenter DEVICE_HUNG/DRIVER_INTERNAL_ERROR.
  CHECK(Has(p115, "REX_SETTING(bool, crash_tracking, true"));
  CHECK(Has(p115, "if (completed_value == UINT64_MAX)"));
  CHECK(Has(p115, "WaitForSingleObject(fence_completion_event_, 100)"));
  CHECK(Has(p115, "GpuFaultOperation::kCommandListClose"));
  CHECK(Has(p115, "GpuFaultOperation::kCommandAllocatorReset"));
  CHECK(Has(p115, "GpuFaultOperation::kFenceSignal"));
  CHECK(Has(p115, "DXGI_ERROR_DEVICE_HUNG"));
  CHECK(Has(p115, "DXGI_ERROR_DRIVER_INTERNAL_ERROR"));

  // 0116: D3D12 empty invalid vertex fetch backing, 3D-as-2D scaled wrapper.
  // The vertex fetch ranges are gathered in one shared helper, so 0118 carries the backing for both backends.
  CHECK(Has(p118, "draw_range_gather.h"));
  CHECK(!Has(p116, "vfetch_request_size"));
  CHECK(Has(p118, "if (!size && fetch.type == xenos::FetchConstantType::kInvalidVertex) {"));
  CHECK(Has(p118, "size = 4096 >> 2;"));
  const std::filesystem::path xenos_dir = std::filesystem::path(CRACKDOWN_SDK_SRC_DIR) / "src/gpu/xenos";
  const std::string gather = check::ReadText(xenos_dir / "draw_range_gather.h");
  CHECK(Has(gather, "if (!size && fetch.type == xenos::FetchConstantType::kInvalidVertex) {"));
  CHECK(Has(gather, "size = 4096 >> 2;"));
  CHECK(Has(check::ReadText(xenos_dir / "vulkan/command_processor.cpp"), "GatherVertexFetchRanges("));
#if defined(_WIN32)
  CHECK(Has(check::ReadText(xenos_dir / "d3d12/command_processor.cpp"), "GatherVertexFetchRanges("));
#endif
  CHECK(Has(p116, "D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION"));
  // The size-0 fetch clamp is upstream: both translators zero every word outside the fetch buffer.
  const std::filesystem::path shader_dir = std::filesystem::path(CRACKDOWN_SDK_SRC_DIR) / "src/gpu/xenos/pipeline/shader";
  CHECK(Has(check::ReadText(shader_dir / "dxbc_translator_fetch.cpp"),
            "a_.OpAnd(dxbc::Dest::R(system_temp_result_, needed_words), result_src, bounds_src);"));
  CHECK(Has(check::ReadText(shader_dir / "spirv_translator_fetch.cpp"),
            "builder_->createTriOp(spv::OpSelect, type_uint, word_in_buffer, word, const_uint_0_);"));

  // 0117: Vulkan VK_EXT_device_fault without altering VulkanDevice struct layout (ABI),
  // null-device fallback, bounded VRAM fallback, bounded submission tracker wait.
  CHECK(!Has(p117, "ui/vulkan/device.h"));
  CHECK(Has(p117, "EXT_device_fault"));
  CHECK(Has(p117, "BuildMemoryTypeFallbackOrder"));
  CHECK(Has(p117, "AllocateMemoryWithFallback"));
  CHECK(Has(p117, "kWaitSliceNs"));

  // 0118: Vulkan atomic device_lost_, dynamic vkGetDeviceFaultInfoEXT, bounded fence waits,
  // empty invalid vertex fetch backing, 3D-as-2D scaled wrapper.
  CHECK(Has(p118, "vkGetDeviceFaultInfoEXT"));
  CHECK(Has(p118, "std::atomic<bool> device_lost_{false};"));
  CHECK(Has(p118, "maxImageDimension2D"));

  // Patch numbers are unique, and every Lote 1 and Lote 2 number is either a candidate or decided in the ledger.
  const std::string ledger = check::ReadText(std::filesystem::path(CRACKDOWN_REPO_ROOT) / "docs/rexglue-v0.12-migration-ledger.md");
  std::set<std::string> numbers;
  for (const auto& entry : std::filesystem::directory_iterator(CRACKDOWN_PATCH_DIR)) {
    const std::string name = entry.path().filename().string();
    if (name.size() < 5 || name.substr(name.size() - 6) != ".patch") continue;
    const std::string num = name.substr(0, 4);
    CHECK(numbers.insert(num).second);
  }
  for (const char* lote1 : {"0105", "0106", "0107", "0108", "0109", "0110", "0111", "0112"}) {
    CHECK(numbers.count(lote1) == 1 || Has(ledger, (std::string("`") + lote1 + "-").c_str()));
  }
  for (const char* lote2 : {"0113", "0114", "0115", "0116", "0117", "0118"}) {
    CHECK(numbers.count(lote2) == 1 || Has(ledger, (std::string("`") + lote2 + "-").c_str()));
  }

  // tools/rexruntime-patch.ps1 refuses a stock runtime and a stock GPU library.
  const std::filesystem::path patch_script =
      std::filesystem::path(CRACKDOWN_PATCH_DIR) / "../../tools/rexruntime-patch.ps1";
  const std::string script_text = check::ReadText(patch_script);
  CHECK(Has(script_text, "if (-not $stock -and $isStock -and $file.IsRuntime)"));
}

}  // namespace

int main() {
  TestD3D12ErrorClassification();
  TestVulkanErrorClassification();
  TestFirstFaultOwnershipAndDuplicateSuppression();
  TestConcurrentFaultDetection();
  TestDiagnosticRecursionAndFailureSafety();
  TestDeterministicFaultInjectionAndSubmissionBlocking();
  TestVulkanVramFallbackPolicy();
#ifdef CRACKDOWN_HAS_FETCH_GATHER
  TestVertexFetchBackingFallback();
#endif
  TestLote2PatchStackAndAbiGuards();
  return check::Finish("lote2_gpu_hardening_tests");
}

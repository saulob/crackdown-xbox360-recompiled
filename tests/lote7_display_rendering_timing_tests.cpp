#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "aspect_ratio.h"
#include "character_step_fixes.h"
#include "check.h"
#include "frame_timing.h"
#include "guest_layout.h"
#include "internal_render_scale.h"
#include "presentation_setting.h"
#include "vehicle_action_step.h"
#include "visibility_grid_guard.h"
#include "window_placement.h"

using namespace crackdown;

namespace {

constexpr int64_t kSecondNs = 1'000'000'000;
constexpr double kPi = 3.14159265358979323846;

void TestFramePacingAcrossRates() {
  // 15, 30, 45 FPS below 60 FPS via CompensatedStepClock
  constexpr double k60Step = 1.0 / 60.0;
  for (const double fps : {15.0, 30.0, 45.0, 60.0}) {
    CompensatedStepClock clock;
    const double interval = 1.0 / fps;
    double sim = 0.0;
    const int frames = int(fps) * 4;
    for (int i = 0; i < frames; ++i) {
      sim += clock.Take(interval, k60Step).seconds;
    }
    if (fps >= 20.0) {
      CHECK(std::fabs(sim - interval * frames) <= 0.5 * k60Step + 1e-9);
    } else {
      // 15 FPS (66.7 ms) exceeds 3x 1/60s cap (50 ms), so each frame clamps cleanly with zero debt.
      CHECK(std::fabs(sim - frames * (kMaxCompensatedSteps * k60Step)) < 1e-9);
      CHECK(clock.owed() == 0.0);
    }
  }

  // High refresh rates: 90, 120, 144, 165, 240 FPS with overshoot and no deadline drift.
  for (const int rate : {90, 120, 144, 165, 240}) {
    FramePacer pacer;
    int64_t now = 10 * kSecondNs;
    const int64_t start = now;
    FramePacer::Frame frame = pacer.Next(rate, now);
    CHECK(frame.release_ns == now);
    double sim = 0.0;
    for (int i = 1; i <= rate * 5; ++i) {
      now += 1'500'000;
      frame = pacer.Next(rate, now);
      CHECK(frame.release_ns >= now);
      CHECK(std::fabs(frame.step.seconds - 1.0 / rate) < 1e-12);
      sim += frame.step.seconds;
      now = frame.release_ns + 75'000;
    }
    CHECK(frame.release_ns == start + 5 * kSecondNs);
    CHECK(std::fabs(sim - 5.0) < 1e-9);
  }
}

void TestClockDiscontinuityAndStallRecovery() {
  FramePacer pacer;
  int64_t now = 20 * kSecondNs;
  pacer.Next(144, now);
  const int64_t period = kSecondNs / 144;
  // Backward clock jump must restart immediately without sleeping for the jump duration.
  const int64_t jumped_back = now - 5 * kSecondNs;
  const FramePacer::Frame recovered = pacer.Next(144, jumped_back);
  CHECK(recovered.release_ns == jumped_back);
  CHECK(std::fabs(recovered.step.seconds - 1.0 / 144.0) < 1e-12);
  const FramePacer::Frame next = pacer.Next(144, jumped_back + 500'000);
  CHECK(next.release_ns == jumped_back + period);

  // 10 s stall must bound step to <= 1/30 s and leave no permanent catch-up burst.
  const FramePacer::Frame post_stall = pacer.Next(144, jumped_back + 10 * kSecondNs);
  CHECK(post_stall.step.seconds <= kMaxMeasuredFrameSeconds);
  double post_sim = 0.0;
  int64_t t = post_stall.release_ns;
  for (int i = 0; i < 144; ++i) {
    const FramePacer::Frame f = pacer.Next(144, t + 1'000'000);
    t = f.release_ns;
    post_sim += f.step.seconds;
  }
  CHECK(post_sim > 0.95 && post_sim < 1.0 + kMaxMeasuredFrameSeconds);
}

void TestWaitUntilDeadlineAndShutdownInterrupt() {
  // Normal wait: sleeps in bounded slices <= kMaxWaitSliceNs, then yields to exact deadline.
  int64_t clock_ns = 1'000'000'000;
  const int64_t deadline_ns = clock_ns + 40'000'000;  // 40 ms
  int sleep_calls = 0;
  int yield_calls = 0;
  int64_t max_sleep = 0;
  WaitUntilDeadline(
      deadline_ns, [&] { return clock_ns; },
      [&](int64_t ns) {
        ++sleep_calls;
        max_sleep = std::max(max_sleep, ns);
        clock_ns += ns;
      },
      [&] {
        ++yield_calls;
        clock_ns += 100'000;
      },
      [] { return false; });
  CHECK(sleep_calls >= 3);
  CHECK(max_sleep <= kMaxWaitSliceNs);
  CHECK(yield_calls >= 1 && yield_calls <= 10);
  CHECK(clock_ns >= deadline_ns);

  // Shutdown interruption: stops after the first bounded slice.
  int64_t stop_clock = 0;
  int stop_sleeps = 0;
  bool stopping = false;
  WaitUntilDeadline(
      100'000'000, [&] { return stop_clock; },
      [&](int64_t ns) {
        ++stop_sleeps;
        stop_clock += ns;
        stopping = true;
      },
      [&] { stop_clock += 100'000; }, [&] { return stopping; });
  CHECK(stop_sleeps == 1);
  CHECK(stop_clock == kMaxWaitSliceNs);

  // Already-passed deadline: zero sleeps and zero yields.
  int past_sleeps = 0, past_yields = 0;
  WaitUntilDeadline(
      100, [] { return int64_t(200); }, [&](int64_t) { ++past_sleeps; }, [&] { ++past_yields; },
      [] { return false; });
  CHECK(past_sleeps == 0 && past_yields == 0);
}

void TestSimulationStepAndCharacterVehicleTiming() {
  // TakeFrameMs never returns 0 at 240 FPS and preserves total ms over 1 second.
  double frac_ms = 0.0;
  uint64_t total_ms = 0;
  for (int i = 0; i < 240; ++i) {
    frac_ms += 1000.0 / 240.0;
    const uint32_t ms = TakeFrameMs(frac_ms);
    CHECK(ms >= 1);
    total_ms += ms;
  }
  CHECK(total_ms >= 999 && total_ms <= 1001);

  // Character step fixes preserve 1.0 identity at 30 FPS and scale cleanly at 120 FPS.
  CHECK(std::fabs(ScaleLedgeSnapDown(0.8f, 1.0) - 0.8f) < 1e-6f);
  CHECK(ScaleLedgeSnapDown(0.8f, 0.25) < 0.8f);
  CHECK(ScaleTickWindow(15, 1.0) == 15);
  CHECK(ScaleTickWindow(15, 0.5) == 30);

  // Vehicle action clock runs once per 1/30 s at 120 FPS.
  VehicleActionClock vehicle_clock;
  int ran = 0;
  for (int i = 0; i < 120; ++i) {
    if (vehicle_clock.Step(0x82001000u, 1.0f / 120.0f) > 0.0f) {
      ++ran;
    }
  }
  CHECK(ran >= 29 && ran <= 31);
}

void TestPresentationAndVulkanVsyncPolicy() {
  const auto win_keys = VsyncOffSettingsForPlatform(true);
  CHECK(win_keys.size() == 1);
  CHECK(win_keys[0] == "d3d12_allow_variable_refresh_rate_and_tearing");

  const auto linux_keys = VsyncOffSettingsForPlatform(false);
  CHECK(linux_keys.size() == 3);
  CHECK(linux_keys[0] == "vulkan_allow_present_mode_immediate");
  CHECK(linux_keys[1] == "vulkan_allow_present_mode_mailbox");
  CHECK(linux_keys[2] == "vulkan_allow_present_mode_fifo_relaxed");

  // VSync On (all three disallowed) forces FIFO even if device supports all modes.
  CHECK(SelectVulkanPresentMode(false, false, false, true, true, true) == VulkanPresentMode::kFifo);
  // VSync Off prefers Immediate -> Mailbox -> FifoRelaxed -> Fifo.
  CHECK(SelectVulkanPresentMode(true, true, true, true, true, true) == VulkanPresentMode::kImmediate);
  CHECK(SelectVulkanPresentMode(true, true, true, false, true, true) == VulkanPresentMode::kMailbox);
  CHECK(SelectVulkanPresentMode(true, true, true, false, false, true) == VulkanPresentMode::kFifoRelaxed);
  CHECK(SelectVulkanPresentMode(true, true, true, false, false, false) == VulkanPresentMode::kFifo);
}

void TestProjectionHorPlusAndAspectFit() {
  // Zero / invalid protection.
  CHECK(!AspectFromDimensions(0, 720));
  CHECK(!AspectFromDimensions(1280, 0));
  CHECK(!AspectFromDimensions(-1920, 1080));
  CHECK(!HorizontalFovFromVertical(0.0, 16.0 / 9.0));
  CHECK(!HorizontalFovFromVertical(kPi, 16.0 / 9.0));
  CHECK(!HorizontalFovFromVertical(1.0, 0.0));

  // Representative monitor dimensions and Hor+ monotonic expansion.
  const double vfov = 60.0 * kPi / 180.0;
  const std::array<std::pair<int, int>, 6> modes = {{{1024, 768},
                                                     {1920, 1200},
                                                     {1920, 1080},
                                                     {2560, 1080},
                                                     {3440, 1440},
                                                     {5120, 1440}}};
  double prev_hfov = 0.0;
  for (const auto& [w, h] : modes) {
    const auto aspect = AspectFromDimensions(w, h);
    CHECK(aspect.has_value());
    const auto hfov = HorizontalFovFromVertical(vfov, *aspect);
    CHECK(hfov.has_value());
    CHECK(*hfov > prev_hfov);
    prev_hfov = *hfov;
  }

  // CameraConstructed guest-memory layout check for Base & TU6 (BE float write).
  for (const auto build : {content::GuestBuild::kBase, content::GuestBuild::kTitleUpdate6}) {
    const GuestLayout& layout = LayoutFor(build);
    CHECK(layout.camera_aspect >= 0x82000000u && layout.camera_aspect < 0x84000000u);
    std::array<uint8_t, 4> guest_slot{};
    const auto override_21x9 = CameraAspectOverride(AspectRatio::k21x9);
    CHECK(override_21x9.has_value());
    const uint32_t bits = std::byteswap(std::bit_cast<uint32_t>(float(*override_21x9)));
    std::memcpy(guest_slot.data(), &bits, sizeof(bits));
    uint32_t read_back = 0;
    std::memcpy(&read_back, guest_slot.data(), sizeof(read_back));
    const float stored = std::bit_cast<float>(std::byteswap(read_back));
    CHECK(std::fabs(stored - float(1680.0 / 720.0)) < 1e-6f);
  }

  // AspectFit: 16:9 video in 21:9 (pillarboxed), 21:9 in 16:9 (letterboxed), odd dimensions, 16:9 identity.
  const FitRect pill = AspectFit(3440.0f, 1440.0f, 1280.0f, 720.0f);
  CHECK(std::fabs(pill.height - 1440.0f) < 1e-3f);
  CHECK(std::fabs(pill.width - 2560.0f) < 1e-3f);
  CHECK(std::fabs(pill.x - 440.0f) < 1e-3f && std::fabs(pill.y) < 1e-3f);

  const FitRect letter = AspectFit(1920.0f, 1080.0f, 2560.0f, 1080.0f);
  CHECK(std::fabs(letter.width - 1920.0f) < 1e-3f);
  CHECK(std::fabs(letter.height - 810.0f) < 1e-3f);
  CHECK(std::fabs(letter.y - 135.0f) < 1e-3f && std::fabs(letter.x) < 1e-3f);

  const FitRect odd = AspectFit(2561.0f, 1081.0f, 1280.0f, 720.0f);
  CHECK(odd.x >= 0.0f && odd.y >= 0.0f && odd.x + odd.width <= 2561.001f && odd.y + odd.height <= 1081.001f);
  CHECK(std::fabs((odd.width / odd.height) - (16.0f / 9.0f)) < 1e-4f);

  const FitRect zero = AspectFit(0.0f, 1080.0f, 1280.0f, 720.0f);
  CHECK(zero.width == 0.0f && zero.height == 0.0f);
}

void TestHighResolutionScalingAndEdramBounds() {
  // Verify mip-first vs scale-first formula from patch 0145 at 1x..4x.
  auto scaled_extent = [](uint32_t base, uint32_t scale, uint32_t level) {
    const uint32_t mip_first = std::max(base >> level, uint32_t(1)) * scale;
    const uint32_t scale_first = std::max((base * scale) >> level, uint32_t(1));
    return std::max(mip_first, scale_first);
  };
  // 1280x720 at 4x, mip 6: (720>>6)*4 = 44 vs (720*4)>>6 = 45 -> must choose 45.
  CHECK(scaled_extent(720, 4, 6) == 45);
  // 1280x720 at 4x, mip 10: (720>>10)*4 = 4 vs (720*4)>>10 = 2 -> must choose 4.
  CHECK(scaled_extent(720, 4, 10) == 4);
  for (uint32_t scale = 1; scale <= 4; ++scale) {
    for (uint32_t level = 0; level <= 11; ++level) {
      const uint32_t ext = scaled_extent(1280, scale, level);
      CHECK(ext >= std::max((1280u * scale) >> level, 1u));
      CHECK(ext >= std::max(1280u >> level, 1u) * scale);
    }
  }

  // Occlusion query normalization at 1x..4x and fractional internal_render_scale quarters.
  auto normalize_occ = [](uint64_t samples, uint64_t qx, uint64_t qy) -> uint64_t {
    if (samples == 0) return 0;
    if ((qx | qy) & 3) {
      const uint64_t s16 = qx * qy;
      return (samples * 16 + (s16 >> 1)) / s16;
    }
    const uint64_t s = (qx >> 2) * (qy >> 2);
    return s <= 1 ? samples : (samples + (s >> 1)) / s;
  };
  CHECK(normalize_occ(1600, 4, 4) == 1600);
  CHECK(normalize_occ(1600, 8, 8) == 400);
  CHECK(normalize_occ(1600, 12, 12) == 178);
  CHECK(normalize_occ(1600, 16, 16) == 100);
  CHECK(normalize_occ(900, 6, 6) == 400);  // 2x @ 75% = 1.5x -> 2.25x area

  // EDRAM tile math (80x16 samples/tile, 2048 tiles physical EDRAM).
  constexpr uint32_t kEdramTileCount = 2048;
  auto tiles_for = [](uint32_t w, uint32_t h) { return ((w + 79) / 80) * ((h + 15) / 16); };
  CHECK(tiles_for(1280, 720) == 720);
  CHECK(tiles_for(1680, 720) == 945);
  CHECK(tiles_for(2560, 720) == 1440);
  CHECK(tiles_for(1280, 720) * 2 <= kEdramTileCount);
  CHECK(tiles_for(1680, 720) * 2 <= kEdramTileCount);
  CHECK(tiles_for(2560, 720) * 2 > kEdramTileCount);  // Untiled exceeds 2048; Crackdown uses predicated tiling.

  // Typed D3D12 buffer view limit (2^27 elements) & 2 GB scratch buffer limit from patch 0144.
  constexpr uint64_t kMaxScratchBytes = uint64_t(1) << 31;
  constexpr uint64_t kMaxTypedTexels = uint64_t(1) << 27;
  const uint64_t four_x_32x9_rgba8 = uint64_t(2560 * 4) * uint64_t(720 * 4) * 4;
  CHECK(four_x_32x9_rgba8 < kMaxScratchBytes);
  CHECK((four_x_32x9_rgba8 >> 2) < kMaxTypedTexels);
}

void TestLote7SdkPatchesPresent() {
  const std::filesystem::path patch_dir(CRACKDOWN_PATCH_DIR);
  const std::array<const char*, 4> required = {
      "0103-d3d12-present-latency-wait.windows.patch",
      "0143-texture-mip-layout.patch",
      "0144-d3d12-scaled-buffer-and-view-size-guards.windows.patch",
      "0145-d3d12-scaled-mip-copy-extent.windows.patch",
  };
  for (const char* name : required) {
    CHECK(std::filesystem::exists(patch_dir / name));
  }
  CHECK(!std::filesystem::exists(patch_dir / "0146-d3d12-fxaa-extreme-pipeline-check.windows.patch"));

  const std::filesystem::path sdk_src(CRACKDOWN_SDK_SRC_DIR);
  if (!std::filesystem::exists(sdk_src / "CMakeLists.txt")) {
    return;
  }
  const auto read_sdk = [&](const char* relative) {
    const std::filesystem::path file = sdk_src / relative;
    CHECK(std::filesystem::exists(file));
    return check::ReadText(file);
  };
  const std::string cp = read_sdk("src/gpu/xenos/d3d12/command_processor.cpp");
  CHECK(cp.find("if (!fxaa_extreme_pipeline_) {") != std::string::npos);
#if defined(_WIN32)  // The D3D12 scaled-extent patches are .windows.patch files; the Linux tree has none of them.
  const std::string tc = read_sdk("src/gpu/xenos/d3d12/texture_cache.cpp");
  CHECK(tc.find("auto ScaledExtent =") != std::string::npos);
  CHECK(tc.find("D3D12_REQ_BUFFER_RESOURCE_TEXEL_COUNT_2_TO_EXP") != std::string::npos);
#endif
  const std::string layout = read_sdk("src/xenos/texture_layout.cpp");
  CHECK(layout.find("bool is_wide = log2_width > std::max(log2_height, static_cast<u32>(1));") != std::string::npos);
  const std::string pres = read_sdk("src/gpu/xenos/host/presenter.cpp");
  CHECK(pres.find("surface_paint_connection_was_optimal_at_successful_paint_") != std::string::npos);
}

}  // namespace

int main() {
  TestFramePacingAcrossRates();
  TestClockDiscontinuityAndStallRecovery();
  TestWaitUntilDeadlineAndShutdownInterrupt();
  TestSimulationStepAndCharacterVehicleTiming();
  TestPresentationAndVulkanVsyncPolicy();
  TestProjectionHorPlusAndAspectFit();
  TestHighResolutionScalingAndEdramBounds();
  TestLote7SdkPatchesPresent();
  return check::Finish("lote7_display_rendering_timing_tests");
}

// Patches 0187 and 0188: the per-frame budget for waiting on pipelines still being created, the stored pipeline
// loader's thread count and the command processor's performance summary, from the production headers.

#include <chrono>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

#include "check.h"
#include "gpu/xenos/performance_summary.h"
#include "gpu/xenos/pipeline_creation.h"

namespace {

using rex::gpu::Bottleneck;
using rex::gpu::PerformanceSummary;
using rex::gpu::PipelineWaitBudget;
using rex::gpu::ResolveUse;
using rex::gpu::SurfaceUse;
using namespace std::chrono_literals;

bool Contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

void TestStorageLoaderThreads() {
  CHECK(rex::gpu::StorageLoaderThreads(32, 8) == 8);
  CHECK(rex::gpu::StorageLoaderThreads(32, 2) == 2);
  // Without a positive limit the loader keeps the upstream count, one per logical processor less one.
  CHECK(rex::gpu::StorageLoaderThreads(32, -1) == 31);
  CHECK(rex::gpu::StorageLoaderThreads(32, 0) == 31);
  CHECK(rex::gpu::StorageLoaderThreads(4, 8) == 3);
  CHECK(rex::gpu::StorageLoaderThreads(1, 4) == 0);
  CHECK(rex::gpu::StorageLoaderThreads(0, 4) == 0);
}

void TestWaitBudget() {
  PipelineWaitBudget budget;
  int calls = 0;
  // Before any frame and with a zero budget nothing waits: the draw is skipped as upstream does.
  CHECK(!budget.Wait([&](PipelineWaitBudget::Clock::time_point) { return ++calls, true; }));
  budget.BeginFrame(0);
  CHECK(!budget.Wait([&](PipelineWaitBudget::Clock::time_point) { return ++calls, true; }));
  CHECK(calls == 0 && budget.totals().budget_skipped == 2 && budget.totals().skipped() == 2);

  budget.BeginFrame(50);
  PipelineWaitBudget::Clock::time_point seen{};
  CHECK(budget.Wait([&](PipelineWaitBudget::Clock::time_point deadline) {
    seen = deadline;
    return true;
  }));
  CHECK(budget.totals().drawn_after_wait == 1);
  CHECK(seen > PipelineWaitBudget::Clock::now() && seen <= PipelineWaitBudget::Clock::now() + 50ms);
  CHECK(budget.left() > 40ms && budget.left() <= 50ms);

  // A pipeline that does not finish in time spends the rest of the frame's budget; later draws skip at once.
  budget.BeginFrame(3);
  CHECK(!budget.Wait([](PipelineWaitBudget::Clock::time_point deadline) {
    std::this_thread::sleep_until(deadline);
    return false;
  }));
  CHECK(budget.left() == PipelineWaitBudget::Clock::duration::zero());
  calls = 0;
  CHECK(!budget.Wait([&](PipelineWaitBudget::Clock::time_point) { return ++calls, true; }));
  CHECK(calls == 0 && budget.totals().skipped() == 4);
  CHECK(budget.totals().timed_out == 1 && budget.totals().budget_skipped == 3);
  CHECK(budget.totals().failed == 0);
  CHECK(budget.totals().waited >= 3ms);

  // Creation that ends without a pipeline before the deadline is a failure, not a timeout.
  budget.BeginFrame(50);
  CHECK(!budget.Wait([](PipelineWaitBudget::Clock::time_point) { return false; }));
  CHECK(budget.totals().failed == 1 && budget.totals().timed_out == 1);
  CHECK(budget.left() > 40ms);

  // The next frame starts a new budget; out of range values are clamped.
  budget.BeginFrame(5000);
  CHECK(budget.left() == std::chrono::milliseconds(1000));
  budget.BeginFrame(-7);
  CHECK(budget.left() == PipelineWaitBudget::Clock::duration::zero());
}

void TestBottleneckRule() {
  CHECK(rex::gpu::ClassifyBottleneck(29, 16.0, 10.0, 0.0, 0.0) == Bottleneck::kUnknown);
  CHECK(rex::gpu::ClassifyBottleneck(60, 16.0, 4.0, 0.0, 0.0) == Bottleneck::kGpu);
  CHECK(rex::gpu::ClassifyBottleneck(60, 16.0, 0.0, 4.0, 0.0) == Bottleneck::kSubmission);
  CHECK(rex::gpu::ClassifyBottleneck(60, 16.0, 0.0, 0.0, 8.0) == Bottleneck::kGuest);
  CHECK(rex::gpu::ClassifyBottleneck(60, 16.0, 5.0, 0.0, 8.0) == Bottleneck::kMixed);
  CHECK(rex::gpu::ClassifyBottleneck(60, 16.0, 1.0, 1.0, 1.0) == Bottleneck::kCommandProcessor);
  CHECK(rex::gpu::ClassifyBottleneck(60, 16.0, 2.0, 0.0, 0.0) == Bottleneck::kUnknown);
  CHECK(std::string(rex::gpu::BottleneckName(Bottleneck::kCommandProcessor)) == "COMMAND PROCESSOR");

  // Log 109 at 60 FPS: guest register waits of 6 to 15 ms per 16.7 ms frame are the frame limit, not the command
  // processor.
  CHECK(rex::gpu::ClassifyBottleneck(600, 16.68, 0.5, 0.3, 0.2, 9.0, 1000.0 / 60.0) == Bottleneck::kFrameLimit);
  CHECK(rex::gpu::ClassifyBottleneck(600, 16.68, 0.5, 0.3, 0.2, 2.0, 1000.0 / 60.0) == Bottleneck::kFrameLimit);
  CHECK(rex::gpu::ClassifyBottleneck(600, 33.4, 0.5, 0.3, 0.2, 9.0, 1000.0 / 60.0) == Bottleneck::kFrameLimit);
  // The same waits off the vertical blank interval, or without one, are the guest.
  CHECK(rex::gpu::ClassifyBottleneck(600, 16.68, 0.5, 0.3, 0.2, 9.0, 0.0) == Bottleneck::kGuest);
  CHECK(rex::gpu::ClassifyBottleneck(600, 22.0, 0.5, 0.3, 0.2, 9.0, 1000.0 / 60.0) == Bottleneck::kGuest);
  // Register waits count against a command processor limit.
  CHECK(rex::gpu::ClassifyBottleneck(600, 22.0, 0.5, 0.3, 0.2, 2.0, 1000.0 / 60.0) == Bottleneck::kUnknown);
  // A saturated command processor at the refresh rate has no waits and stays the command processor.
  CHECK(rex::gpu::ClassifyBottleneck(600, 16.68, 0.5, 0.3, 0.2, 0.3, 1000.0 / 60.0) ==
        Bottleneck::kCommandProcessor);
  // A GPU limit stays a GPU limit at the refresh rate.
  CHECK(rex::gpu::ClassifyBottleneck(600, 16.68, 9.0, 0.3, 0.2, 2.0, 1000.0 / 60.0) == Bottleneck::kGpu);
  CHECK(std::string(rex::gpu::BottleneckName(Bottleneck::kFrameLimit)) == "FRAME LIMIT");
  CHECK(rex::gpu::IsOnFrameLimit(8.4, 1000.0 / 120.0) && !rex::gpu::IsOnFrameLimit(12.0, 1000.0 / 120.0));
}

SurfaceUse Surface(uint32_t color_base, uint32_t depth_base) {
  SurfaceUse surface;
  surface.pitch = 1280;
  surface.color_base = color_base;
  surface.color_format = 6;
  surface.color_targets = color_base == ~0u ? 0 : 1;
  surface.depth_base = depth_base;
  surface.depth_format = 1;
  return surface;
}

void TestSummaryWindow() {
  using Clock = PerformanceSummary::Clock;
  PerformanceSummary summary;
  PerformanceSummary::Backend backend;
  // Totals from before the summary was turned on do not count.
  backend.submissions = 1000;
  backend.gpu_wait = 100s;
  const Clock::time_point start = Clock::time_point{} + 1000s;
  CHECK(!summary.enabled());
  summary.SetEnabled(true, start, backend);
  CHECK(summary.enabled() && !summary.Due(start));

  // 600 frames of 20 ms (one of 60 ms) over twelve seconds: the report comes at the first swap past ten seconds.
  std::vector<std::string> report;
  Clock::time_point now = start;
  int frames = 0;
  while (report.empty() && frames < 1000) {
    for (int i = 0; i < 10; ++i) {
      summary.NoteDraw(Surface(0, 1024));
    }
    summary.NoteDraw(Surface(~0u, 2048));
    if (frames % 2 == 0) {
      ResolveUse resolve;
      resolve.source_pitch = 1280;
      resolve.dest_pitch = 1280;
      resolve.dest_height = 720;
      summary.NoteResolve(resolve);
    }
    summary.AddIdle(1ms);
    now += frames == 100 ? 60ms : 20ms;
    backend.submissions += 2;
    backend.gpu_wait += 6ms;
    report = summary.NoteFrame(now, backend);
    ++frames;
  }
  CHECK(!report.empty());
  CHECK(now - start >= PerformanceSummary::kInterval);
  CHECK(report.size() == 1 + 2 + 1);
  const std::string& line = report.empty() ? std::string() : report[0];
  CHECK(Contains(line, "GPU performance: "));
  CHECK(Contains(line, "per frame 11 draws, 0.5 resolves, 2.0 submissions"));
  // 498 swaps of 6 ms GPU wait over 497 frame intervals (the first swap only starts the clock).
  CHECK(Contains(line, "blocked per frame: GPU 6.01 ms"));
  CHECK(Contains(line, "limited by GPU"));
  CHECK(Contains(line, "60.0 ms max"));
  CHECK(Contains(line, "VRAM 0/0 MiB"));
  CHECK(report.size() > 1 && Contains(report[1], "GPU surface: pitch 1280 1x color@0 fmt 6 x1 depth@1024 fmt 1"));
  CHECK(report.size() > 2 && Contains(report[2], "depth-only"));
  CHECK(report.size() > 3 && Contains(report[3], "GPU resolve: pitch 1280 1x color@0 -> 1280x720"));
  CHECK(summary.FramePercentile(0.5) == 0.0);

  // The next window starts empty.
  CHECK(summary.NoteFrame(now + 20ms, backend).empty());
  summary.SetEnabled(false, now, backend);
  CHECK(!summary.enabled());
}

void TestPercentileAndSlots() {
  using Clock = PerformanceSummary::Clock;
  PerformanceSummary summary;
  PerformanceSummary::Backend backend;
  Clock::time_point now = Clock::time_point{} + 50s;
  summary.SetEnabled(true, now, backend);
  summary.NoteFrame(now, backend);
  for (int i = 0; i < 99; ++i) {
    now += 10ms;
    summary.NoteFrame(now, backend);
  }
  now += 40ms;
  summary.NoteFrame(now, backend);
  CHECK(summary.FramePercentile(0.5) == 10.5);
  CHECK(summary.FramePercentile(0.99) == 10.5);
  // The bucket rounds up, but no percentile passes the slowest frame.
  CHECK(summary.FramePercentile(1.0) == 40.0);

  // More configurations than slots: the busiest stay reported.
  for (uint32_t i = 0; i < 100; ++i) {
    summary.NoteDraw(Surface(i * 16, ~0u));
  }
  for (int i = 0; i < 50; ++i) {
    summary.NoteDraw(Surface(4000, ~0u));
  }
  std::vector<std::string> report;
  while (report.empty()) {
    now += 100ms;
    report = summary.NoteFrame(now, backend);
  }
  CHECK(report.size() == 1 + PerformanceSummary::kReportedSurfaces);
  CHECK(report.size() > 1 && Contains(report[1], "color@4000"));
}

void TestPercentileNotAboveMax() {
  // Log 109 printed p99 18.0 ms with a 17.7 ms maximum.
  using Clock = PerformanceSummary::Clock;
  PerformanceSummary summary;
  PerformanceSummary::Backend backend;
  Clock::time_point now = Clock::time_point{} + 50s;
  summary.SetEnabled(true, now, backend);
  summary.NoteFrame(now, backend);
  std::vector<std::string> report;
  while (report.empty()) {
    now += 17700us;
    report = summary.NoteFrame(now, backend);
  }
  CHECK(!report.empty() && Contains(report[0], "17.7 ms p99, 17.7 ms max"));
}

void TestFirstDrawShare() {
  // The first draw's position is a share of that frame's draws. Log 109 printed 109% and 115% when frames
  // with many draws were measured against the average.
  using Clock = PerformanceSummary::Clock;
  PerformanceSummary summary;
  PerformanceSummary::Backend backend;
  Clock::time_point now = Clock::time_point{} + 50s;
  summary.SetEnabled(true, now, backend);
  summary.NoteFrame(now, backend);
  std::vector<std::string> report;
  for (int frame = 0; report.empty(); ++frame) {
    if (frame % 2 == 0) {
      for (int i = 0; i < 90; ++i) {
        summary.NoteDraw(Surface(0, 1024));
      }
      ResolveUse resolve;
      resolve.source_pitch = 1280;
      summary.NoteResolve(resolve);
      for (int i = 0; i < 10; ++i) {
        summary.NoteDraw(Surface(~0u, 2048));
      }
    } else {
      for (int i = 0; i < 10; ++i) {
        summary.NoteDraw(Surface(0, 1024));
      }
    }
    now += 20ms;
    report = summary.NoteFrame(now, backend);
  }
  CHECK(report.size() == 1 + 2 + 1);
  CHECK(report.size() > 2 && Contains(report[2], "depth-only") &&
        Contains(report[2], "first draw at 90% of the frame"));
  CHECK(report.size() > 1 && Contains(report[1], "first draw at 0% of the frame"));
  CHECK(report.size() > 3 && Contains(report[3], "at 90% of the frame"));
  CHECK(!report.empty() && Contains(report[0], "skipped without budget"));
}

}  // namespace

int main() {
  TestStorageLoaderThreads();
  TestWaitBudget();
  TestBottleneckRule();
  TestSummaryWindow();
  TestPercentileAndSlots();
  TestPercentileNotAboveMax();
  TestFirstDrawShare();
  return check::Finish("gpu_performance_summary_tests");
}

// Headless runtime regression tests for Lote 3 audio, XMA and mixer hardening.
// Runs the SDK kernel APU against a headless audio system (zero audio playback, no window).

#include <atomic>
#include <bit>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

#include <rex/app/app.h>
#include <rex/apu/audio_driver.h>
#include <rex/apu/audio_system.h>
#include <rex/cli.h>
#include <rex/kernel/object/kernel_thread.h>
#include <rex/kernel/object/object_table.h>
#include <rex/kernel/recompiled_module.h>
#include <rex/kernel/thread_registry.h>
#include <rex/kernel/title_runtime.h>
#include <rex/platform/thread.h>
#include <rex/ppc/context.h>
#include <rex/ppc/image.h>
#include <rex/ppc/recompiled_code.h>

#include "gpu/xenos/device_loss.h"
#include "kernel/apu.h"
#include "kernel/title_state.h"
#include "kernel/xma/decoder.h"
#include "setting_access.h"
#include "object_app.h"
#include "title_runtime_support.h"

namespace {

int g_failures = 0;

void Expect(bool cond, const char* expr, int line) {
  if (!cond) {
    std::printf("  FAIL line %d: %s\n", line, expr);
    std::fflush(stdout);
    ++g_failures;
  }
}

#define EXPECT(expr) Expect(static_cast<bool>(expr), #expr, __LINE__)

using rex::kernel::APU;
using rex::kernel::KernelThread;
using rex::kernel::TitleRuntime;
using rex::kernel::X_HANDLE;
using rex::kernel::X_STATUS;
using rex::kernel::XMA_CONTEXT_DATA;
using rex::kernel::XMADecoder;
using rex::kernel::XMARegister;

constexpr uint32_t kCodeBase = 0x82000000;
constexpr uint32_t kCbBlocking = kCodeBase + 0x10;
constexpr uint32_t kCbSelfUnregister = kCodeBase + 0x20;
constexpr uint32_t kCbCounting = kCodeBase + 0x30;
constexpr uint32_t kThreadDummyEntry = kCodeBase + 0x40;

// Headless audio system with the contract of the device system: a stream queues at most max_queued_frames frames, the
// device consumes one queued frame per 256 sample period (an underrun when none is queued) and reports it to the stream.
class HeadlessAudioSystem final : public rex::apu::IAudioSystem {
 public:
  static constexpr auto kPeriod = std::chrono::microseconds(rex::apu::kAudioChannelSamples * 1000000ull /
                                                            rex::apu::kAudioSampleRate);

  HeadlessAudioSystem() : pump_([this](const std::stop_token& stop) {
      auto next = std::chrono::steady_clock::now();
      while (!stop.stop_requested()) {
        {
          std::lock_guard lock(mutex_);
          for (auto& stream : streams_) {
            if (!stream.on_played) {
              continue;
            }
            if (stream.queued > 0) {
              --stream.queued;
            } else {
              underruns.fetch_add(1, std::memory_order_acq_rel);
            }
            stream.on_played();
          }
        }
        next += kPeriod;
        std::this_thread::sleep_until(next);
      }
    }) {}

  ~HeadlessAudioSystem() override {
    pump_.request_stop();
    pump_.join();
  }

  std::atomic<bool> fail_next_create{false};
  std::atomic<int> create_count{0};
  std::atomic<int> destroy_count{0};
  std::atomic<int> submit_count{0};
  std::atomic<int> submit_refused{0};
  std::atomic<uint64_t> underruns{0};

  rex::apu::AudioSettings& GetSettings() override { return settings_; }

  rex::Result<rex::apu::AudioStreamID> OpenStream(rex::MoveOnlyFunction<void()> on_frame_played) override {
    if (fail_next_create.exchange(false, std::memory_order_acq_rel)) {
      return rex::Err<rex::apu::AudioStreamID>(rex::ErrorCategory::kRuntime, "stream refused");
    }
    std::lock_guard lock(mutex_);
    for (size_t i = 0; i < streams_.size(); ++i) {
      if (!streams_[i].on_played) {
        streams_[i].on_played = std::move(on_frame_played);
        streams_[i].queued = 0;
        create_count.fetch_add(1, std::memory_order_acq_rel);
        return rex::apu::AudioStreamID(i + 1);
      }
    }
    return rex::Err<rex::apu::AudioStreamID>(rex::ErrorCategory::kRuntime, "no free stream");
  }

  void CloseStream(rex::apu::AudioStreamID stream) override {
    std::lock_guard lock(mutex_);
    const size_t index = static_cast<size_t>(stream) - 1;
    if (index < streams_.size() && streams_[index].on_played) {
      streams_[index].on_played = nullptr;
      streams_[index].queued = 0;
      destroy_count.fetch_add(1, std::memory_order_acq_rel);
    }
  }

  rex::Result<void> Submit(rex::apu::AudioStreamID stream, rex::apu::AudioFrame) override {
    std::lock_guard lock(mutex_);
    const size_t index = static_cast<size_t>(stream) - 1;
    if (index >= streams_.size() || !streams_[index].on_played) {
      submit_refused.fetch_add(1, std::memory_order_acq_rel);
      return std::unexpected(rex::Error(rex::ErrorCategory::kNotFound, "unknown stream"));
    }
    if (streams_[index].queued >= settings_.max_queued_frames.Get()) {
      submit_refused.fetch_add(1, std::memory_order_acq_rel);
      return std::unexpected(rex::Error(rex::ErrorCategory::kRuntime, "stream queue is full"));
    }
    ++streams_[index].queued;
    submit_count.fetch_add(1, std::memory_order_acq_rel);
    return {};
  }

  uint32_t GetOutputChannels() const override { return rex::apu::kAudioFrameChannels; }

  rex::apu::AudioStats GetStats() const override {
    std::lock_guard lock(mutex_);
    rex::apu::AudioStats stats;
    for (const auto& stream : streams_) {
      if (stream.on_played) {
        ++stats.open_streams;
        stats.queued_frames += stream.queued;
      }
    }
    stats.underruns = underruns.load(std::memory_order_acquire);
    return stats;
  }

  void SetFocused(bool) override {}

 private:
  struct Stream {
    rex::MoveOnlyFunction<void()> on_played;
    uint32_t queued = 0;
  };

  rex::apu::AudioSettings settings_;
  mutable std::mutex mutex_;
  std::array<Stream, rex::apu::IAudioSystem::kMaxStreams> streams_;
  std::jthread pump_;
};

struct CallbackHarness {
  APU* apu = nullptr;
  std::atomic<bool> in_blocking_cb{false};
  std::atomic<bool> release_blocking_cb{false};
  std::atomic<int> blocking_cb_calls{0};
  std::atomic<int> self_unregister_calls{0};
  std::atomic<size_t> self_unregister_index{0};
  std::atomic<int> counting_cb_calls{0};
};

CallbackHarness g_cb;

REX_FUNC(GuestBlockingCallback) {
  g_cb.blocking_cb_calls.fetch_add(1, std::memory_order_acq_rel);
  g_cb.in_blocking_cb.store(true, std::memory_order_release);
  while (!g_cb.release_blocking_cb.load(std::memory_order_acquire)) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  g_cb.in_blocking_cb.store(false, std::memory_order_release);
}

REX_FUNC(GuestSelfUnregisterCallback) {
  g_cb.self_unregister_calls.fetch_add(1, std::memory_order_acq_rel);
  if (g_cb.apu) {
    g_cb.apu->UnregisterClient(g_cb.self_unregister_index.load(std::memory_order_acquire));
  }
}

REX_FUNC(GuestCountingCallback) {
  g_cb.counting_cb_calls.fetch_add(1, std::memory_order_acq_rel);
}

REX_FUNC(GuestDummyThread) {
  std::this_thread::sleep_for(std::chrono::milliseconds(20));
}

const PPCFuncMapping kTestMappings[] = {
    {kCbBlocking, GuestBlockingCallback},
    {kCbSelfUnregister, GuestSelfUnregisterCallback},
    {kCbCounting, GuestCountingCallback},
    {kThreadDummyEntry, GuestDummyThread},
    {0, nullptr},
};

bool WaitUntil(const std::function<bool()>& pred, std::chrono::milliseconds timeout) {
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  while (!pred()) {
    if (std::chrono::steady_clock::now() >= deadline) return false;
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return true;
}

class HostApp final : public rex::test::ObjectApp<rex::app::App> {
 public:
  HostApp() : ObjectApp("crackdown_lote3_audio_runtime_tests") {}
};

rex::ppc::PPCImage MakeImage() {
  rex::ppc::PPCImage image{};
  image.code_base = kCodeBase;
  image.code_size = 0x1000;
  image.image_base = kCodeBase;
  image.image_size = 0x10000;
  image.func_mappings = kTestMappings;
  return image;
}

void TestAudioSystemLifecycleAndUnregister(TitleRuntime& runtime) {
  std::printf("[1] AudioSystem unregister-during-callback, self-unregister, partial fail, shutdown\n");
  HeadlessAudioSystem audio;
  APU apu(runtime, &audio);
  g_cb.apu = &apu;
  EXPECT(apu.Setup());

  // Partial init failure: CreateDriver fails -> returns error, drains semaphore, slot stays free.
  audio.fail_next_create.store(true, std::memory_order_release);
  auto failed = apu.RegisterClient(kCbCounting, 0x1111);
  EXPECT(!failed && rex::kernel::ToXStatus(failed.error()) == rex::kernel::X_STATUS_UNSUCCESSFUL);
  EXPECT(audio.create_count.load() == 0);

  // Register blocking client 0 and verify UnregisterClient waits for active callback before DestroyDriver.
  g_cb.in_blocking_cb.store(false);
  g_cb.release_blocking_cb.store(false);
  g_cb.blocking_cb_calls.store(0);
  auto client0 = apu.RegisterClient(kCbBlocking, 0x2222);
  EXPECT(client0);
  const uint32_t idx0 = client0 ? *client0 : 99;
  EXPECT(idx0 == 0);
  EXPECT(WaitUntil([] { return g_cb.in_blocking_cb.load(std::memory_order_acquire); },
                   std::chrono::milliseconds(2000)));

  std::atomic<bool> unregister_done{false};
  std::thread unreg_thread([&] {
    apu.UnregisterClient(idx0);
    unregister_done.store(true, std::memory_order_release);
  });

  // Unregister must still be waiting while the callback is active, and driver must not be destroyed yet.
  std::this_thread::sleep_for(std::chrono::milliseconds(30));
  EXPECT(!unregister_done.load(std::memory_order_acquire));
  EXPECT(audio.destroy_count.load(std::memory_order_acquire) == 0);

  // Release callback -> UnregisterClient completes and destroys driver cleanly.
  g_cb.release_blocking_cb.store(true, std::memory_order_release);
  unreg_thread.join();
  EXPECT(unregister_done.load(std::memory_order_acquire));
  EXPECT(audio.destroy_count.load(std::memory_order_acquire) == 1);

  // Double unregister and SubmitFrame on unregistered/invalid indices are safe no-ops.
  apu.UnregisterClient(idx0);
  apu.UnregisterClient(99);
  apu.SubmitFrame(idx0, 0);
  apu.SubmitFrame(99, 0);
  EXPECT(audio.destroy_count.load(std::memory_order_acquire) == 1);

  // Self-unregister from inside callback must not deadlock.
  g_cb.self_unregister_calls.store(0);
  auto client_self = apu.RegisterClient(kCbSelfUnregister, 0x3333);
  EXPECT(client_self);
  const uint32_t idx_self = client_self ? *client_self : 99;
  g_cb.self_unregister_index.store(idx_self, std::memory_order_release);
  EXPECT(WaitUntil([&] { return audio.destroy_count.load(std::memory_order_acquire) == 2; },
                   std::chrono::milliseconds(2000)));
  EXPECT(g_cb.self_unregister_calls.load(std::memory_order_acquire) >= 1);

  // Independent clients: destroying client A does not stop client B.
  g_cb.counting_cb_calls.store(0);
  auto client_a = apu.RegisterClient(kCbCounting, 0x4444);
  auto client_b = apu.RegisterClient(kCbCounting, 0x5555);
  EXPECT(client_a);
  EXPECT(client_b);
  apu.UnregisterClient(client_a ? *client_a : 99);
  const int before_b = g_cb.counting_cb_calls.load(std::memory_order_acquire);
  EXPECT(WaitUntil([&] { return g_cb.counting_cb_calls.load(std::memory_order_acquire) > before_b; },
                   std::chrono::milliseconds(2000)));

  // Callbacks are paced at the device period: at least 5.2 ms apart, so one client cannot be called back to back.
  {
    g_cb.counting_cb_calls.store(0);
    const auto window = std::chrono::milliseconds(300);
    const auto start = std::chrono::steady_clock::now();
    const int first = g_cb.counting_cb_calls.load(std::memory_order_acquire);
    std::this_thread::sleep_for(window);
    const int calls = g_cb.counting_cb_calls.load(std::memory_order_acquire) - first;
    const auto elapsed = std::chrono::steady_clock::now() - start;
    const int ceiling = static_cast<int>(elapsed / std::chrono::microseconds(5333 * 39 / 40)) + 2;
    EXPECT(calls > 0);
    EXPECT(calls <= ceiling);
  }
  EXPECT(audio.GetStats().open_streams == 1);

  // The audio system refuses a frame beyond max_queued_frames and a frame for a stream that is not open.
  {
    std::array<float, rex::apu::kAudioFrameSamples> frame{};
    uint32_t live = 0;
    for (uint32_t id = 1; id <= rex::apu::IAudioSystem::kMaxStreams && live == 0; ++id) {
      if (audio.Submit(rex::apu::AudioStreamID(id), frame)) {
        live = id;
      }
    }
    EXPECT(live != 0);
    if (live != 0) {
      const uint32_t limit = audio.GetSettings().max_queued_frames.Get();
      uint32_t accepted = 0;
      uint32_t refused = 0;
      for (uint32_t i = 0; i < limit * 2; ++i) {
        (audio.Submit(rex::apu::AudioStreamID(live), frame) ? accepted : refused)++;
      }
      EXPECT(refused > 0);
      EXPECT(accepted <= limit);
    }
    EXPECT(!audio.Submit(rex::apu::AudioStreamID(0), frame));
  }

  // Pause -> Shutdown must not deadlock, and repeated Shutdown must be idempotent.
  apu.SetPaused(true);
  apu.Shutdown();
  apu.Shutdown();
  EXPECT(audio.destroy_count.load(std::memory_order_acquire) == audio.create_count.load(std::memory_order_acquire));
  g_cb.apu = nullptr;
}

void TestXmaDecoderLifecycleAndGuards(TitleRuntime& runtime) {
  std::printf("[2] XmaDecoder context reuse, stall guard, continuation-pending, invalid input, shutdown\n");
  auto decoder = std::make_unique<XMADecoder>(StateOf(runtime).GetFunctionDispatcher());
  EXPECT(decoder->Setup() == rex::kernel::X_STATUS_SUCCESS);

  auto* mem = StateOf(runtime).GetAddressSpace();
  const uint32_t ctx_ptr = decoder->AllocateContext();
  EXPECT(ctx_ptr != 0);
  auto* ctx_host = mem->TranslateVirtual<uint8_t*>(ctx_ptr);

  // Allocate guest input & output buffers.
  const uint32_t in_buf0 = mem->SystemHeapAlloc(4096, 2048, rex::kernel::kSystemHeapPhysical);
  const uint32_t out_buf = mem->SystemHeapAlloc(8192, 256, rex::kernel::kSystemHeapPhysical);
  EXPECT(in_buf0 != 0 && out_buf != 0);
  const uint32_t in_buf0_phys = mem->GetPhysicalAddress(in_buf0);
  const uint32_t out_buf_phys = mem->GetPhysicalAddress(out_buf);
  std::memset(mem->TranslateVirtual<uint8_t*>(in_buf0), 0, 4096);
  std::memset(mem->TranslateVirtual<uint8_t*>(out_buf), 0, 8192);

  // Case A: Input-starved context -> 0096 stall guard aligns output_buffer_write_offset == read_offset.
  {
    std::memset(ctx_host, 0, sizeof(XMA_CONTEXT_DATA));
    XMA_CONTEXT_DATA d(ctx_host);
    d.input_buffer_0_packet_count = 1;
    d.input_buffer_0_valid = 0;
    d.input_buffer_1_valid = 0;
    d.output_buffer_block_count = 8;
    d.output_buffer_valid = 1;
    d.output_buffer_read_offset = 3;
    d.output_buffer_write_offset = 5;
    d.output_buffer_ptr = out_buf_phys;
    d.Store(ctx_host);

    const uint32_t kick_addr = 0x7FEA0000u + static_cast<uint32_t>(XMARegister::Context0Kick) * 4u;
    decoder->WriteRegister(kick_addr, std::byteswap(1u));
    EXPECT(decoder->BlockOnContext(ctx_ptr, false));

    const XMA_CONTEXT_DATA after(ctx_host);
    EXPECT(after.output_buffer_write_offset == after.output_buffer_read_offset);
    EXPECT(after.output_buffer_valid == 0);
  }

  // Case B: Split frame header at end of buffer 0 with buffer 1 invalid -> 0123 waits (no error_status=4).
  {
    uint8_t* pkt = mem->TranslateVirtual<uint8_t*>(in_buf0);
    std::memset(pkt, 0, 2048);
    // XMA2 packet with 1 frame starting at bit 2048*8 - 8 (last 8 bits < 15-bit header), skip=0.
    const uint32_t first_rel = 2048 * 8 - 8 - 32;
    pkt[0] = static_cast<uint8_t>((1u << 2) | ((first_rel >> 13) & 0x3));
    pkt[1] = static_cast<uint8_t>((first_rel >> 5) & 0xFF);
    pkt[2] = static_cast<uint8_t>(((first_rel & 0x1F) << 3) | 1u);
    pkt[3] = 0;

    std::memset(ctx_host, 0, sizeof(XMA_CONTEXT_DATA));
    XMA_CONTEXT_DATA d(ctx_host);
    d.input_buffer_0_packet_count = 1;
    d.input_buffer_0_valid = 1;
    d.input_buffer_1_valid = 0;
    d.input_buffer_0_ptr = in_buf0_phys;
    d.input_buffer_read_offset = 2048 * 8 - 8;
    d.output_buffer_block_count = 8;
    d.output_buffer_valid = 1;
    d.output_buffer_ptr = out_buf_phys;
    d.subframe_decode_count = 1;
    d.Store(ctx_host);

    const uint32_t kick_addr = 0x7FEA0000u + static_cast<uint32_t>(XMARegister::Context0Kick) * 4u;
    decoder->WriteRegister(kick_addr, std::byteswap(1u));
    EXPECT(decoder->BlockOnContext(ctx_ptr, false));

    const XMA_CONTEXT_DATA after(ctx_host);
    EXPECT(after.error_status == 0);
    EXPECT(after.input_buffer_0_valid == 1);
  }

  // Case C: Release and re-allocate reuses context 0 cleanly with zeroed guest state.
  decoder->ReleaseContext(ctx_ptr);
  const uint32_t reused_ptr = decoder->AllocateContext();
  EXPECT(reused_ptr == ctx_ptr);
  const XMA_CONTEXT_DATA reused(ctx_host);
  EXPECT(reused.input_buffer_0_valid == 0 && reused.output_buffer_valid == 0);
  decoder->ReleaseContext(reused_ptr);

  mem->SystemHeapFree(in_buf0);
  mem->SystemHeapFree(out_buf);

  // Repeated and paused shutdown must complete cleanly.
  decoder->Pause();
  decoder->Shutdown();
  decoder->Shutdown();
}

void TestAudioPriorityAndGpuLossShutdown(TitleRuntime& runtime) {
  std::printf("[3] Guest audio thread priority and shutdown after GPU device loss\n");
  auto dummy = std::make_unique<KernelThread>(runtime, 64 * 1024, 0, kThreadDummyEntry, 0, 0, true, false);
  auto launched = runtime.GetThreadRegistry().Launch(std::move(dummy));
  EXPECT(launched);
  if (launched) {
    {
      auto t = runtime.GetThreadRegistry().FindByHandle(*launched);
      EXPECT(t);
      if (t) {
        t->SetPriority(15);
        EXPECT(t->GetHostPriority() == rex::platform::ThreadPriority::kHighest);
        t->SetPriority(16);
        EXPECT(t->GetHostPriority() == rex::platform::ThreadPriority::kHighest);
        t->SetPriority(0);
        EXPECT(t->GetHostPriority() == rex::platform::ThreadPriority::kNormal);
      }
    }
    runtime.GetThreadRegistry().GetObjectWaiter().WaitGuestObject(*launched, 0, 0, 0, nullptr);
    rex::kernel::CloseOwned(runtime.GetObjectTable(), *launched);
  }

  // Simulated terminal GPU device loss triggers APU::Shutdown cleanly and keeps first fault.
  HeadlessAudioSystem audio;
  APU apu(runtime, &audio);
  EXPECT(apu.Setup());
  auto client = apu.RegisterClient(kCbCounting, 0x7777);
  EXPECT(client);

  rex::gpu::GpuDeviceLossMonitor monitor;
  const bool reported = monitor.ReportFatal(
      rex::gpu::GpuBackend::kD3D12, rex::gpu::GpuFaultOperation::kQueueSubmit,
      "Lote3AudioGpuLoss", rex::gpu::gpu_codes::kDxgiErrorDeviceHung,
      rex::gpu::gpu_codes::kDxgiErrorDeviceHung, [](const auto&) {},
      [&](const auto&) { apu.Shutdown(); });
  EXPECT(reported);
  EXPECT(monitor.IsLost());
  EXPECT(audio.destroy_count.load(std::memory_order_acquire) == 1);
  EXPECT(monitor.phase() == rex::gpu::GpuDeviceLossPhase::kShutdownRequested);

  // A second fault keeps the first record and does not shut the audio down again.
  int second_shutdowns = 0;
  const bool second = monitor.ReportFatal(
      rex::gpu::GpuBackend::kVulkan, rex::gpu::GpuFaultOperation::kQueueSubmit, "Lote3SecondFault",
      rex::gpu::gpu_codes::kVkErrorDeviceLost, 0, [](const auto&) {},
      [&](const auto&) { ++second_shutdowns; apu.Shutdown(); });
  EXPECT(!second);
  EXPECT(second_shutdowns == 0);
  EXPECT(monitor.secondary_suppressed() == 1);
  EXPECT(monitor.HasRecord());
  EXPECT(std::string(monitor.record().site) == "Lote3AudioGpuLoss");
  EXPECT(monitor.record().backend == rex::gpu::GpuBackend::kD3D12);

  // Shutdown after the loss is idempotent and leaves nothing open.
  apu.Shutdown();
  EXPECT(audio.destroy_count.load(std::memory_order_acquire) == 1);
  EXPECT(audio.GetStats().open_streams == 0);
}

}  // namespace

int main() {
  const auto user_data = std::filesystem::temp_directory_path() / "crackdown_lote3_audio_runtime_tests";
  std::filesystem::create_directories(user_data);

  HostApp app;
  const std::string root_argument = "--app.root=" + user_data.string();
  EXPECT(app.Init(rex::CLIArgList::Parse(std::vector<std::string>{root_argument})));
  EXPECT(crackdown::SetSettingText("title.entry", ""));
  rex::kernel::RecompiledModule code("crackdown_test_code", MakeImage());
  auto runtime = crackdown::test::MakeTitleRuntime(code);
  EXPECT(runtime);
  if (!runtime) {
    return 1;
  }
  const auto loaded = runtime->Load();
  if (!loaded) {
    std::printf("title load failed: %s\n", loaded.error().message.c_str());
  }
  EXPECT(loaded);
  if (runtime->IsLoaded()) {
    TestAudioSystemLifecycleAndUnregister(*runtime);
    TestXmaDecoderLifecycleAndGuards(*runtime);
    TestAudioPriorityAndGpuLossShutdown(*runtime);
  }

  runtime.reset();
  app.Shutdown();
  std::error_code ec;
  std::filesystem::remove_all(user_data, ec);
  std::printf("%s: %d failure(s)\n", g_failures ? "FAIL" : "PASS", g_failures);
  return g_failures ? 1 : 0;
}

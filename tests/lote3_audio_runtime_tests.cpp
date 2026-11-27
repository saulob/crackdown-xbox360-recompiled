// Headless runtime regression tests for Lote 3 audio, XMA and mixer hardening (patches 0119-0123).
// Runs against the patched rexruntime.dll with a headless audio sink (zero audio playback, no window).

#include <atomic>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include <rex/audio/audio_driver.h>
#include <rex/audio/audio_system.h>
#include <rex/audio/xma/context.h>
#include <rex/audio/xma/decoder.h>
#include <rex/audio/xma/register_file.h>
#include <rex/graphics/device_loss.h>
#include <rex/image_info.h>
#include <rex/kernel/init.h>
#include <rex/logging/api.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/runtime.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xthread.h>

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

using rex::X_STATUS;
using rex::audio::AudioDriver;
using rex::audio::AudioSystem;
using rex::audio::XMA_CONTEXT_DATA;
using rex::audio::XmaDecoder;
using rex::audio::XmaRegister;
using rex::system::object_ref;
using rex::system::XThread;

constexpr uint32_t kCodeBase = 0x82000000;
constexpr uint32_t kCbBlocking = kCodeBase + 0x10;
constexpr uint32_t kCbSelfUnregister = kCodeBase + 0x20;
constexpr uint32_t kCbCounting = kCodeBase + 0x30;
constexpr uint32_t kThreadDummyEntry = kCodeBase + 0x40;

class HeadlessAudioDriver : public AudioDriver {
 public:
  HeadlessAudioDriver(rex::memory::Memory* memory, rex::thread::Semaphore* semaphore,
                      std::atomic<int>* submits, std::atomic<int>* destroys)
      : AudioDriver(memory), semaphore_(semaphore), submits_(submits), destroys_(destroys) {}

  ~HeadlessAudioDriver() override { destroys_->fetch_add(1, std::memory_order_acq_rel); }

  void SubmitFrame(uint32_t /*samples_ptr*/) override {
    submits_->fetch_add(1, std::memory_order_acq_rel);
    if (semaphore_) {
      semaphore_->Release(1, nullptr);
    }
  }

 private:
  rex::thread::Semaphore* semaphore_ = nullptr;
  std::atomic<int>* submits_ = nullptr;
  std::atomic<int>* destroys_ = nullptr;
};

class HeadlessAudioSystem : public AudioSystem {
 public:
  explicit HeadlessAudioSystem(rex::runtime::FunctionDispatcher* dispatcher)
      : AudioSystem(dispatcher) {}
  ~HeadlessAudioSystem() override { Shutdown(); }

  std::atomic<bool> fail_next_create{false};
  std::atomic<int> create_count{0};
  std::atomic<int> destroy_count{0};
  std::atomic<int> submit_count{0};

 protected:
  X_STATUS CreateDriver(size_t /*index*/, rex::thread::Semaphore* semaphore,
                        AudioDriver** out_driver) override {
    if (fail_next_create.exchange(false, std::memory_order_acq_rel)) {
      return X_STATUS_UNSUCCESSFUL;
    }
    create_count.fetch_add(1, std::memory_order_acq_rel);
    *out_driver = new HeadlessAudioDriver(memory_, semaphore, &submit_count, &destroy_count);
    return X_STATUS_SUCCESS;
  }

  void DestroyDriver(AudioDriver* driver) override { delete driver; }
};

struct CallbackHarness {
  HeadlessAudioSystem* audio = nullptr;
  std::atomic<bool> in_blocking_cb{false};
  std::atomic<bool> release_blocking_cb{false};
  std::atomic<int> blocking_cb_calls{0};
  std::atomic<int> self_unregister_calls{0};
  std::atomic<size_t> self_unregister_index{0};
  std::atomic<int> counting_cb_calls{0};
};

CallbackHarness g_cb;

void GuestBlockingCallback(PPCContext& /*ctx*/, uint8_t* /*base*/) {
  g_cb.blocking_cb_calls.fetch_add(1, std::memory_order_acq_rel);
  g_cb.in_blocking_cb.store(true, std::memory_order_release);
  while (!g_cb.release_blocking_cb.load(std::memory_order_acquire)) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  g_cb.in_blocking_cb.store(false, std::memory_order_release);
}

void GuestSelfUnregisterCallback(PPCContext& /*ctx*/, uint8_t* /*base*/) {
  g_cb.self_unregister_calls.fetch_add(1, std::memory_order_acq_rel);
  if (g_cb.audio) {
    g_cb.audio->UnregisterClient(g_cb.self_unregister_index.load(std::memory_order_acquire));
  }
}

void GuestCountingCallback(PPCContext& /*ctx*/, uint8_t* /*base*/) {
  g_cb.counting_cb_calls.fetch_add(1, std::memory_order_acq_rel);
}

void GuestDummyThread(PPCContext& /*ctx*/, uint8_t* /*base*/) {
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

void TestAudioSystemLifecycleAndUnregister(rex::Runtime* runtime) {
  std::printf("[1] AudioSystem unregister-during-callback, self-unregister, partial fail, shutdown\n");
  HeadlessAudioSystem audio(runtime->function_dispatcher());
  g_cb.audio = &audio;
  EXPECT(audio.Setup(runtime->kernel_state()) == X_STATUS_SUCCESS);

  // Partial init failure: CreateDriver fails -> returns error, drains semaphore, slot stays free.
  audio.fail_next_create.store(true, std::memory_order_release);
  size_t failed_idx = 99;
  EXPECT(audio.RegisterClient(kCbCounting, 0x1111, &failed_idx) == X_STATUS_UNSUCCESSFUL);
  EXPECT(audio.create_count.load() == 0);

  // Register blocking client 0 and verify UnregisterClient waits for active callback before DestroyDriver.
  g_cb.in_blocking_cb.store(false);
  g_cb.release_blocking_cb.store(false);
  g_cb.blocking_cb_calls.store(0);
  size_t idx0 = 99;
  EXPECT(audio.RegisterClient(kCbBlocking, 0x2222, &idx0) == X_STATUS_SUCCESS);
  EXPECT(idx0 == 0);
  EXPECT(WaitUntil([] { return g_cb.in_blocking_cb.load(std::memory_order_acquire); },
                   std::chrono::milliseconds(2000)));

  std::atomic<bool> unregister_done{false};
  std::thread unreg_thread([&] {
    audio.UnregisterClient(idx0);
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
  audio.UnregisterClient(idx0);
  audio.UnregisterClient(99);
  audio.SubmitFrame(idx0, 0);
  audio.SubmitFrame(99, 0);
  EXPECT(audio.destroy_count.load(std::memory_order_acquire) == 1);

  // Self-unregister from inside callback must not deadlock.
  g_cb.self_unregister_calls.store(0);
  size_t idx_self = 99;
  EXPECT(audio.RegisterClient(kCbSelfUnregister, 0x3333, &idx_self) == X_STATUS_SUCCESS);
  g_cb.self_unregister_index.store(idx_self, std::memory_order_release);
  EXPECT(WaitUntil([&] { return audio.destroy_count.load(std::memory_order_acquire) == 2; },
                   std::chrono::milliseconds(2000)));
  EXPECT(g_cb.self_unregister_calls.load(std::memory_order_acquire) >= 1);

  // Independent clients: destroying client A does not stop client B.
  g_cb.counting_cb_calls.store(0);
  size_t idx_a = 99, idx_b = 99;
  EXPECT(audio.RegisterClient(kCbCounting, 0x4444, &idx_a) == X_STATUS_SUCCESS);
  EXPECT(audio.RegisterClient(kCbCounting, 0x5555, &idx_b) == X_STATUS_SUCCESS);
  audio.UnregisterClient(idx_a);
  const int before_b = g_cb.counting_cb_calls.load(std::memory_order_acquire);
  EXPECT(WaitUntil([&] { return g_cb.counting_cb_calls.load(std::memory_order_acquire) > before_b; },
                   std::chrono::milliseconds(2000)));

  // Pause -> Shutdown must not deadlock, and repeated Shutdown must be idempotent.
  audio.Pause();
  audio.Shutdown();
  audio.Shutdown();
  EXPECT(audio.destroy_count.load(std::memory_order_acquire) == audio.create_count.load(std::memory_order_acquire));
  g_cb.audio = nullptr;
}

void TestXmaDecoderLifecycleAndGuards(rex::Runtime* runtime) {
  std::printf("[2] XmaDecoder context reuse, stall guard, continuation-pending, invalid input, shutdown\n");
  auto decoder = std::make_unique<XmaDecoder>(runtime->function_dispatcher());
  EXPECT(decoder->Setup(runtime->kernel_state()) == X_STATUS_SUCCESS);

  auto* mem = runtime->memory();
  const uint32_t ctx_ptr = decoder->AllocateContext();
  EXPECT(ctx_ptr != 0);
  auto* ctx_host = mem->TranslateVirtual(ctx_ptr);

  // Allocate guest input & output buffers.
  const uint32_t in_buf0 = mem->SystemHeapAlloc(4096, 2048, rex::memory::kSystemHeapPhysical);
  const uint32_t out_buf = mem->SystemHeapAlloc(8192, 256, rex::memory::kSystemHeapPhysical);
  EXPECT(in_buf0 != 0 && out_buf != 0);
  const uint32_t in_buf0_phys = mem->GetPhysicalAddress(in_buf0);
  const uint32_t out_buf_phys = mem->GetPhysicalAddress(out_buf);
  std::memset(mem->TranslateVirtual(in_buf0), 0, 4096);
  std::memset(mem->TranslateVirtual(out_buf), 0, 8192);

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

    const uint32_t kick_addr = 0x7FEA0000u + static_cast<uint32_t>(XmaRegister::Context0Kick) * 4u;
    decoder->WriteRegister(kick_addr, std::byteswap(1u));
    EXPECT(decoder->BlockOnContext(ctx_ptr, false));

    const XMA_CONTEXT_DATA after(ctx_host);
    EXPECT(after.output_buffer_write_offset == after.output_buffer_read_offset);
    EXPECT(after.output_buffer_valid == 0);
  }

  // Case B: Split frame header at end of buffer 0 with buffer 1 invalid -> 0123 waits (no error_status=4).
  {
    uint8_t* pkt = mem->TranslateVirtual(in_buf0);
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

    const uint32_t kick_addr = 0x7FEA0000u + static_cast<uint32_t>(XmaRegister::Context0Kick) * 4u;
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

void TestAudioPriorityAndGpuLossShutdown(rex::Runtime* runtime) {
  std::printf("[3] Guest audio thread priority (0121) and shutdown after GPU device loss\n");
  object_ref<XThread> t(
      new XThread(runtime->kernel_state(), 64 * 1024, 0, kThreadDummyEntry, 0, 0, true, false));
  EXPECT(t->Create() == X_STATUS_SUCCESS);
  t->SetPriority(15);
  EXPECT(t->QueryPriority() == rex::thread::ThreadPriority::kHighest);
  t->SetPriority(16);
  EXPECT(t->QueryPriority() == rex::thread::ThreadPriority::kHighest);
  t->SetPriority(0);
  EXPECT(t->QueryPriority() == rex::thread::ThreadPriority::kNormal);
  t->Wait(0, 0, 0, nullptr);
  t.reset();

  // Simulated terminal GPU device loss triggers AudioSystem::Shutdown cleanly and keeps first fault.
  HeadlessAudioSystem audio(runtime->function_dispatcher());
  EXPECT(audio.Setup(runtime->kernel_state()) == X_STATUS_SUCCESS);
  size_t idx = 99;
  EXPECT(audio.RegisterClient(kCbCounting, 0x7777, &idx) == X_STATUS_SUCCESS);

  rex::graphics::GpuDeviceLossMonitor monitor;
  const bool reported = monitor.ReportFatal(
      rex::graphics::GpuBackend::kD3D12, rex::graphics::GpuFaultOperation::kQueueSubmit,
      "Lote3AudioGpuLoss", rex::graphics::gpu_codes::kDxgiErrorDeviceHung,
      rex::graphics::gpu_codes::kDxgiErrorDeviceHung, [](const auto&) {},
      [&](const auto&) { audio.Shutdown(); });
  EXPECT(reported);
  EXPECT(monitor.IsLost());
  EXPECT(audio.destroy_count.load(std::memory_order_acquire) == 1);
}

}  // namespace

int main() {
  rex::InitLoggingEarly();
  const auto user_data = std::filesystem::temp_directory_path() / "crackdown_lote3_audio_runtime_tests";
  std::filesystem::create_directories(user_data);

  auto runtime = std::make_unique<rex::Runtime>(std::filesystem::path{}, user_data);
  rex::RuntimeConfig config;
  config.kernel_init = rex::kernel::InitializeKernel;
  rex::PPCImageInfo image{};
  image.code_base = kCodeBase;
  image.code_size = 0x1000;
  image.image_base = kCodeBase;
  image.image_size = 0x10000;
  image.func_mappings = kTestMappings;
  EXPECT(runtime->Setup(image, std::move(config)) == X_STATUS_SUCCESS);

  TestAudioSystemLifecycleAndUnregister(runtime.get());
  TestXmaDecoderLifecycleAndGuards(runtime.get());
  TestAudioPriorityAndGpuLossShutdown(runtime.get());

  runtime.reset();
  std::error_code ec;
  std::filesystem::remove_all(user_data, ec);
  std::printf("%s: %d failure(s)\n", g_failures ? "FAIL" : "PASS", g_failures);
  return g_failures ? 1 : 0;
}

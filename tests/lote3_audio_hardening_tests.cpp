#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <limits>
#include <string>
#include <thread>
#include <vector>

#include <apu/mix.h>
#include <kernel/xma/context.h>
#include <kernel/xma/packet.h>

#include "audio_pcm_firewall.h"
#include "check.h"

namespace {

using rex::apu::StereoWeights;
using rex::apu::SurroundWeights;
using rex::kernel::XMA_CONTEXT_DATA;
namespace xma = rex::kernel::xma;

constexpr uint32_t kBytesPerPacket = 2048;
constexpr uint32_t kBitsPerPacket = kBytesPerPacket * 8;
static_assert(xma::kBitsPerPacket == kBitsPerPacket);
constexpr uint32_t kHeaderBits = 32;
constexpr uint32_t kNoFrame = 0x7FFF;

bool Near(float a, float b, float eps = 1e-5f) {
  return std::isfinite(a) && std::isfinite(b) && std::fabs(a - b) <= eps;
}

void WriteXmaHeader(uint8_t* packet, uint32_t frame_count, uint32_t first_frame_bit, uint32_t skip,
                    bool xma2 = true) {
  const uint32_t val = first_frame_bit == kNoFrame ? kNoFrame : (first_frame_bit - kHeaderBits);
  packet[0] = static_cast<uint8_t>((frame_count << 2) | ((val >> 13) & 0x3));
  packet[1] = static_cast<uint8_t>((val >> 5) & 0xFF);
  packet[2] = static_cast<uint8_t>(((val & 0x1F) << 3) | (xma2 ? 1u : 0u));
  packet[3] = static_cast<uint8_t>(skip);
}

std::string ReadPatch(const char* prefix) {
  for (const auto& entry : std::filesystem::directory_iterator(CRACKDOWN_PATCH_DIR)) {
    const std::string name = entry.path().filename().string();
    if (name.rfind(prefix, 0) == 0) return check::ReadText(entry.path());
  }
  return {};
}

// 1. Callback pacing: the worker spaces client callbacks just under the frame duration, never catches up in a burst
// after a stall, keeps one schedule per client, and revalidates the client before dispatching.
void TestCallbackPacingSchedule() {
  const std::string apu = check::ReadText(std::filesystem::path(CRACKDOWN_SDK_SRC_DIR) / "src/kernel/apu.cpp");
  CHECK(!apu.empty());
  CHECK(apu.find("constexpr auto kCallbackInterval = std::chrono::microseconds(5333 * 39 / 40);") != std::string::npos);
  CHECK(apu.find("std::array<std::chrono::steady_clock::time_point, kMaxClients> next_callback{};") != std::string::npos);
  CHECK(apu.find("std::max(next_callback[index] + kCallbackInterval, now + kCallbackInterval / 2)") != std::string::npos);
  CHECK(apu.find("if (now < next_callback[index])") != std::string::npos);
  CHECK(apu.find("next_callback[index] = {};") != std::string::npos);
  CHECK(apu.find("callback_pacing.Get()") != std::string::npos);
}

// 2. XMA packet continuity, cross-buffer interleaved skips, and atomic context word updates.
void TestXmaStreamPacketContinuity() {
  const uint32_t counts[2] = {4, 6};
  xma::StreamPacket loc{};

  CHECK(xma::LocateStreamPacket(0, 3, counts, &loc) && loc.buffer == 0 && loc.packet == 3);
  CHECK(xma::LocateStreamPacket(0, 4, counts, &loc) && loc.buffer == 1 && loc.packet == 0);
  CHECK(xma::LocateStreamPacket(0, 7, counts, &loc) && loc.buffer == 1 && loc.packet == 3);
  CHECK(!xma::LocateStreamPacket(0, 10, counts, &loc));
  CHECK(xma::LocateStreamPacket(1, 6, counts, &loc) && loc.buffer == 0 && loc.packet == 0);
  CHECK(xma::LocateStreamPacket(1, 9, counts, &loc) && loc.buffer == 0 && loc.packet == 3);
  CHECK(!xma::LocateStreamPacket(1, 10, counts, &loc));

  // Build synthetic 2 KiB packets across two buffers where buffer 0's tail skips into buffer 1.
  std::vector<uint8_t> buf0(4 * kBytesPerPacket, 0);
  std::vector<uint8_t> buf1(4 * kBytesPerPacket, 0);
  for (uint32_t p = 0; p < 4; ++p) {
    WriteXmaHeader(buf0.data() + p * kBytesPerPacket, 0, kNoFrame, 0xFF, true);
    WriteXmaHeader(buf1.data() + p * kBytesPerPacket, 0, kNoFrame, 0xFF, true);
  }
  // Frame starts at packet 2 of buffer 1, bit offset 64 (32 header + 32 payload).
  WriteXmaHeader(buf1.data() + 2 * kBytesPerPacket, 3, 64, 1, true);
  CHECK(xma::GetPacketFrameCount(buf1.data() + 2 * kBytesPerPacket) == 3);
  CHECK(xma::GetPacketFrameOffset(buf1.data() + 2 * kBytesPerPacket) == 64);
  CHECK(xma::GetPacketSkipCount(buf1.data() + 2 * kBytesPerPacket) == 1);
  CHECK(xma::IsPacketXMA2Type(buf1.data() + 2 * kBytesPerPacket));

  const uint32_t sym_counts[2] = {4, 4};
  auto frame_offset_of = [&](uint8_t b, uint32_t p) -> uint32_t {
    const uint8_t* pkt = (b == 0 ? buf0.data() : buf1.data()) + p * kBytesPerPacket;
    return xma::GetPacketFrameOffset(pkt);
  };

  // Both buffers valid: skips past buffer 0 and lands on buffer 1 packet 2.
  const bool both_valid[2] = {true, true};
  const xma::StreamAdvance adv1 = xma::AdvanceStream(0, 3, sym_counts, both_valid, frame_offset_of);
  CHECK(adv1.found);
  CHECK(adv1.buffers_finished == 1);
  CHECK(adv1.read_offset == 2 * kBitsPerPacket + 64);

  // Continuation buffer not valid yet: carries pending_packet = 2 for when buffer 1 is refilled.
  const bool only_buf0[2] = {true, false};
  const xma::StreamAdvance adv2 = xma::AdvanceStream(0, 6, sym_counts, only_buf0, frame_offset_of);
  CHECK(!adv2.found);
  CHECK(adv2.buffers_finished == 1);
  CHECK(adv2.pending_packet == 2);

  // Refilling buffer 1 and resuming with carried pending_packet lands on the exact frame.
  const bool only_buf1[2] = {false, true};
  const xma::StreamAdvance adv3 =
      xma::AdvanceStream(1, adv2.pending_packet, sym_counts, only_buf1, frame_offset_of);
  CHECK(adv3.found);
  CHECK(adv3.buffers_finished == 0);
  CHECK(adv3.read_offset == 2 * kBitsPerPacket + 64);
}

void TestXmaContextAtomicWordUpdatesAndLayout() {
  static_assert(sizeof(XMA_CONTEXT_DATA) == 64);
  alignas(64) std::array<uint32_t, 16> raw{};

  // Verify loop bitfield layout (0050): start (2b @ 12), end (3b @ 14), skip (3b @ 17).
  const uint32_t dword1 = (2u << 12) | (5u << 14) | (4u << 17) | (1u << 31);
  raw[1] = std::byteswap(dword1);
  const XMA_CONTEXT_DATA snap(raw.data());
  CHECK(snap.loop_subframe_start == 2);
  CHECK(snap.loop_subframe_end == 5);
  CHECK(snap.loop_subframe_skip == 4);
  CHECK(snap.output_buffer_valid == 1);
  CHECK(snap.IsConsumeOnlyContext());

  // Concurrent masked CAS on disjoint bitfields of DWORD 0 must preserve both writers.
  raw[0] = 0;
  std::thread host_writer([&] {
    for (uint32_t i = 0; i < 4000; ++i) {
      XMA_CONTEXT_DATA::UpdateWord(raw.data(), 0, 31u << 27, (i & 31u) << 27);
    }
  });
  std::thread guest_writer([&] {
    for (uint32_t i = 0; i < 4000; ++i) {
      XMA_CONTEXT_DATA::UpdateWord(raw.data(), 0, 0xFFFu, i & 0xFFFu);
    }
  });
  host_writer.join();
  guest_writer.join();

  const XMA_CONTEXT_DATA final_snapshot(raw.data());
  CHECK(final_snapshot.output_buffer_write_offset == (3999u & 31u));
  CHECK(final_snapshot.input_buffer_0_packet_count == (3999u & 0xFFFu));
}

// 3. Downmix & channel handling: channel order, known vectors, gain, clipping, excluded NaN, PCM firewall.
void TestDownmixVectorsAndExcludedChannels() {
  constexpr size_t kSamples = 16;
  std::array<float, 6 * kSamples> input{};
  std::array<float, 2 * kSamples> out_stereo{};
  std::array<float, 6 * kSamples> out_51{};

  // Impulse on each channel at distinct sample indices to verify fl, fr, fc, lf, bl, br ordering.
  const float ch_vals[6] = {0.5f, -0.5f, 0.4f, 0.9f, 0.3f, -0.3f};
  for (size_t c = 0; c < 6; ++c) {
    input[c * kSamples + c] = (ch_vals[c]);
  }

  const StereoWeights fold{};
  rex::apu::MixStereo(out_stereo.data(), input.data(), kSamples, fold, 1.0f);

  // Sample 0: fl only.
  CHECK(Near(out_stereo[0], 0.5f * fold.scale));
  CHECK(Near(out_stereo[1], 0.0f));
  // Sample 1: fr only.
  CHECK(Near(out_stereo[2], 0.0f));
  CHECK(Near(out_stereo[3], -0.5f * fold.scale));
  // Sample 2: fc lands on both sides at fold.center * fold.scale.
  CHECK(Near(out_stereo[4], 0.4f * fold.center * fold.scale));
  CHECK(Near(out_stereo[5], 0.4f * fold.center * fold.scale));
  // Sample 3: lfe default weight is 0.0 -> dropped.
  CHECK(Near(out_stereo[6], 0.0f));
  CHECK(Near(out_stereo[7], 0.0f));
  // Sample 4: bl -> left surround.
  CHECK(Near(out_stereo[8], 0.3f * fold.surround * fold.scale));
  CHECK(Near(out_stereo[9], 0.0f));
  // Sample 5: br -> right surround.
  CHECK(Near(out_stereo[10], 0.0f));
  CHECK(Near(out_stereo[11], -0.3f * fold.surround * fold.scale));

  // 5.1 passthrough with unity SurroundMix and 0.5 gain.
  const SurroundWeights unity{};
  rex::apu::MixSurround(out_51.data(), input.data(), kSamples, unity, 0.5f);
  for (size_t c = 0; c < 6; ++c) {
    CHECK(Near(out_51[c * 6 + c], ch_vals[c] * 0.5f));
  }

  // Excluded channels carrying NaN/Inf must NOT poison output in stereo fold or 5.1 passthrough.
  const float nan = std::numeric_limits<float>::quiet_NaN();
  const float inf = std::numeric_limits<float>::infinity();
  input.fill((0.0f));
  for (size_t i = 0; i < kSamples; ++i) {
    input[0 * kSamples + i] = (0.25f);
    input[1 * kSamples + i] = (-0.25f);
    input[3 * kSamples + i] = (i % 2 == 0 ? nan : inf);
  }
  rex::apu::MixStereo(out_stereo.data(), input.data(), kSamples, fold, 1.0f);
  for (size_t i = 0; i < kSamples; ++i) {
    CHECK(Near(out_stereo[i * 2], 0.25f * fold.scale));
    CHECK(Near(out_stereo[i * 2 + 1], -0.25f * fold.scale));
  }

  SurroundWeights drop_lfe{};
  drop_lfe.lfe = 0.0f;
  rex::apu::MixSurround(out_51.data(), input.data(), kSamples, drop_lfe, 1.0f);
  for (size_t i = 0; i < kSamples; ++i) {
    CHECK(Near(out_51[i * 6 + 0], 0.25f));
    CHECK(Near(out_51[i * 6 + 1], -0.25f));
    CHECK(Near(out_51[i * 6 + 3], 0.0f));
  }

  // Clipping prevention at high gain.
  rex::apu::MixSurround(out_51.data(), input.data(), kSamples, drop_lfe, 10.0f);
  CHECK(Near(out_51[0], 1.0f));
  CHECK(Near(out_51[1], -1.0f));

  // End-to-end PCM firewall -> stereo fold pipeline sanitizes NaN/Inf on active channels.
  std::vector<uint8_t> guest_frame(crackdown::kPcmFirewallSamples * sizeof(uint32_t), 0);
  const auto store_be = [&](size_t idx, float v) {
    const uint32_t w = std::byteswap(std::bit_cast<uint32_t>(v));
    std::memcpy(guest_frame.data() + idx * sizeof(w), &w, sizeof(w));
  };
  store_be(0, nan);
  store_be(1, inf);
  store_be(2, 5.0f);
  store_be(3, -5.0f);
  crackdown::PcmFirewallCounts counts{};
  crackdown::SanitizeBigEndianPcm(guest_frame.data(), crackdown::kPcmFirewallSamples, counts);
  CHECK(counts.sanitized_nan == 1 && counts.sanitized_inf == 1);
  CHECK(counts.clamped_high == 1 && counts.clamped_low == 1);

  std::array<float, 6 * 256> planar{};
  for (size_t i = 0; i < planar.size(); ++i) {
    uint32_t word;
    std::memcpy(&word, guest_frame.data() + i * sizeof(word), sizeof(word));
    planar[i] = std::bit_cast<float>(std::byteswap(word));
  }
  std::array<float, 2 * 256> mixed{};
  rex::apu::MixStereo(mixed.data(), planar.data(), 256, fold, 1.0f);
  bool all_finite = true;
  for (float s : mixed) all_finite &= std::isfinite(s) && s >= -1.0f && s <= 1.0f;
  CHECK(all_finite);
}

// 4. Configuration defaults & SDK patch/source guards for Lote 3.
void TestAudioConfigAndPatchGuards() {
  const std::filesystem::path root(CRACKDOWN_REPO_ROOT);
  const std::string toml = check::ReadText(root / "config/crackdown.toml");
  // Existing validated defaults preserved: do not force audio_maxqframes=16 or 256 frames.
  CHECK(toml.find("audio_maxqframes") == std::string::npos);
  CHECK(toml.find("audio_sdl_device_sample_frames") == std::string::npos);

  const std::string p0119 = ReadPatch("0119-");
  const std::string p0120 = ReadPatch("0120-");
  const std::string p0121 = ReadPatch("0121-");
  const std::string p0122 = ReadPatch("0122-");
  const std::string p0123 = ReadPatch("0123-");
  CHECK(!p0119.empty() && p0119.find("SDL_PutAudioStreamData(stream, scratch_.data()") != std::string::npos);
  CHECK(p0119.find("REXAPU_ERROR(\"SDL_PutAudioStreamData() failed: {}\", SDL_GetError());") != std::string::npos);
  CHECK(!p0120.empty() && p0120.find("audio_sdl_device_sample_frames, 0,") != std::string::npos);
  CHECK(p0120.find("period {} frames") != std::string::npos);
  CHECK(!p0121.empty() && p0121.find("SetCurrentThreadPriority(rex::platform::ThreadPriority::kHighest)") != std::string::npos);
  CHECK(p0121.find("value == 15 || value == 16") != std::string::npos);
  CHECK(!p0122.empty() && p0122.find("WaitForCallbackExit") != std::string::npos);
  CHECK(p0122.find("clients_[index].callback = 0;") != std::string::npos && p0122.find("running_client_.store(static_cast<i32>(index)") != std::string::npos);
  CHECK(!p0123.empty() && p0123.find("IsContinuationPending") != std::string::npos);
  CHECK(p0123.find("AdvanceToPacket") != std::string::npos);

  // The pinned v0.12 XMA context keeps the upstream loop/reuse fixes and the Lote 3 additions.
  const std::filesystem::path sdk_xma = std::filesystem::path(CRACKDOWN_SDK_SRC_DIR) / "src/kernel/xma/context.cpp";
  {
    const std::string src = check::ReadText(sdk_xma);
    CHECK(!src.empty());
    CHECK(src.find("ResetDecoderState()") != std::string::npos);
    CHECK(src.find("is_loop_end_frame") != std::string::npos);
    CHECK(src.find("kDecoderStartPadding") != std::string::npos);
    CHECK(src.find("IsContinuationPending") != std::string::npos);
  }
}

}  // namespace

int main() {
  TestCallbackPacingSchedule();
  TestXmaStreamPacketContinuity();
  TestXmaContextAtomicWordUpdatesAndLayout();
  TestDownmixVectorsAndExcludedChannels();
  TestAudioConfigAndPatchGuards();
  return check::Finish("lote3_audio_hardening_tests");
}

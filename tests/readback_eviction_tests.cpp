// Readback buffers the GPU may still copy into are only released behind the submission fence. Eviction and both
// backends' retire steps are the header patch 0189 adds, taken from the patch; the resources, the deferred lists and the
// GPU queue are fakes shaped like the backends'. Their wiring is checked in sdk_patch_guards_tests.
// Run: crackdown_readback_eviction_tests

#include <algorithm>
#include <cstdint>
#include <deque>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

#include <gpu/xenos/readback_eviction.h>

#include "check.h"

namespace {

constexpr uint64_t kMaxAge = 60;
constexpr size_t kMaxEntries = 256;
constexpr uint64_t kLatency = 3;

struct Resource {
  int unmaps = 0;
  int releases = 0;
  void Unmap(unsigned, std::nullptr_t) { ++unmaps; }
};

struct D3D12Entry {
  Resource* buffers[2] = {};
  void* mapped_data[2] = {};
  uint64_t last_used_frame = 0;
};

struct VulkanEntry {
  uint64_t buffers[2] = {};
  uint64_t memories[2] = {};
  void* mapped_data[2] = {};
  uint64_t last_used_frame = 0;
};

using Deferred = std::deque<std::pair<uint64_t, Resource*>>;

// One submission per frame, finished by the GPU kLatency frames later.
struct Gpu {
  uint64_t frame = 0;
  std::deque<std::pair<uint64_t, Resource*>> copies;
  size_t copies_into_released = 0;

  void Run(uint64_t completed) {
    while (!copies.empty() && copies.front().first <= completed) {
      copies_into_released += copies.front().second->releases != 0;
      copies.pop_front();
    }
  }
};

void Drain(Deferred& deferred, uint64_t completed) {
  while (!deferred.empty() && deferred.front().first <= completed) {
    ++deferred.front().second->releases;
    deferred.pop_front();
  }
}

enum class Release { kImmediate, kBehindFence };

class D3D12Simulation {
 public:
  explicit D3D12Simulation(Release release = Release::kBehindFence) : release_(release) {}

  void Resolve(uint64_t key) {
    D3D12Entry& entry = entries_[key];
    if (!entry.buffers[0]) {
      resources_.push_back(std::make_unique<Resource>());
      entry.buffers[0] = resources_.back().get();
      entry.mapped_data[0] = entry.buffers[0];
    }
    entry.last_used_frame = gpu_.frame;
    gpu_.copies.emplace_back(gpu_.frame, entry.buffers[0]);
  }

  void EndFrame() {
    rex::gpu::EvictReadbackEntries(entries_, gpu_.frame, kMaxAge, kMaxEntries, [this](D3D12Entry& entry) {
      rex::gpu::RetireReadbackResources(entry, gpu_.frame, deferred_);
      if (release_ == Release::kImmediate) Drain(deferred_, UINT64_MAX);
    });
    if (gpu_.frame >= kLatency) Complete(gpu_.frame - kLatency);
    ++gpu_.frame;
    peak_ = std::max(peak_, Live());
  }

  // Shutdown awaits the queue unless the device is lost, then releases the maps and the deferred list.
  void Shutdown(bool device_lost) {
    if (!device_lost) Complete(gpu_.frame);
    rex::gpu::EvictReadbackEntries(entries_, gpu_.frame, 0, 0, [this](D3D12Entry& entry) {
      rex::gpu::RetireReadbackResources(entry, gpu_.frame, deferred_);
    });
    Drain(deferred_, UINT64_MAX);
  }

  size_t entries() const { return entries_.size(); }
  bool Has(uint64_t key) const { return entries_.count(key) != 0; }
  size_t deferred() const { return deferred_.size(); }
  size_t created() const { return resources_.size(); }
  size_t peak() const { return peak_; }
  size_t copies_into_released() const { return gpu_.copies_into_released; }
  size_t Live() const { return Count(0); }
  size_t Count(int releases) const {
    size_t count = 0;
    for (const auto& resource : resources_) count += resource->releases == releases;
    return count;
  }
  bool EveryReleasedResourceWasUnmappedOnce() const {
    for (const auto& resource : resources_) {
      if (resource->releases && resource->unmaps != 1) return false;
    }
    return true;
  }

 private:
  void Complete(uint64_t submission) {
    gpu_.Run(submission);
    Drain(deferred_, submission);
  }

  Release release_;
  Gpu gpu_;
  std::unordered_map<uint64_t, D3D12Entry> entries_;
  std::vector<std::unique_ptr<Resource>> resources_;
  Deferred deferred_;
  size_t peak_ = 0;
};

void TestAroundTheCap() {
  std::printf("255 and 256 fresh entries stay; 257 retires exactly one\n");
  for (const size_t count : {kMaxEntries - 1, kMaxEntries, kMaxEntries + 1}) {
    D3D12Simulation simulation;
    for (uint64_t key = 0; key < count; ++key) simulation.Resolve(key);
    simulation.EndFrame();
    CHECK(simulation.entries() == std::min(count, kMaxEntries));
    CHECK(simulation.deferred() == count - std::min(count, kMaxEntries));
    CHECK(simulation.Live() == count);
  }
}

void TestReleasedOnceAfterTheGpuFinishes() {
  std::printf("a retired buffer lives until its submission completes, then is released once\n");
  D3D12Simulation simulation;
  for (uint64_t key = 0; key < kMaxEntries + 40; ++key) simulation.Resolve(key);
  for (uint64_t frame = 0; frame < kLatency; ++frame) {
    simulation.EndFrame();
    CHECK(simulation.Count(1) == 0);
    CHECK(simulation.deferred() == 40);
  }
  simulation.EndFrame();
  CHECK(simulation.Count(1) == 40);
  CHECK(simulation.deferred() == 0);
  CHECK(simulation.copies_into_released() == 0);
  CHECK(simulation.EveryReleasedResourceWasUnmappedOnce());
}

void TestMemoryStaysBounded() {
  std::printf("sustained churn holds the cap plus what is in flight, and leaks nothing\n");
  constexpr size_t kNewPerFrame = 40;
  D3D12Simulation simulation;
  uint64_t key = 0;
  for (int frame = 0; frame < 500; ++frame) {
    for (size_t i = 0; i < kNewPerFrame; ++i) simulation.Resolve(key++);
    simulation.EndFrame();
  }
  CHECK(simulation.entries() <= kMaxEntries);
  CHECK(simulation.peak() <= kMaxEntries + kNewPerFrame * (kLatency + 1));
  CHECK(simulation.copies_into_released() == 0);
  simulation.Shutdown(false);
  CHECK(simulation.Count(1) == simulation.created());
  CHECK(simulation.EveryReleasedResourceWasUnmappedOnce());
}

void TestLostDeviceShutdown() {
  std::printf("a lost device completes nothing; shutdown still releases each buffer once\n");
  D3D12Simulation simulation;
  for (uint64_t key = 0; key < kMaxEntries + 40; ++key) simulation.Resolve(key);
  simulation.EndFrame();
  simulation.Shutdown(true);
  CHECK(simulation.Count(1) == simulation.created());
  CHECK(simulation.deferred() == 0);
}

void TestEvictedKeyGetsANewBuffer() {
  std::printf("an evicted key is served by a new buffer while the old one is still pending\n");
  D3D12Simulation simulation;
  simulation.Resolve(1);
  for (uint64_t frame = 0; frame <= kMaxAge; ++frame) {
    simulation.EndFrame();
    CHECK(simulation.Has(1));
  }
  simulation.EndFrame();
  CHECK(!simulation.Has(1));
  simulation.Resolve(1);
  CHECK(simulation.created() == 2);
  simulation.Shutdown(false);
  CHECK(simulation.Count(1) == 2);
}

void TestControlImmediateRelease() {
  std::printf("control: releasing at eviction time lets pending copies land in released buffers\n");
  D3D12Simulation simulation(Release::kImmediate);
  for (uint64_t key = 0; key < kMaxEntries + 40; ++key) simulation.Resolve(key);
  simulation.EndFrame();
  simulation.Shutdown(false);
  CHECK(simulation.copies_into_released() == 40);
}

void TestVulkanHandles() {
  std::printf("Vulkan unmaps at once and queues both slots' buffer and memory\n");
  VulkanEntry entry;
  int mapping = 0;
  entry.buffers[0] = 11;
  entry.memories[0] = 12;
  entry.mapped_data[0] = &mapping;
  entry.buffers[1] = 21;
  entry.memories[1] = 22;
  std::vector<uint64_t> unmapped;
  std::deque<std::pair<uint64_t, uint64_t>> buffers, memories;
  rex::gpu::RetireReadbackHandles(
      entry, 7, [&unmapped](uint64_t memory) { unmapped.push_back(memory); }, buffers, memories);
  CHECK((unmapped == std::vector<uint64_t>{12}));
  CHECK((buffers == std::deque<std::pair<uint64_t, uint64_t>>{{7, 11}, {7, 21}}));
  CHECK((memories == std::deque<std::pair<uint64_t, uint64_t>>{{7, 12}, {7, 22}}));

  std::unordered_map<uint64_t, VulkanEntry> empty{{1, VulkanEntry{}}};
  buffers.clear();
  memories.clear();
  rex::gpu::EvictReadbackEntries(empty, 100, kMaxAge, kMaxEntries, [&](VulkanEntry& retired) {
    rex::gpu::RetireReadbackHandles(retired, 7, [](uint64_t) { CHECK(false); }, buffers, memories);
  });
  CHECK(empty.empty() && buffers.empty() && memories.empty());
}

}  // namespace

int main() {
  TestAroundTheCap();
  TestReleasedOnceAfterTheGpuFinishes();
  TestMemoryStaysBounded();
  TestLostDeviceShutdown();
  TestEvictedKeyGetsANewBuffer();
  TestControlImmediateRelease();
  TestVulkanHandles();
  return check::Finish("readback_eviction_tests");
}

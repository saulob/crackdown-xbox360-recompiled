// The runtime refuses a guest commit past the title memory cap, which is how Title Update 6 with both packs mounted
// lost an allocation during campaign start; the cap Crackdown applies lets the same commit through.
// Run: crackdown_title_memory_budget_tests   (exit code 0 = all checks passed)

#include <cstdint>
#include <cstdio>
#include <vector>

#include <rex/kernel/heap.h>

#include "title_memory.h"

namespace {

using rex::kernel::BaseHeap;
using rex::kernel::GuestAddressSpace;

constexpr uint32_t kChunkBytes = 1u << 20;
constexpr uint32_t kPagesPerChunk = kChunkBytes >> 12;
constexpr uint32_t kBudgetMb = 8;
constexpr uint32_t kTitleCommit = rex::kernel::kMemoryAllocationReserve | rex::kernel::kMemoryAllocationCommit |
                                  rex::kernel::kMemoryAllocationTitle;
constexpr uint32_t kReadWrite = rex::kernel::kMemoryProtectRead | rex::kernel::kMemoryProtectWrite;

int g_failures = 0;

void Check(bool condition, const char* text) {
  if (!condition) {
    std::printf("CHECK failed: %s\n", text);
    ++g_failures;
  }
}

bool CommitChunk(BaseHeap& heap, std::vector<uint32_t>& blocks) {
  uint32_t address = 0;
  if (!heap.Alloc(kChunkBytes, 0x10000, kTitleCommit, kReadWrite, false, &address)) {
    return false;
  }
  blocks.push_back(address);
  return true;
}

}  // namespace

int main() {
  GuestAddressSpace memory;
  if (!memory.Initialize()) {
    std::printf("GuestAddressSpace::Initialize failed\n");
    return 2;
  }
  auto* heap = const_cast<BaseHeap*>(memory.LookupHeap(0x40000000));
  if (!heap) {
    std::printf("no heap at 40000000\n");
    return 2;
  }

  std::printf("a commit past the cap is refused and a release makes room again\n");
  memory.SetBudget(kBudgetMb);
  std::vector<uint32_t> blocks;
  while (blocks.size() < 2 * kBudgetMb && CommitChunk(*heap, blocks)) {
  }
  Check(blocks.size() == kBudgetMb, "exactly the budget commits before the refusal");
  Check(memory.GetTitlePages() == kBudgetMb * kPagesPerChunk, "title pages equal the budget when full");

  uint32_t refused = 0xFFFFFFFF;
  Check(!heap->Alloc(0x10000, 0x10000, kTitleCommit, kReadWrite, false, &refused), "one more 64 KiB page is refused");
  Check(memory.GetTitlePages() == kBudgetMb * kPagesPerChunk, "a refused commit counts nothing");

  Check(heap->Release(blocks.back(), nullptr), "a release succeeds");
  blocks.pop_back();
  Check(memory.GetTitlePages() == (kBudgetMb - 1) * kPagesPerChunk, "a release returns its pages");
  Check(CommitChunk(*heap, blocks), "the freed budget commits again");

  std::printf("the cap Crackdown applies lets the refused commit through\n");
  memory.SetBudget(crackdown::kTitleMemoryCapMb);
  Check(memory.GetBudgetPages() == 0, "the title cap is removed");
  Check(CommitChunk(*heap, blocks), "the commit that was refused now succeeds");
  while (blocks.size() < 3 * kBudgetMb && CommitChunk(*heap, blocks)) {
  }
  Check(blocks.size() == 3 * kBudgetMb, "commits continue far past the old cap");

  for (const uint32_t address : blocks) {
    Check(heap->Release(address, nullptr), "cleanup release");
  }
  Check(memory.GetTitlePages() == 0, "every title page is released");

  std::printf(g_failures == 0 ? "PASS\n" : "FAIL\n");
  return g_failures == 0 ? 0 : 1;
}

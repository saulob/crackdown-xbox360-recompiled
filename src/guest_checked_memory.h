#pragma once

#include <bit>
#include <cstdint>
#include <cstring>
#include <optional>

#include <rex/kernel/heap.h>
#include <rex/kernel/thread_state.h>

namespace crackdown::guest {

// Guest reads and writes that check every page of the range against the heap page table first, the rule
// rex::kernel::GuestMemory applies, so a stale or garbage pointer is refused instead of faulting the host.
class CheckedMemory {
 public:
  explicit CheckedMemory(rex::kernel::GuestAddressSpace* space) : space_(space) {}

  // The address space of the calling guest thread; empty on any other thread.
  static CheckedMemory ForGuestThread() {
    const rex::kernel::ThreadState* thread = rex::kernel::ThreadState::Get();
    return CheckedMemory(thread ? thread->GetAddressSpace() : nullptr);
  }

  explicit operator bool() const { return space_ != nullptr; }

  bool Readable(uint32_t address, uint32_t length) const {
    return Allows(address, length, rex::kernel::kMemoryProtectRead);
  }

  bool Writable(uint32_t address, uint32_t length) const {
    return Allows(address, length, rex::kernel::kMemoryProtectRead | rex::kernel::kMemoryProtectWrite);
  }

  uint8_t* View(uint32_t address, uint32_t length, bool writable) const {
    if (!(writable ? Writable(address, length) : Readable(address, length))) {
      return nullptr;
    }
    return space_->TranslateVirtual<uint8_t*>(address);
  }

  std::optional<uint32_t> Load32(uint32_t address) const {
    if ((address & 3) != 0 || !Readable(address, 4)) {
      return std::nullopt;
    }
    uint32_t value = 0;
    std::memcpy(&value, space_->TranslateVirtual<const uint8_t*>(address), sizeof(value));
    return std::byteswap(value);
  }

  bool Store32(uint32_t address, uint32_t value) const {
    if ((address & 3) != 0 || !Writable(address, 4)) {
      return false;
    }
    value = std::byteswap(value);
    std::memcpy(space_->TranslateVirtual<uint8_t*>(address), &value, sizeof(value));
    return true;
  }

 private:
  bool Allows(uint32_t address, uint32_t length, uint32_t required) const {
    const uint64_t end = uint64_t(address) + length;
    if (!space_ || length == 0 || end > 0x100000000ull) {
      return false;
    }
    rex::kernel::BaseHeap* heap = space_->LookupHeap(address);
    if (!heap || end > uint64_t(heap->GetHeapBase()) + heap->GetHeapSize()) {
      return false;
    }
    const uint64_t page_size = heap->GetPageSize();
    for (uint64_t page = address & ~(page_size - 1); page < end; page += page_size) {
      uint32_t protect = 0;
      uint32_t state = 0;
      if (!heap->QueryProtect(uint32_t(page), &protect, &state) ||
          !(state & rex::kernel::kMemoryAllocationCommit) || (protect & required) != required) {
        return false;
      }
    }
    return true;
  }

  rex::kernel::GuestAddressSpace* space_;
};

}  // namespace crackdown::guest

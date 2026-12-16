// Host code to guest function, as crash reports name native frames (src/guest_function_lookup.h). In the layout below
// the original of a hooked function has no mapping, and the nearest mapped function below it is an unrelated one.
#include <cstdint>
#include <cstdio>

#include "check.h"
#include "guest_function_lookup.h"

namespace {

constexpr uint64_t kImage = 0x140000000ull;

PPCFunc* Host(uint64_t rva) { return reinterpret_cast<PPCFunc*>(kImage + rva); }

const PPCFuncMapping kMappings[] = {
    {0x82724F88u, Host(0x5BDFB20)},  // mapped neighbour below the unmapped frame-loop original at 0x5BDFDD0
    {0x82799828u, Host(0x337BE70)},
    {0x822ED1D0u, Host(0x42376C0)},
    {0x822ED748u, Host(0x3457B70)},
    {0x82140010u, Host(0x1000000)},  // two guest functions folded into one body
    {0x82140020u, Host(0x1000000)},
    {0, nullptr},
};

// Negative control: the mapped function starting closest below, within 32 KiB.
uint32_t NearestMappedBelow(uint64_t host) {
  uint32_t guest = 0;
  uint64_t start = 0;
  for (const PPCFuncMapping* m = kMappings; m->address != 0; ++m) {
    const uint64_t candidate = reinterpret_cast<uint64_t>(m->host);
    if (candidate <= host && host - candidate < 0x8000 && candidate > start) {
      start = candidate;
      guest = uint32_t(m->address);
    }
  }
  return guest;
}

void TestExactStartNamesTheFunction() {
  std::printf("a function entry names its guest function\n");
  CHECK(crackdown::GuestFunctionStartingAt(kMappings, kImage + 0x42376C0) == 0x822ED1D0u);
  CHECK(crackdown::GuestFunctionStartingAt(kMappings, kImage + 0x3457B70) == 0x822ED748u);
  CHECK(crackdown::GuestFunctionStartingAt(kMappings, kImage + 0x337BE70) == 0x82799828u);
}

void TestUnmappedFunctionIsNotItsNeighbour() {
  std::printf("an unmapped function is unknown, not the mapped function below it\n");
  const uint64_t frame_loop_original = kImage + 0x5BDFDD0;
  const uint64_t frame16 = kImage + 0x5BE011C;
  CHECK(NearestMappedBelow(frame16) == 0x82724F88u);
  CHECK(crackdown::GuestFunctionStartingAt(kMappings, frame_loop_original) == 0);
}

void TestFoldedBodyNamesNoSingleFunction() {
  std::printf("a body shared by folded functions names none of them\n");
  CHECK(crackdown::GuestFunctionStartingAt(kMappings, kImage + 0x1000000) == 0);
}

void TestNoTableOrAddress() {
  std::printf("no table or a null address names nothing\n");
  CHECK(crackdown::GuestFunctionStartingAt(nullptr, kImage + 0x42376C0) == 0);
  CHECK(crackdown::GuestFunctionStartingAt(kMappings, 0) == 0);
}

}  // namespace

int main() {
  TestExactStartNamesTheFunction();
  TestUnmappedFunctionIsNotItsNeighbour();
  TestFoldedBodyNamesNoSingleFunction();
  TestNoTableOrAddress();
  return check::Finish("guest_function_lookup_tests");
}

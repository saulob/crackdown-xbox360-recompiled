// Patch 0179: each wheel notch becomes a press and a release long enough for the polling title to see.

#include <cstdint>
#include <cstdio>
#include <vector>

#include "check.h"
#include "hid/wheel_pulse.h"

using rex::hid::detail::WheelPulses;

namespace {

constexpr uint64_t kFrameMs = 16;

// The directions of the presses seen over two seconds of title reads, one entry per press.
std::vector<int> Presses(WheelPulses& wheel, uint64_t& now) {
  std::vector<int> presses;
  int held = 0;
  for (int i = 0; i < 120; ++i, now += kFrameMs) {
    const int next = wheel.Read(now, true);
    if (next != 0 && next != held) {
      presses.push_back(next);
    }
    held = next;
  }
  CHECK(held == 0);
  return presses;
}

void TestOneNotch() {
  std::printf("a notch is one tap, released well before a hold\n");
  WheelPulses wheel;
  wheel.Scroll(1.0f);
  CHECK(wheel.Read(0, true) == 1);
  CHECK(wheel.Read(10, true) == 1);
  CHECK(wheel.Read(WheelPulses::kPressMs - 1, true) == 1);
  CHECK(wheel.Read(WheelPulses::kPressMs, true) == 0);
  uint64_t now = WheelPulses::kPressMs + kFrameMs;
  CHECK(Presses(wheel, now).empty());
}

void TestSlowAndAbsentReads() {
  std::printf("a slow title still sees the press, and an unread one cannot stick\n");
  WheelPulses wheel;
  wheel.Scroll(-1.0f);
  CHECK(wheel.Read(1000, true) == -1);
  CHECK(wheel.Read(1100, true) == -1);
  CHECK(wheel.Read(1150, true) == 0);

  wheel.Clear();
  wheel.Scroll(1.0f);
  CHECK(wheel.Read(0, false) == 1);
  CHECK(wheel.Read(WheelPulses::kPressMs + 10, false) == 1);
  CHECK(wheel.Read(WheelPulses::kMaxPhaseMs, false) == 0);
}

void TestQueue() {
  std::printf("rapid and opposite turns\n");
  uint64_t now = 0;
  WheelPulses wheel;
  wheel.Scroll(2.0f);
  CHECK(Presses(wheel, now) == (std::vector<int>{1, 1}));
  wheel.Scroll(40.0f);
  CHECK(Presses(wheel, now) == std::vector<int>(WheelPulses::kMaxQueued, 1));

  wheel.Scroll(3.0f);
  CHECK(wheel.Read(now, true) == 1);
  wheel.Scroll(-1.0f);
  std::vector<int> after = Presses(wheel, now);
  CHECK(after == (std::vector<int>{1, -1}));
}

void TestFractions() {
  std::printf("a smooth wheel adds up to notches and drops them on reversal\n");
  uint64_t now = 0;
  WheelPulses wheel;
  wheel.Scroll(0.5f);
  CHECK(Presses(wheel, now).empty());
  wheel.Scroll(0.5f);
  CHECK(Presses(wheel, now) == std::vector<int>{1});
  wheel.Scroll(0.6f);
  wheel.Scroll(-0.6f);
  CHECK(Presses(wheel, now).empty());
}

void TestClear() {
  std::printf("clearing releases at once and forgets the queue\n");
  uint64_t now = 0;
  WheelPulses wheel;
  wheel.Scroll(3.0f);
  CHECK(wheel.Read(now, true) == 1);
  wheel.Clear();
  CHECK(wheel.Read(now, true) == 0);
  CHECK(Presses(wheel, now).empty());
}

}  // namespace

int main() {
  TestOneNotch();
  TestSlowAndAbsentReads();
  TestQueue();
  TestFractions();
  TestClear();
  return check::Finish("wheel_pulse_tests");
}

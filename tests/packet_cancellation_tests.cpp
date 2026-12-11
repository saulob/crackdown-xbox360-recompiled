// The command processor reports a packet its shutdown cancelled as a cancellation, and anything else as a failure. The
// classifier is the header patch 0186 adds, taken from the patch; the loops and the wait are checked in the patch text
// because the processor itself needs the rebuilt runtime and a GPU. Run: crackdown_packet_cancellation_tests

#include <string>

#include <gpu/xenos/packet_cancellation.h>

#include "check.h"

using rex::gpu::ClassifyPacketOutcome;
using rex::gpu::PacketOutcome;

namespace {

std::string Patch() {
  return check::ReadText(std::string(CRACKDOWN_PATCH_DIR) + "/0186-command-processor-wait-cancellation.patch");
}

bool Has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

size_t Count(const std::string& text, const std::string& part) {
  size_t count = 0;
  for (size_t at = text.find(part); at != std::string::npos; at = text.find(part, at + part.size())) {
    ++count;
  }
  return count;
}

void TestClassification() {
  std::printf("only a cancelled wait with the worker stopped is a cancellation\n");
  CHECK(ClassifyPacketOutcome(true, false, true) == PacketOutcome::kExecuted);
  CHECK(ClassifyPacketOutcome(true, true, false) == PacketOutcome::kExecuted);
  CHECK(ClassifyPacketOutcome(false, true, false) == PacketOutcome::kCancelledByShutdown);
  CHECK(ClassifyPacketOutcome(false, true, true) == PacketOutcome::kFailed);
  CHECK(ClassifyPacketOutcome(false, false, false) == PacketOutcome::kFailed);
  CHECK(ClassifyPacketOutcome(false, false, true) == PacketOutcome::kFailed);
}

void TestEveryLoopClassifiesAndKeepsTheFailurePath() {
  std::printf("the primary ring, indirect buffer and single packet loops classify; a failure still asserts\n");
  const std::string patch = Patch();
  CHECK(Count(patch, "ClassifyPacketOutcome(false, packet_cancelled_, worker_running_) ==") == 3);
  CHECK(Has(patch, "REXGPU_INFO(\"primary ring buffer cancelled by the command processor shutdown\")"));
  CHECK(Has(patch, "REXGPU_INFO(\"indirect buffer cancelled by the command processor shutdown\")"));
  CHECK(Has(patch, "REXGPU_INFO(\"packet cancelled by the command processor shutdown\")"));
  CHECK(Has(patch, "REXGPU_ERROR(\"primary ring buffer failed to execute a packet\")"));
  CHECK(Has(patch, "REXGPU_ERROR(\"indirect buffer failed to execute a packet\")"));
  CHECK(Has(patch, "REXGPU_ERROR(\"ExecutePacket failed to execute a packet\")"));
  CHECK(Count(patch, "\n-      REX_ASSERT_ALWAYS();\n") == 3);
  CHECK(Count(patch, "\n+        REX_ASSERT_ALWAYS();\n") == 3);
}

void TestWaitMarksTheCancellationOnlyWhenStopped() {
  std::printf("the wait marks itself cancelled only on the stop path, and later packets do not run\n");
  const std::string patch = Patch();
  const size_t wait = patch.find("WAIT_REG_MEM cancelled by the command processor shutdown");
  CHECK(wait != std::string::npos);
  CHECK(patch.find("packet_cancelled_ = true;", wait) != std::string::npos);
  CHECK(Count(patch, "+        packet_cancelled_ = true;") == 1);
  CHECK(Has(patch, "       if (!worker_running_) {\n+        REXGPU_INFO(\n"));
  CHECK(Has(patch, "+        packet_cancelled_ = true;\n         return false;\n"));
  CHECK(Has(patch, "+  if (packet_cancelled_) {\n+    return false;\n+  }\n"));
  CHECK(Has(patch, "+  packet_cancelled_ = false;\n"));
  CHECK(Has(patch, "+  bool packet_cancelled_ = false;\n"));
}

}  // namespace

int main() {
  TestClassification();
  TestEveryLoopClassifiesAndKeepsTheFailurePath();
  TestWaitMarksTheCancellationOnlyWhenStopped();
  return check::Finish("packet_cancellation_tests");
}

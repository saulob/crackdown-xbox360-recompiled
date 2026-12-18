// The title's receive wait: the production slicing over the runtime's own WSAWaitForMultipleEvents and WSA events,
// with a stream event first and a VDP event second as the receive thread passes them.

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <rex/app/app.h>
#include <rex/cli.h>
#include <rex/kernel/heap.h>
#include <rex/kernel/object/kernel_thread.h>
#include <rex/kernel/object/object_table.h>
#include <rex/kernel/recompiled_module.h>
#include <rex/kernel/thread_registry.h>
#include <rex/kernel/title_runtime.h>
#include <rex/ppc/context.h>
#include <rex/ppc/image.h>
#include <rex/ppc/recompiled_code.h>

#include "be_bytes.h"
#include "setting_access.h"
#include "socket_select.h"
#include "title_runtime_support.h"

extern "C" {
REX_FUNC(__imp__NetDll_WSACreateEvent);
REX_FUNC(__imp__NetDll_WSACloseEvent);
REX_FUNC(__imp__NetDll_WSASetEvent);
REX_FUNC(__imp__NetDll_WSAResetEvent);
REX_FUNC(__imp__NetDll_WSAWaitForMultipleEvents);
}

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

using rex::kernel::KernelThread;
using rex::kernel::TitleRuntime;

constexpr uint32_t kWaitFailed = 0xFFFFFFFF;
constexpr uint32_t kTimedOut = 258;
constexpr uint32_t kStream = 0;
constexpr uint32_t kVdp = 1;

class HostApp final : public rex::app::App {
 public:
  HostApp() : App("crackdown_netwait_runtime_tests") {}
};

// The runtime's imports, called with the title's register layout.
class Imports {
 public:
  explicit Imports(TitleRuntime& runtime)
      : runtime_(runtime), base_(runtime.GetMembase().GetBase()),
        array_(runtime.GetGuestHeap().SystemHeapAlloc(65 * 4)) {}
  ~Imports() { runtime_.GetGuestHeap().SystemHeapFree(array_); }

  uint32_t Create() { return Call(__imp__NetDll_WSACreateEvent, 0); }
  bool Close(uint32_t event) { return Call(__imp__NetDll_WSACloseEvent, event) == 1; }
  bool Set(uint32_t event) { return Call(__imp__NetDll_WSASetEvent, event) == 1; }
  bool Reset(uint32_t event) { return Call(__imp__NetDll_WSAResetEvent, event) == 1; }

  uint32_t Wait(const std::vector<uint32_t>& events, bool wait_all, uint32_t milliseconds,
                const std::function<void()>& pump) {
    for (size_t i = 0; i < events.size() && i < 65; ++i) {
      crackdown::StoreBE32(runtime_.GetMembase().TranslateVirtual<uint8_t*>(array_), i * 4, events[i]);
    }
    PPCContext ctx{};
    ctx.r3.u64 = uint32_t(events.size());
    ctx.r4.u64 = array_;
    ctx.r5.u64 = wait_all ? 1 : 0;
    ctx.r6.u64 = milliseconds;
    ctx.r7.u64 = 0;
    crackdown::WaitForEventsInSlices(ctx, pump, [&] { __imp__NetDll_WSAWaitForMultipleEvents(ctx, base_); });
    EXPECT(ctx.r4.u32 == array_);
    return ctx.r3.u32;
  }

 private:
  uint32_t Call(PPCFunc* function, uint32_t argument) {
    PPCContext ctx{};
    ctx.r3.u64 = argument;
    function(ctx, base_);
    return ctx.r3.u32;
  }

  TitleRuntime& runtime_;
  uint8_t* base_;
  uint32_t array_;
};

uint32_t MillisecondsSince(std::chrono::steady_clock::time_point started) {
  return uint32_t(
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count());
}

void TestSignaledIndex(Imports& imports) {
  const std::vector<uint32_t> events = {imports.Create(), imports.Create()};
  EXPECT(events[kStream] != 0 && events[kVdp] != 0);
  const auto idle = [] {};

  EXPECT(imports.Wait(events, false, 0, idle) == kTimedOut);
  EXPECT(imports.Set(events[kStream]));
  EXPECT(imports.Wait(events, false, 1000, idle) == kStream);
  EXPECT(imports.Reset(events[kStream]));
  EXPECT(imports.Set(events[kVdp]));
  EXPECT(imports.Wait(events, false, 1000, idle) == kVdp);
  // The title's events are manual reset, so the answer stays until it resets them.
  EXPECT(imports.Wait(events, false, 0, idle) == kVdp);
  EXPECT(imports.Set(events[kStream]));
  EXPECT(imports.Wait(events, false, 1000, idle) == kStream);
  EXPECT(imports.Reset(events[kStream]));
  EXPECT(imports.Wait(events, false, 1000, idle) == kVdp);

  EXPECT(imports.Wait(events, true, 20, idle) == kTimedOut);
  EXPECT(imports.Set(events[kStream]));
  EXPECT(imports.Wait(events, true, 1000, idle) == 0);

  for (const uint32_t event : events) EXPECT(imports.Close(event));
}

void TestTimeoutPumpsAndFailures(Imports& imports) {
  const std::vector<uint32_t> events = {imports.Create(), imports.Create()};
  uint32_t pumps = 0;
  const auto count = [&] { ++pumps; };

  auto started = std::chrono::steady_clock::now();
  EXPECT(imports.Wait(events, false, 60, count) == kTimedOut);
  EXPECT(MillisecondsSince(started) >= 55);
  EXPECT(pumps > 2);

  // A receive that only a pump can complete ends the wait with that socket's index, long before its timeout.
  pumps = 0;
  started = std::chrono::steady_clock::now();
  EXPECT(imports.Wait(events, false, 30'000, [&] {
    if (++pumps == 3) EXPECT(imports.Set(events[kVdp]));
  }) == kVdp);
  EXPECT(pumps == 3);
  EXPECT(MillisecondsSince(started) < 5'000);
  EXPECT(imports.Reset(events[kVdp]));

  // So does an infinite wait.
  pumps = 0;
  EXPECT(imports.Wait(events, false, 0xFFFFFFFF, [&] {
    if (++pumps == 3) EXPECT(imports.Set(events[kStream]));
  }) == kStream);
  EXPECT(imports.Reset(events[kStream]));

  EXPECT(imports.Wait(std::vector<uint32_t>(65, events[kStream]), false, 1000, [] {}) == kWaitFailed);
  EXPECT(imports.Close(events[kVdp]));
  EXPECT(imports.Wait(events, false, 1000, [] {}) == kWaitFailed);
  EXPECT(imports.Close(events[kStream]));
}

void TestRepeatedSessions(Imports& imports) {
  for (uint32_t session = 0; session < 200; ++session) {
    const std::vector<uint32_t> events = {imports.Create(), imports.Create()};
    const uint32_t signaled = session % 2 ? kVdp : kStream;
    EXPECT(imports.Wait(events, false, 0, [] {}) == kTimedOut);
    EXPECT(imports.Set(events[signaled]));
    EXPECT(imports.Wait(events, false, 1000, [] {}) == signaled);
    for (const uint32_t event : events) EXPECT(imports.Close(event));
  }
}

}  // namespace

int main() {
  const auto user_data = std::filesystem::temp_directory_path() / "crackdown_netwait_runtime_tests";
  std::filesystem::create_directories(user_data);
  HostApp app;
  EXPECT(app.Init(rex::CLIArgList::Parse(std::vector<std::string>{"--app.root=" + user_data.string()})));
  EXPECT(crackdown::SetSettingText("title.entry", ""));

  static const PPCFuncMapping kEmptyMappings[] = {{0, nullptr}};
  rex::ppc::PPCImage image{};
  image.code_base = 0x82000000;
  image.code_size = 0x1000;
  image.image_base = 0x82000000;
  image.image_size = 0x10000;
  image.func_mappings = kEmptyMappings;
  rex::kernel::RecompiledModule code("crackdown_test_code", image);
  auto runtime = crackdown::test::MakeTitleRuntime(code);
  EXPECT(runtime);
  if (!runtime) {
    return 1;
  }
  EXPECT(runtime->Load());
  if (runtime->IsLoaded()) {
    auto body = [&runtime] {
      Imports imports(*runtime);
      TestSignaledIndex(imports);
      TestTimeoutPumpsAndFailures(imports);
      TestRepeatedSessions(imports);
    };
    auto thread = std::make_unique<KernelThread>(*runtime, 64 * 1024, 0, [&body]() -> int {
      body();
      return 0;
    });
    auto launched = runtime->GetThreadRegistry().Launch(std::move(thread));
    EXPECT(launched);
    if (launched) {
      runtime->GetThreadRegistry().GetObjectWaiter().WaitGuestObject(*launched, 0, 0, 0, nullptr);
      rex::kernel::CloseOwned(runtime->GetObjectTable(), *launched);
    }
    runtime->Unload(rex::kernel::TitleUnloadReason::kTitleExit);
  }

  std::printf("netwait_runtime_tests: %s (%d failures)\n", g_failures ? "FAILED" : "OK", g_failures);
  return g_failures ? 1 : 0;
}

// Logging across the ReXGlue library boundary with the SDK's own librexbase: the macros the Vulkan debug messenger uses
// at every log.level, "{}" with each argument kind of libstdc++'s fast path, and threads. On Linux the executable's
// std::format vtables are the ones every library binds to, so a mismatch in their size is issue #39. The last case runs a
// real TitleRuntime with a main guest thread at every log.level, after the host has already logged as the launcher does.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <format>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <rex/app/app.h>
#include <rex/cli.h>
#include <rex/kernel/object/kernel_thread.h>
#include <rex/kernel/object/object_table.h>
#include <rex/kernel/recompiled_module.h>
#include <rex/kernel/thread_registry.h>
#include <rex/kernel/title_runtime.h>
#include <rex/logging/logger.h>
#include <rex/ppc/image.h>
#include <rex/ppc/recompiled_code.h>

#include "check.h"
#include "setting_access.h"
#include "title_runtime_support.h"

#if defined(__linux__) && defined(__GLIBCXX__)
#include <dlfcn.h>
#include <link.h>
#endif

namespace {

using rex::log::Level;

struct Captured {
  Level level;
  std::string category;
  std::string text;
};

class CaptureSink final : public rex::log::ILogSink {
 public:
  void Write(const rex::log::Message& message) override {
    std::lock_guard lock(mutex_);
    messages_.push_back({message.level, std::string(message.category), std::string(message.text)});
  }
  void Flush() override {}
  std::vector<Captured> Take(bool gpu_only = true) {
    rex::GetLogger().Flush();
    std::lock_guard lock(mutex_);
    auto taken = std::exchange(messages_, {});
    for (const Captured& message : taken) {
      if (gpu_only && message.category != "gpu") {
        std::printf("  unexpected %s message: %s\n", message.category.c_str(), message.text.c_str());
        CHECK(message.category == "gpu");
      }
    }
    return taken;
  }

 private:
  std::mutex mutex_;
  std::vector<Captured> messages_;
};

std::atomic<int> g_formats{0};

struct Counted {};

}  // namespace

REXLOG_CATEGORY(title_test, "Messages of the test's own guest code")
REXLOG_TABLE(kGpuTestLog, gpu)
REXLOG_TABLE(kTitleTestLog, title_test)

template <>
struct std::formatter<Counted> : std::formatter<std::string_view> {
  auto format(const Counted&, std::format_context& context) const {
    g_formats.fetch_add(1, std::memory_order_relaxed);
    return std::formatter<std::string_view>::format("counted", context);
  }
};

namespace {

#if defined(__linux__) && defined(__GLIBCXX__)
struct Definition {
  const link_map* map = nullptr;
  size_t size = 0;
};

bool Lookup(void* handle, const char* name, Definition& out) {
  void* address = dlsym(handle, name);
  Dl_info info{};
  void* entry = nullptr;
  void* map = nullptr;
  if (address == nullptr || dladdr1(address, &info, &entry, RTLD_DL_SYMENT) == 0 || entry == nullptr ||
      dladdr1(address, &info, &map, RTLD_DL_LINKMAP) == 0) {
    return false;
  }
  out = {static_cast<const link_map*>(map), size_t(static_cast<const ElfW(Sym)*>(entry)->st_size)};
  return true;
}

std::string LoadedRexBase() {
  std::string path;
  dl_iterate_phdr(
      [](dl_phdr_info* info, size_t, void* data) {
        const std::string_view name = info->dlpi_name ? info->dlpi_name : "";
        const size_t slash = name.rfind('/');
        if (name.substr(slash == std::string_view::npos ? 0 : slash + 1).starts_with("librexbase")) {
          *static_cast<std::string*>(data) = std::string(name);
          return 1;
        }
        return 0;
      },
      &path);
  return path;
}

// Every ReXGlue module beside librexbase, with the plugins the app loads only when the game starts. A module that cannot be
// loaded here (a driver library this machine lacks) is an error: it would hide the one that matters.
void TestFormatVtablesAgree() {
  std::printf("the executable's std::format sink vtables match those of every ReXGlue module\n");
  // Instantiates the sinks here, as crackdown does, so this executable's copies are the ones bound.
  CHECK(std::format("{}", std::string(300, 'v')).size() == 300);
  const std::filesystem::path rexbase = LoadedRexBase();
  CHECK(!rexbase.empty());
  if (rexbase.empty()) {
    return;
  }
  constexpr const char* kSeqSink =
      "_ZTVNSt8__format9_Seq_sinkINSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEEEE";
  constexpr const char* kIterSink = "_ZTVNSt8__format10_Iter_sinkIcNS_9_Sink_iterIcEEEE";
  int modules = 0;
  int interposed = 0;
  bool gpu_plugin = false;
  for (const auto& entry : std::filesystem::directory_iterator(rexbase.parent_path())) {
    const std::string file = entry.path().filename().string();
    if (!file.starts_with("librex") || !file.ends_with(".so")) {
      continue;
    }
    void* handle = dlopen(entry.path().c_str(), RTLD_NOW);
    if (handle == nullptr) {
      std::printf("  %s: %s\n", file.c_str(), dlerror());
    }
    CHECK(handle != nullptr);
    if (handle == nullptr) {
      continue;
    }
    ++modules;
    gpu_plugin |= file.starts_with("librexgpu-xenos-vulkan");
    link_map* map = nullptr;
    CHECK(dlinfo(handle, RTLD_DI_LINKMAP, &map) == 0 && map != nullptr);
    for (const char* name : {kSeqSink, kIterSink}) {
      Definition own;
      Definition bound;
      // dlsym on a handle also searches its dependencies; only the module's own copy says what it was compiled for.
      if (map == nullptr || !Lookup(handle, name, own) || own.map != map) {
        continue;
      }
      CHECK(Lookup(RTLD_DEFAULT, name, bound));
      if (bound.size != own.size) {
        std::printf("  %s: %s: bound copy is %zu bytes, the module was compiled for %zu\n", file.c_str(), name, bound.size,
                    own.size);
      }
      CHECK(bound.size == own.size);
      interposed += bound.map != own.map;
    }
    // Left loaded: the modules keep thread-local state and are never unloaded by the app either.
  }
  std::printf("  %d modules, %d sink vtables taken from another module\n", modules, interposed);
  CHECK(modules > 1 && gpu_plugin);
  // Without this the test would not exercise the interposition that crashed issue #39.
  CHECK(interposed > 0);
}
#endif

constexpr Level kEmitted[] = {Level::kTrace, Level::kDebug, Level::kInfo, Level::kWarn, Level::kError};

template <typename Arg>
void EmitAtEveryLevel(const Arg& arg) {
  REXGPU_TRACE("{}", arg);
  REXGPU_DEBUG("{}", arg);
  REXGPU_INFO("{}", arg);
  REXGPU_WARN("{}", arg);
  REXGPU_ERROR("{}", arg);
}

void TestEveryThreshold(CaptureSink& sink) {
  std::printf("log.level trace, debug, info, warn and error: \"{}\" at every level, formatted only when written\n");
  auto& setting = rex::GetLogger().level;
  const std::pair<const char*, Level> thresholds[] = {{"trace", Level::kTrace}, {"debug", Level::kDebug},
                                                      {"info", Level::kInfo},   {"warn", Level::kWarn},
                                                      {"error", Level::kError}};
  for (const auto& [name, threshold] : thresholds) {
    CHECK(setting.SetText(rex::SettingLayer::kRuntime, name).has_value());
    g_formats.store(0);
    EmitAtEveryLevel(Counted{});
    const std::string driver = std::format("Vulkan {} (General, ID 0): {}", name, std::string(1500, 'd'));
    EmitAtEveryLevel(driver);
    std::vector<Level> written;
    for (Level level : kEmitted) {
      if (level >= threshold) {
        written.push_back(level);
      }
    }
    const auto messages = sink.Take();
    CHECK(g_formats.load() == int(written.size()));
    CHECK(messages.size() == 2 * written.size());
    if (messages.size() != 2 * written.size()) {
      std::printf("  threshold %s: %zu messages, expected %zu\n", name, messages.size(), 2 * written.size());
      continue;
    }
    for (size_t index = 0; index < written.size(); ++index) {
      const Captured& counted = messages[index];
      const Captured& text = messages[written.size() + index];
      CHECK(counted.level == written[index] && counted.text == "counted" && counted.category == "gpu");
      CHECK(text.level == written[index] && text.text == driver);
    }
  }
  // log_level = "0" is not a level: the setting refuses it and the previous level stays.
  CHECK(!setting.SetText(rex::SettingLayer::kRuntime, "0").has_value());
  CHECK(rex::log::gpu.IsEnabled(Level::kError) && !rex::log::gpu.IsEnabled(Level::kWarn));
  CHECK(setting.SetText(rex::SettingLayer::kRuntime, "info").has_value());
  CHECK(rex::log::gpu.IsEnabled(Level::kInfo) && !rex::log::gpu.IsEnabled(Level::kDebug));
}

void TestFastPathArguments(CaptureSink& sink) {
  std::printf("\"{}\" with strings, integers, bool and char, and driver-like messages, arrives verbatim\n");
  const std::string driver =
      "Vulkan Warning (General, ID 0: Loader Message): loader_scan_for_implicit_layers: "
      "VK_LAYER_MESA_device_select { \"file_format_version\" : \"1.0.0\" } " +
      std::string(2000, 'd');
  const std::string long_text(70000, 'L');
  const std::string braces = "{} {{ }} {0} {:>9} %s %n";
  const std::string utf8 = "Vulkan a\xC3\xA7\xC3\xA3o \xE2\x9C\x93 GPU 0x1002";
  REXGPU_WARN("{}", driver);
  REXGPU_WARN("{}", long_text);
  REXGPU_WARN("{}", std::string());
  REXGPU_WARN("{}", braces);
  REXGPU_WARN("{}", std::string_view(utf8));
  REXGPU_WARN("{}", braces.c_str());
  REXGPU_WARN("{}", 42);
  REXGPU_WARN("{}", -9223372036854775807LL - 1);
  REXGPU_WARN("{}", 18446744073709551615ULL);
  REXGPU_WARN("{}", true);
  REXGPU_WARN("{}", false);
  REXGPU_WARN("{}", 'x');
  REXGPU_WARN("{} {:>6} {:#x}", "two", 42, 255u);
  const std::vector<std::string> expected = {driver, long_text, "", braces, utf8, braces,
                                             "42", "-9223372036854775808", "18446744073709551615",
                                             "true", "false", "x", "two     42 0xff"};
  const auto messages = sink.Take();
  CHECK(messages.size() == expected.size());
  for (size_t index = 0; index < std::min(messages.size(), expected.size()); ++index) {
    if (messages[index].text != expected[index]) {
      std::printf("  message %zu differs (%zu bytes, expected %zu)\n", index, messages[index].text.size(),
                  expected[index].size());
    }
    CHECK(messages[index].text == expected[index]);
    CHECK(messages[index].level == Level::kWarn);
  }
}

void TestConcurrentWriters(CaptureSink& sink) {
  std::printf("eight threads write through librexbase at once\n");
  constexpr int kThreads = 8;
  constexpr int kPerThread = 250;
  std::vector<std::thread> threads;
  for (int thread = 0; thread < kThreads; ++thread) {
    threads.emplace_back([thread] {
      for (int index = 0; index < kPerThread; ++index) {
        REXGPU_WARN("{}", std::format("thread {} message {} {}", thread, index, std::string(200 + index % 97, 'x')));
      }
    });
  }
  for (auto& thread : threads) {
    thread.join();
  }
  std::vector<std::string> expected;
  for (int thread = 0; thread < kThreads; ++thread) {
    for (int index = 0; index < kPerThread; ++index) {
      expected.push_back(std::format("thread {} message {} {}", thread, index, std::string(200 + index % 97, 'x')));
    }
  }
  std::vector<std::string> actual;
  for (auto& message : sink.Take()) {
    actual.push_back(std::move(message.text));
  }
  std::ranges::sort(expected);
  std::ranges::sort(actual);
  CHECK(actual == expected);
}

void EmitTitleText(const std::string& text) {
  REXLOG_CAT_TRACE(rex::log::title_test, "{}", text);
  REXLOG_CAT_DEBUG(rex::log::title_test, "{}", text);
  REXLOG_CAT_INFO(rex::log::title_test, "{}", text);
  REXLOG_CAT_WARN(rex::log::title_test, "{}", text);
  REXLOG_CAT_ERROR(rex::log::title_test, "{}", text);
}

constexpr uint32_t kCodeBase = 0x82000000;
constexpr uint32_t kMainEntry = kCodeBase + 0x100;
std::atomic<int> g_guest_runs{0};

// The first guest thread: logs as the kernel, XAM and the GPU plugin do on the title's behalf.
REX_RECOMPILED_CODE_SECTION REX_FUNC(GuestMain) {
  static_cast<void>(ctx);
  static_cast<void>(base);
  EmitTitleText("guest running");
  g_guest_runs.fetch_add(1);
}

const PPCFuncMapping kMappings[] = {{kMainEntry, GuestMain}, {0, nullptr}};

class HostApp final : public rex::app::App {
 public:
  HostApp() : App("crackdown_log_abi_runtime_tests") {}
};

// The module outlives its runtime and serves the next one, as when the launcher starts the game again.
void TestGuestLaunchAtEveryThreshold(CaptureSink& sink, const std::filesystem::path& root) {
  std::printf("TitleRuntime load, first guest thread and teardown at every log.level\n");
  HostApp app;
  const bool started = bool(app.Init(rex::CLIArgList::Parse(std::vector<std::string>{"--app.root=" + root.string()})));
  CHECK(started);
  if (!started) {
    return;
  }
  CHECK(rex::GetLogger().AddCategories(rex::log::kTitleTestLog).has_value());
  CHECK(crackdown::SetSettingText("title.entry", ""));
  CHECK(bool(rex::ppc::AddRecompiledCode(REX_RECOMPILED_CODE())));
  rex::ppc::PPCImage image{};
  image.code_base = kCodeBase;
  image.code_size = 0x1000;
  image.image_base = kCodeBase;
  image.image_size = 0x10000;
  image.func_mappings = kMappings;
  rex::kernel::RecompiledModule code("crackdown_test_code", image);
  size_t threshold = 0;
  for (const char* name : {"trace", "debug", "info", "warn", "error"}) {
    CHECK(rex::GetLogger().level.SetText(rex::SettingLayer::kRuntime, name).has_value());
    EmitTitleText("launcher running");
    const int before = g_guest_runs.load();
    sink.Take(false);
    {
      auto runtime = crackdown::test::MakeTitleRuntime(code);
      const bool loaded = runtime && runtime->Load();
      CHECK(loaded);
      if (!loaded) {
        break;
      }
      auto thread = std::make_unique<rex::kernel::KernelThread>(*runtime, 64 * 1024, 0, kMainEntry, 0, 0, true, true);
      const auto handle = runtime->GetThreadRegistry().Launch(std::move(thread));
      CHECK(bool(handle));
      if (handle) {
        runtime->GetThreadRegistry().GetObjectWaiter().WaitGuestObject(*handle, 0, 0, 0, nullptr);
        rex::kernel::CloseOwned(runtime->GetObjectTable(), *handle);
      }
    }
    CHECK(g_guest_runs.load() == before + 1);
    size_t from_guest = 0;
    for (const Captured& message : sink.Take(false)) {
      from_guest += message.text == "guest running";
    }
    if (from_guest != std::size(kEmitted) - threshold) {
      std::printf("  log.level %s: %zu guest messages, expected %zu\n", name, from_guest, std::size(kEmitted) - threshold);
    }
    CHECK(from_guest == std::size(kEmitted) - threshold);
    ++threshold;
  }
  rex::GetLogger().RemoveCategories(rex::log::kTitleTestLog);
  app.Shutdown();
}

}  // namespace

int main() {
#if defined(__linux__) && defined(__GLIBCXX__)
  TestFormatVtablesAgree();
#endif
  CHECK(rex::GetLogger().AddCategories(rex::log::kGpuTestLog).has_value());
  CaptureSink sink;
  {
    const rex::ScopeGuard attached = rex::GetLogger().AddSink(sink);
    sink.Take(false);  // AddSink replays what the logger buffered before the sink existed
    TestEveryThreshold(sink);
    TestFastPathArguments(sink);
    TestConcurrentWriters(sink);
  }
  // rexgpu brings the real category when the app loads it.
  rex::GetLogger().RemoveCategories(rex::log::kGpuTestLog);
  {
    const auto root = std::filesystem::temp_directory_path() /
                      std::format("crackdown_log_abi_runtime_tests_{}",
                                  std::chrono::steady_clock::now().time_since_epoch().count());
    CHECK(std::filesystem::create_directory(root));
    {
      const rex::ScopeGuard attached = rex::GetLogger().AddSink(sink);
      TestGuestLaunchAtEveryThreshold(sink, root);
    }
    std::error_code error;
    std::filesystem::remove_all(root, error);
  }
  return check::Finish("log ABI runtime tests");
}

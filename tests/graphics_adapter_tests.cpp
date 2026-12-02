#include <cstdio>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <windows.h>

#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>
#endif

#include "check.h"
#include "graphics_adapters.h"

using namespace crackdown;

namespace {

void TestValues() {
  CHECK(!ParseGraphicsAdapter("auto"));
  CHECK(!ParseGraphicsAdapter(""));
  CHECK(!ParseGraphicsAdapter("-1"));
  CHECK(!ParseGraphicsAdapter("1x"));
  CHECK(!ParseGraphicsAdapter("Intel"));
  CHECK(ParseGraphicsAdapter("0") == 0);
  CHECK(ParseGraphicsAdapter("12") == 12);

  const std::vector<GraphicsAdapter> adapters = {{0, "NVIDIA GeForce RTX 4070"}, {1, "Intel UHD Graphics 730"}};
  CHECK(ResolveGraphicsAdapter("auto", adapters) == 0);
  CHECK(ResolveGraphicsAdapter("", adapters) == 0);
  CHECK(ResolveGraphicsAdapter("0", adapters) == 0);
  CHECK(ResolveGraphicsAdapter("1", adapters) == 1);
  CHECK(ResolveGraphicsAdapter("2", adapters) == 0);
  CHECK(!ResolveGraphicsAdapter("1", {}));
  CHECK(!ResolveGraphicsAdapter("auto", {}));
  // The index is the DXGI one, not the position in the list.
  const std::vector<GraphicsAdapter> gap = {{1, "A"}, {3, "B"}};
  CHECK(ResolveGraphicsAdapter("3", gap) == 3);
  CHECK(ResolveGraphicsAdapter("0", gap) == 1);
  CHECK(ResolveGraphicsAdapter("auto", gap) == 1);

  const std::vector<GraphicsAdapter> single = {{0, "Only GPU"}};
  CHECK(ResolveGraphicsAdapter("auto", single) == 0);
  CHECK(ResolveGraphicsAdapter("4", single) == 0);

  auto options = GraphicsAdapterOptions(adapters);
  CHECK(options.size() == 2);
  CHECK(options[0].first == "0" && options[0].second == "NVIDIA GeForce RTX 4070");
  CHECK(options[1].first == "1" && options[1].second == "Intel UHD Graphics 730");
  for (const auto& [value, label] : options) {
    CHECK(value != "auto" && label.find("Automatic") == std::string::npos);
  }
  CHECK(GraphicsAdapterOptions(single).size() == 1);
  CHECK(GraphicsAdapterOptions({}).empty());
  options = GraphicsAdapterOptions({{0, "Same"}, {1, "Same"}});
  CHECK(options[0].second == "Same (0)" && options[1].second == "Same (1)");

  // Default metadata fields remain zeroed/empty when omitted from aggregate initializers.
  CHECK(adapters[0].vendor_id == 0 && adapters[0].device_id == 0);
  CHECK(adapters[0].dedicated_vram_bytes == 0 && adapters[0].available_vram_bytes == 0);
  CHECK(adapters[0].driver_version.empty());

  // Explicit metadata does not alter adapter resolution or UI labels.
  const std::vector<GraphicsAdapter> with_meta = {
      {0, "Test GPU A", 0x10DE, 0x2684, 8ull << 30, 6ull << 30, "32.0.15.6603"},
      {2, "Test GPU B", 0x1002, 0x744C, 16ull << 30, 12ull << 30, "31.0.24033.1003"},
  };
  CHECK(ResolveGraphicsAdapter("2", with_meta) == 2);
  CHECK(with_meta[0].driver_version == "32.0.15.6603");
  CHECK(with_meta[1].vendor_id == 0x1002 && with_meta[1].dedicated_vram_bytes == (16ull << 30));
}

#if defined(_WIN32)
// ReXGlue opens d3d12_adapter = N as the Nth adapter of EnumAdapters1.
void TestEnumerationMatchesRuntime() {
  const std::vector<GraphicsAdapter> adapters = ListGraphicsAdapters();
  for (const GraphicsAdapter& adapter : adapters) {
    std::printf("  %d  %s\n", adapter.index, adapter.name.c_str());
  }
  CHECK(!adapters.empty());
  Microsoft::WRL::ComPtr<IDXGIFactory2> factory;
  CHECK(SUCCEEDED(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory))));
  if (!factory) {
    return;
  }
  for (size_t i = 0; i < adapters.size(); ++i) {
    CHECK(i == 0 || adapters[i].index > adapters[i - 1].index);
    Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
    CHECK(factory->EnumAdapters1(UINT(adapters[i].index), &adapter) == S_OK);
    DXGI_ADAPTER_DESC1 desc;
    CHECK(adapter && SUCCEEDED(adapter->GetDesc1(&desc)) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE));
    CHECK(adapters[i].vendor_id == desc.VendorId && adapters[i].device_id == desc.DeviceId);
  }
}
#elif defined(CRACKDOWN_FAKE_VULKAN_LIB)
void TestVulkanEnumeration() {
  setenv("CRACKDOWN_FAKE_VULKAN", "cpu:llvmpipe;integrated:AMD Custom GPU 0405;discrete:AMD Radeon RX 7800 XT", 1);
  unsetenv("CRACKDOWN_FAKE_VULKAN_FAIL");
  unsetenv("MESA_VK_DEVICE_SELECT");
  unsetenv("DRI_PRIME");
  unsetenv("VK_LOADER_DEVICE_SELECT");
  unsetenv("__NV_PRIME_RENDER_OFFLOAD");
  const std::vector<GraphicsAdapter> adapters = ListVulkanAdapters(CRACKDOWN_FAKE_VULKAN_LIB);
  CHECK(adapters.size() == 2);
  if (adapters.size() == 2) {
    CHECK(adapters[0].index == 2 && adapters[0].name == "AMD Radeon RX 7800 XT");
    CHECK(adapters[1].index == 1 && adapters[1].name == "AMD Custom GPU 0405");
    CHECK(adapters[0].dedicated_vram_bytes == (uint64_t(4) << 30));
    CHECK(!adapters[0].driver_version.empty());
  }
  // When an environment device-selection variable is set, preserve the loader's order.
  setenv("MESA_VK_DEVICE_SELECT", "1002:163f", 1);
  const std::vector<GraphicsAdapter> env_adapters = ListVulkanAdapters(CRACKDOWN_FAKE_VULKAN_LIB);
  CHECK(env_adapters.size() == 2);
  if (env_adapters.size() == 2) {
    CHECK(env_adapters[0].index == 1 && env_adapters[0].name == "AMD Custom GPU 0405");
    CHECK(env_adapters[1].index == 2 && env_adapters[1].name == "AMD Radeon RX 7800 XT");
  }
  unsetenv("MESA_VK_DEVICE_SELECT");
  setenv("CRACKDOWN_FAKE_VULKAN_FAIL", "create", 1);
  CHECK(ListVulkanAdapters(CRACKDOWN_FAKE_VULKAN_LIB).empty());
  unsetenv("CRACKDOWN_FAKE_VULKAN_FAIL");
  unsetenv("CRACKDOWN_FAKE_VULKAN");
}
#endif

}  // namespace

int main() {
  TestValues();
#if defined(_WIN32)
  TestEnumerationMatchesRuntime();
#elif defined(CRACKDOWN_FAKE_VULKAN_LIB)
  TestVulkanEnumeration();
#endif
  return check::Finish("graphics_adapter_tests");
}

#include "graphics_adapters.h"

#if defined(_WIN32)

#include <windows.h>

#include <cstdio>

#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

namespace crackdown {
namespace {

using CreateDeviceFunction = HRESULT(WINAPI*)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**);

std::string Utf8Name(const wchar_t* text) {
  const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
  if (size <= 1) {
    return {};
  }
  std::string name(size_t(size - 1), '\0');
  WideCharToMultiByte(CP_UTF8, 0, text, -1, name.data(), size, nullptr, nullptr);
  return name;
}

std::string QueryDriverVersion(IDXGIAdapter1* adapter) {
  LARGE_INTEGER umd{};
  if (!adapter || FAILED(adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &umd))) {
    return {};
  }
  char buf[48];
  std::snprintf(buf, sizeof(buf), "%u.%u.%u.%u",
                static_cast<unsigned>(HIWORD(umd.HighPart)),
                static_cast<unsigned>(LOWORD(umd.HighPart)),
                static_cast<unsigned>(HIWORD(umd.LowPart)),
                static_cast<unsigned>(LOWORD(umd.LowPart)));
  return buf;
}

uint64_t QueryAvailableVram(IDXGIAdapter1* adapter) {
  Microsoft::WRL::ComPtr<IDXGIAdapter3> adapter3;
  if (!adapter || FAILED(adapter->QueryInterface(IID_PPV_ARGS(&adapter3)))) {
    return 0;
  }
  DXGI_QUERY_VIDEO_MEMORY_INFO info{};
  if (FAILED(adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info))) {
    return 0;
  }
  return info.Budget > info.CurrentUsage ? (info.Budget - info.CurrentUsage) : 0;
}

}  // namespace

std::vector<GraphicsAdapter> ListGraphicsAdapters() {
  std::vector<GraphicsAdapter> adapters;
  const HMODULE d3d12 = LoadLibraryExW(L"d3d12.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  const auto create_device =
      d3d12 ? reinterpret_cast<CreateDeviceFunction>(GetProcAddress(d3d12, "D3D12CreateDevice")) : nullptr;
  Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
  if (!create_device || FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
    return adapters;
  }
  Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
  for (UINT index = 0; factory->EnumAdapters1(index, &adapter) == S_OK; ++index, adapter.Reset()) {
    DXGI_ADAPTER_DESC1 desc;
    if (FAILED(adapter->GetDesc1(&desc)) || (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) ||
        FAILED(create_device(adapter.Get(), D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), nullptr))) {
      continue;
    }
    GraphicsAdapter entry{};
    entry.index = int(index);
    entry.name = Utf8Name(desc.Description);
    entry.vendor_id = desc.VendorId;
    entry.device_id = desc.DeviceId;
    entry.dedicated_vram_bytes = static_cast<uint64_t>(desc.DedicatedVideoMemory);
    entry.available_vram_bytes = QueryAvailableVram(adapter.Get());
    entry.driver_version = QueryDriverVersion(adapter.Get());
    adapters.push_back(std::move(entry));
  }
  return adapters;
}

}  // namespace crackdown

#else

#include <dlfcn.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include <vulkan/vulkan_core.h>

namespace crackdown {
namespace {

bool IsVulkanDeviceSelectedByEnvironment() {
  for (const char* name : {"DRI_PRIME", "MESA_VK_DEVICE_SELECT", "VK_LOADER_DEVICE_SELECT",
                           "__NV_PRIME_RENDER_OFFLOAD"}) {
    const char* value = std::getenv(name);
    if (value && *value) {
      return true;
    }
  }
  return false;
}

struct VulkanDeviceRecord {
  GraphicsAdapter adapter;
  int rank = 0;
};

int DeviceTypeRank(VkPhysicalDeviceType type) {
  switch (type) {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
      return 3;
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
      return 2;
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:
      return 1;
    default:
      return 0;
  }
}

std::string FormatVulkanDriverVersion(uint32_t vendor_id, uint32_t driver_version) {
  char buf[48];
  if (vendor_id == 0x10DE) {
    std::snprintf(buf, sizeof(buf), "%u.%u.%u.%u",
                  (driver_version >> 22) & 0x3FFu,
                  (driver_version >> 14) & 0xFFu,
                  (driver_version >> 6) & 0xFFu,
                  driver_version & 0x3Fu);
  } else {
    std::snprintf(buf, sizeof(buf), "%u.%u.%u",
                  VK_API_VERSION_MAJOR(driver_version),
                  VK_API_VERSION_MINOR(driver_version),
                  VK_API_VERSION_PATCH(driver_version));
  }
  return buf;
}

std::vector<VulkanDeviceRecord> EnumerateVulkanDevices(const char* library_name) {
  std::vector<VulkanDeviceRecord> devices;
  if (!library_name || !*library_name) {
    return devices;
  }
  void* const library = dlopen(library_name, RTLD_NOW | RTLD_LOCAL);
  if (library == nullptr) {
    return devices;
  }
  const auto get_proc = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(library, "vkGetInstanceProcAddr"));
  const auto create =
      get_proc ? reinterpret_cast<PFN_vkCreateInstance>(get_proc(nullptr, "vkCreateInstance")) : nullptr;
  if (create == nullptr) {
    dlclose(library);
    return devices;
  }
  VkApplicationInfo application{};
  application.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
  application.apiVersion = VK_API_VERSION_1_0;
  VkInstanceCreateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
  info.pApplicationInfo = &application;
  VkInstance instance = VK_NULL_HANDLE;
  if (create(&info, nullptr, &instance) != VK_SUCCESS || instance == VK_NULL_HANDLE) {
    dlclose(library);
    return devices;
  }
  const auto enumerate =
      reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(get_proc(instance, "vkEnumeratePhysicalDevices"));
  const auto properties_of = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(
      get_proc(instance, "vkGetPhysicalDeviceProperties"));
  const auto mem_properties_of = reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties>(
      get_proc(instance, "vkGetPhysicalDeviceMemoryProperties"));
  const auto destroy = reinterpret_cast<PFN_vkDestroyInstance>(get_proc(instance, "vkDestroyInstance"));
  uint32_t count = 0;
  if (enumerate != nullptr && properties_of != nullptr && enumerate(instance, &count, nullptr) == VK_SUCCESS &&
      count > 0) {
    std::vector<VkPhysicalDevice> physical(count);
    if (enumerate(instance, &count, physical.data()) == VK_SUCCESS || count > 0) {
      for (uint32_t index = 0; index < count && index < physical.size(); ++index) {
        VkPhysicalDeviceProperties properties{};
        properties_of(physical[index], &properties);
        if (properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU) {
          continue;
        }
        GraphicsAdapter entry{};
        entry.index = int(index);
        entry.name = properties.deviceName;
        entry.vendor_id = properties.vendorID;
        entry.device_id = properties.deviceID;
        entry.driver_version = FormatVulkanDriverVersion(properties.vendorID, properties.driverVersion);
        if (mem_properties_of != nullptr) {
          VkPhysicalDeviceMemoryProperties mem{};
          mem_properties_of(physical[index], &mem);
          for (uint32_t h = 0; h < mem.memoryHeapCount && h < VK_MAX_MEMORY_HEAPS; ++h) {
            if ((mem.memoryHeaps[h].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0) {
              entry.dedicated_vram_bytes += static_cast<uint64_t>(mem.memoryHeaps[h].size);
            }
          }
        }
        devices.push_back({std::move(entry), DeviceTypeRank(properties.deviceType)});
      }
    }
  }
  if (destroy != nullptr) {
    destroy(instance, nullptr);
  }
  dlclose(library);
  if (!IsVulkanDeviceSelectedByEnvironment()) {
    std::stable_sort(devices.begin(), devices.end(),
                     [](const VulkanDeviceRecord& a, const VulkanDeviceRecord& b) { return a.rank > b.rank; });
  }
  return devices;
}

constexpr char kVulkanLoader[] = "libvulkan.so.1";

}  // namespace

std::vector<GraphicsAdapter> ListVulkanAdapters(const char* library) {
  std::vector<GraphicsAdapter> adapters;
  for (VulkanDeviceRecord& record : EnumerateVulkanDevices(library)) {
    adapters.push_back(std::move(record.adapter));
  }
  return adapters;
}

std::vector<GraphicsAdapter> ListGraphicsAdapters() {
  return ListVulkanAdapters(kVulkanLoader);
}

}  // namespace crackdown

#endif

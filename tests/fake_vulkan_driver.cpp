// Stand-in for libvulkan.so.1 loaded by graphics_adapter_tests on Linux.
// Devices come from CRACKDOWN_FAKE_VULKAN ("type:name" entries separated by ';').
// CRACKDOWN_FAKE_VULKAN_FAIL=create forces vkCreateInstance to fail.

#include <vulkan/vulkan_core.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

struct FakeDevice {
  VkPhysicalDeviceType type;
  std::string name;
};

std::vector<FakeDevice> Devices() {
  std::vector<FakeDevice> devices;
  const char* spec = std::getenv("CRACKDOWN_FAKE_VULKAN");
  if (spec == nullptr) {
    return devices;
  }
  const std::string text = spec;
  size_t start = 0;
  while (start <= text.size()) {
    size_t end = text.find(';', start);
    if (end == std::string::npos) {
      end = text.size();
    }
    const std::string entry = text.substr(start, end - start);
    const size_t colon = entry.find(':');
    if (colon != std::string::npos) {
      const std::string kind = entry.substr(0, colon);
      VkPhysicalDeviceType type = VK_PHYSICAL_DEVICE_TYPE_OTHER;
      if (kind == "discrete") type = VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
      if (kind == "integrated") type = VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;
      if (kind == "virtual") type = VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU;
      if (kind == "cpu") type = VK_PHYSICAL_DEVICE_TYPE_CPU;
      devices.push_back({type, entry.substr(colon + 1)});
    }
    start = end + 1;
  }
  return devices;
}

VkResult VKAPI_CALL CreateInstance(const VkInstanceCreateInfo*, const VkAllocationCallbacks*, VkInstance* instance) {
  const char* fail = std::getenv("CRACKDOWN_FAKE_VULKAN_FAIL");
  if (fail != nullptr && std::strcmp(fail, "create") == 0) {
    return VK_ERROR_INCOMPATIBLE_DRIVER;
  }
  *instance = reinterpret_cast<VkInstance>(std::uintptr_t(1));
  return VK_SUCCESS;
}

void VKAPI_CALL DestroyInstance(VkInstance, const VkAllocationCallbacks*) {}

VkResult VKAPI_CALL EnumeratePhysicalDevices(VkInstance, uint32_t* count, VkPhysicalDevice* out) {
  const std::vector<FakeDevice> devices = Devices();
  if (out == nullptr) {
    *count = uint32_t(devices.size());
    return VK_SUCCESS;
  }
  const uint32_t written = *count < devices.size() ? *count : uint32_t(devices.size());
  for (uint32_t i = 0; i < written; ++i) {
    out[i] = reinterpret_cast<VkPhysicalDevice>(std::uintptr_t(i + 1));
  }
  *count = written;
  return written < devices.size() ? VK_INCOMPLETE : VK_SUCCESS;
}

void VKAPI_CALL GetPhysicalDeviceProperties(VkPhysicalDevice device, VkPhysicalDeviceProperties* properties) {
  const std::vector<FakeDevice> devices = Devices();
  const size_t index = reinterpret_cast<std::uintptr_t>(device) - 1;
  *properties = {};
  if (index >= devices.size()) {
    return;
  }
  properties->deviceType = devices[index].type;
  properties->vendorID = 0x1002 + uint32_t(index);
  properties->deviceID = 0x163F + uint32_t(index);
  properties->driverVersion = VK_MAKE_API_VERSION(0, 24, 2, 1);
  std::strncpy(properties->deviceName, devices[index].name.c_str(), VK_MAX_PHYSICAL_DEVICE_NAME_SIZE - 1);
}

void VKAPI_CALL GetPhysicalDeviceMemoryProperties(VkPhysicalDevice, VkPhysicalDeviceMemoryProperties* mem) {
  *mem = {};
  mem->memoryHeapCount = 1;
  mem->memoryHeaps[0].size = uint64_t(4) << 30;
  mem->memoryHeaps[0].flags = VK_MEMORY_HEAP_DEVICE_LOCAL_BIT;
}

}  // namespace

extern "C" __attribute__((visibility("default"))) PFN_vkVoidFunction vkGetInstanceProcAddr(VkInstance, const char* name) {
  const std::string function = name;
  if (function == "vkCreateInstance") return reinterpret_cast<PFN_vkVoidFunction>(CreateInstance);
  if (function == "vkDestroyInstance") return reinterpret_cast<PFN_vkVoidFunction>(DestroyInstance);
  if (function == "vkEnumeratePhysicalDevices") return reinterpret_cast<PFN_vkVoidFunction>(EnumeratePhysicalDevices);
  if (function == "vkGetPhysicalDeviceProperties") return reinterpret_cast<PFN_vkVoidFunction>(GetPhysicalDeviceProperties);
  if (function == "vkGetPhysicalDeviceMemoryProperties")
    return reinterpret_cast<PFN_vkVoidFunction>(GetPhysicalDeviceMemoryProperties);
  return nullptr;
}

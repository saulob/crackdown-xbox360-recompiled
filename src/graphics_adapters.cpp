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

namespace crackdown {

std::vector<GraphicsAdapter> ListGraphicsAdapters() {
  return {};
}

}  // namespace crackdown

#endif

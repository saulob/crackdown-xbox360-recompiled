#pragma once

// The DLL names a built program imports, read from the file without running it. Include <windows.h> first.

#include <cctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace pe_imports {

inline std::vector<std::string> ImportedLibraries(const std::filesystem::path& executable) {
  std::vector<std::string> names;
  std::ifstream file(executable, std::ios::binary);
  const std::string image{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
  const auto* base = reinterpret_cast<const unsigned char*>(image.data());
  if (image.size() < sizeof(IMAGE_DOS_HEADER)) {
    return names;
  }
  const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
  if (dos->e_magic != IMAGE_DOS_SIGNATURE || size_t(dos->e_lfanew) + sizeof(IMAGE_NT_HEADERS64) > image.size()) {
    return names;
  }
  const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
  const IMAGE_DATA_DIRECTORY imports = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
  const IMAGE_SECTION_HEADER* sections = IMAGE_FIRST_SECTION(nt);
  auto to_offset = [&](DWORD rva) -> size_t {
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
      const IMAGE_SECTION_HEADER& section = sections[i];
      if (rva >= section.VirtualAddress && rva < section.VirtualAddress + section.Misc.VirtualSize) {
        return size_t(section.PointerToRawData + (rva - section.VirtualAddress));
      }
    }
    return image.size();
  };
  for (size_t at = to_offset(imports.VirtualAddress); imports.Size && at + sizeof(IMAGE_IMPORT_DESCRIPTOR) <= image.size();
       at += sizeof(IMAGE_IMPORT_DESCRIPTOR)) {
    const auto* descriptor = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + at);
    if (descriptor->Name == 0) {
      break;
    }
    const size_t name = to_offset(descriptor->Name);
    if (name < image.size()) {
      names.emplace_back(image.c_str() + name);
    }
  }
  return names;
}

inline bool IsSystemLibrary(std::string name) {
  for (char& c : name) {
    c = char(std::tolower(static_cast<unsigned char>(c)));
  }
  static const char* kSystem[] = {"kernel32.dll", "shell32.dll", "user32.dll", "advapi32.dll", "ntdll.dll",
                                  "shlwapi.dll", "ole32.dll", "bcrypt.dll"};
  if (name.rfind("api-ms-win-", 0) == 0) {
    return true;
  }
  for (const char* system : kSystem) {
    if (name == system) {
      return true;
    }
  }
  return false;
}

}  // namespace pe_imports

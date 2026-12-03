// The Windows Release build fixes of the ReXGlue v0.12 migration: the launcher standard, the VsDevCmd command line, the
// SDL3 linker options and the toml++ headers the SDK no longer installs.
#include <filesystem>
#include <regex>
#include <string>

#include "check.h"

namespace {

using check::ReadText;

const std::filesystem::path kRoot = CRACKDOWN_REPO_ROOT;

bool Has(const std::string& text, const char* needle) {
  return text.find(needle) != std::string::npos;
}

std::string Patch(const char* prefix) {
  for (const auto& entry : std::filesystem::directory_iterator(CRACKDOWN_PATCH_DIR)) {
    if (entry.path().filename().string().rfind(prefix, 0) == 0) return ReadText(entry.path());
  }
  return {};
}

void TestLauncherUsesTheProjectStandard() {
  const std::string cmake = ReadText(kRoot / "cmake/crackdown_launcher.cmake");
  CHECK(!cmake.empty());
  CHECK(!std::regex_search(cmake, std::regex("CXX_STANDARD\\s+17")));
  CHECK(Has(cmake, "set_target_properties(trg_launcher PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)"));

  std::string trg_patch;
  for (const auto& entry : std::filesystem::directory_iterator(kRoot / "patches/trg-launcher")) {
    if (entry.path().filename().string().rfind("0016-", 0) == 0) trg_patch = ReadText(entry.path());
  }
  CHECK(Has(trg_patch, "src/platform.cpp"));
  CHECK(Has(trg_patch, "+  const auto p = Utf8Path(utf8_path);"));
  CHECK(Has(trg_patch, "-  const auto p = std::filesystem::u8path(utf8_path);"));
}

void TestVsDevCmdRunsWithAShortPath() {
  const std::string common = ReadText(kRoot / "tools/build-common.ps1");
  const size_t function = common.find("function Import-BuildEnvironment");
  CHECK(function != std::string::npos);
  const std::string body = common.substr(function);
  const size_t minimal = body.find("$env:PATH = \"$system32;");
  const size_t run = body.find("cmd.exe /c");
  const size_t merge = body.find("Join-PathEntries @($env:PATH, $userPath)");
  CHECK(minimal != std::string::npos && run != std::string::npos && merge != std::string::npos);
  CHECK(minimal < run && run < merge);
  CHECK(Has(common, "function Join-PathEntries"));
}

void TestSdl3SkipsElfLinkerOptionsForMsvcTargets() {
  const std::string sdl = Patch("0164-");
  CHECK(Has(sdl, "thirdparty/sdl3/CMakeLists.txt"));
  CHECK(Has(sdl, "thirdparty/sdl3/cmake/macros.cmake"));
  CHECK(Has(sdl, "+  if(NOT OPENBSD AND NOT CMAKE_C_SIMULATE_ID STREQUAL \"MSVC\")"));
  CHECK(Has(sdl, "OR CMAKE_C_SIMULATE_ID STREQUAL \"MSVC\")"));
  bool windows_only = false;
  for (const auto& entry : std::filesystem::directory_iterator(CRACKDOWN_PATCH_DIR)) {
    const std::string name = entry.path().filename().string();
    if (name.rfind("0164-", 0) == 0 || name.rfind("0165-", 0) == 0) {
      CHECK(name.size() > 14 && name.substr(name.size() - 14) == ".windows.patch");
      windows_only = true;
    }
  }
  CHECK(windows_only);
  const std::string glslang = Patch("0165-");
  CHECK(Has(glslang, "+find_host_package(Python3 REQUIRED COMPONENTS Interpreter)"));
  CHECK(Has(glslang, "+set(PYTHON_EXECUTABLE \"${Python3_EXECUTABLE}\")"));
}

void TestTomlHeadersComeFromTheProject() {
  CHECK(std::filesystem::exists(kRoot / "third_party/tomlplusplus/include/toml++/toml.hpp"));
  CHECK(std::filesystem::exists(kRoot / "third_party/tomlplusplus/LICENSE"));
  CHECK(Has(ReadText(kRoot / "CMakeLists.txt"), "third_party/tomlplusplus/include"));
  CHECK(Has(ReadText(kRoot / "tests/CMakeLists.txt"), "third_party/tomlplusplus/include"));
}

void TestGpuSelectionSymbolsAreDefinedOnlyBySdk() {
  const std::string platform = ReadText(kRoot / "src/platform.cpp");
  CHECK(!platform.empty());
  CHECK(!Has(platform, "NvOptimusEnablement"));
  CHECK(!Has(platform, "AmdPowerXpressRequestHighPerformance"));
  CHECK(Has(ReadText(kRoot / "cmake/rexglue_pregenerated.cmake"), "rexglue_configure_target(${target_name}"));
}

void TestEveryProductionSourceIsRegistered() {
  const std::string cmake = ReadText(kRoot / "CMakeLists.txt");
  const std::string guests = ReadText(kRoot / "cmake/crackdown_guests.cmake");
  for (const auto& entry : std::filesystem::directory_iterator(kRoot / "src")) {
    if (entry.path().extension() != ".cpp") continue;
    const std::string name = entry.path().filename().string();
    const bool listed = Has(cmake, ("src/" + name + "\n").c_str()) || Has(cmake, ("src/" + name + "\r").c_str()) ||
                        Has(guests, name.c_str());
    CHECK(listed);
  }
}

void TestSdlUsersLinkSdl3() {
  const std::string cmake = ReadText(kRoot / "CMakeLists.txt");
  CHECK(Has(cmake, "target_link_libraries(crackdown PRIVATE trg::launcher SDL3::SDL3-shared crackdown::rexhid crackdown::rexui crackdown::rexfilesystem)"));
  const std::string pregenerated = ReadText(kRoot / "cmake/rexglue_pregenerated.cmake");
  for (const char* module : {"hid", "ui", "filesystem"}) {
    CHECK(Has(pregenerated, (std::string("crackdown_add_sdk_import(") + module + ")").c_str()));
  }
  const std::string baseline = ReadText(std::filesystem::path(CRACKDOWN_PATCH_DIR) / "baseline.env");
  CHECK(Has(baseline, "SDK_WINDOWS_PATCHED_IMPORT_LIBS=rexfilesystem,rexapu,rexhid,rexui"));
}

}  // namespace

int main() {
  TestLauncherUsesTheProjectStandard();
  TestVsDevCmdRunsWithAShortPath();
  TestSdl3SkipsElfLinkerOptionsForMsvcTargets();
  TestTomlHeadersComeFromTheProject();
  TestGpuSelectionSymbolsAreDefinedOnlyBySdk();
  TestEveryProductionSourceIsRegistered();
  TestSdlUsersLinkSdl3();
  return check::Finish("windows_build_fixes");
}

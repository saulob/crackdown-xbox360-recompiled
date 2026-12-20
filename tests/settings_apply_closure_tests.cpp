#include <filesystem>
#include <regex>
#include <set>
#include <string>

#include "check.h"

namespace {

namespace fs = std::filesystem;

std::string ApplyBody(const std::string& source) {
  const size_t start = source.find("void GameSettings::Apply() const {");
  if (start == std::string::npos) return {};
  const size_t end = source.find("\n}\n", start);
  return source.substr(start, end - start);
}

std::set<std::string> CalledFunctions(const std::string& body) {
  std::set<std::string> names;
  static const std::regex call(R"(\n\s+([A-Z]\w*)\()");
  for (std::sregex_iterator it(body.begin(), body.end(), call), end; it != end; ++it) names.insert((*it)[1]);
  return names;
}

std::set<std::string> ClosureSources(const std::string& tests_cmake) {
  std::set<std::string> files;
  const size_t start = tests_cmake.find("set(CRACKDOWN_SETTINGS_SOURCES");
  const size_t end = tests_cmake.find(')', start);
  const std::string list = tests_cmake.substr(start, end - start);
  static const std::regex source(R"(\.\./src/([\w]+\.cpp))");
  for (std::sregex_iterator it(list.begin(), list.end(), source), stop; it != stop; ++it) files.insert((*it)[1]);
  return files;
}

bool Defines(const std::string& source, const std::string& name) {
  const std::regex definition("\\n[A-Za-z_][\\w:<>,\\*& ]*[ \\*&]" + name + "\\([^;{]*\\)\\s*(const\\s*)?\\{");
  return std::regex_search(source, definition);
}

}  // namespace

int main() {
  const fs::path root = fs::path(CRACKDOWN_SRC_DIR).parent_path();
  const std::string settings = check::ReadText(root / "src" / "settings.cpp");
  const std::set<std::string> closure = ClosureSources(check::ReadText(root / "tests" / "CMakeLists.txt"));
  const std::string root_cmake = check::ReadText(root / "CMakeLists.txt");

  const std::set<std::string> calls = CalledFunctions(ApplyBody(settings));
  CHECK(calls.count("ApplyFieldOfView") == 1);
  CHECK(closure.count("settings.cpp") == 1);

  for (const std::string& name : calls) {
    for (const auto& entry : fs::directory_iterator(root / "src")) {
      if (entry.path().extension() != ".cpp") continue;
      const std::string file = entry.path().filename().string();
      if (!Defines(check::ReadText(entry.path()), name)) continue;
      const bool linked = file == "settings.cpp" || closure.count(file) == 1;
      if (!linked) std::printf("GameSettings::Apply calls %s defined only in %s\n", name.c_str(), file.c_str());
      CHECK(linked);
      CHECK(root_cmake.find("src/" + file) != std::string::npos);
    }
  }
  return check::Finish("settings_apply_closure_tests");
}

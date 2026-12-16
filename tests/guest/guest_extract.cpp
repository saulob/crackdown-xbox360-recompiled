// Copies chosen recompiled functions out of a generated guest into one translation unit, so a test can execute them.
//
// guest_extract <generated dir> <spec> <out header> <out source>
// Spec lines: `run <role> <symbol>` copies the function, `hook <role> <symbol>` copies it as the original and leaves
// the symbol to the test, `host <role> <symbol>` leaves it to the test, `value <name> <number>` is a constant.
// Every other callee becomes a stub that fails the test, so no unexpected path is silently faked. The midasm hooks a
// copied function calls are declared for the test to define.
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace {

struct Entry {
  std::string kind;
  std::string role;
  std::string symbol;
};

std::string ReadFile(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  std::erase(text, '\r');
  return text;
}

bool IsHelper(const std::string& symbol) { return symbol.starts_with("__save") || symbol.starts_with("__rest"); }

std::vector<std::string> Callees(const std::string& body) {
  constexpr std::string_view kCall = "(ctx, base);";
  std::vector<std::string> callees;
  for (size_t at = body.find(kCall); at != std::string::npos; at = body.find(kCall, at + 1)) {
    size_t start = at;
    while (start && (std::isalnum(static_cast<unsigned char>(body[start - 1])) || body[start - 1] == '_')) --start;
    if (start != at) callees.push_back(body.substr(start, at - start));
  }
  return callees;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 5) {
    std::cerr << "usage: guest_extract <generated dir> <spec> <out header> <out source>\n";
    return 1;
  }
  std::vector<Entry> entries;
  std::vector<std::pair<std::string, std::string>> values;
  std::istringstream spec(ReadFile(argv[2]));
  for (std::string line; std::getline(spec, line);) {
    std::istringstream words(line);
    Entry entry;
    if (!(words >> entry.kind >> entry.role >> entry.symbol) || entry.kind.starts_with("#")) continue;
    if (entry.kind == "value") {
      values.emplace_back(entry.role, entry.symbol);
    } else {
      entries.push_back(entry);
    }
  }

  std::map<std::string, std::string> bodies;
  std::map<std::string, std::string> hook_declarations;
  for (const auto& file : std::filesystem::directory_iterator(argv[1])) {
    const std::string name = file.path().filename().string();
    if (name.find("_recomp.") == std::string::npos || file.path().extension() != ".cpp") continue;
    const std::string text = ReadFile(file.path());
    constexpr std::string_view kHook = "extern void crackdown_";
    for (size_t at = text.find(kHook); at != std::string::npos; at = text.find(kHook, at + 1)) {
      const size_t name_start = at + std::string_view("extern void ").size();
      const size_t name_end = text.find('(', name_start);
      const size_t line_end = text.find('\n', at);
      if (name_end != std::string::npos && line_end != std::string::npos) {
        hook_declarations[text.substr(name_start, name_end - name_start)] = text.substr(at, line_end - at);
      }
    }
    constexpr std::string_view kDefine = "DEFINE_REX_FUNC(";
    for (size_t at = text.find(kDefine); at != std::string::npos; at = text.find(kDefine, at + 1)) {
      const size_t close = text.find(')', at);
      const size_t open = text.find('{', close);
      const size_t end = text.find("\n}\n", open);
      if (end == std::string::npos) break;
      bodies[text.substr(at + kDefine.size(), close - at - kDefine.size())] = text.substr(open, end + 3 - open);
    }
  }

  std::map<std::string, std::string> definitions;  // symbol to copy -> name it is defined as
  std::set<std::string> provided;
  std::vector<std::string> pending;
  for (const Entry& entry : entries) {
    provided.insert(entry.symbol);
    if (entry.kind == "host") continue;
    definitions[entry.symbol] = entry.kind == "hook" ? "__imp__" + entry.symbol : entry.symbol;
    pending.push_back(entry.symbol);
  }
  std::set<std::string> stubs;
  while (!pending.empty()) {
    const std::string symbol = pending.back();
    pending.pop_back();
    const auto body = bodies.find(symbol);
    if (body == bodies.end()) {
      std::cerr << "guest_extract: no function " << symbol << " in " << argv[1] << "\n";
      return 1;
    }
    for (const std::string& callee : Callees(body->second)) {
      if (provided.contains(callee) || definitions.contains(callee)) continue;
      if (IsHelper(callee)) {
        definitions[callee] = callee;
        pending.push_back(callee);
      } else {
        stubs.insert(callee);
      }
    }
  }

  std::ofstream header(argv[3], std::ios::binary);
  header << "#pragma once\n#include \"crackdown_pch.h\"\n"
         << "void GuestIndirectCall(PPCContext& ctx, u8* base, u32 target);\n"
         << "[[noreturn]] void GuestUnexpected(const char* symbol);\n"
         << "#undef REX_CALL_INDIRECT_FUNC\n"
         << "#define REX_CALL_INDIRECT_FUNC(x) GuestIndirectCall(ctx, base, static_cast<u32>(x))\n"
         // Extracted code runs without the runtime's guest clock; a timebase read is a constant.
         << "#undef REX_QUERY_TIMEBASE\n"
         << "#define REX_QUERY_TIMEBASE() u64(0)\n";
  std::set<std::string> declared = provided;
  declared.insert(stubs.begin(), stubs.end());
  for (const auto& [symbol, name] : definitions) {
    declared.insert(symbol);
    declared.insert(name);
  }
  for (const std::string& symbol : declared) header << "REX_EXTERN(" << symbol << ");\n";
  for (const auto& [hook, declaration] : hook_declarations) {
    for (const auto& [symbol, name] : definitions) {
      if (bodies[symbol].find(hook + "(") != std::string::npos) {
        header << declaration << "\n";
        break;
      }
    }
  }
  for (const Entry& entry : entries) {
    header << "#define " << entry.role << " " << entry.symbol << "\n";
    if (entry.kind == "hook") header << "#define " << entry.role << "_original __imp__" << entry.symbol << "\n";
  }
  for (const auto& [name, value] : values) header << "inline constexpr u32 " << name << " = " << value << ";\n";

  std::ofstream source(argv[4], std::ios::binary);
  source << "#include \"" << std::filesystem::path(argv[3]).filename().string() << "\"\n\n";
  for (const auto& [symbol, name] : definitions) source << "REX_EXTERN(" << name << ") " << bodies[symbol] << "\n";
  for (const std::string& symbol : stubs) {
    source << "REX_EXTERN(" << symbol << ") { GuestUnexpected(\"" << symbol << "\"); }\n";
  }
  return header && source ? 0 : 1;
}

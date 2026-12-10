#pragma once

#include <cstdlib>
#include <string>

inline std::string TestEnv(const char* name) {
#if defined(_WIN32)
  char* value = nullptr;
  size_t size = 0;
  if (_dupenv_s(&value, &size, name) != 0 || !value) return {};
  std::string text(value);
  std::free(value);
  return text;
#else
  const char* value = std::getenv(name);
  return value ? std::string(value) : std::string();
#endif
}

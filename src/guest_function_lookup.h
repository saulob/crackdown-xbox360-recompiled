#pragma once

#include <cstdint>

#include <rex/ppc/recompiled_code.h>

namespace crackdown {

// The guest function whose generated code starts at host_start, or 0. The nearest mapped function below a host
// address is not the one holding it: the linker does not keep guest order, and functions without a mapping (the
// originals of hooked functions) sit between mapped ones. Folded functions sharing one body name no single function.
inline uint32_t GuestFunctionStartingAt(const PPCFuncMapping* mappings, uint64_t host_start) {
  if (!mappings || host_start == 0) return 0;
  uint32_t found = 0;
  for (const PPCFuncMapping* m = mappings; m->address != 0; ++m) {
    if (reinterpret_cast<uint64_t>(m->host) != host_start) continue;
    if (found != 0) return 0;
    found = static_cast<uint32_t>(m->address);
  }
  return found;
}

}  // namespace crackdown

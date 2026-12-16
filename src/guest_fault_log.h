#pragma once

#include <cstdint>

namespace crackdown {

// Adds the guest registers and guest functions to crash reports, runtime aborts included, and logs the first few guest
// access violations the runtime leaves unhandled. membase is the guest memory base. Call it after the runtime started.
void InstallCrashDiagnostics(const uint8_t* membase);

}  // namespace crackdown

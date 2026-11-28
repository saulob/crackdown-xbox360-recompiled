#pragma once

#include <cstdint>
#include <string>

namespace crackdown {

struct PhysicalMemoryInfo {
  uint64_t total_bytes = 0;
  uint64_t available_bytes = 0;
};

// Non-identifying OS description (no hostname or account name).
std::string OsDescription();

std::string CpuDescription();
int LogicalProcessorCount();
PhysicalMemoryInfo QueryPhysicalMemory();

const char* BuildConfigurationName();
const char* RuntimePatchFingerprint();

void InitializeProcessUptime();
uint64_t ProcessUptimeMs();
std::string ProcessUptimeText();

}  // namespace crackdown

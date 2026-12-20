#pragma once

#include <cstddef>
#include <cstdint>

#include "diagnostics.h"

namespace crackdown {

// An unhandled Windows exception or a fatal Linux signal appends one CRASH REPORT block to the current run's log;
// Windows also writes a minidump. The write path avoids the logger, the heap and application locks.

struct CrashLogTime {
  int year = 0;
  int month = 0;
  int day = 0;
  int hour = 0;
  int minute = 0;
  int second = 0;
  int millis = 0;
};

struct CrashModuleRef {
  char name[64] = {};
  uint64_t base = 0;
  bool known = false;
};

constexpr size_t kCrashReportMaxParameters = 15;
constexpr size_t kCrashReportMaxFrames = 32;
constexpr size_t kCrashReportMaxEvents = 12;
constexpr size_t kCrashReportMaxModules = 12;

struct CrashFrame {
  uint64_t address = 0;
  CrashModuleRef module;
  uint32_t guest_function = 0;
};

struct CrashModule {
  CrashModuleRef module;
  char build_id[65] = {};
};

struct CrashMemoryRegion {
  bool known = false;
  uint64_t start = 0;
  uint64_t end = 0;
  char permissions[5] = {};
  char name[64] = {};
};

constexpr size_t kCrashGuestNonvolatileGprs = 19;

struct CrashGuestContext {
  bool valid = false;
  bool is_guest_fault = false;
  uint32_t guest_fault_address = 0;
  char guest_fault_region[32] = {};
  uint32_t guest_function_address = 0;
  uint32_t guest_thread_id = 0;
  uint64_t lr = 0;
  uint64_t ctr = 0;
  uint32_t cr = 0;
  uint32_t xer = 0;
  uint32_t r1 = 0;
  uint32_t r3 = 0;
  uint32_t r4 = 0;
  uint32_t r5 = 0;
  uint32_t r6 = 0;
  uint32_t r7 = 0;
  uint32_t r8 = 0;
  uint32_t r9 = 0;
  uint32_t r10 = 0;
  uint32_t r11 = 0;
  uint32_t r12 = 0;
  uint32_t nonvolatile[kCrashGuestNonvolatileGprs] = {};  // r13..r31
  uint32_t last_indirect_target = 0;
};

struct CrashReport {
  CrashLogTime time;
  bool runtime_abort = false;
  const char* signal_name = nullptr;  // POSIX fatal signal; null for a Windows exception
  int signal_number = 0;
  int signal_code = 0;
  const char* signal_reason = nullptr;
  uint32_t code = 0;
  uint32_t flags = 0;
  uint64_t address = 0;
  uint32_t parameter_count = 0;
  uint64_t parameters[kCrashReportMaxParameters] = {};
  CrashModuleRef faulting_module;
  bool fault_region_checked = false;
  CrashMemoryRegion fault_region;
  uint32_t thread_id = 0;
  uint32_t process_id = 0;
  char thread_name[32] = {};
  const char* platform = nullptr;
  const char* architecture = nullptr;
  const char* game_version = nullptr;
  const char* build_config = nullptr;
  const char* sdk_version = nullptr;
  const char* guest_build = nullptr;
  const char* session_id = nullptr;
  const char* renderer = nullptr;
  const char* startup_phase = nullptr;
  const char* last_transition = nullptr;
  const char* code_revision = nullptr;
  const char* runtime_fingerprint = nullptr;
  const char* critical_line = nullptr;
  uint32_t executable_timestamp = 0;
  uint32_t executable_image_size = 0;
  uint64_t uptime_ms = 0;
  bool has_context = false;
  uint64_t instruction_pointer = 0;
  uint64_t stack_pointer = 0;
  uint64_t frame_pointer = 0;
  CrashGuestContext guest;
  bool frames_scanned = false;  // found on the stack instead of unwound
  uint32_t frame_count = 0;
  CrashFrame frames[kCrashReportMaxFrames];
  uint32_t module_count = 0;
  CrashModule modules[kCrashReportMaxModules];
  uint32_t event_count = 0;
  DiagnosticEvent events[kCrashReportMaxEvents];
  const char* minidump_status = nullptr;
};

// Caches session metadata included in unhandled exception blocks.
void SetCrashSessionContext(const char* session_id, const char* build_config, const char* renderer);

// Names the ReXGlue SDK release and the selected guest build in crash reports.
void SetCrashBuildIdentity(const char* sdk_version, const char* guest_build);

// Registers an optional provider that fills `CrashGuestContext` when a valid guest context exists.
using CrashGuestContextProvider = bool (*)(uint64_t host_rip, uint64_t fault_address,
                                           CrashGuestContext* out);
void SetCrashGuestContextProvider(CrashGuestContextProvider provider);

// Registers an optional resolver naming the guest function whose generated code holds a host address (0 for none).
using CrashGuestFunctionResolver = uint32_t (*)(uint64_t host_address);
void SetCrashGuestFunctionResolver(CrashGuestFunctionResolver resolver);

// Windows: a runtime fatal ends in std::abort, which never reaches the unhandled exception filter. Writes the block
// for it and then runs the SIGABRT handler installed before, so call it after the runtime installed its own.
void InstallRuntimeAbortReport();

// Symbolic name of a common Windows exception code ("STATUS_HEAP_CORRUPTION" for 0xC0000374), or
// nullptr for codes outside the short table.
const char* ExceptionCodeName(uint32_t code);

// Writes the CRASH REPORT block. `buffer` is NUL-terminated when `size` is not zero; returns the
// number of characters written.
size_t FormatCrashReport(const CrashReport& report, char* buffer, size_t size);

// Caches `utf8_log_file` as the target of crash reports and installs the unhandled exception filter (and minidump
// support) or the fatal signal handlers once. Empty path disables crash reporting.
void InstallCrashReporting(const char* utf8_log_file);

// True once the exception filter or the signal handlers are installed.
bool CrashReportingInstalled();

namespace crash_detail {

// Recursion and double-fault guard of the crash writer: the first caller enters, later callers
// fail and let the unhandled exception terminate the process.
bool EnterCrashWrite();
bool CrashWriteActive();
void ResetCrashWrite();

}  // namespace crash_detail

}  // namespace crackdown

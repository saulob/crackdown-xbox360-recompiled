#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>

namespace crackdown {

constexpr uint32_t kCrashDumpDefaultTimeoutMs = 15000;

// Builds the matching .dmp path for a session log: "<stem>.dmp" for attempt 1,
// "<stem>_<attempt>.dmp" for attempt >= 2. Returns true when it fits in `out`.
bool CrashDumpPath(const char* log_path, int attempt, char* out, size_t size);

// Lightweight check that `path` exists, has at least a 32-byte header, and starts with "MDMP".
bool ValidateMinidumpHeader(const std::filesystem::path& path);

// Serializes DbgHelp operations across crash dump writing and hang stack symbolization.
// TryAcquireDbgHelpLock uses a bounded wait so crash handling never deadlocks.
void AcquireDbgHelpLock() noexcept;
bool TryAcquireDbgHelpLock(uint32_t max_wait_ms) noexcept;
void ReleaseDbgHelpLock() noexcept;

// Windows: loads dbghelp.dll and starts the dedicated crash-reporting thread before any fault.
// Linux: no-op returning false.
bool InstallCrashDumpSupport();
bool CrashDumpSupportInstalled();

// Windows: cleanly signals and joins the dedicated crash-reporting thread on normal shutdown.
// Linux: no-op.
void ShutdownCrashDumpSupport();

// Windows: requests a conservative minidump on the dedicated thread with a bounded wait.
// Never overwrites an existing dump and prevents duplicate dumps for the same terminal failure.
// `exception_pointers` is null or a valid Windows EXCEPTION_POINTERS* kept alive until this returns.
// Returns true if a valid minidump was written.
bool WriteCrashMinidump(const char* utf8_log_path, const char* session_id, void* exception_pointers,
                        uint32_t faulting_thread_id, char* status_out, size_t status_size,
                        uint32_t timeout_ms = kCrashDumpDefaultTimeoutMs);

namespace crash_dump_detail {

// Test hook for deterministic failure/timeout testing without crashing the test runner.
using CustomMinidumpWriter = bool (*)(const char* dump_path, uint32_t faulting_thread_id,
                                      void* exception_pointers, uint32_t* out_error);
void SetMinidumpWriterForTest(CustomMinidumpWriter writer);
void ResetCrashDumpStateForTest();

}  // namespace crash_dump_detail

}  // namespace crackdown

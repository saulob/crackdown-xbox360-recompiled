#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace crackdown {

// Registers the clean-exit finalizer once. With Detailed logging off, a normal process exit then
// discards this run's log; with it on, or on any crash/failure/unknown exit, the log is kept.
void InstallSessionLogCleanup();

// Discards this run's log only when Detailed logging is off and the exit is classified as normal
// with no crash report. Idempotent. Call before a controlled hard exit and at normal exit.
void FinalizeSessionLog();

// Current and parent session identifiers (for relaunch and updater-restart correlation).
void SetCurrentSessionId(std::string session_id);
std::string CurrentSessionId();
std::string ParentSessionId();

// Marks a parent session ID for an updater restart (new process creates a fresh log linked to parent).
void ExportParentSessionForUpdater();
void ConsumeParentSessionFromEnvironment();

// The launcher and the game share one normal log. A relaunch hands the active log to the next
// process: Begin sets the inherited path, Cancel clears it when the relaunch fails, and the child
// takes it once the previous process has exited. `same_process`: next image runs in this process (exec).
void BeginSessionLogHandoff(bool same_process = false);
void CancelSessionLogHandoff();
std::optional<std::filesystem::path> TakeInheritedSessionLog();
std::optional<std::filesystem::path> TakeInheritedSessionLog(
    const std::vector<std::filesystem::path>& allowed_folders);

}  // namespace crackdown

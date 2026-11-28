#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>

namespace crackdown {

struct RetentionPolicy {
  size_t max_normal_logs = 10;
  size_t max_crash_sessions = 10;
};

struct RetentionResult {
  size_t kept_normal = 0;
  size_t kept_crash = 0;
  size_t removed_files = 0;
  size_t failed_removals = 0;
  size_t skipped_unrelated = 0;
  bool rejected_unsafe_dir = false;
};

bool IsOwnedSessionLogName(std::string_view filename);
bool IsOwnedSessionDumpName(std::string_view filename);
bool IsOwnedDiscardMarkerName(std::string_view filename);

// Returns the shared session stem (e.g. "crackdown_20261127-201530-p1234-a1b2" or "crackdown_001")
// for owned session logs, rotated logs, minidumps, and discard markers; empty for unrelated files.
std::string SessionStemFromArtifact(std::string_view filename);

// Validates that `logs_dir` is a safe, existing, non-symlink directory that is not a filesystem
// root, repository root, or .git/.claude path.
bool ValidateRetentionDirectory(const std::filesystem::path& logs_dir);

// Scans `logs_dir` and enforces bounded retention for owned Crackdown session logs and paired
// minidumps. Never deletes the active session, unrelated files, manually exported bug reports,
// symlinks/junctions, or anything outside `logs_dir`.
RetentionResult EnforceLogRetention(const std::filesystem::path& logs_dir,
                                    const std::filesystem::path& active_log,
                                    const RetentionPolicy& policy = {});

}  // namespace crackdown

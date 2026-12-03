#pragma once

#include <filesystem>
#include <string_view>

#include <rex/logging/log_category.h>

namespace crackdown {

// Minimal mode keeps warnings, errors and the first-line startup diagnostics; it drops the ordinary
// runtime chatter. Pure, so the classification can be tested without a logger.
bool ShouldLogInMinimalMode(rex::log::Level level, std::string_view category, std::string_view message);

// The `crackdown.detailed_logging` setting in effect now.
bool DetailedLoggingEnabled();

// Opens `file` as the session log and registers it with the process logger, which replays the lines it
// kept so far. The app disables the SDK's own log file, so this is the only one. Returns false when the
// file cannot be opened or a session log is already attached.
bool AttachSessionLog(const std::filesystem::path& file);

// Switches the attached session log between Detailed and Minimal to match the setting. Safe from any
// thread and before AttachSessionLog (the mode is applied when the file is attached).
void ApplyDetailedLogging();

// Same, with the mode given explicitly.
void ApplyLogMode(bool detailed);

// True while a session log is attached and Minimal mode is filtering it.
bool MinimalLogFilterInstalled();

// Flushes, unregisters and closes the session log. Never call it from inside a sink. SessionLogFile()
// is empty afterwards.
void DetachSessionLog();

// The session log file, empty when none is attached.
std::filesystem::path SessionLogFile();

}  // namespace crackdown

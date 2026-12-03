#pragma once

#include <filesystem>

namespace crackdown {

// The log file this run is writing: the session log attached by AttachSessionLog. Empty when file
// logging is not active. Crash reporting caches this path at startup so a crash always appends to
// the current run's log, never to an older one.
std::filesystem::path ActiveLogFile();

}  // namespace crackdown

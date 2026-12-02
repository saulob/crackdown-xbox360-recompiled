#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace crackdown {

// Generates a collision-resistant session ID: YYYYMMDD-HHMMSS-p<pid>-<rand4>.
std::string GenerateSessionId();

unsigned NumberedLogSequence(std::string_view digits);
unsigned FirstAllocatedLogNumber(const std::filesystem::path& folder, std::string_view name);

// Atomically creates a unique, collision-safe <name>_NNN.log in `folder`
// (creating `folder` if needed). Returns empty path if creation fails.
std::filesystem::path CreateSessionLogFile(const std::filesystem::path& folder, std::string_view name,
                                           std::string* out_session_id = nullptr);

// The folder holding the logs users send: the active log's folder, or <port folder>/logs with the
// AppImage fallback to <user data>/logs.
std::filesystem::path LogsFolder(const std::filesystem::path& port_folder,
                                 const std::filesystem::path& user_data_root,
                                 const std::filesystem::path& active_log, bool appimage);

}  // namespace crackdown

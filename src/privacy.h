#pragma once

#include <string>
#include <string_view>

namespace crackdown {

// Replaces local user account segments in Windows/POSIX home paths with "<user>".
std::string RedactSensitivePath(std::string_view text);

// Redacts user profile paths and common credential/token patterns from diagnostic text.
std::string RedactSensitiveText(std::string_view text);

}  // namespace crackdown

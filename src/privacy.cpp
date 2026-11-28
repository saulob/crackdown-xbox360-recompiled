#include "privacy.h"

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>

namespace crackdown {
namespace {

bool StartsWithInsensitive(std::string_view text, size_t pos, std::string_view prefix) {
  if (pos + prefix.size() > text.size()) {
    return false;
  }
  for (size_t i = 0; i < prefix.size(); ++i) {
    if (std::tolower(static_cast<unsigned char>(text[pos + i])) !=
        std::tolower(static_cast<unsigned char>(prefix[i]))) {
      return false;
    }
  }
  return true;
}

bool IsPathSep(char c) {
  return c == '\\' || c == '/';
}

bool IsTokenChar(char c) {
  const unsigned char uc = static_cast<unsigned char>(c);
  return std::isalnum(uc) != 0 || c == '_' || c == '-' || c == '.' || c == '+' || c == '/' || c == '=';
}

bool RedactHomeSegment(std::string_view text, size_t& pos, std::string& out) {
  static constexpr std::string_view kWindowsMarkers[] = {":\\Users\\", ":/Users/"};
  for (const std::string_view marker : kWindowsMarkers) {
    if (pos > 0 && std::isalpha(static_cast<unsigned char>(text[pos - 1])) &&
        StartsWithInsensitive(text, pos, marker)) {
      out.append(text.substr(pos, marker.size()));
      pos += marker.size();
      const size_t start = pos;
      while (pos < text.size() && !IsPathSep(text[pos]) &&
             !std::isspace(static_cast<unsigned char>(text[pos])) && text[pos] != '"' &&
             text[pos] != '\'' && text[pos] != ')' && text[pos] != ',') {
        ++pos;
      }
      if (pos > start) {
        const std::string_view user = text.substr(start, pos - start);
        if (StartsWithInsensitive(user, 0, "Public") && user.size() == 6) {
          out.append(user);
        } else {
          out.append("<user>");
        }
      }
      return true;
    }
  }

  static constexpr std::string_view kPosixMarkers[] = {"/home/", "/Users/"};
  for (const std::string_view marker : kPosixMarkers) {
    const bool at_boundary = (pos == 0) || std::isspace(static_cast<unsigned char>(text[pos - 1])) ||
                             text[pos - 1] == '"' || text[pos - 1] == '\'' || text[pos - 1] == '=' ||
                             text[pos - 1] == '(' || text[pos - 1] == ':';
    if (at_boundary && text.substr(pos).starts_with(marker)) {
      out.append(marker);
      pos += marker.size();
      const size_t start = pos;
      while (pos < text.size() && !IsPathSep(text[pos]) &&
             !std::isspace(static_cast<unsigned char>(text[pos])) && text[pos] != '"' &&
             text[pos] != '\'' && text[pos] != ')' && text[pos] != ',') {
        ++pos;
      }
      if (pos > start) {
        out.append("<user>");
      }
      return true;
    }
  }
  return false;
}

}  // namespace

std::string RedactSensitivePath(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  size_t pos = 0;
  while (pos < text.size()) {
    if (RedactHomeSegment(text, pos, out)) {
      continue;
    }
    out.push_back(text[pos]);
    ++pos;
  }
  return out;
}

std::string RedactSensitiveText(std::string_view text) {
  std::string path_redacted = RedactSensitivePath(text);
  std::string out;
  out.reserve(path_redacted.size());

  static constexpr std::string_view kKeyValuePrefixes[] = {
      "token=", "access_token=", "auth_token=", "api_key=", "apikey=", "password=", "passwd=", "secret=",
  };
  static constexpr std::string_view kTokenPrefixes[] = {
      "ghp_", "gho_", "ghu_", "ghs_", "github_pat_",
  };

  size_t pos = 0;
  while (pos < path_redacted.size()) {
    if (StartsWithInsensitive(path_redacted, pos, "Bearer ")) {
      out.append(path_redacted.substr(pos, 7));
      pos += 7;
      const size_t start = pos;
      while (pos < path_redacted.size() && IsTokenChar(path_redacted[pos])) {
        ++pos;
      }
      out.append(pos > start ? "<redacted>" : "");
      continue;
    }

    bool matched = false;
    for (const std::string_view prefix : kKeyValuePrefixes) {
      if (StartsWithInsensitive(path_redacted, pos, prefix)) {
        out.append(path_redacted.substr(pos, prefix.size()));
        pos += prefix.size();
        while (pos < path_redacted.size() &&
               !std::isspace(static_cast<unsigned char>(path_redacted[pos])) &&
               path_redacted[pos] != '&' && path_redacted[pos] != ';' &&
               path_redacted[pos] != '"' && path_redacted[pos] != '\'') {
          ++pos;
        }
        out.append("<redacted>");
        matched = true;
        break;
      }
    }
    if (matched) {
      continue;
    }

    for (const std::string_view prefix : kTokenPrefixes) {
      if (path_redacted.substr(pos).starts_with(prefix)) {
        pos += prefix.size();
        while (pos < path_redacted.size() && IsTokenChar(path_redacted[pos])) {
          ++pos;
        }
        out.append("<redacted>");
        matched = true;
        break;
      }
    }
    if (matched) {
      continue;
    }

    out.push_back(path_redacted[pos]);
    ++pos;
  }
  return out;
}

}  // namespace crackdown

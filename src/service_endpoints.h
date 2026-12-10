#pragma once

#include <cctype>
#include <string>
#include <string_view>

namespace crackdown {

// A saved or environment override naming one of the two services the "crackdown" Worker replaced is ignored, so the
// default applies without rewriting the player's configuration.
inline bool IsRetiredServiceUrl(std::string_view url) {
  if (const size_t scheme = url.find("://"); scheme != std::string_view::npos) url.remove_prefix(scheme + 3);
  while (!url.empty() && url.front() == ' ') url.remove_prefix(1);
  std::string host(url.substr(0, url.find_first_of("/:?# \t\r\n")));
  for (char& c : host) c = char(std::tolower(static_cast<unsigned char>(c)));
  while (host.ends_with('.')) host.pop_back();
  return host == "crackdown-bug-reports.saulobenigno.workers.dev" || host == "crackdown-lobby.saulobenigno.workers.dev";
}

}  // namespace crackdown

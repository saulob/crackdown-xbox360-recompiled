#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace crackdown::online {

struct LanInterface {
  uint32_t address = 0;  // host byte order
  uint32_t mask = 0;
};
// The IPv4 interfaces that are up, loopback excluded.
std::vector<LanInterface> LanInterfaces();

// 127.0.0.1, plus this PC's private LAN address when it has one. These are offered to a peer behind the same router.
std::vector<std::string> LocalCandidates();

bool IsPrivateIPv4(const std::string& ip);

}  // namespace crackdown::online

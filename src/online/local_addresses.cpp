#include "online/local_addresses.h"

#include <cstdio>

#include "online/net_addr.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace crackdown::online {
namespace {

std::string PrimaryLanAddress() {
#if defined(_WIN32)
  WSADATA data;
  if (WSAStartup(MAKEWORD(2, 2), &data) != 0) return {};
  const SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  const bool valid = s != INVALID_SOCKET;
#else
  const int s = socket(AF_INET, SOCK_DGRAM, 0);
  const bool valid = s >= 0;
#endif
  std::string result;
  if (valid) {
    // Connecting a UDP socket sends nothing; it only makes the system pick the outgoing interface.
    sockaddr_in remote{};
    remote.sin_family = AF_INET;
    remote.sin_port = htons(9);
    inet_pton(AF_INET, "192.0.2.1", &remote.sin_addr);
    sockaddr_in local{};
#if defined(_WIN32)
    int length = sizeof(local);
#else
    socklen_t length = sizeof(local);
#endif
    char text[INET_ADDRSTRLEN] = {};
    if (connect(s, reinterpret_cast<sockaddr*>(&remote), sizeof(remote)) == 0 &&
        getsockname(s, reinterpret_cast<sockaddr*>(&local), &length) == 0 &&
        inet_ntop(AF_INET, &local.sin_addr, text, sizeof(text))) {
      result = text;
    }
  }
#if defined(_WIN32)
  if (valid) closesocket(s);
  WSACleanup();
#else
  if (valid) close(s);
#endif
  return result;
}

}  // namespace

std::vector<LanInterface> LanInterfaces() {
  std::vector<LanInterface> out;
#if defined(_WIN32)
  if (!net::SocketsReady()) return out;
  const SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (s == INVALID_SOCKET) return out;
  INTERFACE_INFO entries[32];
  DWORD bytes = 0;
  if (WSAIoctl(s, SIO_GET_INTERFACE_LIST, nullptr, 0, entries, sizeof entries, &bytes, nullptr, nullptr) == 0) {
    for (size_t i = 0; i < bytes / sizeof(INTERFACE_INFO); ++i) {
      if (!(entries[i].iiFlags & IFF_UP) || (entries[i].iiFlags & IFF_LOOPBACK)) continue;
      out.push_back({ntohl(entries[i].iiAddress.AddressIn.sin_addr.s_addr),
                     ntohl(entries[i].iiNetmask.AddressIn.sin_addr.s_addr)});
    }
  }
  closesocket(s);
#else
  ifaddrs* list = nullptr;
  if (getifaddrs(&list) != 0) return out;
  for (const ifaddrs* at = list; at; at = at->ifa_next) {
    if (!at->ifa_addr || !at->ifa_netmask || at->ifa_addr->sa_family != AF_INET) continue;
    if (!(at->ifa_flags & IFF_UP) || (at->ifa_flags & IFF_LOOPBACK)) continue;
    out.push_back({ntohl(reinterpret_cast<const sockaddr_in*>(at->ifa_addr)->sin_addr.s_addr),
                   ntohl(reinterpret_cast<const sockaddr_in*>(at->ifa_netmask)->sin_addr.s_addr)});
  }
  freeifaddrs(list);
#endif
  return out;
}

bool IsPrivateIPv4(const std::string& ip) {
  const uint32_t address = net::ParseIp(ip);
  const uint32_t a = address >> 24, b = (address >> 16) & 0xFF;
  return a == 10 || (a == 172 && b >= 16 && b <= 31) || (a == 192 && b == 168);
}

std::vector<std::string> LocalCandidates() {
  std::vector<std::string> out = {"127.0.0.1"};
  const std::string lan = PrimaryLanAddress();
  if (IsPrivateIPv4(lan)) out.push_back(lan);
  return out;
}

}  // namespace crackdown::online

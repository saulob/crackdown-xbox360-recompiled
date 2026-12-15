#pragma once

#include <cstdint>
#include <format>
#include <mutex>
#include <string>
#include <string_view>

namespace crackdown {

// Session logs travel with Bug Reports. Public IPv4 addresses and friend codes become tags that only match within
// one run; private, loopback and synthetic addresses stay readable since they identify nothing beyond this network.
std::string RedactOnlineLogLine(std::string_view line, uint64_t salt);

// Rate limit for one log site: `burst` lines at once, then one more per `refill_ms`.
class LogBudget {
 public:
  constexpr LogBudget(uint32_t burst = 20, uint32_t refill_ms = 1000) noexcept
      : burst_(burst), refill_ms_(refill_ms), tokens_(burst) {}

  // True when a line may be written; `dropped` gets how many were refused since the last one written.
  bool Take(uint64_t now_ms, uint32_t& dropped) noexcept;

 private:
  std::mutex mutex_;
  const uint32_t burst_;
  const uint32_t refill_ms_;
  uint32_t tokens_;
  uint64_t refilled_ms_ = 0;
  uint32_t refused_ = 0;
};

// kEvent lines are rare state changes; they also go to the diagnostic history that crash reports carry.
enum class OnlineLogKind { kDetail, kEvent };

// `prefix` is one of [ONLINE], [SIGNIN], [STARTUP], [XSTORAGE], [XFRIENDS], [XSESSION], [XNET], [NETPLAY] or [SYSLINK]. Defined with the game runtime.
void WriteOnlineLog(LogBudget& budget, std::string_view prefix, std::string_view text, OnlineLogKind kind);

}  // namespace crackdown

#define CRACKDOWN_ONLINE_LOG_KIND(kind, prefix, fmtstr, ...)                                             \
  do {                                                                                                  \
    static ::crackdown::LogBudget crackdown_online_log_budget_;                                         \
    ::crackdown::WriteOnlineLog(crackdown_online_log_budget_, prefix,                                   \
                                std::format(fmtstr __VA_OPT__(, ) __VA_ARGS__), kind);                  \
  } while (0)
#define CRACKDOWN_ONLINE_LOG(prefix, fmtstr, ...) \
  CRACKDOWN_ONLINE_LOG_KIND(::crackdown::OnlineLogKind::kDetail, prefix, fmtstr __VA_OPT__(, ) __VA_ARGS__)
#define CRACKDOWN_ONLINE_EVENT(prefix, fmtstr, ...) \
  CRACKDOWN_ONLINE_LOG_KIND(::crackdown::OnlineLogKind::kEvent, prefix, fmtstr __VA_OPT__(, ) __VA_ARGS__)

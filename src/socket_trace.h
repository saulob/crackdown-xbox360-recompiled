#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <mutex>
#include <optional>

namespace crackdown {

// What the game itself moved through one of its session sockets, so a log shows where a handshake stopped: only the
// first transfers of each direction are worth a line, and the totals once the socket closes.
class SocketTrace {
 public:
  static constexpr uint32_t kLoggedTransfers = 6;
  static constexpr size_t kMostSockets = 64;

  struct Totals {
    uint32_t sends = 0;
    uint32_t receives = 0;
    uint64_t sent_bytes = 0;
    uint64_t received_bytes = 0;
  };

  // The number of this transfer in its direction while it is still worth a line.
  std::optional<uint32_t> Note(uint32_t handle, bool send, size_t bytes) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (sockets_.size() >= kMostSockets && !sockets_.count(handle)) sockets_.erase(sockets_.begin());
    Totals& totals = sockets_[handle];
    (send ? totals.sent_bytes : totals.received_bytes) += bytes;
    const uint32_t number = ++(send ? totals.sends : totals.receives);
    return number <= kLoggedTransfers ? std::optional<uint32_t>(number) : std::nullopt;
  }

  // Everything the still open sockets have moved.
  Totals Sum() {
    std::lock_guard<std::mutex> lock(mutex_);
    Totals sum;
    for (const auto& [handle, totals] : sockets_) {
      sum.sends += totals.sends;
      sum.receives += totals.receives;
      sum.sent_bytes += totals.sent_bytes;
      sum.received_bytes += totals.received_bytes;
    }
    return sum;
  }

  // Nothing for a socket that moved nothing.
  std::optional<Totals> Close(uint32_t handle) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto found = sockets_.find(handle);
    if (found == sockets_.end()) return std::nullopt;
    const Totals totals = found->second;
    sockets_.erase(found);
    return totals;
  }

 private:
  std::mutex mutex_;
  std::map<uint32_t, Totals> sockets_;
};

}  // namespace crackdown

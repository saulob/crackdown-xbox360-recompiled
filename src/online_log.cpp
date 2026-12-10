#include "online_log.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <optional>

namespace crackdown {
namespace {

bool IsDigit(char c) { return c >= '0' && c <= '9'; }

// Parses a dotted IPv4 address at `pos` that is not part of a longer number or dotted run.
std::optional<std::array<uint32_t, 4>> Ipv4At(std::string_view s, size_t pos, size_t& end) {
  if (pos > 0 && (IsDigit(s[pos - 1]) || s[pos - 1] == '.')) return std::nullopt;
  std::array<uint32_t, 4> octets{};
  size_t i = pos;
  for (int part = 0; part < 4; ++part) {
    if (part > 0) {
      if (i >= s.size() || s[i] != '.') return std::nullopt;
      ++i;
    }
    const size_t start = i;
    uint32_t value = 0;
    while (i < s.size() && IsDigit(s[i]) && i - start < 3) value = value * 10 + uint32_t(s[i++] - '0');
    if (i == start || value > 255 || (i < s.size() && IsDigit(s[i]))) return std::nullopt;
    octets[part] = value;
  }
  if (i + 1 < s.size() && s[i] == '.' && IsDigit(s[i + 1])) return std::nullopt;
  end = i;
  return octets;
}

bool IsLocalAddress(const std::array<uint32_t, 4>& a) {
  return a[0] == 0 || a[0] == 10 || a[0] == 127 || a[0] >= 224 || (a[0] == 169 && a[1] == 254) ||
         (a[0] == 172 && a[1] >= 16 && a[1] <= 31) || (a[0] == 192 && a[1] == 168) ||
         (a[0] == 100 && a[1] >= 64 && a[1] <= 127);
}

std::string Tag(std::string_view kind, std::string_view value, uint64_t salt) {
  uint64_t hash = 1469598103934665603ull ^ salt;
  for (const char c : value) hash = (hash ^ uint8_t(c)) * 1099511628211ull;
  return std::format("<{}-{:04x}>", kind, uint32_t(hash >> 48));
}

}  // namespace

std::string RedactOnlineLogLine(std::string_view line, uint64_t salt) {
  static constexpr std::string_view kFriendCodeKey = "friend_code=";
  std::string out;
  out.reserve(line.size());
  size_t pos = 0;
  while (pos < line.size()) {
    if (line.compare(pos, kFriendCodeKey.size(), kFriendCodeKey) == 0) {
      out.append(kFriendCodeKey);
      pos += kFriendCodeKey.size();
      const size_t start = pos;
      while (pos < line.size() && !std::isspace(uint8_t(line[pos]))) ++pos;
      const std::string_view code = line.substr(start, pos - start);
      out.append(code.empty() || code == "-" ? std::string(code) : Tag("friend", code, salt));
      continue;
    }
    size_t end = 0;
    if (IsDigit(line[pos])) {
      if (const auto octets = Ipv4At(line, pos, end)) {
        const std::string_view text = line.substr(pos, end - pos);
        out.append(IsLocalAddress(*octets) ? std::string(text) : Tag("public", text, salt));
        pos = end;
        continue;
      }
      while (pos < line.size() && (IsDigit(line[pos]) || line[pos] == '.')) out.push_back(line[pos++]);
      continue;
    }
    out.push_back(line[pos++]);
  }
  return out;
}

bool LogBudget::Take(uint64_t now_ms, uint32_t& dropped) noexcept {
  std::lock_guard<std::mutex> lock(mutex_);
  if (refill_ms_ > 0 && now_ms > refilled_ms_) {
    const uint64_t earned = (now_ms - refilled_ms_) / refill_ms_;
    if (earned > 0) {
      tokens_ = uint32_t(std::min<uint64_t>(burst_, tokens_ + earned));
      refilled_ms_ += earned * refill_ms_;
    }
  }
  if (tokens_ == 0) {
    ++refused_;
    return false;
  }
  if (tokens_ == burst_) refilled_ms_ = now_ms;
  --tokens_;
  dropped = refused_;
  refused_ = 0;
  return true;
}

}  // namespace crackdown

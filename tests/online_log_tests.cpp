// Online session-log lines: public addresses and friend codes masked before the log can reach a Bug Report, and the
// per-site rate limit. Pure logic.
// Run: crackdown_online_log_tests

#include <cstdio>
#include <string>

#include "online_log.h"

using crackdown::LogBudget;
using crackdown::RedactOnlineLogLine;

namespace {

int g_failures = 0;
int g_checks = 0;

#define CHECK(cond)                                                 \
  do {                                                              \
    ++g_checks;                                                     \
    if (!(cond)) {                                                  \
      ++g_failures;                                                 \
      std::printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
    }                                                               \
  } while (0)

bool Has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

void TestPublicAddressesAreTagged() {
  const std::string line = RedactOnlineLogLine("STUN stun.example: 203.0.113.229:64973", 7);
  CHECK(!Has(line, "203.0.113"));
  CHECK(Has(line, "STUN stun.example: <public-") && Has(line, ">:64973"));
  // The same address gives the same tag within a run, so two lines can still be matched up.
  const std::string again = RedactOnlineLogLine("udp candidate selected endpoint=203.0.113.229:1000", 7);
  CHECK(line.substr(line.find("<public-"), 13) == again.substr(again.find("<public-"), 13));
  CHECK(RedactOnlineLogLine("a 8.8.8.8 b 8.8.4.4", 7).find("<public-") != std::string::npos);
  CHECK(RedactOnlineLogLine("x 8.8.8.8", 7) != RedactOnlineLogLine("x 8.8.8.8", 8));
  CHECK(!Has(RedactOnlineLogLine("router address 203.0.113.9", 1), "203.0.113.9"));
}

void TestLocalAddressesStay() {
  for (const char* text : {"local=0.0.0.0:7001", "lan 192.168.1.20:7001", "lan 10.83.0.2", "lan 172.20.1.1",
                           "loop 127.0.0.1:58131", "cgnat 100.64.3.4", "link 169.254.9.9"}) {
    CHECK(RedactOnlineLogLine(text, 3) == text);
  }
  CHECK(!Has(RedactOnlineLogLine("edge 172.32.0.1", 3), "172.32.0.1"));
}

void TestNotAddresses() {
  for (const char* text : {"version 0.13.0", "build 1.2.3.4.5", "ratio 300.1.1.1", "big 1234.5.6.7", "n=12345",
                           "worker build=2026.12.07", "flags=0000000A slots=4", ""}) {
    CHECK(RedactOnlineLogLine(text, 3) == text);
  }
}

void TestFriendCodes() {
  const std::string line = RedactOnlineLogLine("online signed in name=Ann friend_code=K7QX-2M9P", 5);
  CHECK(!Has(line, "K7QX") && Has(line, "name=Ann friend_code=<friend-"));
  CHECK(RedactOnlineLogLine("online friend request failed friend_code=- reason=x", 5) ==
        "online friend request failed friend_code=- reason=x");
  // Error codes use a different key and stay readable.
  CHECK(RedactOnlineLogLine("room refused code=full", 5) == "room refused code=full");
}

void TestBudget() {
  LogBudget budget(3, 1000);
  uint32_t dropped = 99;
  CHECK(budget.Take(10, dropped) && dropped == 0);
  CHECK(budget.Take(11, dropped) && budget.Take(12, dropped));
  CHECK(!budget.Take(13, dropped) && !budget.Take(14, dropped));
  CHECK(!budget.Take(1009, dropped));
  // One line per second after the burst, carrying the count of what was refused.
  CHECK(budget.Take(1010, dropped) && dropped == 3);
  CHECK(!budget.Take(1500, dropped));
  CHECK(budget.Take(2010, dropped) && dropped == 1);
  // A long silence refills the burst, never beyond it.
  CHECK(budget.Take(60000, dropped) && dropped == 0);
  CHECK(budget.Take(60001, dropped) && budget.Take(60002, dropped));
  CHECK(!budget.Take(60003, dropped));
}

}  // namespace

int main() {
  TestPublicAddressesAreTagged();
  TestLocalAddressesStay();
  TestNotAddresses();
  TestFriendCodes();
  TestBudget();
  std::printf("%d checks, %d failures\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}

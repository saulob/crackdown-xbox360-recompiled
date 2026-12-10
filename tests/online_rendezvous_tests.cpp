// Match setup on the gameplay socket: the STUN exchange that learns the socket's mapped endpoint, the peer's
// candidates, and the punch whose acknowledgement alone proves a path. In memory: no socket is opened.
// Run: crackdown_online_rendezvous_tests

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "online/rendezvous.h"

using namespace crackdown::online;
using crackdown::netplay::Endpoint;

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

struct Sent {
  Endpoint to;
  std::vector<uint8_t> data;
};

class FakeTransport final : public crackdown::netplay::Transport {
 public:
  bool Send(const Endpoint& to, const uint8_t* data, size_t size) override {
    sent.push_back({to, std::vector<uint8_t>(data, data + size)});
    return true;
  }
  size_t Receive(uint8_t*, size_t, Endpoint&) override { return 0; }
  std::vector<Sent> sent;
};

constexpr Endpoint kStunA{0x0A000001, 3478};
constexpr Endpoint kStunB{0x0A000002, 19302};
constexpr Endpoint kPublicPeer{0xC633643F, 54114};  // 198.51.100.63:54114, a mapping of local port 7001
constexpr Endpoint kPublicSelf{0xCB0071E5, 57219};    // 203.0.113.229:57219

std::vector<uint8_t> StunAnswer(const std::vector<uint8_t>& request, const Endpoint& mapped) {
  std::vector<uint8_t> reply(32);
  reply[0] = 0x01, reply[1] = 0x01, reply[3] = 0x0c;
  std::memcpy(reply.data() + 4, request.data() + 4, 16);
  const uint16_t port = mapped.port ^ 0x2112;
  const uint32_t ip = mapped.address ^ 0x2112a442u;
  const uint8_t attribute[12] = {0x00, 0x20, 0x00, 0x08, 0x00, 0x01, uint8_t(port >> 8), uint8_t(port),
                                 uint8_t(ip >> 24), uint8_t(ip >> 16), uint8_t(ip >> 8), uint8_t(ip)};
  std::memcpy(reply.data() + 20, attribute, sizeof attribute);
  return reply;
}

struct Fixture {
  std::vector<std::string> logs;
  Rendezvous rendezvous{[this](const std::string& line) { logs.push_back(line); }};
  FakeTransport out;

  int Count(const std::string& part) const {
    int n = 0;
    for (const std::string& line : logs) n += line.find(part) != std::string::npos ? 1 : 0;
    return n;
  }
  bool Feed(const Endpoint& from, const std::vector<uint8_t>& data) {
    return rendezvous.Take(from, data.data(), data.size(), out);
  }
  int SentTo(const Endpoint& to) const {
    int n = 0;
    for (const Sent& s : out.sent) n += s.to == to ? 1 : 0;
    return n;
  }
};

void TestStunLearnsTheMappedEndpointWithItsOwnPort() {
  Fixture f;
  f.rendezvous.StartStun({kStunA, kStunB}, 7001, 1000, f.out);
  CHECK(f.rendezvous.stun_stage() == Rendezvous::Stage::kRunning && f.rendezvous.active());
  CHECK(f.out.sent.size() == 2 && f.out.sent[0].to == kStunA && f.out.sent[1].to == kStunB);
  CHECK(f.out.sent[0].data.size() == 20 && f.out.sent[0].data != f.out.sent[1].data);  // one transaction each

  CHECK(f.Feed(kStunA, StunAnswer(f.out.sent[0].data, kPublicPeer)));
  CHECK(f.rendezvous.stun_stage() == Rendezvous::Stage::kDone);
  CHECK(f.rendezvous.mapped() == kPublicPeer);  // 54114, not the local 7001
  CHECK(f.Count("stun mapped endpoint=198.51.100.63:54114 local_port=7001") == 1);

  CHECK(f.Feed(kStunB, StunAnswer(f.out.sent[1].data, kPublicPeer)));
  CHECK(f.rendezvous.mapped() == kPublicPeer);

  // A port the NAT keeps is reported as it is.
  Fixture kept;
  kept.rendezvous.StartStun({kStunA}, 7001, 0, kept.out);
  CHECK(kept.Feed(kStunA, StunAnswer(kept.out.sent[0].data, {kPublicSelf.address, 7001})));
  CHECK(kept.rendezvous.mapped() == (Endpoint{kPublicSelf.address, 7001}));
}

void TestStunRetriesThenGivesUp() {
  Fixture f;
  f.rendezvous.StartStun({kStunA, kStunB}, 7001, 0, f.out);
  f.rendezvous.Tick(100, f.out);
  CHECK(f.out.sent.size() == 2);
  f.rendezvous.Tick(260, f.out);
  CHECK(f.out.sent.size() == 4);
  // Another transaction's answer, and an answer that is not STUN at all, change nothing.
  std::vector<uint8_t> foreign = f.out.sent[0].data;
  foreign[10] ^= 0xff;
  CHECK(f.Feed(kStunA, StunAnswer(foreign, kPublicPeer)));
  CHECK(f.rendezvous.stun_stage() == Rendezvous::Stage::kRunning);
  f.rendezvous.Tick(2600, f.out);
  CHECK(f.rendezvous.stun_stage() == Rendezvous::Stage::kFailed && !f.rendezvous.active());
  CHECK(f.rendezvous.mapped() == Endpoint{});
  CHECK(f.Count("stun mapped endpoint=none reason=no_answer local_port=7001") == 1);

  Fixture none;
  none.rendezvous.StartStun({}, 7001, 0, none.out);
  CHECK(none.rendezvous.stun_stage() == Rendezvous::Stage::kFailed && none.out.sent.empty());
}

void TestSecondStunMappingThatDiffers() {
  Fixture f;
  f.rendezvous.StartStun({kStunA, kStunB}, 7001, 0, f.out);
  f.Feed(kStunA, StunAnswer(f.out.sent[0].data, kPublicPeer));
  f.Feed(kStunB, StunAnswer(f.out.sent[1].data, {kPublicPeer.address, 54200}));
  CHECK(f.rendezvous.mapped() == kPublicPeer);
}

PeerInfo Peer(const std::string& ip, uint16_t port, const std::string& public_ip = {}, uint16_t public_port = 0) {
  PeerInfo peer;
  peer.slot = 2;
  peer.ip = ip;
  peer.port = port;
  peer.public_ip = public_ip;
  peer.public_port = public_port;
  return peer;
}

void TestCandidates() {
  // The STUN endpoint first; the observed address with the local port only after it, as a fallback.
  auto c = PeerCandidates(Peer("2001:db8:14d::1", 7001, "198.51.100.63", 54114), {}, kPublicSelf);
  CHECK(c.size() == 1 && c[0].type == CandidateType::kStun && c[0].endpoint == kPublicPeer);
  c = PeerCandidates(Peer("198.51.100.63", 7001, "198.51.100.63", 54114), {}, kPublicSelf);
  CHECK(c.size() == 2 && c[0].type == CandidateType::kStun && c[0].endpoint == kPublicPeer &&
        c[1].type == CandidateType::kObserved && c[1].endpoint == (Endpoint{kPublicPeer.address, 7001}));
  // A NAT that keeps the port makes both the same endpoint: offered once, as the STUN one.
  c = PeerCandidates(Peer("198.51.100.63", 54114, "198.51.100.63", 54114), {}, kPublicSelf);
  CHECK(c.size() == 1 && c[0].type == CandidateType::kStun);

  // IPv4-mapped IPv6 is the same IPv4 address.
  c = PeerCandidates(Peer("::ffff:198.51.100.63", 7001, "::ffff:198.51.100.63", 54114), {}, kPublicSelf);
  CHECK(c.size() == 2 && c[0].type == CandidateType::kStun && c[0].endpoint == kPublicPeer);

  // No STUN endpoint: only then the observed guess, and only when it is IPv4.
  c = PeerCandidates(Peer("198.51.100.63", 7001), {}, kPublicSelf);
  CHECK(c.size() == 1 && c[0].type == CandidateType::kObserved && c[0].endpoint == (Endpoint{kPublicPeer.address, 7001}));
  CHECK(PeerCandidates(Peer("2001:db8:14d::1", 7001), {}, kPublicSelf).empty());
  CHECK(PeerCandidates(Peer("not-an-ip", 7001), {}, kPublicSelf).empty());
  CHECK(PeerCandidates(Peer("", 7001), {}, kPublicSelf).empty());
  c = PeerCandidates(Peer("2001:db8:14d::1", 7001, "garbage", 54114), {}, kPublicSelf);
  CHECK(c.empty());
  c = PeerCandidates(Peer("198.51.100.63", 0, "198.51.100.63", 0), {}, kPublicSelf);  // no usable port anywhere
  CHECK(c.empty());

  // Same network: LAN endpoints first, then the STUN one.
  PeerInfo lan = Peer("198.51.100.63", 7002, "198.51.100.63", 54114);
  lan.same_network = true;
  lan.lan = {"127.0.0.1", "192.168.1.9"};
  c = PeerCandidates(lan, {"127.0.0.1", "192.168.1.5"}, kPublicPeer);
  CHECK(c.size() == 3 && c[0].type == CandidateType::kLan && c[0].endpoint == (Endpoint{0xC0A80109, 7002}) &&
        c[1].type == CandidateType::kStun && c[2].type == CandidateType::kObserved);
  // The same public address counts as the same network even when the WebSocket addresses differ.
  lan.same_network = false;
  c = PeerCandidates(lan, {"192.168.1.5"}, {kPublicPeer.address, 61000});
  CHECK(c.size() == 3 && c[0].type == CandidateType::kLan);
  c = PeerCandidates(lan, {"192.168.1.5"}, kPublicSelf);
  CHECK(c.size() == 2 && c[0].type == CandidateType::kStun);  // different networks: no LAN guesses
  // Same PC (its LAN address is ours): loopback, at the other instance's own port.
  lan.same_network = true;
  c = PeerCandidates(lan, {"192.168.1.9"}, kPublicPeer);
  CHECK(!c.empty() && c[0].endpoint == (Endpoint{0x7F000001, 7002}));

  // A "LAN" address that is none is never dialled, even from the same network.
  lan.lan = {"192.168.1.9", "8.8.8.8", "0.0.0.0", "not-an-ip", "2001:db8:14d::1", "169.254.1.1"};
  c = PeerCandidates(lan, {"127.0.0.1", "192.168.1.5"}, kPublicPeer);
  CHECK(c.size() == 4 && c[0].endpoint == (Endpoint{0xC0A80109, 7002}) && c[1].endpoint == (Endpoint{0xA9FE0101, 7002}) &&
        c[2].type == CandidateType::kStun && c[3].type == CandidateType::kObserved);
  // Loopback only ever means this PC: a peer on another PC of the network gets none.
  lan.lan = {"127.0.0.1", "192.168.1.9"};
  c = PeerCandidates(lan, {"127.0.0.1", "192.168.1.5"}, kPublicPeer);
  CHECK(std::none_of(c.begin(), c.end(), [](const Candidate& x) { return x.endpoint.address == 0x7F000001; }));
}

void TestPunchPacketFormat() {
  const std::vector<uint8_t> bytes = EncodePunch({PunchKind::kAck, 2, 0x0123456789abcdefull});
  CHECK(bytes.size() == 14 && std::memcmp(bytes.data(), "SFPN", 4) == 0);
  const auto packet = DecodePunch(bytes.data(), bytes.size());
  CHECK(packet && packet->kind == PunchKind::kAck && packet->side == 2 && packet->key == 0x0123456789abcdefull);
  CHECK(!DecodePunch(bytes.data(), 13));
  std::vector<uint8_t> bad = bytes;
  bad[4] = 9;
  CHECK(!DecodePunch(bad.data(), bad.size()));
  bad = bytes;
  bad[0] = 'X';
  CHECK(!DecodePunch(bad.data(), bad.size()));
  CHECK(PunchKey("m1") != PunchKey("m2") && PunchKey("m1") == PunchKey("m1") && PunchKey("") != 0);
}

void TestOnlyAnAcknowledgementSelects() {
  Fixture f;
  const uint64_t key = PunchKey("m1");
  f.rendezvous.StartPunch(key, 1, {{CandidateType::kStun, kPublicPeer}}, 0, f.out);
  CHECK(f.rendezvous.punch_stage() == Rendezvous::Stage::kRunning && f.SentTo(kPublicPeer) == 1);
  for (uint64_t t = 100; t <= 500; t += 100) f.rendezvous.Tick(t, f.out);
  CHECK(f.SentTo(kPublicPeer) == 6);
  CHECK(f.rendezvous.punch_stage() == Rendezvous::Stage::kRunning);

  // Its punch: answered, and no proof for this side.
  f.out.sent.clear();
  CHECK(f.Feed(kPublicPeer, EncodePunch({PunchKind::kPunch, 2, key})));
  CHECK(f.out.sent.size() == 1 && f.out.sent[0].to == kPublicPeer);
  const auto ack = DecodePunch(f.out.sent[0].data.data(), f.out.sent[0].data.size());
  CHECK(ack && ack->kind == PunchKind::kAck && ack->side == 1 && ack->key == key);
  CHECK(f.rendezvous.punch_stage() == Rendezvous::Stage::kRunning);

  // Stale (another match), its own side reflected back, or garbage: consumed, never selected or answered.
  f.out.sent.clear();
  CHECK(f.Feed(kPublicPeer, EncodePunch({PunchKind::kAck, 2, PunchKey("m0")})));
  CHECK(f.Feed(kPublicPeer, EncodePunch({PunchKind::kAck, 1, key})));
  CHECK(f.Feed(kPublicPeer, EncodePunch({PunchKind::kPunch, 2, PunchKey("m0")})));
  CHECK(f.out.sent.empty() && f.rendezvous.punch_stage() == Rendezvous::Stage::kRunning);

  // Game traffic is not the tap's.
  const std::vector<uint8_t> game = {'S', 'F', 'R', 'T', 1, 2, 3};
  CHECK(!f.Feed(kPublicPeer, game));
  CHECK(!f.Feed(kPublicPeer, {0}));

  CHECK(f.Feed(kPublicPeer, EncodePunch({PunchKind::kAck, 2, key})));
  CHECK(f.rendezvous.punch_stage() == Rendezvous::Stage::kDone && !f.rendezvous.active());
  CHECK(f.rendezvous.selected().endpoint == kPublicPeer && f.rendezvous.selected().type == CandidateType::kStun);
  CHECK(f.Count("udp candidate selected endpoint=198.51.100.63:54114 type=stun") == 1);

  // Once selected it stops punching but keeps answering, so the peer can finish too.
  f.out.sent.clear();
  f.rendezvous.Tick(600, f.out);
  CHECK(f.out.sent.empty());
  CHECK(f.Feed(kPublicPeer, EncodePunch({PunchKind::kPunch, 2, key})) && f.out.sent.size() == 1);
}

// The acknowledgement selects the address it came from, which a NAT may give another port than the advertised one.
void TestPeerReflexiveCandidate() {
  Fixture f;
  const uint64_t key = PunchKey("m1");
  f.rendezvous.StartPunch(key, 2, {{CandidateType::kStun, kPublicSelf}}, 0, f.out);
  const Endpoint other_port{kPublicSelf.address, 61234};
  f.Feed(other_port, EncodePunch({PunchKind::kPunch, 1, key}));
  f.out.sent.clear();
  f.rendezvous.Tick(100, f.out);
  CHECK(f.SentTo(other_port) == 1 && f.SentTo(kPublicSelf) == 1);
  f.Feed(other_port, EncodePunch({PunchKind::kAck, 1, key}));
  CHECK(f.rendezvous.selected().endpoint == other_port && f.rendezvous.selected().type == CandidateType::kPeer);
}

void TestPunchTimesOutAndStopForgetsTheMatch() {
  Fixture f;
  const uint64_t key = PunchKey("m1");
  f.rendezvous.StartPunch(key, 1, {{CandidateType::kStun, kPublicPeer}, {CandidateType::kStun, kPublicPeer}}, 0, f.out);
  f.rendezvous.Tick(9900, f.out);
  CHECK(f.rendezvous.punch_stage() == Rendezvous::Stage::kRunning);
  f.rendezvous.Tick(10000, f.out);
  CHECK(f.rendezvous.punch_stage() == Rendezvous::Stage::kFailed);
  CHECK(f.Count("udp rendezvous failed reason=punch_timeout candidates=1 peer_heard=false") == 1);
  const size_t sent = f.out.sent.size();
  f.rendezvous.Tick(10100, f.out);
  CHECK(f.out.sent.size() == sent);  // bounded: nothing more after the timeout

  Fixture none;
  none.rendezvous.StartPunch(key, 1, {}, 0, none.out);
  CHECK(none.rendezvous.punch_stage() == Rendezvous::Stage::kFailed);
  CHECK(none.Count("reason=no_candidates") == 1);

  Fixture stopped;
  stopped.rendezvous.StartPunch(key, 1, {{CandidateType::kStun, kPublicPeer}}, 0, stopped.out);
  stopped.rendezvous.Stop();
  stopped.out.sent.clear();
  CHECK(stopped.Feed(kPublicPeer, EncodePunch({PunchKind::kPunch, 2, key})));  // still not the game's
  CHECK(stopped.out.sent.empty() && stopped.rendezvous.punch_stage() == Rendezvous::Stage::kIdle);
  stopped.rendezvous.Tick(200, stopped.out);
  CHECK(stopped.out.sent.empty());
}

// Several pairs on the one socket: a punch is routed by its pair key and only that pair's rendezvous sees it.
void TestPairsAreRoutedByTheirOwnKey() {
  std::vector<std::string> logs;
  RendezvousSet set([&logs](const std::string& line) { logs.push_back(line); });
  FakeTransport out;
  const Endpoint two{0x0A000002, 7002}, three{0x0A000003, 7003}, four{0x0A000004, 7004};
  const uint64_t k12 = PairPunchKey("m1", 1, 2), k13 = PairPunchKey("m1", 1, 3), k14 = PairPunchKey("m1", 4, 1);
  CHECK(k12 == PairPunchKey("m1", 2, 1) && k12 != k13 && k13 != k14 && k12 != PairPunchKey("m2", 1, 2));
  set.pair(2).StartPunch(k12, 1, {{CandidateType::kLan, two}}, 0, out);
  set.pair(3).StartPunch(k13, 1, {{CandidateType::kLan, three}}, 0, out);
  set.pair(4).StartPunch(k14, 2, {{CandidateType::kLan, four}}, 0, out);
  out.sent.clear();

  // An acknowledgement for the pair with 3 selects that pair only.
  const std::vector<uint8_t> ack3 = EncodePunch({PunchKind::kAck, 2, k13});
  CHECK(set.Take(three, ack3.data(), ack3.size(), out));
  CHECK(set.pair(3).punch_stage() == Rendezvous::Stage::kDone && set.pair(2).punch_stage() == Rendezvous::Stage::kRunning &&
        set.pair(4).punch_stage() == Rendezvous::Stage::kRunning);
  // A punch of pair 1-4 is answered with that pair's side, and does not select anything.
  const std::vector<uint8_t> punch = EncodePunch({PunchKind::kPunch, 1, k14});
  CHECK(set.Take(four, punch.data(), punch.size(), out) && out.sent.size() == 1 && out.sent[0].to == four);
  const auto ack = DecodePunch(out.sent[0].data.data(), out.sent[0].data.size());
  CHECK(ack && ack->kind == PunchKind::kAck && ack->side == 2 && ack->key == k14);
  CHECK(set.pair(4).punch_stage() == Rendezvous::Stage::kRunning);
  // A punch of a key no pair owns is swallowed, never handed to the game.
  const std::vector<uint8_t> foreign = EncodePunch({PunchKind::kPunch, 2, PairPunchKey("other", 1, 2)});
  out.sent.clear();
  CHECK(set.Take(two, foreign.data(), foreign.size(), out) && out.sent.empty());
  // Game datagrams pass.
  const std::vector<uint8_t> game = {'T', 'M', 'L', 'B', 1};
  CHECK(!set.Take(two, game.data(), game.size(), out));
  // STUN answers go to the one STUN owner.
  set.stun().StartStun({kStunA}, 7001, 0, out);
  const std::vector<uint8_t> answer = StunAnswer(out.sent.back().data, kPublicPeer);
  CHECK(set.Take(kStunA, answer.data(), answer.size(), out) && set.stun().stun_stage() == Rendezvous::Stage::kDone &&
        set.stun().mapped() == kPublicPeer);
  set.StopPair(3);
  CHECK(!set.find_pair(3) && set.find_pair(2));
  set.Stop();
  CHECK(!set.find_pair(2) && !set.find_pair(4));
}

}  // namespace

int main() {
  std::printf("online rendezvous tests\n");
  TestPairsAreRoutedByTheirOwnKey();
  TestStunLearnsTheMappedEndpointWithItsOwnPort();
  TestStunRetriesThenGivesUp();
  TestSecondStunMappingThatDiffers();
  TestCandidates();
  TestPunchPacketFormat();
  TestOnlyAnAcknowledgementSelects();
  TestPeerReflexiveCandidate();
  TestPunchTimesOutAndStopForgetsTheMatch();
  std::printf("%d checks, %d failures\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}

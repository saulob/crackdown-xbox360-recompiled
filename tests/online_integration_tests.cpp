// Real clients against the Worker's logic on loopback: node server/crackdown/local/server.js, then
//   CRACKDOWN_LOBBY_TEST_URL=ws://127.0.0.1:8791/ online_integration_tests [direct|relay|refusals|repeat|public|compat|stream]
// Exits 77 (not run) without the variable. Only the online protocol and loopback UDP run; no game, no window.
// Two-player sessions, as Crackdown has: friends, invites, search, public sessions joined by strangers, Direct and Relay
// paths, the game's TCP stream carried over either, refusals for incompatible builds and missing content, and several
// matches in one run, each starting from nothing.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "netplay/guest_sockets.h"
#include "netplay/lobby_mux.h"
#include "netplay/online_game_socket.h"
#include "online_test_env.h"
#include "online/online_service.h"

using namespace crackdown::online;
namespace np = crackdown::netplay;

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

double Now() {
  static const auto start = std::chrono::steady_clock::now();
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

// A room connection the test can lose, as a dropped network would.
class LosableChannel final : public LobbyChannel {
 public:
  LosableChannel(std::unique_ptr<LobbyChannel> inner, std::atomic<bool>& lose) : inner_(std::move(inner)), lose_(lose) {}
  bool Poll(ChannelEvent& out) override {
    if (lose_.exchange(false)) {
      inner_->Close();
      out = {ChannelEvent::Kind::kClosed, "lost"};
      return true;
    }
    return inner_->Poll(out);
  }
  void Send(const std::string& text) override { inner_->Send(text); }
  bool SendBinary(std::vector<uint8_t>&& bytes) override { return inner_->SendBinary(std::move(bytes)); }
  void Close() override { inner_->Close(); }

 private:
  std::unique_ptr<LobbyChannel> inner_;
  std::atomic<bool>& lose_;
};

struct ClientOptions {
  std::string guest = kGuestBase;
  int build = kOnlineBuild;
  uint32_t content = 0;
};

struct Client {
  np::OnlineGameSocket socket;  // outlives the service, which taps it
  OnlineService service;
  std::string name;
  std::mutex mutex;
  std::vector<std::string> events;
  std::vector<std::string> logs;
  std::vector<AcceptedInvite> delivered;
  std::atomic<bool> lose_room{false};

  Client(const std::string& url, int id, const char* display_name, uint16_t port, const ClientOptions& options = {})
      : service(Config(url, id, options)), name(display_name) {
    socket.Open({port}, true);
    service.Apply({true, display_name});
    service.SetGameOpen(true);
  }

  ServiceConfig Config(const std::string& url, int id, const ClientOptions& options) {
    ServiceConfig config;
    config.url = url;
    config.guest = options.guest;
    config.build = options.build;
    config.content = options.content;
    config.version = "0.13.0";
    config.platform = "Windows";
    config.lan = {"127.0.0.1"};
    config.stun = "off";
    config.upnp = false;
    config.synchronous_probes = true;
    config.game_socket = &socket;
    // Every test player is its own identity: a 64-digit hex token made from its number.
    config.identity = [id] {
      char token[65];
      std::snprintf(token, sizeof token, "%064x", 0xC0DE00 + id);
      Identity identity;
      identity.token = token;
      identity.player_id = DerivePlayerId(identity.token);
      return identity;
    };
    config.event = [this](const SessionEvent& event) {
      std::lock_guard<std::mutex> lock(mutex);
      events.push_back(event.name);
    };
    config.log = [this](const std::string& line) {
      std::lock_guard<std::mutex> lock(mutex);
      logs.push_back(line);
    };
    config.invite_accepted = [this](const AcceptedInvite& invite) {
      std::lock_guard<std::mutex> lock(mutex);
      delivered.push_back(invite);
    };
    config.open_channel = [this](const std::string& channel_url) -> std::unique_ptr<LobbyChannel> {
      std::unique_ptr<LobbyChannel> link = OpenLobbyLink(channel_url);
      if (channel_url.find("/match/") == std::string::npos) return link;
      return std::make_unique<LosableChannel>(std::move(link), lose_room);
    };
    return config;
  }

  std::string code() { return service.snapshot().friend_code; }

  bool Logged(const std::string& part) {
    std::lock_guard<std::mutex> lock(mutex);
    for (const std::string& line : logs) {
      if (line.find(part) != std::string::npos) return true;
    }
    return false;
  }

  bool Saw(const std::string& event) {
    std::lock_guard<std::mutex> lock(mutex);
    for (const std::string& seen : events) {
      if (seen == event) return true;
    }
    return false;
  }

  size_t Delivered() {
    std::lock_guard<std::mutex> lock(mutex);
    return delivered.size();
  }

  std::optional<PeerView> PeerOf(int slot) {
    for (const PeerView& peer : service.snapshot().peers) {
      if (peer.slot == slot) return peer;
    }
    return std::nullopt;
  }

  bool PeerReady(int slot) {
    const auto peer = PeerOf(slot);
    return peer && (peer->transport == MatchTransport::kDirect || peer->transport == MatchTransport::kRelay);
  }
};

using Clients = std::vector<Client*>;

bool WaitFor(const std::function<bool()>& done, const Clients& clients, double seconds = 25.0) {
  const double end = Now() + seconds;
  while (Now() < end) {
    for (Client* client : clients) client->service.Update(Now());
    if (done()) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  return false;
}

bool SignedIn(const Clients& clients) {
  return WaitFor([&] {
    for (Client* client : clients) {
      const Snapshot s = client->service.snapshot();
      if (s.connection != Connection::kOnline || s.friend_code.empty() || !s.fetched) return false;
    }
    return true;
  }, clients);
}

bool HasFriend(Client& client, const std::string& code) {
  for (const Friend& f : client.service.snapshot().friends) {
    if (f.player == code) return true;
  }
  return false;
}

bool BecomeFriends(Client& a, Client& b, const Clients& clients) {
  if (!SignedIn({&a, &b})) return false;
  if (HasFriend(a, b.code()) && HasFriend(b, a.code())) return true;
  if (a.service.AddFriend(b.code()) != FriendRequestResult::kSent) return false;
  if (!WaitFor([&] { return !b.service.snapshot().incoming.empty(); }, clients)) return false;
  b.service.AcceptFriend(a.code());
  return WaitFor([&] { return HasFriend(a, b.code()) && HasFriend(b, a.code()); }, clients);
}

bool FormParty(Client& host, Client& guest, const Clients& clients) {
  if (!host.service.CreateParty()) return false;
  if (!WaitFor([&] { return host.service.party().has_value(); }, clients)) return false;
  if (!host.service.InviteToParty(guest.code())) return false;
  if (!WaitFor([&] { return !guest.service.Invites().empty(); }, clients)) return false;
  if (!guest.service.AcceptPartyInvite(guest.service.Invites().front().id)) return false;
  return WaitFor([&] { return host.service.party() && host.service.party()->members.size() == 2; }, clients);
}

bool PairConnected(Client& a, Client& b) {
  return a.PeerReady(b.service.my_slot()) && b.PeerReady(a.service.my_slot());
}

// A datagram from `from` reaches `to` over whichever path the pair chose.
bool Delivers(Client& from, Client& to, const Clients& clients) {
  const int to_slot = to.service.my_slot();
  const int from_slot = from.service.my_slot();
  const auto assignment = from.service.Assignment(to_slot);
  if (!assignment) return false;
  const std::optional<np::Endpoint> endpoint =
      np::LobbyPeerEndpoint(to_slot, assignment->relay, assignment->peer_ip, assignment->peer_port);
  if (!endpoint) return false;
  const std::string text = "HELLO " + std::to_string(from_slot) + ">" + std::to_string(to_slot);
  if (!from.socket.Send(*endpoint, reinterpret_cast<const uint8_t*>(text.data()), text.size())) return false;
  return WaitFor([&] {
    uint8_t buffer[64];
    np::Endpoint origin;
    while (const size_t size = to.socket.Receive(buffer, sizeof buffer, origin)) {
      if (std::string(reinterpret_cast<char*>(buffer), size) == text) return true;
    }
    return false;
  }, clients, 5.0);
}

void Leave(const Clients& clients) {
  for (Client* client : clients) client->service.Apply({false, client->name});
  WaitFor([] { return false; }, clients, 0.3);
}

void BlockBetween(Client& x, Client& y) {
  const uint16_t x_port = x.socket.bound_port();
  const uint16_t y_port = y.socket.bound_port();
  x.socket.SetDirectFilter([y_port](const np::Endpoint& endpoint) { return endpoint.port != y_port; });
  y.socket.SetDirectFilter([x_port](const np::Endpoint& endpoint) { return endpoint.port != x_port; });
}

void TestTwoPlayersDirect(const std::string& url) {
  std::printf("  two players, direct\n");
  Client a(url, 1, "Alpha", 58201), b(url, 2, "Bravo", 58202);
  const Clients clients = {&a, &b};
  CHECK(BecomeFriends(a, b, clients));
  CHECK(FormParty(a, b, clients));
  const Party party = *a.service.party();
  CHECK(party.members.size() == 2 && party.host == a.code() && party.slots == 2);
  CHECK(a.service.my_slot() == 1 && b.service.my_slot() == 2);
  CHECK(b.service.party()->match == party.match && !party.diag.empty() && b.service.party()->diag == party.diag);

  CHECK(WaitFor([&] { return PairConnected(a, b); }, clients));
  CHECK(a.PeerOf(2)->transport == MatchTransport::kDirect && !a.PeerOf(2)->relay_used);
  CHECK(a.service.Assignments().size() == 1 && b.service.Assignments().size() == 1);
  CHECK(Delivers(a, b, clients) && Delivers(b, a, clients));
  CHECK(WaitFor([&] { return a.PeerOf(2) && a.PeerOf(2)->rtt_ms && b.PeerOf(1) && b.PeerOf(1)->rtt_ms; }, clients, 15.0));
  CHECK(a.PeerOf(2)->rtt_ms && *a.PeerOf(2)->rtt_ms < 1000);

  // The game's own session advertisement, two slots wide, found by the party's guest.
  a.service.HostPlayerMatch({}, 2);
  CHECK(WaitFor([&] { return !a.service.snapshot().player_match.session.empty(); }, clients));
  b.service.SetPlayerMatchSearch(true);
  CHECK(WaitFor([&] { return !b.service.PlayerMatchResults().empty(); }, clients));
  CHECK(b.service.PlayerMatchResults().front().slots == 2 && b.service.PlayerMatchResults().front().player == a.code());
  CHECK(b.service.JoinPlayerMatch(b.service.PlayerMatchResults().front().session));
  CHECK(WaitFor([&] { return b.Saw("join_completed"); }, clients));

  // A third player cannot enter a full session.
  Client c(url, 3, "Charlie", 58203);
  const Clients with_c = {&a, &b, &c};
  CHECK(BecomeFriends(a, c, with_c));
  a.service.InviteToParty(c.code());
  CHECK(WaitFor([&] { return a.service.snapshot().notice == "The party is full."; }, with_c, 5.0));
  CHECK(!c.service.party().has_value() && a.service.party()->members.size() == 2);

  // The game starts: both exchange game traffic.
  for (Client* client : clients) client->service.NoteGameStart();
  a.service.SetPeerLink(2, NetplayLink::kConnected);
  b.service.SetPeerLink(1, NetplayLink::kConnected);
  CHECK(WaitFor([&] { return a.Saw("game_start_success") && b.Saw("game_start_success"); }, with_c, 10.0));

  // The guest disconnects without leaving: the host sees its peer go.
  b.service.Apply({false, b.name});
  CHECK(WaitFor([&] {
    const auto host_party = a.service.party();
    const PartyMember* guest = host_party ? host_party->member(2) : nullptr;
    return !guest || guest->state == MemberState::kDisconnected;
  }, with_c, 15.0));
  // And reconnects: the same identity signs in again with its friends intact.
  b.service.Apply({true, b.name});
  CHECK(SignedIn({&b}) && WaitFor([&] { return HasFriend(b, a.code()); }, with_c));
  CHECK(b.Logged("online signed in"));
  CHECK(a.Saw("direct_attempt") && a.Saw("transport_selected") && b.Saw("invite_received"));
  Leave(with_c);
}

void TestRelayFallbackOutlivesALostRoom(const std::string& url) {
  std::printf("  relay fallback, and a relayed pair outlives a lost room connection\n");
  Client a(url, 4, "Alpha", 58221), b(url, 5, "Bravo", 58222);
  const Clients clients = {&a, &b};
  BlockBetween(a, b);
  CHECK(BecomeFriends(a, b, clients));
  CHECK(FormParty(a, b, clients));
  CHECK(WaitFor([&] { return PairConnected(a, b); }, clients, 40.0));
  CHECK(a.PeerOf(2)->transport == MatchTransport::kRelay && b.PeerOf(1)->transport == MatchTransport::kRelay);
  CHECK(a.PeerOf(2)->relay_used && !a.PeerOf(2)->fallback_reason.empty() && a.PeerOf(2)->relay_result == "ok");
  CHECK(a.Saw("relay_fallback"));
  CHECK(Delivers(a, b, clients) && Delivers(b, a, clients));
  CHECK(a.socket.peer_traffic(2).relay_tx_packets > 0 && a.socket.peer_traffic(2).udp_tx_packets == 0);

  b.lose_room = true;
  CHECK(WaitFor([&] { return b.Logged("relay resumed peer=1") && a.Logged("relay resumed peer=2"); }, clients));
  CHECK(Delivers(a, b, clients) && Delivers(b, a, clients));
  a.lose_room = true;
  CHECK(WaitFor([&] { return a.service.snapshot().room_state != "online"; }, clients, 2.0));
  CHECK(WaitFor([&] { return a.service.snapshot().room_state == "online"; }, clients));
  CHECK(WaitFor([&] { return Delivers(a, b, clients) && Delivers(b, a, clients); }, clients, 10.0));
  CHECK(a.PeerOf(2)->failure.empty() && b.PeerOf(1)->failure.empty());
  Leave(clients);
}

void TestRefusals(const std::string& url) {
  std::printf("  refusals\n");
  Client a(url, 6, "Alpha", 58231), b(url, 7, "Bravo", 58232);
  const Clients clients = {&a, &b};
  CHECK(BecomeFriends(a, b, clients));
  CHECK(!a.service.InviteToParty(b.code()));  // no party yet
  CHECK(a.service.CreateParty());
  CHECK(WaitFor([&] { return a.service.party().has_value(); }, clients));
  CHECK(a.service.InviteToParty(b.code()));
  CHECK(WaitFor([&] { return !b.service.Invites().empty(); }, clients));
  const std::string id = b.service.Invites().front().id;
  b.service.DeclinePartyInvite(id);
  CHECK(b.service.Invites().empty() && !b.service.AcceptPartyInvite(id));
  CHECK(!b.service.party().has_value());
  a.service.LeaveParty();
  CHECK(!a.service.party().has_value());
  // Joining a session nobody advertises is refused, not hung.
  b.service.SetPlayerMatchSearch(true);
  CHECK(!b.service.JoinPlayerMatch("0123456789abcdef"));
  Leave(clients);
}

void HostMatch(Client& host, const Clients& clients, const SessionOptions& options = {}) {
  host.service.HostPlayerMatch({}, 2, options);
  // The game always publishes its QoS listen data with its session; an invited guest's probe needs it.
  host.service.SetPlayerMatchQos({0x43, 0x52, 0x41, 0x4B});
  CHECK(WaitFor([&] { return !host.service.snapshot().player_match.session.empty() && host.service.party(); }, clients));
}

// The way the game's Quick Match goes: search until the session shows, then join it.
void JoinBySearch(Client& guest, const Clients& clients) {
  CHECK(WaitFor([&] {
    guest.service.AskPlayerMatchSearch();
    return !guest.service.PlayerMatchResults().empty();
  }, clients));
  CHECK(guest.service.JoinPlayerMatch(guest.service.PlayerMatchResults().front().session));
  CHECK(WaitFor([&] { return guest.service.party().has_value(); }, clients));
}

// The way an accepted invite goes: the party first, then the game joins the session the invite names.
void JoinByInvite(Client& host, Client& guest, const Clients& clients) {
  CHECK(host.service.InviteToParty(guest.code()));
  CHECK(WaitFor([&] { return !guest.service.Invites().empty(); }, clients));
  CHECK(guest.service.AcceptPartyInvite(guest.service.Invites().front().id));
  CHECK(WaitFor([&] { return guest.service.AcceptedInviteInfo().has_value(); }, clients));
  const AcceptedInvite accepted = *guest.service.AcceptedInviteInfo();
  CHECK(accepted.slots == 2 && accepted.qos == "4352414b");
  CHECK(guest.service.JoinPlayerMatch(accepted.session));
  CHECK(WaitFor([&] { return !guest.service.AcceptedInviteInfo().has_value(); }, clients));
}

void EndMatch(const Clients& players, const Clients& clients) {
  for (Client* player : players) {
    player->service.CancelPlayerMatch();
    player->service.LeaveFinishedMatch();
  }
  CHECK(WaitFor([&] {
    for (Client* player : players) {
      if (player->service.party() || !player->service.Peers().empty() || !player->service.Assignments().empty()) return false;
      if (player->service.snapshot().player_match.hosting) return false;
    }
    return true;
  }, clients));
}

void CheckNothingCarriedOver(const Clients& players) {
  for (Client* player : players) {
    uint8_t buffer[64];
    np::Endpoint origin;
    while (const size_t size = player->socket.Receive(buffer, sizeof buffer, origin)) {
      CHECK(std::memcmp(buffer, "HELLO", std::min<size_t>(size, 5)) != 0);
    }
  }
}

void TestMatchesInARow(const std::string& url) {
  std::printf("  matches in a row\n");
  Client a(url, 8, "Alpha", 58241), b(url, 9, "Bravo", 58242);
  const Clients clients = {&a, &b};
  CHECK(BecomeFriends(a, b, clients));
  std::set<std::string> matches, sessions;
  const auto play = [&](Client& host, Client& guest) {
    const std::string match = host.service.party()->match;
    CHECK(matches.insert(match).second);
    CHECK(sessions.insert(host.service.snapshot().player_match.session).second);
    CHECK(guest.service.party() && guest.service.party()->match == match && host.service.my_slot() == 1);
    CHECK(WaitFor([&] { return PairConnected(host, guest); }, clients));
    CHECK(Delivers(host, guest, clients) && Delivers(guest, host, clients));
  };
  HostMatch(a, clients);
  JoinBySearch(b, clients);
  play(a, b);
  EndMatch(clients, clients);
  CheckNothingCarriedOver(clients);

  HostMatch(a, clients);
  JoinByInvite(a, b, clients);
  play(a, b);
  EndMatch(clients, clients);
  CheckNothingCarriedOver(clients);

  // The guest hosts and the host joins.
  HostMatch(b, clients);
  JoinBySearch(a, clients);
  play(b, a);
  EndMatch(clients, clients);
  Leave(clients);
}

const LobbySession* ListedSession(Client& viewer, const std::string& session) {
  static thread_local LobbySession found;
  for (const LobbySession& row : viewer.service.snapshot().lobby.sessions) {
    if (row.session == session) {
      found = row;
      return &found;
    }
  }
  return nullptr;
}

void TestPublicSessionJoinedByAStranger(const std::string& url) {
  std::printf("  public session joined by a stranger\n");
  Client host(url, 10, "Alpha", 58251), stranger(url, 11, "Bravo", 58252), outsider(url, 12, "Charlie", 58253);
  const Clients clients = {&host, &stranger, &outsider};
  CHECK(SignedIn(clients));
  CHECK(host.service.Capabilities().public_sessions);
  CHECK(host.service.Capabilities().max_party == 2);

  // Friends-only sessions are never listed to strangers.
  HostMatch(host, clients);
  const std::string friends_only = host.service.snapshot().player_match.session;
  stranger.service.NoteLobbyViewed();
  CHECK(WaitFor([&] { return stranger.service.snapshot().lobby.sessions_fetched; }, clients));
  CHECK(!ListedSession(stranger, friends_only));
  host.service.CancelPlayerMatch();
  host.service.LeaveFinishedMatch();
  CHECK(WaitFor([&] { return !host.service.party(); }, clients));

  SessionOptions open;
  open.privacy = kPrivacyPublic;
  HostMatch(host, clients, open);
  const std::string session = host.service.snapshot().player_match.session;
  CHECK(WaitFor([&] {
    stranger.service.NoteLobbyViewed();
    stranger.service.RefreshLobby();
    return ListedSession(stranger, session) != nullptr;
  }, clients, 40.0));
  const LobbySession* row = ListedSession(stranger, session);
  CHECK(row && row->joinable && row->players == 1 && row->capacity == 2 && row->name == "Alpha" && !row->friend_host);

  // The game's own search lists it too, without the host's friend code.
  CHECK(WaitFor([&] {
    stranger.service.AskPlayerMatchSearch();
    for (const PlayerMatchAd& ad : stranger.service.PlayerMatchResults()) {
      if (ad.session == session) return ad.player.empty() && ad.privacy == "public";
    }
    return false;
  }, clients));

  // Joined from the launcher: the party first, then the game is told as for an accepted invite.
  CHECK(stranger.service.JoinLobbySession(session));
  CHECK(WaitFor([&] { return stranger.Delivered() == 1 && stranger.service.party().has_value(); }, clients));
  CHECK(stranger.service.JoinPlayerMatch(session));
  CHECK(WaitFor([&] { return PairConnected(host, stranger); }, clients));
  CHECK(Delivers(host, stranger, clients) && Delivers(stranger, host, clients));

  // Full now: a second stranger sees it as not joinable.
  CHECK(WaitFor([&] {
    outsider.service.NoteLobbyViewed();
    outsider.service.RefreshLobby();
    const LobbySession* seen = ListedSession(outsider, session);
    return !seen || !seen->joinable;
  }, clients, 40.0));
  EndMatch({&host, &stranger}, clients);

  Leave(clients);
}

void TestIncompatibleClientsNeverMeet(const std::string& url) {
  std::printf("  incompatible builds and missing content\n");
  ClientOptions tu6;
  tu6.guest = kGuestTu6;
  tu6.content = kContentFreeForAll;
  ClientOptions tu6_bare;
  tu6_bare.guest = kGuestTu6;
  ClientOptions newer;
  newer.build = kOnlineBuild + 1;
  Client base(url, 13, "Alpha", 58261), host(url, 14, "Bravo", 58262, tu6), bare(url, 15, "Charlie", 58263, tu6_bare),
      future(url, 16, "Delta", 58264, newer);
  const Clients clients = {&base, &host, &bare, &future};
  CHECK(SignedIn(clients));

  SessionOptions racing;
  racing.privacy = kPrivacyPublic;
  racing.mode = "street_race";
  racing.required = kContentFreeForAll;
  HostMatch(host, clients, racing);
  const std::string session = host.service.snapshot().player_match.session;

  // Same guest without the content: listed, not joinable, and the join is refused.
  CHECK(WaitFor([&] {
    bare.service.NoteLobbyViewed();
    bare.service.RefreshLobby();
    return ListedSession(bare, session) != nullptr;
  }, clients, 40.0));
  const LobbySession* row = ListedSession(bare, session);
  CHECK(row && !row->joinable && row->content == "content_missing" && row->required == kContentFreeForAll && row->mode == "street_race");
  CHECK(!bare.service.JoinLobbySession(session));

  // Another guest or another build never sees it.
  for (Client* other : {&base, &future}) {
    other->service.NoteLobbyViewed();
    other->service.RefreshLobby();
  }
  CHECK(WaitFor([&] { return base.service.snapshot().lobby.sessions_fetched && future.service.snapshot().lobby.sessions_fetched; },
                clients));
  CHECK(!ListedSession(base, session) && !ListedSession(future, session));

  // Friends across guests stay friends, but an invite across them is refused.
  CHECK(BecomeFriends(host, base, clients));
  CHECK(WaitFor([&] { return !host.service.snapshot().friends.empty() && !host.service.snapshot().friends[0].compatible; }, clients));
  CHECK(!host.service.InviteToParty(base.code()));
  CHECK(host.service.InviteFailureReason(base.code()) == "version_mismatch");
  CHECK(WaitFor([&] { return host.service.snapshot().notice == "Game versions do not match."; }, clients, 5.0));
  CHECK(base.service.Invites().empty());
  Leave(clients);
}

// The peer link the game's sockets use, over the gameplay socket of a running match.
class MuxLink final : public np::PeerLink {
 public:
  explicit MuxLink(np::LobbyMux& mux) : mux_(mux) {}
  bool Send(int slot, const np::LobbyDatagram& d) override { return mux_.SendLobby(slot, d); }
  bool Take(int& slot, np::LobbyDatagram& d) override { return mux_.TakeLobby(slot, d); }

 private:
  np::LobbyMux& mux_;
};

// The game's TCP connection (host listens on 1002, the guest connects from 1000) carried over a real match transport.
void StreamOver(Client& host, Client& guest, const Clients& clients, bool relay) {
  const auto host_to_guest = host.service.Assignment(2);
  const auto guest_to_host = guest.service.Assignment(1);
  CHECK(host_to_guest && guest_to_host);
  if (!host_to_guest || !guest_to_host) return;
  CHECK(host_to_guest->relay == relay && guest_to_host->relay == relay);
  np::LobbyMux host_mux(host.socket), guest_mux(guest.socket);
  host_mux.SetMatch(0x00C0FFEE);
  guest_mux.SetMatch(0x00C0FFEE);
  host_mux.SetPeer(2, *np::LobbyPeerEndpoint(2, host_to_guest->relay, host_to_guest->peer_ip, host_to_guest->peer_port));
  guest_mux.SetPeer(1, *np::LobbyPeerEndpoint(1, guest_to_host->relay, guest_to_host->peer_ip, guest_to_host->peer_port));
  MuxLink host_link(host_mux), guest_link(guest_mux);
  np::GuestSockets host_sockets(7), guest_sockets(9);
  const std::vector<np::NetRoute> host_routes{{2, 0x0A530202}};
  const std::vector<np::NetRoute> guest_routes{{1, 0x0A530101}};

  const uint32_t listener = host_sockets.Create(true);
  CHECK(host_sockets.Bind(listener, 1002) == 0 && host_sockets.Listen(listener) == 0);
  const uint32_t client = guest_sockets.Create(true);
  CHECK(guest_sockets.Bind(client, 1000) == 0);
  CHECK(guest_sockets.Connect(client, 0x0A530101, 1002, Now(), guest_routes) == np::kWsaWouldBlock);
  uint32_t server = 0;
  const auto pump = [&] {
    host_sockets.Pump(Now(), host_routes, host_link);
    guest_sockets.Pump(Now(), guest_routes, guest_link);
  };
  CHECK(WaitFor([&] {
    pump();
    uint32_t error = 0;
    if (!server) {
      if (auto accepted = host_sockets.Accept(listener, host_routes, error)) server = accepted->handle;
    }
    return server && guest_sockets.Ready(client).writable;
  }, clients, 10.0));

  std::vector<uint8_t> data(96 * 1024);
  for (size_t i = 0; i < data.size(); ++i) data[i] = uint8_t(i * 7 + 3);
  size_t sent = 0;
  std::vector<uint8_t> got;
  CHECK(WaitFor([&] {
    uint32_t error = 0;
    if (sent < data.size()) {
      const int64_t n = host_sockets.Send(server, data.data() + sent, data.size() - sent, host_routes, host_link, error);
      if (n > 0) sent += size_t(n);
    }
    pump();
    uint8_t buffer[1024];
    int64_t n = 0;
    while ((n = guest_sockets.Recv(client, buffer, sizeof buffer, error)) > 0) got.insert(got.end(), buffer, buffer + n);
    return got.size() >= data.size();
  }, clients, 30.0));
  CHECK(got == data);

  // And VDP datagrams beside it, on port 1000 at both ends.
  const uint32_t host_vdp = host_sockets.Create(false), guest_vdp = guest_sockets.Create(false);
  host_sockets.Bind(host_vdp, 1000);
  guest_sockets.Bind(guest_vdp, 1000);
  const uint8_t state[] = {0, 8, 0, 42, 1, 2, 3, 4};
  uint32_t error = 0;
  CHECK(guest_sockets.SendTo(guest_vdp, 0x0A530101, 1000, state, sizeof state, guest_routes, guest_link, error) == 8);
  CHECK(WaitFor([&] {
    pump();
    return host_sockets.Ready(host_vdp).readable;
  }, clients, 5.0));
  uint8_t buffer[16];
  np::GuestSockets::Received from;
  CHECK(host_sockets.Recv(host_vdp, buffer, sizeof buffer, error, &from) == 8 && std::memcmp(buffer, state, 8) == 0);
  CHECK(from.address == 0x0A530202 && from.port == 1000);

  guest_sockets.Close(client);
  CHECK(WaitFor([&] {
    pump();
    uint8_t byte = 0;
    return host_sockets.Recv(server, &byte, 1, error) == 0;
  }, clients, 5.0));
}

void TestGameStreamOverDirectAndRelay(const std::string& url) {
  std::printf("  the game's stream and datagrams over direct and relay\n");
  {
    Client a(url, 17, "Alpha", 58271), b(url, 18, "Bravo", 58272);
    const Clients clients = {&a, &b};
    CHECK(BecomeFriends(a, b, clients) && FormParty(a, b, clients));
    CHECK(WaitFor([&] { return PairConnected(a, b); }, clients));
    StreamOver(a, b, clients, false);
    Leave(clients);
  }
  {
    Client a(url, 19, "Alpha", 58273), b(url, 20, "Bravo", 58274);
    const Clients clients = {&a, &b};
    BlockBetween(a, b);
    CHECK(BecomeFriends(a, b, clients) && FormParty(a, b, clients));
    CHECK(WaitFor([&] { return PairConnected(a, b); }, clients, 40.0));
    StreamOver(a, b, clients, true);
    Leave(clients);
  }
}

}  // namespace

int main(int argc, char** argv) {
  const std::string only = argc > 1 ? argv[1] : "";
  const std::string url = TestEnv("CRACKDOWN_LOBBY_TEST_URL");
  if (url.empty()) {
    std::printf("skipped: CRACKDOWN_LOBBY_TEST_URL is not set\n");
    return 77;
  }
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  std::printf("online integration tests (two-player sessions)\n");
  if (only.empty() || only == "direct") TestTwoPlayersDirect(url);
  if (only.empty() || only == "relay") TestRelayFallbackOutlivesALostRoom(url);
  if (only.empty() || only == "refusals") TestRefusals(url);
  if (only.empty() || only == "repeat") TestMatchesInARow(url);
  if (only.empty() || only == "public") TestPublicSessionJoinedByAStranger(url);
  if (only.empty() || only == "compat") TestIncompatibleClientsNeverMeet(url);
  if (only.empty() || only == "stream") TestGameStreamOverDirectAndRelay(url);
  std::printf("%d checks, %d failures\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}

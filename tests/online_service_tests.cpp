// Online service state machine over a scripted channel: Online off by default, sign-in, friends, the party and its
// invites, the match room, the game-session advertisement, reconnects, telemetry and the connection test.
// Headless: no sockets, no threads, no window.
// Run: crackdown_online_service_tests

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <deque>
#include <memory>
#include <stdexcept>
#include <regex>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "netplay/online_game_socket.h"
#include "online/friend_view.h"
#include "online/online_service.h"
#include "online/telemetry.h"

using namespace crackdown::online;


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

#define CHECK_MSG(cond, message)                                      \
  do {                                                                \
    ++g_checks;                                                       \
    if (!(cond)) {                                                    \
      ++g_failures;                                                   \
      std::printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, message); \
    }                                                                 \
  } while (0)

constexpr char kToken[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
constexpr char kFriendA[] = "ABCD-2345";
constexpr char kFriendB[] = "EFGH-6789";
constexpr char kSession[] = "00112233445566aa";

bool Contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

bool HasNotice(const std::vector<std::string>& notices, const std::string& text) {
  return std::find(notices.begin(), notices.end(), text) != notices.end();
}

struct ChannelState {
  std::string url;
  std::deque<ChannelEvent> in;
  std::vector<std::string> sent;
  std::vector<std::vector<uint8_t>> binary;
  bool closed = false;
};

class FakeChannel final : public LobbyChannel {
 public:
  explicit FakeChannel(std::shared_ptr<ChannelState> state) : state_(std::move(state)) {}
  bool Poll(ChannelEvent& out) override {
    if (state_->in.empty()) return false;
    out = std::move(state_->in.front());
    state_->in.pop_front();
    return true;
  }
  void Send(const std::string& text) override { state_->sent.push_back(text); }
  bool SendBinary(std::vector<uint8_t>&& bytes) override {
    if (state_->closed) return false;
    state_->binary.push_back(std::move(bytes));
    return true;
  }
  void Close() override { state_->closed = true; }

 private:
  std::shared_ptr<ChannelState> state_;
};

int SeqOf(const std::string& request) {
  const size_t at = request.find("\"seq\":");
  return at == std::string::npos ? 0 : std::atoi(request.c_str() + at + 6);
}

std::string FriendJson(const char* player, const char* name, bool online, const char* state = "online",
                       const char* guest = "base", bool compatible = true, bool game_open = true) {
  return std::string("{\"player\":\"") + player + "\",\"name\":\"" + name + "\",\"online\":" + (online ? "true" : "false") +
         ",\"state\":\"" + (online ? state : "offline") + "\",\"platform\":\"Windows\",\"version\":\"0.2.2\",\"guest\":\"" +
         guest + "\",\"compatible\":" + (compatible ? "true" : "false") + ",\"game_open\":" + (game_open ? "true" : "false") + "}";
}

std::string LobbyJson(const char* player, const char* name, const char* state = "online", bool compatible = true) {
  return std::string("{\"player\":\"") + player + "\",\"name\":\"" + name + "\",\"state\":\"" + state +
         "\",\"platform\":\"Windows\",\"version\":\"0.2.2\",\"guest\":\"base\",\"compatible\":" +
         (compatible ? "true" : "false") + "}";
}

std::string LobbyRowJson(const char* handle, const char* name, const char* relation = "none",
                         const char* display_name = nullptr) {
  return std::string("{\"player\":\"") + handle + "\",\"name\":\"" + name + "\",\"version\":\"0.2.2\",\"state\":\"" +
         relation + "\"" + (display_name ? std::string(",\"display_name\":\"") + display_name + "\"" : std::string()) + "}";
}

struct Rig {
  std::vector<std::shared_ptr<ChannelState>> channels;
  std::vector<std::string> logs;
  int test_calls = 0;
  bool test_throws = false;
  bool beacon_throws = false;
  std::vector<std::string> beacons;
  std::vector<AcceptedInvite> delivered;
  std::vector<std::string> refused;
  std::vector<std::pair<std::string, std::string>> invite_refusals;
  ConnectionReport test_result;
  ConnectionTestRequest test_request;
  std::unique_ptr<OnlineService> service;
  std::string me;
  double now = 100;
  int identity_pending = 0;
  std::string identity_pending_text;
  int identity_asked = 0;
  bool delivered_probe = false;
  bool probe_saw_party = false;

  explicit Rig(const std::string& guest = kGuestBase, bool ephemeral = false, const std::string& token = kToken,
               crackdown::netplay::OnlineGameSocket* socket = nullptr) {
    ServiceConfig config;
    config.url = "wss://example.test/";
    config.guest = guest;
    config.version = "0.2.2";
    config.platform = "Windows";
    config.synchronous_probes = true;
    config.lan = {"127.0.0.1", "192.168.1.5"};
    config.game_socket = socket;
    config.resolve_stun = [](const std::string&) { return std::vector<crackdown::netplay::Endpoint>(); };
    config.identity = [this, ephemeral, token] {
      ++identity_asked;
      Identity id;
      if (identity_pending > 0) {
        --identity_pending;
        id.pending = true;
        id.error = identity_pending_text;
        return id;
      }
      id.token = token;
      id.player_id = DerivePlayerId(token);
      id.ephemeral = ephemeral;
      return id;
    };
    config.log = [this](const std::string& line) { logs.push_back(line); };
    config.open_channel = [this](const std::string& url) {
      auto state = std::make_shared<ChannelState>();
      state->url = url;
      channels.push_back(state);
      return std::unique_ptr<LobbyChannel>(new FakeChannel(state));
    };
    config.test = [this](const ConnectionTestRequest& request) {
      ++test_calls;
      test_request = request;
      if (test_throws) throw std::runtime_error("test broke");
      return test_result;
    };
    config.invite_accepted = [this](const AcceptedInvite& invite) {
      delivered.push_back(invite);
      if (delivered_probe) probe_saw_party = service->party().has_value();
    };
    config.refused = [this](const std::string& code) { refused.push_back(code); };
    config.invite_refused = [this](const std::string& player, const std::string& code) {
      invite_refusals.emplace_back(player, code);
    };
    config.test_beacon = [this](const std::string& path) {
      beacons.push_back(path);
      if (beacon_throws) throw std::runtime_error("beacon broke");
    };
    service = std::make_unique<OnlineService>(config);
    me = DerivePlayerId(token);
  }

  int CountLogs(const std::string& part) const {
    int n = 0;
    for (const std::string& line : logs) n += Contains(line, part) ? 1 : 0;
    return n;
  }

  ChannelState& Last() {
    for (auto it = channels.rbegin(); it != channels.rend(); ++it) {
      if (!Contains((*it)->url, "/match/")) return **it;
    }
    return *channels.back();
  }
  ChannelState& Room() {
    for (auto it = channels.rbegin(); it != channels.rend(); ++it) {
      if (Contains((*it)->url, "/match/")) return **it;
    }
    return *channels.back();
  }
  void FeedRoom(const std::string& text) {
    Room().in.push_back({ChannelEvent::Kind::kText, text});
    Tick(0.01);
  }
  void EventRoom(ChannelEvent::Kind kind, const std::string& why = {}) {
    Room().in.push_back({kind, why});
    Tick(0.01);
  }
  std::string LastRoomRequest(const std::string& op) {
    for (auto it = Room().sent.rbegin(); it != Room().sent.rend(); ++it) {
      if (Contains(*it, "\"op\":\"" + op + "\"")) return *it;
    }
    return {};
  }
  void Tick(double seconds = 0.1) {
    now += seconds;
    service->Update(now);
  }
  void Feed(const std::string& text) {
    Last().in.push_back({ChannelEvent::Kind::kText, text});
    Tick(0.01);
  }
  void Event(ChannelEvent::Kind kind, const std::string& why = {}) {
    Last().in.push_back({kind, why});
    Tick(0.01);
  }
  int Count(const std::string& op) {
    int n = 0;
    for (const std::string& s : Last().sent) n += Contains(s, "\"op\":\"" + op + "\"") ? 1 : 0;
    return n;
  }
  std::string LastRequest(const std::string& op) {
    for (auto it = Last().sent.rbegin(); it != Last().sent.rend(); ++it) {
      if (Contains(*it, "\"op\":\"" + op + "\"")) return *it;
    }
    return {};
  }
  void Reply(const std::string& op, const std::string& body = {}, const char* code = "ok") {
    const std::string request = LastRequest(op);
    CHECK(!request.empty());
    Feed("{\"re\":" + std::to_string(SeqOf(request)) + ",\"code\":\"" + code + "\"" + (body.empty() ? "" : "," + body) + "}");
  }

  void Enable(const char* name = "Saulo") { service->Apply({true, name}); }

  void EnableLobby(const char* name = "Saulo", bool visible = false) {
    service->Apply({true, name, visible});
  }

  void SignIn(const char* name = "Saulo") {
    Enable(name);
    Tick();
    Event(ChannelEvent::Kind::kOpen);
    Reply("hello", "\"player\":\"" + me + "\",\"name\":\"" + name + "\",\"friend_code\":\"" + me + "\"");
  }

  void SignInLobby(const char* name = "Saulo", bool visible = false) {
    EnableLobby(name, visible);
    Tick();
    Event(ChannelEvent::Kind::kOpen);
    Reply("hello", "\"player\":\"" + me + "\",\"name\":\"" + name + "\",\"friend_code\":\"" + me + "\"," +
                       "\"capabilities\":{\"protocol_version\":1,\"worker_build\":\"test-worker-2\","
                       "\"public_lobby\":true,\"public_sessions\":true,\"content_mask\":15,\"max_party\":2}");
  }

  void JoinLobby(const char* name = "Saulo") {
    SignInLobby(name, true);
    Tick(0.1);
    Reply("lobby.publish", "\"visible\":true");
    Tick(0.1);
  }

  void SignInWithFriends() {
    SignIn();
    Reply("friends.list", "\"friends\":[" + FriendJson(kFriendA, "SauloB", true) + "," + FriendJson(kFriendB, "Zed", false) + "]");
    Reply("friends.requests", "\"incoming\":[],\"outgoing\":[]");
  }
};

std::string SearchAnswerFor(int slots) {
  return std::string("\"sessions\":[{\"session\":\"") + kSession + "\",\"player\":\"" + kFriendA +
         "\",\"name\":\"SauloB\",\"guest\":\"base\",\"build\":1,\"slots\":" + std::to_string(slots) +
         ",\"rules\":{},\"platform\":\"Windows\",\"version\":\"0.2.2\",\"requires\":0}]";
}


void TestOnlineOffHasNoNetworkBehaviour() {
  Rig rig;
  for (int i = 0; i < 50; ++i) rig.Tick(1.0);
  CHECK(rig.channels.empty());
  rig.service->AddFriend(kFriendA);
  rig.service->HostPlayerMatch({});
  rig.service->CreateParty();
  rig.service->SetPlayerMatchSearch(true);
  CHECK(!rig.service->JoinPlayerMatch(kSession));
  rig.service->TestConnection();
  rig.service->SetPeerLink(2, NetplayLink::kNone);
  rig.Tick();
  CHECK(rig.channels.empty());
  CHECK(rig.test_calls == 0);
  CHECK(!rig.service->Assignment(2) && rig.service->Assignments().empty());
  CHECK(rig.service->snapshot().connection == Connection::kOff);

  rig.Enable();
  rig.Tick();
  CHECK(rig.channels.size() == 1);
  rig.service->Apply({false, "Saulo"});
  const size_t opened = rig.channels.size();
  for (int i = 0; i < 20; ++i) rig.Tick(5.0);
  CHECK(rig.channels.size() == opened);
  CHECK(rig.service->snapshot().connection == Connection::kOff);
}

void TestSignInSendsPresenceDetailsAndNeverTheTokenInLogs() {
  Rig rig;
  rig.SignIn();
  const std::string hello = rig.LastRequest("hello");
  CHECK(Contains(hello, "\"presence\":true") && Contains(hello, "\"platform\":\"Windows\"") &&
        Contains(hello, "\"version\":\"0.2.2\"") && Contains(hello, "\"guest\":\"base\""));
  CHECK(Contains(hello, kToken));
  for (const std::string& line : rig.logs) CHECK(!Contains(line, kToken));
  const Snapshot s = rig.service->snapshot();
  CHECK(s.connection == Connection::kOnline);
  CHECK(s.friend_code == rig.me);
  CHECK(rig.Count("friends.list") == 1 && rig.Count("friends.requests") == 1);
  CHECK(rig.channels[0]->url == "wss://example.test/");
}

void TestFriendsAndPresenceAreShown() {
  Rig rig;
  rig.SignInWithFriends();
  const Snapshot s = rig.service->snapshot();
  CHECK(s.friends.size() == 2 && s.fetched);
  CHECK(FriendStatusLine(s.friends[0]) == "Online \xC2\xB7 Windows \xC2\xB7 v0.2.2");
  CHECK(FriendStatusLine(s.friends[1]) == "Offline");
  CHECK(DescribeFriend(s, s.friends[0]).status == "Online \xC2\xB7 Windows \xC2\xB7 v0.2.2");
  CHECK(!DescribeFriend(s, s.friends[0]).incompatible);

  rig.Feed("{\"ev\":\"friend.status\",\"friend\":" + FriendJson(kFriendB, "Zed", true, "in_game") + "}");
  const Snapshot after = rig.service->snapshot();
  CHECK(after.friends[1].online && FriendStatusLine(after.friends[1]) == "In game \xC2\xB7 Windows \xC2\xB7 v0.2.2");
  rig.Feed("{\"ev\":\"friend.status\",\"friend\":" + FriendJson(kFriendA, "SauloB", true, "player_match") + "}");
  const Snapshot hosting = rig.service->snapshot();
  CHECK(FriendStatusLine(hosting.friends[0]) == "Online Match \xC2\xB7 Windows \xC2\xB7 v0.2.2");
  rig.Feed(std::string("{\"ev\":\"friend.offline\",\"player\":\"") + kFriendB + "\"}");
  CHECK(!rig.service->snapshot().friends[1].online);
}

void TestAddFriendValidatesBeforeSending() {
  Rig rig;
  rig.SignInWithFriends();
  CHECK(rig.service->AddFriend("nonsense") == FriendRequestResult::kInvalid);
  CHECK(Contains(rig.service->snapshot().notice, "not a valid friend code"));
  CHECK(rig.service->AddFriend("ABCD") == FriendRequestResult::kInvalid);
  CHECK(rig.service->AddFriend("ABCD-234") == FriendRequestResult::kInvalid);
  CHECK(rig.service->AddFriend("ABCD-1234") == FriendRequestResult::kInvalid);
  CHECK(rig.service->AddFriend(rig.me) == FriendRequestResult::kOwnCode);
  CHECK(rig.service->snapshot().notice == "That is your own friend code.");
  CHECK(rig.service->AddFriend(kFriendA) == FriendRequestResult::kAlreadyFriends);
  CHECK(rig.service->snapshot().notice == "Already friends.");
  CHECK(rig.Count("friends.add") == 0);
  CHECK(!rig.service->TakeNotices().empty());

  CHECK(rig.service->AddFriend("jklm 3456") == FriendRequestResult::kSent);
  CHECK(rig.Count("friends.add") == 1);
  CHECK(Contains(rig.LastRequest("friends.add"), "\"code\":\"JKLM-3456\""));
  rig.Reply("friends.add", "\"player\":\"JKLM-3456\",\"name\":\"Kim\",\"state\":\"pending\"");
  CHECK(rig.service->snapshot().notice.empty());
  CHECK(HasNotice(rig.service->TakeNotices(), "Friend request sent."));

  CHECK(rig.service->AddFriend("NPQR-7892") == FriendRequestResult::kSent);
  rig.Reply("friends.add", "", "not_found");
  CHECK(Contains(rig.service->snapshot().notice, "No player has that friend code"));
}

void TestFriendRequestReachesTheServiceAndIsLogged() {
  Rig rig;
  rig.SignInWithFriends();
  CHECK(rig.service->AddFriend(" jklm-3456\r\n") == FriendRequestResult::kSent);
  CHECK(rig.CountLogs("online friend request sent friend_code=JKLM-3456") == 1);
  CHECK(rig.Count("friends.add") == 1);
  rig.Reply("friends.add", "\"player\":\"JKLM-3456\",\"name\":\"Kim\",\"state\":\"pending\"");
  CHECK(rig.CountLogs("friend request accepted by service friend_code=JKLM-3456 state=pending") == 1);

  CHECK(rig.service->AddFriend("NPQR-7892") == FriendRequestResult::kSent);
  rig.Reply("friends.add", "", "not_found");
  CHECK(rig.CountLogs("online friend request failed friend_code=NPQR-7892 reason=not_found") == 1);

  CHECK(rig.service->AddFriend("nonsense") == FriendRequestResult::kInvalid);
  CHECK(rig.CountLogs("online friend request failed friend_code=- reason=invalid") == 1);
  CHECK(rig.service->AddFriend(rig.me) == FriendRequestResult::kOwnCode);
  CHECK(rig.CountLogs("failed friend_code=" + rig.me + " reason=own_code") == 1);
  for (const std::string& line : rig.logs) CHECK(!Contains(line, kToken));
}

void TestPendingAndReverseRequests() {
  Rig rig;
  rig.SignInWithFriends();
  CHECK(rig.service->AddFriend("JKLM-3456") == FriendRequestResult::kSent);
  rig.Reply("friends.add", "\"player\":\"JKLM-3456\",\"name\":\"Kim\",\"state\":\"pending\"");
  rig.Reply("friends.requests", "\"incoming\":[],\"outgoing\":[{\"player\":\"JKLM-3456\",\"name\":\"Kim\"}]");
  CHECK(rig.service->AddFriend("JKLM-3456") == FriendRequestResult::kAlreadyPending);
  CHECK(rig.service->snapshot().notice == "Friend request already pending.");
  CHECK(rig.Count("friends.add") == 1);
  CHECK(rig.CountLogs("failed friend_code=JKLM-3456 reason=already_pending") == 1);

  rig.Feed("{\"ev\":\"friend.request\",\"player\":\"NPQR-7892\",\"name\":\"Zoe\"}");
  rig.Reply("friends.requests", "\"incoming\":[{\"player\":\"NPQR-7892\",\"name\":\"Zoe\"}],\"outgoing\":[]");
  rig.service->TakeNotices();
  CHECK(rig.service->AddFriend("NPQR-7892") == FriendRequestResult::kSent);
  rig.Reply("friends.add", "\"player\":\"NPQR-7892\",\"name\":\"Zoe\",\"state\":\"friends\"");
  CHECK(rig.service->snapshot().notice.empty());
  CHECK(HasNotice(rig.service->TakeNotices(), "You are now friends."));
}

void TestDisplayNameIsPreferredForFriendsAndRequests() {
  Rig rig;
  rig.SignIn();
  rig.Reply("friends.list",
            "\"friends\":[{\"player\":\"" + std::string(kFriendA) +
                "\",\"name\":\"Player\",\"display_name\":\"Player-A41C\",\"online\":true,\"state\":\"online\"}]");
  rig.Reply("friends.requests",
            "\"incoming\":[{\"player\":\"" + std::string(kFriendB) +
                "\",\"name\":\"Player\",\"display_name\":\"Player-09F2\"}],\"outgoing\":[]");
  const Snapshot shown = rig.service->snapshot();
  CHECK(shown.friends.size() == 1 && shown.friends[0].name == "Player-A41C");
  CHECK(shown.incoming.size() == 1 && shown.incoming[0].name == "Player-09F2");

  rig.Feed("{\"ev\":\"friend.request\",\"player\":\"" + std::string(kFriendA) +
           "\",\"name\":\"Player\",\"display_name\":\"Player-A41C\"}");
  CHECK(Contains(rig.service->snapshot().notice, "Player-A41C wants to be your friend"));

  rig.Feed("{\"ev\":\"friend.added\",\"friend\":{\"player\":\"" + std::string(kFriendB) +
           "\",\"name\":\"Player\",\"display_name\":\"Player-09F2\",\"online\":true,\"state\":\"online\"}}");
  CHECK(HasNotice(rig.service->TakeNotices(), "Player-09F2 is now your friend."));
}

void TestLobbyHandleRelationAndActions() {
  Rig rig;
  rig.JoinLobby();
  CHECK(rig.CountLogs("online worker build=test-worker-2") == 1);
  rig.service->NoteLobbyViewed();
  rig.Tick(0.1);
  const std::string handle = "0123456789abcdef0123456789abcdef";
  rig.Reply("lobby.list", "\"players\":[" + LobbyRowJson(handle.c_str(), "Player-A41C", "pending") +
                              "],\"rev\":9,\"visible\":true");
  const Snapshot state = rig.service->snapshot();
  CHECK(state.lobby.players.size() == 1 && state.lobby.players[0].player == handle);
  CHECK(state.lobby.players[0].name == "Player-A41C" && state.lobby.players[0].relation == "pending" &&
        state.lobby.players[0].compatible);
  const std::vector<const LobbyPlayer*> visible = VisibleLobbyPlayers(state.lobby);
  CHECK(visible.size() == 1 && visible[0]->name == "Player-A41C");
  CHECK(DescribeLobbyPlayer(state, state.lobby.players[0]).relation == LobbyRelation::kOutgoing);

  CHECK(rig.service->AddFriendFromLobby(handle) == FriendRequestResult::kSent);
  const std::string add = rig.LastRequest("friends.add");
  CHECK(Contains(add, "\"player\":\"" + handle + "\"") && !Contains(add, "\"code\":"));

  rig.Reply("friends.add", "\"player\":\"" + std::string(kFriendB) + "\",\"name\":\"Player\",\"display_name\":\"Player-A41C\",\"state\":\"pending\"");
  CHECK(HasNotice(rig.service->TakeNotices(), "Friend request sent."));
  const Snapshot pending = rig.service->snapshot();
  CHECK(pending.lobby.pending_handles.size() == 1);
  CHECK(DescribeLobbyPlayer(pending, pending.lobby.players[0]).relation == LobbyRelation::kOutgoing);

  rig.Reply("lobby.list", "\"players\":[" + LobbyRowJson(handle.c_str(), "Player-A41C", "pending") +
                              "],\"rev\":10,\"visible\":true");
  CHECK(rig.service->snapshot().lobby.pending_handles.empty());

  rig.service->DeclineLobbyFriend(handle);
  CHECK(Contains(rig.LastRequest("friends.decline"), "\"player\":\"" + handle + "\""));
}

void TestFriendRequestNeedsAConnection() {
  Rig rig;
  CHECK(rig.service->AddFriend("JKLM-3456") == FriendRequestResult::kNotConnected);
  CHECK(rig.channels.empty());
  rig.Enable();
  rig.Tick();
  CHECK(rig.service->AddFriend("JKLM-3456") == FriendRequestResult::kNotConnected);
  CHECK(rig.Count("friends.add") == 0);
  CHECK(rig.service->snapshot().notice == "Not connected to the online service.");
}

void TestCopiedFriendCodeCanBePastedByAnotherInstance() {
  Rig a;
  const std::string token_b(64, 'b');
  Rig b(kGuestBase, false, token_b);
  a.SignIn("TestA");
  b.SignIn("TestB");
  const std::string copied = a.service->snapshot().friend_code;
  CHECK(copied == a.me && copied.size() == 9 && copied[4] == '-');
  CHECK(copied.find_first_of(" \t\r\n") == std::string::npos);
  CHECK(copied != b.service->snapshot().friend_code);
  CHECK(NormalizeFriendCode(copied) == copied);

  CHECK(b.service->AddFriend(copied + "\r\n") == FriendRequestResult::kSent);
  CHECK(Contains(b.LastRequest("friends.add"), "\"code\":\"" + copied + "\""));
  CHECK(a.service->AddFriend(copied) == FriendRequestResult::kOwnCode);
}

void TestFriendRequestsAreAnswered() {
  Rig rig;
  rig.SignInWithFriends();
  rig.Feed(std::string("{\"ev\":\"friend.request\",\"player\":\"") + kFriendB + "\",\"name\":\"Zed\"}");
  CHECK(Contains(rig.service->snapshot().notice, "Zed wants to be your friend"));
  rig.Reply("friends.requests", std::string("\"incoming\":[{\"player\":\"") + kFriendB + "\",\"name\":\"Zed\"}],\"outgoing\":[]");
  CHECK(rig.service->snapshot().incoming.size() == 1);
  rig.service->AcceptFriend(kFriendB);
  CHECK(rig.service->snapshot().incoming.empty());
  CHECK(Contains(rig.LastRequest("friends.accept"), kFriendB));
  rig.service->RemoveFriend(kFriendA);
  CHECK(rig.service->snapshot().friends.size() == 1);
  CHECK(Contains(rig.LastRequest("friends.remove"), kFriendA));
  rig.service->DeclineFriend(kFriendB);
  CHECK(Contains(rig.LastRequest("friends.decline"), kFriendB));
}

void TestLobbyRequestsAreAnsweredByTheirId() {
  const std::string id(32, 'c');
  const std::string waiting(32, 'd');
  Rig rig;
  rig.SignInWithFriends();
  rig.Feed("{\"ev\":\"friend.request\",\"request\":\"" + id + "\",\"name\":\"Zed\"}");
  CHECK(Contains(rig.service->snapshot().notice, "Zed wants to be your friend"));
  rig.Reply("friends.requests", "\"incoming\":[{\"request\":\"" + id + "\",\"name\":\"Zed\"}],\"outgoing\":[]");
  CHECK(rig.service->snapshot().incoming.size() == 1 && rig.service->snapshot().incoming[0].player.empty());

  const std::string key = RequestKey(rig.service->snapshot().incoming[0]);
  CHECK(key == id);
  rig.service->AcceptFriend(key);
  CHECK(rig.service->snapshot().incoming.empty());
  const std::string accept = rig.LastRequest("friends.accept");
  CHECK(Contains(accept, "\"request\":\"" + id + "\"") && !Contains(accept, "\"player\""));
  rig.Reply("friends.accept");

  rig.Reply("friends.requests", "\"incoming\":[{\"request\":\"" + id + "\",\"name\":\"Zed\"}],\"outgoing\":[]");
  CHECK(rig.service->snapshot().incoming.size() == 1);
  rig.service->DeclineFriend(key);
  CHECK(rig.service->snapshot().incoming.empty());
  const std::string decline = rig.LastRequest("friends.decline");
  CHECK(Contains(decline, "\"request\":\"" + id + "\"") && !Contains(decline, "\"player\""));
  rig.Reply("friends.decline");

  rig.Reply("friends.requests", "\"incoming\":[],\"outgoing\":[{\"request\":\"" + waiting + "\",\"name\":\"Kim\"}]");
  CHECK(rig.service->snapshot().outgoing.size() == 1 && rig.service->snapshot().outgoing[0].name == "Kim");
  const std::string withdrawn = RequestKey(rig.service->snapshot().outgoing[0]);
  rig.service->DeclineFriend(withdrawn);
  CHECK(rig.service->snapshot().outgoing.empty());
  CHECK(Contains(rig.LastRequest("friends.decline"), "\"request\":\"" + waiting + "\""));
}

void TestLobbyRefreshIsOneReadAtATimeAndRetriesAfterAFailure() {
  Rig rig;
  rig.JoinLobby();
  rig.service->NoteLobbyViewed();
  rig.Tick(0.1);
  CHECK_MSG(rig.Count("lobby.list") == 1 && rig.service->snapshot().lobby.refreshing, "Refreshing... did not start a read");

  rig.service->RefreshLobby();
  rig.service->RefreshLobby();
  rig.Tick(10.0);
  CHECK_MSG(rig.Count("lobby.list") == 1, "a second Lobby read started while one was in flight");

  rig.Reply("lobby.list", {}, "unavailable");
  const Snapshot failed = rig.service->snapshot();
  CHECK_MSG(failed.lobby.failed && !failed.lobby.refreshing && LobbyMessage(failed.lobby) == "Could not refresh the Lobby.",
            "a failed Lobby read did not show the error");
  rig.service->NoteLobbyViewed();
  rig.Tick(kLobbyRetrySeconds - 12.0);
  CHECK_MSG(rig.Count("lobby.list") == 1, "the Lobby retried before the retry delay");
  rig.Tick(kLobbyRetrySeconds);
  rig.service->NoteLobbyViewed();
  rig.Tick(0.1);
  CHECK_MSG(rig.Count("lobby.list") == 2, "the Lobby did not retry after a failed read");
  rig.Reply("lobby.list", "\"players\":[],\"rev\":3,\"visible\":true");
  const Snapshot recovered = rig.service->snapshot();
  CHECK_MSG(!recovered.lobby.failed && recovered.lobby.fetched && recovered.lobby.updated_seconds_ago < 1.0,
            "a successful read did not clear the error and refresh the timestamp");
  CHECK(LobbyUpdatedText(int(recovered.lobby.updated_seconds_ago / 60.0)) == "Updated just now");
}

void TestLobbyCountFollowsTheDisplayedCompatibleRows() {
  Rig rig;
  rig.JoinLobby();
  rig.service->NoteLobbyViewed();
  rig.Tick(0.1);
  const auto count_after = [&](const std::string& rows, int rev) {
    rig.Tick(6.0);
    rig.service->RefreshLobby();
    rig.Tick(0.1);
    rig.Reply("lobby.list", "\"players\":[" + rows + "],\"rev\":" + std::to_string(rev) + ",\"visible\":true");
    return VisibleLobbyPlayers(rig.service->snapshot().lobby).size();
  };
  CHECK_MSG(count_after({}, 1) == 0, "Players in Lobby (0) was not shown for an empty list");
  CHECK_MSG(count_after(LobbyJson("a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1", "Saulo"), 2) == 1, "one compatible player was not counted");
  const std::string two = LobbyJson("a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1", "Saulo") + "," + LobbyJson("b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2", "Player1");
  CHECK_MSG(count_after(two, 3) == 2, "two compatible players were not counted");
  const std::string mixed = two + "," + LobbyJson("c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3", "Other", "online", false);
  CHECK_MSG(count_after(mixed, 4) == 2, "Lobby refresh count did not match displayed compatible players");
  CHECK(rig.service->snapshot().lobby.players.size() == 3);
}

void TestLobbyRowsOfEveryRelationShowOnlySafeText() {
  Rig rig;
  rig.JoinLobby();
  rig.service->NoteLobbyViewed();
  rig.Tick(0.1);
  const std::string handle(32, 'e');
  rig.Reply("lobby.list", "\"players\":[" + LobbyRowJson(handle.c_str(), "Player", "none", "Player-A41C") + "," +
                              LobbyRowJson("1111111111111111111111111111111f", "Kim", "pending") + "," +
                              LobbyRowJson("2222222222222222222222222222222f", "Zed", "incoming") + "," +
                              LobbyRowJson("3333333333333333333333333333333f", "Cat", "friend") + "],\"rev\":5,\"visible\":true");
  const Snapshot state = rig.service->snapshot();
  const char* expected[] = {"Send friend request", "Pending", "Accept", "Friend"};
  for (size_t i = 0; i < state.lobby.players.size(); ++i) {
    const LobbyPlayer& player = state.lobby.players[i];
    const LobbyRowView view = DescribeLobbyPlayer(state, player);
    const LobbyAction action = LobbyActionOf(view.relation);
    CHECK_MSG(std::string(action.text) == expected[i], "a Lobby row offers the wrong action for its relationship");
    for (const std::string& shown : {view.status, std::string(action.text), LobbyVersionLabel(player)}) {
      CHECK_MSG(shown.find(player.player) == std::string::npos && shown.find(kFriendA) == std::string::npos,
                "the Lobby UI text shows a handle or a friend code");
    }
  }
  CHECK(state.lobby.players[0].name == "Player-A41C");
  CHECK(DescribeLobbyPlayer(state, state.lobby.players[2]).relation == LobbyRelation::kIncoming);
  CHECK(LobbyActionOf(LobbyRelation::kIncoming).decline && !LobbyActionOf(LobbyRelation::kOutgoing).enabled);
}

void TestOldAndNewWorkerRequestShapesBothWork() {
  const std::string handle(32, 'f');
  for (const bool new_worker : {false, true}) {
    Rig rig;
    rig.JoinLobby();
    rig.service->NoteLobbyViewed();
    rig.Tick(0.1);
    rig.Reply("lobby.list", "\"players\":[" + LobbyRowJson(handle.c_str(), "Kim") + "],\"rev\":1,\"visible\":true");
    CHECK(rig.service->AddFriendFromLobby(handle) == FriendRequestResult::kSent);
    rig.Reply("friends.add", new_worker ? "\"request\":\"" + std::string(32, 'a') + "\",\"name\":\"Kim\",\"state\":\"pending\""
                                        : "\"player\":\"" + std::string(kFriendB) + "\",\"name\":\"Kim\",\"state\":\"pending\"");
    CHECK_MSG(HasNotice(rig.service->TakeNotices(), "Friend request sent."), "a Lobby request answer was not understood");
    rig.Reply("friends.requests", new_worker ? "\"incoming\":[],\"outgoing\":[{\"request\":\"" + std::string(32, 'a') + "\",\"name\":\"Kim\"}]"
                                             : "\"incoming\":[],\"outgoing\":[{\"player\":\"" + std::string(kFriendB) + "\",\"name\":\"Kim\"}]");
    const Snapshot state = rig.service->snapshot();
    CHECK(state.outgoing.size() == 1 && state.outgoing[0].name == "Kim" && state.outgoing[0].player.empty() == new_worker);
    CHECK(!RequestKey(state.outgoing[0]).empty());
  }
}

void TestUnreachableServiceRetriesWithoutLosingState() {
  Rig rig;
  rig.Enable();
  rig.Tick();
  rig.Event(ChannelEvent::Kind::kClosed, "unreachable");
  CHECK(rig.service->snapshot().connection == Connection::kOffline);
  CHECK(rig.service->snapshot().connection_text == "Unable to reach online service.");
  size_t opened = rig.channels.size();
  rig.Tick(0.2);
  CHECK(rig.channels.size() == opened);
  for (int i = 0; i < 6; ++i) rig.Tick(10.0);
  CHECK(rig.channels.size() > opened);
}

void TestFatalSignInErrorsDoNotRetryAtOnce() {
  Rig rig;
  rig.Enable();
  rig.Tick();
  rig.Event(ChannelEvent::Kind::kOpen);
  rig.Reply("hello", "", "proto");
  CHECK(rig.service->snapshot().connection == Connection::kError);
  CHECK(Contains(rig.service->snapshot().connection_text, "different version"));
  const size_t opened = rig.channels.size();
  rig.Tick(10.0);
  CHECK(rig.channels.size() == opened);
}

void TestMalformedServerMessagesAreIgnored() {
  Rig rig;
  rig.SignInWithFriends();
  for (const char* text : {"", "not json", "[]", "{}", "{\"ev\":\"match.peer\"}", "{\"ev\":\"nope\"}",
                           "{\"re\":99,\"code\":\"ok\"}", "{\"ev\":\"party.update\",\"party\":{}}", "{\"ev\":\"invite\",\"invite\":\"x\"}",
                           "{\"ev\":\"friend.status\",\"friend\":{}}"}) {
    rig.Feed(text);
  }
  const Snapshot s = rig.service->snapshot();
  CHECK(s.connection == Connection::kOnline && s.friends.size() == 2 && !s.party && s.peers.empty());
}

void TestEveryConnectionReportCountsAsFinished() {
  Rig rig;
  rig.Enable();
  CHECK(rig.service->snapshot().tests_finished == 0);
  for (const char* verdict : {"Ready for online play", "Limited: the multiplayer UDP port could not be opened",
                              "Not ready: cannot reach the online service"}) {
    rig.test_result.verdict = verdict;
    rig.service->TestConnection();
    CHECK(rig.service->snapshot().testing || rig.service->snapshot().tests_finished > 0);
    rig.Tick();
    CHECK(!rig.service->snapshot().testing && rig.service->snapshot().test->verdict == verdict);
  }
  CHECK(rig.service->snapshot().tests_finished == 3);

  rig.test_throws = true;
  rig.service->TestConnection();
  rig.Tick();
  const Snapshot stopped = rig.service->snapshot();
  CHECK(!stopped.testing && stopped.tests_finished == 3);
  CHECK(rig.CountLogs("online connection test stopped without a report: test broke") == 1);

  // Online play off drops a test that is still running.
  Rig off;
  off.Enable();
  off.service->Apply({false, "Saulo"});
  off.service->TestConnection();
  off.Tick();
  CHECK(off.test_calls == 0 && off.service->snapshot().tests_finished == 0);
}

void TestConnectionTestRunsOnlyWhenEnabled() {
  Rig rig;
  rig.service->TestConnection();
  CHECK(rig.test_calls == 0);
  rig.Enable();
  rig.test_result.verdict = "Ready for online play";
  rig.test_result.ready = true;
  rig.test_result.latency_ms = 42;
  rig.test_result.details = {"service: ok", "STUN a: 1.2.3.4:5"};
  rig.service->TestConnection();
  rig.Tick();
  CHECK(rig.test_calls == 1);
  const Snapshot s = rig.service->snapshot();
  CHECK(s.test && s.test->latency_ms == 42 && s.test->verdict == "Ready for online play" && !s.testing);
  CHECK(rig.test_request.url == "wss://example.test/" && rig.test_request.name == "Saulo" &&
        rig.test_request.guest == "base" && rig.test_request.upnp &&
        rig.test_request.game_ports == (std::vector<uint16_t>{7001, 7002, 7003, 7004}));
  CHECK(rig.test_request.identity.player_id == rig.me && rig.test_request.stun == net::kDefaultStunServers);
  CHECK(rig.CountLogs("online connection test service: ok") == 1);
  CHECK(rig.CountLogs("online connection test Ready for online play") == 1);
  for (const std::string& line : rig.logs) CHECK(!Contains(line, kToken));
}

void TestTemporaryIdentityGetsASuffix() {
  Rig rig(kGuestBase, true);
  rig.Enable("Saulo");
  rig.Tick();
  rig.Event(ChannelEvent::Kind::kOpen);
  CHECK(Contains(rig.LastRequest("hello"), "\"name\":\"Saulo-2\""));
}

// ---- The party: invites into one hidden match, its room, and what is reported ----

constexpr char kMatch[] = "00ff00ff00ff00ff";
constexpr char kDiag[] = "0123456789ab";
constexpr char kJoinToken[] = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";

std::string MemberJson(int slot, const char* player, const char* name, const char* state = "joined") {
  return "{\"slot\":" + std::to_string(slot) + ",\"player\":\"" + player + "\",\"name\":\"" + name +
         "\",\"platform\":\"Windows\",\"version\":\"0.2.2\",\"state\":\"" + state + "\"}";
}

std::string PartyJson(const std::vector<std::string>& members, const std::string& invited = "[]") {
  std::string list;
  for (size_t i = 0; i < members.size(); ++i) list += (i ? "," : "") + members[i];
  return std::string("{\"match\":\"") + kMatch + "\",\"diag\":\"" + kDiag + "\",\"host\":\"" + kFriendA +
         "\",\"generation\":1,\"session\":\"\",\"members\":[" + list + "],\"invited\":" + invited + "}";
}

std::string AccessBody(int slot, const std::string& party) {
  return std::string("\"match\":\"") + kMatch + "\",\"diag\":\"" + kDiag + "\",\"slot\":" + std::to_string(slot) +
         ",\"join_token\":\"" + kJoinToken + "\",\"generation\":0,\"party\":" + party;
}

// The service is signed in, a party exists and its room is open and greeted.
void InPartyAsHost(Rig& rig) {
  rig.SignInWithFriends();
  CHECK(rig.service->CreateParty());
  rig.Reply("party.create", AccessBody(1, PartyJson({MemberJson(1, rig.me.c_str(), "Saulo")})));
  rig.Tick();
}

void OpenRoom(Rig& rig, const std::string& members = "[]") {
  rig.Tick(0.1);
  CHECK(rig.channels.size() >= 2);
  rig.EventRoom(ChannelEvent::Kind::kOpen);
  const std::string hello = rig.LastRoomRequest("match.hello");
  CHECK(!hello.empty());
  rig.FeedRoom("{\"re\":" + std::to_string(SeqOf(hello)) + ",\"code\":\"ok\",\"generation\":1,\"relay_token\":4000000000,\"members\":" +
           members + "}");
}

void TestPartyIsCreatedByTheHostAndOpensItsRoom() {
  Rig rig;
  rig.SignInWithFriends();
  CHECK(rig.service->CreateParty());
  rig.Reply("party.create", AccessBody(1, PartyJson({MemberJson(1, rig.me.c_str(), "Saulo")})));
  const auto party = rig.service->party();
  CHECK(party && party->match == kMatch && party->diag == kDiag && party->members.size() == 1);
  CHECK(rig.service->my_slot() == 1);
  CHECK(!rig.service->CreateParty());  // already in one
  CHECK(rig.CountLogs(kJoinToken) == 0 && rig.CountLogs(std::string("token=") + kJoinToken) == 0);  // never logged

  // The room is a second connection to the match's own address, greeted with the private join token.
  rig.Tick(0.1);
  CHECK(rig.channels.size() == 2 && Contains(rig.channels[1]->url, std::string("/match/") + kMatch));
  rig.EventRoom(ChannelEvent::Kind::kOpen);
  const std::string hello = rig.LastRoomRequest("match.hello");
  CHECK(Contains(hello, std::string("\"match\":\"") + kMatch + "\"") && Contains(hello, "\"slot\":1") &&
        Contains(hello, std::string("\"token\":\"") + kJoinToken + "\"") && Contains(hello, "\"relay\":true") &&
        Contains(hello, "\"proto\":1"));
  CHECK(rig.service->snapshot().room_state == "connecting");
  rig.FeedRoom("{\"re\":" + std::to_string(SeqOf(hello)) + ",\"code\":\"ok\",\"generation\":1,\"relay_token\":4000000000,\"members\":[]}");
  CHECK(rig.service->snapshot().room_state == "online");
}

void TestInvitesAreSentForTheSameParty() {
  Rig rig;
  InPartyAsHost(rig);
  for (const char* friend_code : {"BBBB-2222", "CCCC-3333"}) {
    CHECK(rig.service->InviteToParty(friend_code));
    const std::string request = rig.LastRequest("invite.send");
    CHECK(Contains(request, std::string("\"player\":\"") + friend_code + "\""));
    CHECK(!Contains(request, "match") && !Contains(request, kMatch));  // the service knows the one party
    rig.Reply("invite.send", "\"invite\":\"i" + std::string(1, friend_code[0]) + "\"");
  }
  CHECK(rig.Count("invite.send") == 2);
  rig.Feed(std::string("{\"ev\":\"party.update\",\"party\":") +
           PartyJson({MemberJson(1, rig.me.c_str(), "Saulo", "connected")},
                     "[{\"player\":\"BBBB-2222\",\"name\":\"B\"},{\"player\":\"CCCC-3333\",\"name\":\"C\"}]") +
           "}");
  const Snapshot state = rig.service->snapshot();
  CHECK(state.party && state.party->invited.size() == 2);
  int invited_cards = 0;
  for (const PartySlotView& slot : DescribePartySlots(state)) invited_cards += slot.invited ? 1 : 0;
  CHECK(invited_cards == 1);  // one free place shows one pending invite

}

void TestInviteErrorsAreExplainedAndReported() {
  Rig rig;
  InPartyAsHost(rig);
  const struct {
    const char* code;
    const char* text;
  } cases[] = {{"party_full", "The party is full."}, {"already_invited", "That friend already has an invite."},
               {"not_friends", "That player is not your friend."}, {"offline", "Your friend is not online."},
               {"version_mismatch", "Game versions do not match."}, {"busy", "One of you is already in a match."}};
  for (const auto& entry : cases) {
    CHECK(rig.service->InviteToParty("BBBB-2222"));
    rig.Reply("invite.send", {}, entry.code);
    CHECK(rig.service->snapshot().notice == entry.text);
  }
  rig.Feed("{\"re\":1,\"code\":\"ok\"}");
}

void TestInviteIsAcceptedAndJoinsTheHiddenMatch() {
  Rig rig;
  rig.SignInWithFriends();
  rig.Feed("{\"ev\":\"invite\",\"invite\":\"i1\",\"from\":{\"player\":\"ABCD-2345\",\"name\":\"SauloB\"},\"expires_ms\":120000}");
  const Snapshot offered = rig.service->snapshot();
  CHECK(offered.invites.size() == 1 && offered.invites[0].id == "i1" && offered.invites[0].from_name == "SauloB");
  CHECK(Contains(offered.notice, "invited you to a party"));
  CHECK(!rig.service->AcceptPartyInvite("nope"));
  CHECK(rig.service->AcceptPartyInvite("i1"));
  CHECK(Contains(rig.LastRequest("invite.accept"), "\"invite\":\"i1\""));
  rig.Reply("invite.accept", AccessBody(2, PartyJson({MemberJson(1, kFriendA, "SauloB", "connected"), MemberJson(2, rig.me.c_str(), "Saulo")})));
  CHECK(rig.service->my_slot() == 2 && rig.service->party()->members.size() == 2);
  CHECK(rig.service->Invites().empty());
  OpenRoom(rig);
  const auto peers = rig.service->Peers();
  CHECK(peers.size() == 1 && peers[0].slot == 1 && peers[0].host && peers[0].player == kFriendA);
  CHECK(peers[0].match == kMatch);
}

std::string InviteWithSession(const char* id, const char* session) {
  return std::string("{\"ev\":\"invite\",\"invite\":\"") + id + "\",\"from\":{\"player\":\"" + kFriendA +
         "\",\"name\":\"SauloB\"},\"session\":\"" + session + "\"}";
}

// The party's own advertisement as a member's search reads it, with the host's QoS listen data.
std::string PartyAdAnswer(const std::string& session, const char* qos) {
  return std::string("\"sessions\":[{\"session\":\"") + session + "\",\"player\":\"" + kFriendA +
         "\",\"name\":\"SauloB\",\"guest\":\"base\",\"build\":1,\"slots\":2,\"rules\":{},\"qos\":\"" + qos + "\",\"requires\":0}]";
}

void ReadHostAd(Rig& rig, const std::string& session = kSession, const char* qos = "4352414b") {
  rig.Reply("pm.search", PartyAdAnswer(session, qos));
}

void AcceptInviteIntoParty(Rig& rig, const char* id) {
  const int searches = rig.Count("pm.search");
  CHECK(rig.service->AcceptPartyInvite(id));
  rig.Reply("invite.accept", AccessBody(2, PartyJson({MemberJson(1, kFriendA, "SauloB", "connected"), MemberJson(2, rig.me.c_str(), "Saulo")})));
  if (rig.Count("pm.search") > searches) ReadHostAd(rig);
}

void TestAcceptedInviteIsDeliveredOnceItsPartyIsJoinedAndJoinsOnce() {
  Rig rig;
  rig.SignInWithFriends();
  rig.Feed(InviteWithSession("i1", kSession));
  CHECK(rig.service->Invites().size() == 1 && rig.service->Invites()[0].session == kSession);
  CHECK(rig.service->AcceptPartyInvite("i1"));
  CHECK(!rig.service->AcceptedInviteInfo() && rig.delivered.empty());  // not before the party is joined
  rig.Reply("invite.accept", AccessBody(2, PartyJson({MemberJson(1, kFriendA, "SauloB", "connected"), MemberJson(2, rig.me.c_str(), "Saulo")})));
  // Joined, but the game's QoS probe of the host needs the host's listen data first.
  CHECK(!rig.service->AcceptedInviteInfo() && rig.delivered.empty() && rig.Count("pm.search") == 1);
  ReadHostAd(rig, kSession, "");
  CHECK(!rig.service->AcceptedInviteInfo() && rig.delivered.empty());
  rig.Tick(0.5);
  CHECK(rig.Count("pm.search") == 1);
  rig.Tick(0.6);
  CHECK(rig.Count("pm.search") == 2);
  ReadHostAd(rig);
  CHECK(rig.delivered.size() == 1 && rig.delivered[0].generation == 1 && rig.delivered[0].session == kSession &&
        rig.delivered[0].host == kFriendA && rig.delivered[0].host_name == "SauloB" && rig.delivered[0].qos == "4352414b");
  CHECK(rig.CountLogs("accepted invite host advertisement read generation=1 qos_bytes=4") == 1);
  const auto accepted = rig.service->AcceptedInviteInfo();
  CHECK(accepted && accepted->session == kSession && accepted->ready);
  const auto results = rig.service->PlayerMatchResults();
  CHECK(results.size() == 1 && results[0].session == kSession && results[0].player == kFriendA && results[0].qos == "4352414b");
  rig.Tick(5);
  CHECK(rig.Count("pm.search") == 2);  // read once
  CHECK(rig.service->JoinPlayerMatch(kSession));
  CHECK(Contains(rig.LastRequest("pm.join"), std::string("\"session\":\"") + kSession + "\""));
  CHECK(!rig.service->JoinPlayerMatch(kSession));  // one join at a time
  rig.Reply("pm.join", AccessBody(2, PartyJson({MemberJson(1, kFriendA, "SauloB", "connected"), MemberJson(2, rig.me.c_str(), "Saulo")})));
  CHECK(!rig.service->AcceptedInviteInfo() && rig.service->PlayerMatchResults().empty());
  CHECK(rig.service->party().has_value() && rig.delivered.size() == 1);
}

// The title's XINVITE_INFO read drains until it fails: the invite is handed over once, and only the one the player
// accepted next is handed over again.
void TestAcceptedInviteInfoIsTakenOnce() {
  Rig rig;
  rig.SignInWithFriends();
  rig.Feed(InviteWithSession("i1", kSession));
  CHECK(!rig.service->TakeAcceptedInviteInfo());
  CHECK(rig.service->AcceptPartyInvite("i1"));
  rig.Reply("invite.accept", AccessBody(2, PartyJson({MemberJson(1, kFriendA, "SauloB", "connected"), MemberJson(2, rig.me.c_str(), "Saulo")})));
  CHECK(!rig.service->TakeAcceptedInviteInfo());
  ReadHostAd(rig);
  const auto first = rig.service->TakeAcceptedInviteInfo();
  CHECK(first && first->session == kSession && first->ready);
  for (int i = 0; i < 1000; ++i) CHECK(!rig.service->TakeAcceptedInviteInfo());
  // The search-by-ID and QoS answers still see it.
  CHECK(rig.service->AcceptedInviteInfo() && !rig.service->PlayerMatchResults().empty());
  CHECK(rig.service->party().has_value());
  rig.service->LeaveParty();
  rig.service->DropAcceptedInvite("left");
  rig.Feed(InviteWithSession("i2", kSession));
  CHECK(rig.service->AcceptPartyInvite("i2"));
  rig.Reply("invite.accept", AccessBody(2, PartyJson({MemberJson(1, kFriendA, "SauloB", "connected"), MemberJson(2, rig.me.c_str(), "Saulo")})));
  ReadHostAd(rig);
  const auto second = rig.service->TakeAcceptedInviteInfo();
  CHECK(second && second->generation == 2 && !rig.service->TakeAcceptedInviteInfo());
}

// Reading the info does not keep the seat: a join that never starts still gives it back.
void TestTakenInviteStillExpires() {
  Rig rig;
  rig.SignInWithFriends();
  rig.Feed(InviteWithSession("i1", kSession));
  CHECK(rig.service->AcceptPartyInvite("i1"));
  rig.Reply("invite.accept", AccessBody(2, PartyJson({MemberJson(1, kFriendA, "SauloB", "connected"), MemberJson(2, rig.me.c_str(), "Saulo")})));
  ReadHostAd(rig);
  CHECK(rig.service->TakeAcceptedInviteInfo());
  rig.Tick(61.0);
  rig.Tick(1.0);
  CHECK(!rig.service->AcceptedInviteInfo() && !rig.service->party());
  CHECK(rig.Count("party.leave") == 1 && rig.CountLogs("accepted invite dropped generation=1 reason=join_timeout") == 1);
}

void TestAcceptedInviteWithoutTheHostsAdvertisementLeavesItsParty() {
  Rig rig;
  rig.SignInWithFriends();
  rig.Feed(InviteWithSession("i1", kSession));
  CHECK(rig.service->AcceptPartyInvite("i1"));
  rig.Reply("invite.accept", AccessBody(2, PartyJson({MemberJson(1, kFriendA, "SauloB", "connected"), MemberJson(2, rig.me.c_str(), "Saulo")})));
  int answered = 0;
  for (int i = 0; i < 70; ++i) {
    if (rig.Count("pm.search") > answered) {
      ++answered;
      ReadHostAd(rig, kSession, "");
    }
    rig.Tick(1.0);
  }
  CHECK(answered > 30);
  CHECK(rig.delivered.empty() && !rig.service->AcceptedInviteInfo() && !rig.service->party());
  CHECK(rig.CountLogs("accepted invite dropped generation=1 reason=host_advertisement_missing") == 1);
  CHECK(rig.Count("party.leave") == 1);
}

// The invited guest's game may still start a session of its own before it joins: that one is never advertised, and
// leaving it keeps the invite and its party.
void TestInvitedGuestsOwnSessionStaysLocal() {
  Rig rig;
  rig.SignInWithFriends();
  rig.Feed(InviteWithSession("i1", kSession));
  AcceptInviteIntoParty(rig, "i1");
  CHECK(rig.delivered.size() == 1);
  rig.service->HostPlayerMatch({}, 2);
  rig.service->SetPlayerMatchQos({0x43, 0x52, 0x41, 0x4B});
  rig.Tick(10);
  CHECK(rig.Count("pm.host") == 0);
  CHECK(rig.CountLogs("player_match host session kept local: member of another party") == 1);
  rig.service->CancelPlayerMatch();
  rig.service->LeaveFinishedMatch();
  CHECK(rig.service->AcceptedInviteInfo().has_value() && rig.service->party().has_value() && rig.Count("party.leave") == 0);
  CHECK(rig.service->JoinPlayerMatch(kSession));
}

void TestInviteWithoutAHostedSessionOnlyJoinsTheParty() {
  Rig rig;
  rig.SignInWithFriends();
  rig.Feed("{\"ev\":\"invite\",\"invite\":\"i1\",\"from\":{\"player\":\"ABCD-2345\",\"name\":\"SauloB\"},\"session\":\"\"}");
  AcceptInviteIntoParty(rig, "i1");
  CHECK(rig.delivered.empty() && !rig.service->AcceptedInviteInfo() && rig.service->party().has_value());
  CHECK(!rig.service->JoinPlayerMatch(kSession));
}

void TestRejectedInviteAcceptAndRejectedJoinEndOnlyThatInvite() {
  Rig rig;
  rig.SignInWithFriends();
  rig.Feed(InviteWithSession("i1", kSession));
  CHECK(rig.service->AcceptPartyInvite("i1"));
  rig.Reply("invite.accept", {}, "party_full");
  CHECK(rig.delivered.empty() && !rig.service->AcceptedInviteInfo() && !rig.service->party());
  CHECK(rig.CountLogs("accepted invite dropped generation=1 reason=accept_rejected_party_full") == 1);

  rig.Feed(InviteWithSession("i2", kSession));
  AcceptInviteIntoParty(rig, "i2");
  CHECK(rig.delivered.size() == 1 && rig.delivered[0].generation == 2);
  CHECK(rig.service->JoinPlayerMatch(kSession));
  rig.Reply("pm.join", {}, "not_found");
  CHECK(!rig.service->AcceptedInviteInfo() && rig.service->party().has_value());  // the party stays
  CHECK(!rig.service->JoinPlayerMatch(kSession));
}

void TestEndedOrReplacedInviteFailsItsGeneration() {
  Rig rig;
  rig.SignInWithFriends();
  rig.Feed(InviteWithSession("i1", kSession));
  CHECK(rig.service->AcceptPartyInvite("i1"));
  rig.Feed("{\"ev\":\"invite.ended\",\"invite\":\"i1\",\"reason\":\"expired\"}");
  CHECK(!rig.service->AcceptedInviteInfo());
  CHECK(rig.CountLogs("accepted invite dropped generation=1 reason=invite_ended_expired") == 1);

  Rig left;
  left.SignInWithFriends();
  left.Feed(InviteWithSession("i1", kSession));
  AcceptInviteIntoParty(left, "i1");
  CHECK(left.service->AcceptedInviteInfo().has_value());
  left.Feed(std::string("{\"ev\":\"party.ended\",\"match\":\"") + kMatch + "\",\"reason\":\"host_left\"}");
  CHECK(!left.service->AcceptedInviteInfo() && !left.service->JoinPlayerMatch(kSession));
  CHECK(left.CountLogs("accepted invite dropped generation=1 reason=party_ended_host_left") == 1);

  Rig declined;
  declined.SignInWithFriends();
  declined.Feed(InviteWithSession("i1", kSession));
  AcceptInviteIntoParty(declined, "i1");
  declined.service->DropAcceptedInvite("declined");
  CHECK(!declined.service->AcceptedInviteInfo() && !declined.service->JoinPlayerMatch(kSession));
}

void TestInviteRefusalsAndEndings() {
  Rig rig;
  rig.SignInWithFriends();
  rig.Feed("{\"ev\":\"invite\",\"invite\":\"i1\",\"from\":{\"player\":\"ABCD-2345\",\"name\":\"SauloB\"}}");
  rig.service->DeclinePartyInvite("i1");
  CHECK(rig.service->Invites().empty() && Contains(rig.LastRequest("invite.decline"), "\"invite\":\"i1\""));

  rig.Feed("{\"ev\":\"invite\",\"invite\":\"i2\",\"from\":{\"player\":\"ABCD-2345\",\"name\":\"SauloB\"}}");
  rig.Feed("{\"ev\":\"invite.ended\",\"invite\":\"i2\",\"reason\":\"expired\"}");
  CHECK(rig.service->Invites().empty());

  rig.Feed("{\"ev\":\"invite\",\"invite\":\"i3\",\"from\":{\"player\":\"ABCD-2345\",\"name\":\"SauloB\"}}");
  CHECK(rig.service->AcceptPartyInvite("i3"));
  rig.Reply("invite.accept", {}, "party_full");
  CHECK(rig.service->Invites().empty() && !rig.service->party() && rig.service->snapshot().notice == "The party is full.");
  rig.Feed("{\"ev\":\"invite\",\"invite\":\"i4\",\"from\":{\"player\":\"ABCD-2345\",\"name\":\"SauloB\"}}");
  CHECK(rig.service->AcceptPartyInvite("i4"));
  rig.Reply("invite.accept", {}, "host_left");
  CHECK(rig.service->snapshot().notice == "The host has already left.");
  rig.Feed("{\"ev\":\"invite\",\"invite\":\"i5\",\"from\":{\"player\":\"ABCD-2345\",\"name\":\"SauloB\"}}");
  CHECK(rig.service->AcceptPartyInvite("i5"));
  rig.Reply("invite.accept", {}, "expired");
  CHECK(rig.service->snapshot().notice == "The invite has expired.");
  CHECK(rig.channels.size() == 1);  // no room was ever opened
}

void TestInviteEndingsAreExplainedToTheirAudience() {
  Rig rig;
  rig.SignInWithFriends();
  rig.Feed("{\"ev\":\"invite\",\"invite\":\"i1\",\"from\":{\"player\":\"ABCD-2345\",\"name\":\"SauloB\"}}");
  rig.Feed("{\"ev\":\"invite.ended\",\"invite\":\"i1\",\"reason\":\"expired\"}");
  CHECK(rig.service->snapshot().notice == "The invite expired.");
  rig.Feed("{\"ev\":\"invite\",\"invite\":\"i2\",\"from\":{\"player\":\"ABCD-2345\",\"name\":\"SauloB\"}}");
  rig.Feed("{\"ev\":\"invite.ended\",\"invite\":\"i2\",\"reason\":\"host_left\"}");
  CHECK(rig.service->snapshot().notice == "The host has already left.");
  rig.Feed("{\"ev\":\"invite\",\"invite\":\"i3\",\"from\":{\"player\":\"ABCD-2345\",\"name\":\"SauloB\"}}");
  rig.Feed("{\"ev\":\"invite.ended\",\"invite\":\"i3\",\"reason\":\"party_full\"}");
  CHECK(rig.service->snapshot().notice == "The party is full.");

  // The sender hears refusals; an acceptance needs no explanation.
  rig.Feed("{\"ev\":\"invite.ended\",\"invite\":\"sent1\",\"reason\":\"declined\"}");
  CHECK(rig.service->snapshot().notice == "A friend declined your invite.");
  rig.Feed("{\"ev\":\"invite.ended\",\"invite\":\"sent2\",\"reason\":\"accepted\"}");
  CHECK(rig.service->snapshot().notice == "A friend declined your invite.");
  CHECK(DescribeInviteEnded("accepted_elsewhere", true).empty());
}

void TestAcceptingWhileInAPartyIsExplained() {
  Rig rig;
  InPartyAsHost(rig);
  rig.Feed(InviteWithSession("i1", kSession));
  CHECK(!rig.service->AcceptPartyInvite("i1"));
  CHECK(Contains(rig.service->snapshot().notice, "Leave your party"));
  CHECK(rig.Count("invite.accept") == 0 && rig.service->Invites().size() == 1);
}

// A party serves one game session: whoever was in the session leaves when the game does, so the next match starts on a
// new party, room and relay, and a former host can be a guest.
void TestTheGameLeavingItsSessionLeavesTheParty() {
  Rig guest;
  guest.SignInWithFriends();
  guest.Feed("{\"ev\":\"invite\",\"invite\":\"i1\",\"from\":{\"player\":\"ABCD-2345\",\"name\":\"SauloB\"},\"session\":\"\"}");
  AcceptInviteIntoParty(guest, "i1");
  CHECK(guest.service->party().has_value() && guest.service->my_slot() == 2);
  guest.service->LeaveFinishedMatch();
  CHECK(!guest.service->party() && guest.Count("party.leave") == 1);

  Rig host;
  InPartyAsHost(host);
  OpenRoom(host);
  host.service->HostPlayerMatch({}, 3);
  host.service->LeaveFinishedMatch();
  CHECK(!host.service->party() && host.Count("party.leave") == 1 && host.Room().closed);
  CHECK(!host.service->snapshot().player_match.hosting);
  const size_t channels = host.channels.size();
  host.service->HostPlayerMatch({}, 2);
  CHECK(Contains(host.LastRequest("pm.host"), "\"slots\":2"));
  host.Reply("pm.host", std::string("\"session\":\"") + kSession + "\"," + AccessBody(1, PartyJson({MemberJson(1, host.me.c_str(), "Saulo")})));
  host.Tick(0.1);
  CHECK(host.channels.size() == channels + 1);  // the second match has a room of its own

  Rig none;
  none.SignInWithFriends();
  none.service->LeaveFinishedMatch();
  CHECK(none.Count("party.leave") == 0);
}

// The title may tear down an older session while it is on its way to the invited one.
void TestAnAcceptedInviteSurvivesTheGamesOwnTeardown() {
  Rig rig;
  rig.SignInWithFriends();
  rig.Feed(InviteWithSession("i1", kSession));
  AcceptInviteIntoParty(rig, "i1");
  rig.service->CancelPlayerMatch();
  rig.service->LeaveFinishedMatch();
  CHECK(rig.service->party().has_value() && rig.service->AcceptedInviteInfo().has_value());
  CHECK(rig.Count("party.leave") == 0 && rig.CountLogs("party kept") == 1);
  CHECK(rig.service->JoinPlayerMatch(kSession));
  rig.Reply("pm.join", std::string("\"session\":\"") + kSession + "\"");
  CHECK(!rig.service->AcceptedInviteInfo());
  rig.service->LeaveFinishedMatch();
  CHECK(!rig.service->party() && rig.Count("party.leave") == 1);
}

void TestAnAcceptedInviteOutlivesALinkLossButNotTheJoinDeadline() {
  Rig rig;
  rig.SignInWithFriends();
  rig.Feed(InviteWithSession("i1", kSession));
  AcceptInviteIntoParty(rig, "i1");
  rig.Tick(0.1);
  rig.Event(ChannelEvent::Kind::kClosed, "closed");
  CHECK(rig.service->AcceptedInviteInfo().has_value() && rig.service->party().has_value());

  // Accepted but not answered yet: the service forgets a request of a closed link, so nothing can complete it.
  Rig early;
  early.SignInWithFriends();
  early.Feed(InviteWithSession("i1", kSession));
  CHECK(early.service->AcceptPartyInvite("i1"));
  early.Event(ChannelEvent::Kind::kClosed, "closed");
  CHECK(early.CountLogs("accepted invite dropped generation=1 reason=link_lost") == 1);

  // A game that never reaches the invited session gives its seat back.
  Rig idle;
  idle.SignInWithFriends();
  idle.Feed(InviteWithSession("i1", kSession));
  AcceptInviteIntoParty(idle, "i1");
  idle.Tick(59.0);
  CHECK(idle.service->AcceptedInviteInfo().has_value());
  idle.Tick(1.5);
  CHECK(!idle.service->AcceptedInviteInfo() && !idle.service->party() && idle.Count("party.leave") == 1);
  CHECK(idle.service->snapshot().notice == "The invited match could not be joined.");
  CHECK(idle.CountLogs("reason=join_timeout") >= 1);

  // A join on its way is not cut off.
  Rig joining;
  joining.SignInWithFriends();
  joining.Feed(InviteWithSession("i1", kSession));
  AcceptInviteIntoParty(joining, "i1");
  CHECK(joining.service->JoinPlayerMatch(kSession));
  joining.Tick(70.0);
  CHECK(joining.service->party().has_value() && joining.Count("party.leave") == 0);
}

void TestAJoinAnsweredAfterTheGameLeftIsUndone() {
  Rig rig;
  rig.SignInWithFriends();
  CHECK(rig.service->AskPlayerMatchSearch().pending);
  rig.Reply("pm.search", SearchAnswerFor(4));
  CHECK(rig.service->JoinPlayerMatch(kSession));
  rig.service->LeaveFinishedMatch();
  rig.Reply("pm.join", std::string("\"session\":\"") + kSession + "\"," + AccessBody(2, PartyJson({MemberJson(1, kFriendA, "SauloB"), MemberJson(2, rig.me.c_str(), "Saulo")})));
  CHECK(!rig.service->party() && rig.service->my_slot() == 0 && rig.Count("party.leave") == 1);
}

void TestAHostAnsweredAfterTheGameCancelledIsUndone() {
  Rig rig;
  rig.SignInWithFriends();
  const std::string made = std::string("\"session\":\"") + kSession + "\"," +
                           AccessBody(1, PartyJson({MemberJson(1, rig.me.c_str(), "Saulo")}));
  for (int round = 1; round <= 20; ++round) {
    rig.service->HostPlayerMatch({}, 2);
    rig.service->CancelPlayerMatch();
    rig.service->LeaveFinishedMatch();
    rig.Reply("pm.host", made);
    CHECK(!rig.service->party() && rig.Count("party.leave") == round);
  }
  rig.service->HostPlayerMatch({}, 2);
  rig.Reply("pm.host", made);
  CHECK(rig.service->party().has_value() && rig.service->my_slot() == 1 && rig.Count("party.leave") == 20);
}

void TestCancellingAnInvitedJoinLeavesTheHostsParty() {
  Rig rig;
  rig.SignInWithFriends();
  rig.Feed(InviteWithSession("i1", kSession));
  AcceptInviteIntoParty(rig, "i1");
  CHECK(rig.service->JoinPlayerMatch(kSession));
  rig.service->LeaveFinishedMatch();
  CHECK(!rig.service->party() && rig.service->my_slot() == 0 && !rig.service->AcceptedInviteInfo());
  CHECK(rig.Count("party.leave") == 1);
  // The service answers a member's join without new access.
  rig.Reply("pm.join", std::string("\"session\":\"") + kSession + "\"");
  CHECK(!rig.service->party() && rig.Count("party.leave") == 1);
  rig.service->HostPlayerMatch({}, 2);
  CHECK(rig.Count("pm.host") == 1);
}

void TestASecondAcceptWaitsForTheFirst() {
  Rig rig;
  rig.SignInWithFriends();
  rig.Feed(InviteWithSession("i1", kSession));
  rig.Feed(InviteWithSession("i2", "aabbccddeeff0011"));
  CHECK(rig.service->AcceptPartyInvite("i1"));
  CHECK(!rig.service->AcceptPartyInvite("i2"));
  CHECK(rig.Count("invite.accept") == 1 && rig.service->Invites().size() == 2);
}

// The session's own capacity reaches the game; a service that does not say offers the whole party.
void TestAnInviteCarriesItsSessionsSlots() {
  for (const int slots : {2}) {
    Rig rig;
    rig.SignInWithFriends();
    rig.Feed(std::string("{\"ev\":\"invite\",\"invite\":\"i1\",\"from\":{\"player\":\"ABCD-2345\",\"name\":\"SauloB\"},\"session\":\"") +
             kSession + "\",\"slots\":" + std::to_string(slots) + "}");
    CHECK(rig.service->Invites()[0].slots == slots);
    AcceptInviteIntoParty(rig, "i1");
    CHECK(rig.service->AcceptedInviteInfo()->slots == slots && rig.delivered[0].slots == slots);
    const auto results = rig.service->PlayerMatchResults();
    CHECK(results.size() == 1 && results[0].slots == slots);
  }
  Rig old;
  old.SignInWithFriends();
  old.Feed(InviteWithSession("i1", kSession));
  CHECK(old.service->Invites()[0].slots == kMaxParty);

  Snapshot state;
  Friend ann;
  ann.player = "AAAA-1111";
  ann.name = "Ann";
  ann.online = true;
  ann.state = FriendState::kOnline;
  state.friends = {ann};
  state.party = Party{};
  state.my_slot = 1;
  state.party->slots = 2;
  PartyMember host;
  host.slot = 1;
  host.player = "HOST-0000";
  PartyMember guest;
  guest.slot = 2;
  guest.player = "BBBB-2222";
  state.party->members = {host};
  CHECK(PartyInviteChoices(state)[0].selectable);
  state.party->members = {host, guest};  // a two-player session is full, whatever the party's maximum
  const std::vector<InviteChoice> full = PartyInviteChoices(state);
  CHECK(!full[0].selectable && full[0].status == "Party full");
}

void TestAnInviteWaitsForTheAdvertisement() {
  Rig rig;
  InPartyAsHost(rig);
  rig.service->HostPlayerMatch({}, 4);
  CHECK(!rig.service->InviteToParty(kFriendA));
  CHECK(rig.service->snapshot().notice == "The match is not ready yet." && rig.Count("invite.send") == 0);
  rig.Reply("pm.host", std::string("\"session\":\"") + kSession + "\"");
  CHECK(rig.service->InviteToParty(kFriendA) && rig.Count("invite.send") == 1);
}

void TestInviteDeliveryIsReported() {
  Rig rig;
  InPartyAsHost(rig);
  rig.service->HostPlayerMatch({}, 4);
  CHECK(!rig.service->CanInvite());  // the invite has to name the session
  rig.Reply("pm.host", std::string("\"session\":\"") + kSession + "\"");
  CHECK(rig.service->CanInvite() && rig.service->InviteStatus(kFriendA) == InviteDelivery::kNone);
  CHECK(rig.service->InviteToParty(kFriendA));
  CHECK(rig.service->InviteStatus(kFriendA) == InviteDelivery::kPending);
  rig.Reply("invite.send", "\"invite\":\"i1\"");
  CHECK(rig.service->InviteStatus(kFriendA) == InviteDelivery::kSent);
  CHECK(rig.service->InviteToParty(kFriendA));
  rig.Reply("invite.send", {}, "offline");
  CHECK(rig.service->InviteStatus(kFriendA) == InviteDelivery::kFailed);
  CHECK(rig.service->InviteToParty(kFriendA));
  rig.Reply("invite.send", {}, "already_invited");  // the first one is still waiting for the friend
  CHECK(rig.service->InviteStatus(kFriendA) == InviteDelivery::kSent);
}

void TestAdvertisementCarriesTheSessionValues() {
  Rig rig;
  rig.SignInWithFriends();
  rig.service->SetPlayerMatchAttributes("0000000900000002");
  rig.service->HostPlayerMatch({}, 2);
  CHECK(Contains(rig.LastRequest("pm.host"), "\"attributes\":\"0000000900000002\""));
  rig.Reply("pm.host", std::string("\"session\":\"") + kSession + "\"," +
                           AccessBody(1, PartyJson({MemberJson(1, rig.me.c_str(), "Saulo")})));
  const int before = rig.Count("pm.host");
  rig.service->SetPlayerMatchAttributes("0000000900000002");  // unchanged
  rig.Tick(1.0);
  CHECK(rig.Count("pm.host") == before);
  // Several values set in one frame are published together.
  rig.service->SetPlayerMatchAttributes("0000000900000003");
  rig.service->SetPlayerMatchAttributes("0000000900000003000000080000000100");
  rig.service->SetPlayerMatchAttributes("00000009000000030000000800000001");
  rig.Tick(0.1);
  CHECK(rig.Count("pm.host") == before);
  rig.Tick(0.6);
  CHECK(rig.Count("pm.host") == before + 1);
  CHECK(Contains(rig.LastRequest("pm.host"), "\"attributes\":\"00000009000000030000000800000001\""));
}

void TestKnownPlayersNamesEachPlayerOnce() {
  Snapshot state;
  Friend buddy;
  buddy.player = kFriendA;
  buddy.name = "Buddy";
  state.friends.push_back(buddy);
  PlayerMatchAd same;
  same.player = kFriendA;
  PlayerMatchAd stranger;  // a public row of a stranger carries no friend code
  stranger.name = "Stranger";
  PlayerMatchAd other;
  other.player = "CCCC-3333";
  other.name = "Other";
  state.player_match.results = {same, stranger, other};
  const std::vector<KnownPlayer> known = KnownPlayers(state);
  CHECK(known.size() == 2);
  CHECK(known.size() == 2 && known[0].name == "Buddy" && known[1].player == "CCCC-3333" && known[1].status.empty());
}

void TestSearchEndsOnceTheGameStopsAsking() {
  Rig rig;
  rig.SignIn();
  const auto first = rig.service->AskPlayerMatchSearch();
  rig.Reply("pm.search", "\"sessions\":[]");
  rig.Tick(4.0);
  const int asked = rig.Count("pm.search");
  CHECK(asked >= 2 && rig.service->snapshot().player_match.searching);
  rig.Tick(4.0);
  rig.Tick(4.0);
  CHECK(!rig.service->snapshot().player_match.searching && rig.CountLogs("the game stopped asking") == 1);
  const int stopped = rig.Count("pm.search");
  for (int i = 0; i < 10; ++i) rig.Tick(5.0);
  CHECK(rig.Count("pm.search") == stopped);
  const auto next = rig.service->AskPlayerMatchSearch();  // a new Find Match
  CHECK(next.epoch != first.epoch && rig.Count("pm.search") == stopped + 1);

  // An invite is on its way: the game is not told to wait for a search.
  Rig invited;
  invited.SignInWithFriends();
  invited.Feed(InviteWithSession("i1", kSession));
  AcceptInviteIntoParty(invited, "i1");
  CHECK(!invited.service->AskPlayerMatchSearch().pending);
}

void TestAPartyLeftBehindOnTheServiceIsLeftAfterSigningIn() {
  Rig rig;
  rig.SignIn();
  rig.Feed(std::string("{\"ev\":\"party.update\",\"party\":") + PartyJson({MemberJson(1, kFriendA, "SauloB"), MemberJson(2, rig.me.c_str(), "Saulo")}) + "}");
  CHECK(!rig.service->party() && rig.service->snapshot().my_slot == 0);
  CHECK(rig.Count("party.leave") == 1 && rig.CountLogs("left behind") == 1);
  CHECK(rig.service->CreateParty());

  // Only once per sign-in: a late update of a party just left must not leave the next one.
  Rig left;
  left.SignInWithFriends();
  left.Feed("{\"ev\":\"invite\",\"invite\":\"i1\",\"from\":{\"player\":\"ABCD-2345\",\"name\":\"SauloB\"},\"session\":\"\"}");
  AcceptInviteIntoParty(left, "i1");
  left.service->LeaveParty();
  const int leaves = left.Count("party.leave");
  left.Feed(std::string("{\"ev\":\"party.update\",\"party\":") + PartyJson({MemberJson(1, kFriendA, "SauloB")}) + "}");
  CHECK(left.Count("party.leave") == leaves && !left.service->party());
}

void TestAHostWhosePartyWasLostMovesToTheNewOne() {
  Rig rig;
  InPartyAsHost(rig);
  OpenRoom(rig);
  rig.service->HostPlayerMatch({}, 3);
  rig.Reply("pm.host", std::string("\"session\":\"") + kSession + "\"");
  rig.Event(ChannelEvent::Kind::kClosed, "closed");
  rig.Tick(1.5);
  rig.Event(ChannelEvent::Kind::kOpen);
  rig.Reply("hello", "\"player\":\"" + rig.me + "\",\"name\":\"Saulo\",\"friend_code\":\"" + rig.me + "\"");
  CHECK(rig.Count("pm.host") == 1);  // advertised again

  const char* replaced = "11ff11ff11ff11ff";
  std::string access = AccessBody(1, PartyJson({MemberJson(1, rig.me.c_str(), "Saulo")}));
  access.replace(access.find(kMatch), 16, replaced);
  access.replace(access.find(kMatch), 16, replaced);
  rig.Reply("pm.host", "\"session\":\"aabbccddeeff0011\"," + access);
  CHECK(rig.service->party()->match == replaced && rig.service->snapshot().player_match.hosting);
  CHECK(rig.channels[1]->closed);
  rig.Tick(0.1);
  CHECK(Contains(rig.Room().url, replaced));
  rig.Feed(std::string("{\"ev\":\"party.update\",\"party\":") + PartyJson({MemberJson(9, kFriendA, "Old")}) + "}");  // the old party's
  CHECK(rig.service->party()->match == replaced);
}

void TestARoomRefusalIsNotHeldAgainstTheNextParty() {
  Rig rig;
  InPartyAsHost(rig);
  for (int i = 0; i < 7 && rig.service->party(); ++i) {
    rig.Tick(30.0);
    rig.EventRoom(ChannelEvent::Kind::kOpen);
    rig.FeedRoom("{\"re\":" + std::to_string(SeqOf(rig.LastRoomRequest("match.hello"))) + ",\"code\":\"not_found\"}");
  }
  CHECK(!rig.service->party());
  CHECK(rig.service->CreateParty());
  rig.Reply("party.create", AccessBody(1, PartyJson({MemberJson(1, rig.me.c_str(), "Saulo")})));
  rig.Tick(0.1);
  rig.EventRoom(ChannelEvent::Kind::kOpen);
  rig.FeedRoom("{\"re\":" + std::to_string(SeqOf(rig.LastRoomRequest("match.hello"))) + ",\"code\":\"not_found\"}");
  CHECK(rig.service->party().has_value());  // the first refusal of a new party still races its roster
}

void TestOnlyTheHelloAnswerIsTakenForTheHello() {
  Rig rig;
  InPartyAsHost(rig);
  OpenRoom(rig);
  const int seq = SeqOf(rig.LastRoomRequest("match.hello"));
  CHECK(rig.CountLogs("room joined") == 1);
  // The session numbers its own requests, so one of its answers can carry the hello's sequence number.
  rig.FeedRoom("{\"re\":" + std::to_string(seq) + ",\"code\":\"ok\"}");
  CHECK(rig.CountLogs("room joined") == 1 && rig.service->snapshot().room_state == "online");
}

void TestAnIdentityThatIsNotReadyNeverHoldsUpTheFrame() {
  Rig rig;
  rig.identity_pending = 3;
  rig.Enable();
  rig.Tick(0.1);
  CHECK(rig.channels.empty() && rig.identity_asked == 1);
  CHECK(rig.service->snapshot().connection == Connection::kChecking);
  rig.Tick(0.01);
  CHECK(rig.identity_asked == 1);  // not asked every frame
  rig.service->TestConnection();
  CHECK(rig.test_calls == 0 && rig.service->snapshot().testing);
  for (int i = 0; i < 4; ++i) rig.Tick(0.3);
  CHECK(rig.identity_asked == 4 && rig.channels.size() == 1 && rig.test_calls == 1);
  CHECK(rig.test_request.identity.ok());
}

void TestAnIdentityHeldByAnotherProcessIsWaitedForNotSubstituted() {
  Rig rig;
  rig.identity_pending = 6;
  rig.identity_pending_text = "Another Crackdown process is using this user folder.";
  rig.Enable();
  for (int i = 0; i < 5; ++i) rig.Tick(0.3);
  CHECK(rig.channels.empty());
  const Snapshot waiting = rig.service->snapshot();
  CHECK(waiting.connection == Connection::kChecking && waiting.connection_text == rig.identity_pending_text);
  for (int i = 0; i < 3; ++i) rig.Tick(0.3);
  CHECK(rig.channels.size() == 1);  // the holder exited: the folder's own identity signs in
  CHECK(rig.service->snapshot().connection_text != rig.identity_pending_text);
}

void TestAnAcceptedInviteIsAnnouncedOutsideTheServiceLock() {
  Rig rig;
  rig.delivered_probe = true;
  rig.SignInWithFriends();
  rig.Feed(InviteWithSession("i1", kSession));
  AcceptInviteIntoParty(rig, "i1");
  CHECK(rig.delivered.size() == 1 && rig.probe_saw_party);
}

void TestALimitedSignInBacksOff() {
  Rig rig;
  rig.Enable();
  rig.Tick();
  rig.Event(ChannelEvent::Kind::kOpen);
  rig.Reply("hello", {}, "limit");
  const size_t opened = rig.channels.size();
  rig.Tick(30.0);
  CHECK(rig.channels.size() == opened);
  rig.Tick(31.0);
  CHECK(rig.channels.size() == opened + 1);

  Rig busy;
  busy.Enable();
  busy.Tick();
  busy.Event(ChannelEvent::Kind::kOpen);
  busy.Reply("hello", {}, "internal");
  busy.Tick(1.5);
  busy.Event(ChannelEvent::Kind::kOpen);
  busy.Reply("hello", {}, "internal");
  const size_t again = busy.channels.size();
  busy.Tick(1.5);
  CHECK(busy.channels.size() == again);  // the delay doubled
  busy.Tick(1.0);
  CHECK(busy.channels.size() == again + 1);
}

std::string PeerEvent(int slot, uint16_t port) {
  return "{\"ev\":\"match.peer\",\"slot\":" + std::to_string(slot) + ",\"name\":\"Peer\",\"ip\":\"127.0.0.1\",\"port\":" +
         std::to_string(port) + ",\"lan\":[\"127.0.0.1\"],\"same_network\":true,\"service_forwards_public\":true}";
}

constexpr char kRoomOfTwo[] = "[{\"slot\":1,\"name\":\"A\",\"state\":\"connecting\",\"links\":[]},{\"slot\":2,\"name\":\"B\",\"state\":\"connecting\",\"links\":[]}]";

// Two services on loopback, with the room scripted, until each has a Direct link to the other.
struct DirectPair {
  crackdown::netplay::OnlineGameSocket host_socket, guest_socket;
  Rig host, guest;
  DirectPair() : host(kGuestBase, false, kToken, &host_socket), guest(kGuestBase, false, std::string(64, 'c'), &guest_socket) {
    CHECK(host_socket.Open({58151}, true) && guest_socket.Open({58152}, true));
    InPartyAsHost(host);
    OpenDirectRoom(host, 1);
    guest.SignIn();
    guest.Feed("{\"ev\":\"invite\",\"invite\":\"i1\",\"from\":{\"player\":\"ABCD-2345\",\"name\":\"SauloB\"},\"session\":\"\"}");
    CHECK(guest.service->AcceptPartyInvite("i1"));
    guest.Reply("invite.accept", AccessBody(2, PartyJson({MemberJson(1, kFriendA, "A"), MemberJson(2, guest.me.c_str(), "B")})));
    OpenDirectRoom(guest, 2);
    host.Feed(std::string("{\"ev\":\"party.update\",\"party\":") + PartyJson({MemberJson(1, host.me.c_str(), "A"), MemberJson(2, kFriendB, "B")}) + "}");
    host.FeedRoom(PeerEvent(2, 58152));
    guest.FeedRoom(PeerEvent(1, 58151));
    for (int i = 0; i < 200 && !(host.service->Assignment(2) && guest.service->Assignment(1)); ++i) {
      host.Tick(0.02);
      guest.Tick(0.02);
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK(host.service->Assignment(2).has_value() && guest.service->Assignment(1).has_value());
  }
  static void OpenDirectRoom(Rig& rig, int) {
    rig.Tick(0.1);
    rig.EventRoom(ChannelEvent::Kind::kOpen);
    rig.FeedRoom("{\"re\":" + std::to_string(SeqOf(rig.LastRoomRequest("match.hello"))) + ",\"code\":\"ok\",\"generation\":1,\"relay_token\":0,\"members\":" +
                 kRoomOfTwo + "}");
  }
};

void TestALiveDirectGameOutlivesTheService() {
  DirectPair pair;
  CHECK(pair.host.service->Peers().size() == 1);
  pair.host.service->SetPeerLink(2, NetplayLink::kConnected);
  CHECK(Contains(pair.host.LastRoomRequest("match.link"), "\"state\":\"connected\"") &&
        Contains(pair.host.LastRoomRequest("match.link"), "\"peer\":2"));
  pair.host.Room().sent.clear();
  pair.host.service->SetPeerLink(2, NetplayLink::kConnected);
  CHECK(pair.host.LastRoomRequest("match.link").empty());  // on change only

  const size_t channels = pair.host.channels.size();
  ChannelState& room = pair.host.Room();
  pair.host.FeedRoom("{\"ev\":\"match.ended\",\"reason\":\"expired\"}");
  CHECK(pair.host.service->party().has_value() && pair.host.service->Peers().size() == 1);
  CHECK(pair.host.service->Assignment(2).has_value() && room.closed);
  CHECK(pair.host.CountLogs("while playing directly reason=expired") == 1);
  for (int i = 0; i < 5; ++i) pair.host.Tick(5.0);
  CHECK(pair.host.channels.size() == channels);  // nothing to come back to
  pair.host.Feed(std::string("{\"ev\":\"party.ended\",\"match\":\"") + kMatch + "\",\"reason\":\"host_left\"}");
  CHECK(pair.host.service->party().has_value());

  pair.host.service->LeaveFinishedMatch();
  CHECK(!pair.host.service->party() && pair.host.service->Peers().empty() && pair.host.service->Assignments().empty());

  // Nobody played: the party ends as it always did.
  CHECK(pair.guest.service->party().has_value());
  pair.guest.FeedRoom("{\"ev\":\"match.ended\",\"reason\":\"host_left\"}");
  CHECK(!pair.guest.service->party());
}

void TestAKickEndsEvenALiveDirectGame() {
  DirectPair pair;
  pair.guest.service->SetPeerLink(1, NetplayLink::kConnected);
  pair.guest.Feed(std::string("{\"ev\":\"party.ended\",\"match\":\"") + kMatch + "\",\"reason\":\"kicked\"}");
  CHECK(!pair.guest.service->party());
}

void TestJoinAnswerTellsTheGame() {
  Rig rig;
  rig.SignInWithFriends();
  rig.Feed(InviteWithSession("i1", kSession));
  AcceptInviteIntoParty(rig, "i1");
  CHECK(!rig.service->JoinAnswer().pending);
  CHECK(rig.service->JoinPlayerMatch(kSession));
  CHECK(rig.service->JoinAnswer().pending && rig.service->JoinAnswer().refused.empty());
  CHECK(!rig.service->JoinPlayerMatch(kSession));
  CHECK(rig.service->JoinAnswer().pending && rig.service->JoinAnswer().refused == "busy");
  rig.Reply("pm.join", {}, "party_full");
  CHECK(!rig.service->JoinAnswer().pending && rig.service->JoinAnswer().refused == "party_full");
  CHECK(!rig.service->JoinPlayerMatch("ffffffffffffffff"));
  CHECK(rig.service->JoinAnswer().refused == "not_found");

  Rig accepted;
  accepted.SignInWithFriends();
  accepted.Feed(InviteWithSession("i1", kSession));
  AcceptInviteIntoParty(accepted, "i1");
  CHECK(accepted.service->JoinPlayerMatch(kSession));
  accepted.Reply("pm.join", AccessBody(2, PartyJson({MemberJson(1, kFriendA, "SauloB", "connected"), MemberJson(2, accepted.me.c_str(), "Saulo")})));
  CHECK(!accepted.service->JoinAnswer().pending && accepted.service->JoinAnswer().refused.empty());

  Rig lost;
  lost.SignInWithFriends();
  lost.Feed(InviteWithSession("i1", kSession));
  AcceptInviteIntoParty(lost, "i1");
  CHECK(lost.service->JoinPlayerMatch(kSession));
  lost.Last().in.push_back({ChannelEvent::Kind::kClosed, "closed"});
  lost.Tick();
  CHECK(!lost.service->JoinAnswer().pending && lost.service->JoinAnswer().refused == "link_lost");
}

void TestARefusedAdvertisementIsRetriedSoon() {
  Rig rig;
  rig.SignIn();
  rig.service->HostPlayerMatch({});
  rig.Reply("pm.host", {}, "limit");
  CHECK(rig.Count("pm.host") == 1);
  rig.Tick(4.9);
  CHECK(rig.Count("pm.host") == 1);
  rig.Tick(0.2);
  CHECK(rig.Count("pm.host") == 2);
  rig.Reply("pm.host", std::string("\"session\":\"") + kSession + "\"");
  CHECK(rig.service->snapshot().player_match.session == kSession);
  rig.Tick(30);
  CHECK(rig.Count("pm.host") == 2);
}

struct RelayRig {
  crackdown::netplay::OnlineGameSocket socket;
  Rig rig;
  std::vector<uint8_t> data{1, 2, 3};
  RelayRig() : rig(kGuestBase, false, kToken, &socket) {
    CHECK(socket.Open({58154}, true));
    InPartyAsHost(rig);
    Greet();
    rig.FeedRoom(PeerEvent(2, 58155));
    rig.Tick(3);
    rig.Tick(0.1);
    rig.FeedRoom("{\"ev\":\"match.transport\",\"a\":1,\"b\":2,\"transport\":\"relay\",\"by\":1}");
    CHECK(rig.service->Assignment(2).has_value() && socket.relay_selected(2));
  }
  void Greet() {
    rig.Tick(0.1);
    rig.EventRoom(ChannelEvent::Kind::kOpen);
    rig.FeedRoom("{\"re\":" + std::to_string(SeqOf(rig.LastRoomRequest("match.hello"))) +
                 ",\"code\":\"ok\",\"generation\":1,\"relay_token\":7,\"members\":" + kRoomOfTwo + "}");
  }
  size_t Relayed() {  // the session's own round-trip probes ride the relay too
    const size_t before = rig.Room().binary.size();
    CHECK(socket.Send(crackdown::netplay::RelayPeerEndpoint(2), data.data(), data.size()));
    return rig.Room().binary.size() - before;
  }
};

void TestARelayedPairFollowsTheRoomBack() {
  RelayRig relay;
  Rig& rig = relay.rig;
  CHECK(relay.Relayed() == 1);
  rig.EventRoom(ChannelEvent::Kind::kClosed, "closed");
  CHECK(rig.service->Assignment(2).has_value() && rig.service->party().has_value());
  CHECK(relay.Relayed() == 0);
  rig.Tick(1.5);
  // The new connection carries nothing before the room greets it.
  rig.EventRoom(ChannelEvent::Kind::kOpen);
  CHECK(relay.Relayed() == 0 && rig.CountLogs("relay suspended peer=2") == 1);
  rig.FeedRoom("{\"re\":" + std::to_string(SeqOf(rig.LastRoomRequest("match.hello"))) +
               ",\"code\":\"ok\",\"generation\":2,\"relay_token\":7,\"members\":" + kRoomOfTwo + "}");
  CHECK(relay.Relayed() == 1 && rig.CountLogs("relay resumed peer=2") == 1);
  rig.Tick(40);
  CHECK(rig.service->snapshot().peers.front().failure.empty());
}

void TestARelayedPairThatNeverGetsItsRoomBackFails() {
  RelayRig relay;
  Rig& rig = relay.rig;
  rig.EventRoom(ChannelEvent::Kind::kClosed, "closed");
  for (int i = 0; i < 300; ++i) rig.Tick(0.1);
  rig.Tick(1);
  CHECK(rig.CountLogs("transport lost peer=2 reason=relay_closed") == 1);
}

void TestLinkStatesReachANewRoomConnection() {
  DirectPair pair;
  pair.host.service->SetPeerLink(2, NetplayLink::kConnected);
  pair.host.EventRoom(ChannelEvent::Kind::kClosed, "closed");
  pair.host.Tick(1.5);
  pair.host.EventRoom(ChannelEvent::Kind::kOpen);
  pair.host.FeedRoom("{\"re\":" + std::to_string(SeqOf(pair.host.LastRoomRequest("match.hello"))) + ",\"code\":\"ok\",\"generation\":2,\"relay_token\":0,\"members\":" + kRoomOfTwo + "}");
  CHECK(Contains(pair.host.LastRoomRequest("match.link"), "\"state\":\"connected\""));
}

void TestConnectionTestNamesThePortTheGameHolds() {
  crackdown::netplay::OnlineGameSocket socket;
  Rig rig(kGuestBase, false, kToken, &socket);
  CHECK(socket.Open({58153}, true));
  rig.SignIn();
  rig.service->TestConnection();
  rig.Tick();
  CHECK(rig.test_calls == 1 && rig.test_request.game_port == 58153);

  Rig closed;
  closed.SignIn();
  closed.service->TestConnection();
  closed.Tick();
  CHECK(closed.test_request.game_port == 0);
}


void TestRoomHelloThatRacesTheRosterIsRetried() {
  Rig rig;
  InPartyAsHost(rig);
  rig.Tick(0.1);
  rig.EventRoom(ChannelEvent::Kind::kOpen);
  rig.FeedRoom("{\"re\":" + std::to_string(SeqOf(rig.LastRoomRequest("match.hello"))) + ",\"code\":\"not_found\"}");
  CHECK(rig.service->party().has_value());  // not given up on the first refusal
  CHECK(rig.channels.size() == 2);
  rig.Tick(2.5);
  CHECK(rig.channels.size() == 3);  // a new room connection
  rig.EventRoom(ChannelEvent::Kind::kOpen);
  rig.FeedRoom("{\"re\":" + std::to_string(SeqOf(rig.LastRoomRequest("match.hello"))) + ",\"code\":\"ok\",\"generation\":1,\"relay_token\":7,\"members\":[]}");
  CHECK(rig.service->snapshot().room_state == "online");

  // A refusal that will not change ends the party.
  Rig denied;
  InPartyAsHost(denied);
  denied.Tick(0.1);
  denied.EventRoom(ChannelEvent::Kind::kOpen);
  denied.FeedRoom("{\"re\":" + std::to_string(SeqOf(denied.LastRoomRequest("match.hello"))) + ",\"code\":\"unauthorized\"}");
  CHECK(!denied.service->party().has_value());
}

void TestPartyEndsWhenTheServiceSaysSo() {
  Rig rig;
  InPartyAsHost(rig);
  OpenRoom(rig);
  rig.Feed(std::string("{\"ev\":\"party.ended\",\"match\":\"") + kMatch + "\",\"reason\":\"host_left\"}");
  CHECK(!rig.service->party() && rig.service->my_slot() == 0 && rig.service->snapshot().room_state == "none");
  CHECK(rig.service->snapshot().notice == "The host left the party.");
  CHECK(rig.service->Peers().empty());
  CHECK(rig.Room().closed);  // the room connection is dropped

  // An event of another match does not touch this party.
  Rig other;
  InPartyAsHost(other);
  other.Feed("{\"ev\":\"party.ended\",\"match\":\"ffffffffffffffff\",\"reason\":\"expired\"}");
  CHECK(other.service->party().has_value());
  // Being left out of the roster means being removed.
  other.Feed(std::string("{\"ev\":\"party.update\",\"party\":") + PartyJson({MemberJson(2, kFriendB, "Zed")}) + "}");
  CHECK(!other.service->party().has_value() && other.service->snapshot().notice == "You were removed from the party.");
}

void TestLeavingAndTurningOnlineOffLeavesTheParty() {
  Rig rig;
  InPartyAsHost(rig);
  OpenRoom(rig);
  rig.service->LeaveParty();
  CHECK(rig.Count("party.leave") == 1 && !rig.service->party());
  CHECK(rig.channels[1]->closed);

  Rig off;
  InPartyAsHost(off);
  OpenRoom(off);
  off.service->Apply({false, "Saulo"});
  CHECK(!off.service->party() && off.channels[1]->closed);
  CHECK(off.service->snapshot().peers.empty() && off.service->snapshot().connection == Connection::kOff);
}

void TestRoomLossReconnectsWithItsGeneration() {
  Rig rig;
  InPartyAsHost(rig);
  OpenRoom(rig);
  const size_t before = rig.channels.size();
  rig.EventRoom(ChannelEvent::Kind::kClosed, "closed");
  CHECK(rig.service->party().has_value() && rig.service->snapshot().room_state == "connecting");
  rig.Tick(1.5);
  CHECK(rig.channels.size() == before + 1);
  rig.EventRoom(ChannelEvent::Kind::kOpen);
  const std::string hello = rig.LastRoomRequest("match.hello");
  CHECK(Contains(hello, "\"generation_seen\":1") && Contains(hello, "\"slot\":1"));
}

Friend OnlineFriend(const char* code, const char* name) {
  Friend entry;
  entry.player = code;
  entry.name = name;
  entry.online = true;
  entry.state = FriendState::kOnline;
  return entry;
}

PartyMember Member(int slot, const char* code, const char* name) {
  PartyMember member;
  member.slot = slot;
  member.player = code;
  member.name = name;
  return member;
}

const InviteChoice* ChoiceFor(const std::vector<InviteChoice>& choices, const char* code) {
  for (const InviteChoice& choice : choices) {
    if (choice.player == code) return &choice;
  }
  return nullptr;
}

void TestInGameInviteListFollowsThePartyPlaces() {
  Snapshot state;
  state.friends = {OnlineFriend("AAAA-1111", "Ann"), OnlineFriend("BBBB-2222", "Bo"), OnlineFriend("CCCC-3333", "Cy"),
                   OnlineFriend("DDDD-4444", "Di")};
  state.friends[3].online = false;
  state.friends[3].state = FriendState::kOffline;
  for (const InviteChoice& choice : PartyInviteChoices(state)) CHECK(!choice.selectable);  // no party yet

  state.party = Party{};
  state.my_slot = 1;
  state.party->members = {Member(1, "HOST-0000", "Host")};
  std::vector<InviteChoice> choices = PartyInviteChoices(state);  // 2 players: one invite
  CHECK(choices.size() == 4 && ChoiceFor(choices, "AAAA-1111")->selectable && ChoiceFor(choices, "BBBB-2222")->selectable);
  CHECK(!ChoiceFor(choices, "DDDD-4444")->selectable && ChoiceFor(choices, "DDDD-4444")->status == "Offline");

  state.party->invited = {PartyInvited{"AAAA-1111", "Ann"}};  // a repeated invite is not offered
  choices = PartyInviteChoices(state);
  CHECK(!ChoiceFor(choices, "AAAA-1111")->selectable && ChoiceFor(choices, "AAAA-1111")->status == "Invited");
  CHECK(!ChoiceFor(choices, "BBBB-2222")->selectable);  // the one free place is taken by the invite

  state.party->invited.clear();
  state.party->members.push_back(Member(2, "AAAA-1111", "Ann"));  // 2 players: the party is full
  choices = PartyInviteChoices(state);
  CHECK(ChoiceFor(choices, "AAAA-1111")->status == "In your party" && !ChoiceFor(choices, "AAAA-1111")->selectable);
  for (const InviteChoice& choice : choices) CHECK(!choice.selectable);
  CHECK(ChoiceFor(choices, "DDDD-4444")->status == "Offline");

  state.my_slot = 2;  // only the host invites
  choices = PartyInviteChoices(state);
  for (const InviteChoice& choice : choices) CHECK(!choice.selectable);
}

void TestLauncherOnlyFriendIsOnlineButNotOffered() {
  Snapshot state;
  state.friends = {OnlineFriend("AAAA-1111", "Ann"), OnlineFriend("BBBB-2222", "Bo")};
  state.friends[0].game_open = false;
  state.party = Party{};
  state.my_slot = 1;
  state.party->members = {Member(1, "HOST-0000", "Host")};
  state.party->slots = 4;
  const std::vector<InviteChoice> choices = PartyInviteChoices(state);
  const InviteChoice* launcher = ChoiceFor(choices, "AAAA-1111");
  CHECK(launcher && !launcher->selectable && launcher->status == "In the launcher");
  CHECK(ChoiceFor(choices, "BBBB-2222")->selectable && ChoiceFor(choices, "BBBB-2222")->status == "Online");
  CHECK(state.friends[0].online && state.friends[0].state == FriendState::kOnline);
}

void TestInviteToAFriendWhoseGameIsNotOpenIsRefusedHere() {
  Rig rig;
  InPartyAsHost(rig);
  rig.Feed("{\"ev\":\"friend.status\",\"friend\":" + FriendJson(kFriendB, "Zed", true, "online", "base", true, false) + "}");
  CHECK(rig.service->snapshot().friends.size() == 2);
  const int before = rig.Count("invite.send");
  CHECK(!rig.service->InviteToParty(kFriendB));
  CHECK(rig.Count("invite.send") == before);
  CHECK(rig.service->snapshot().notice == "Your friend is not in the game.");
  CHECK(rig.service->InviteStatus(kFriendB) == InviteDelivery::kFailed);
  rig.Feed("{\"ev\":\"friend.status\",\"friend\":" + FriendJson(kFriendB, "Zed", true) + "}");
  CHECK(rig.service->InviteToParty(kFriendB));
  CHECK(rig.Count("invite.send") == before + 1);
  rig.Reply("invite.send", {}, "not_in_game");
  CHECK(rig.service->snapshot().notice == "Your friend is not in the game.");
}

void TestRefusedInviteKeepsTheServicesReason() {
  Rig rig;
  InPartyAsHost(rig);
  CHECK(rig.service->InviteFailureReason(kFriendB).empty());
  CHECK(rig.service->InviteToParty(kFriendB));
  rig.Reply("invite.send", {}, "version_mismatch");
  CHECK(rig.service->InviteStatus(kFriendB) == InviteDelivery::kFailed);
  CHECK(rig.service->InviteFailureReason(kFriendB) == "version_mismatch");
  CHECK(rig.service->snapshot().notice == "Game versions do not match.");
  CHECK(rig.service->InviteToParty(kFriendB));  // a new attempt starts without the old reason
  CHECK(rig.service->InviteFailureReason(kFriendB).empty());
  rig.Reply("invite.send", "\"invite\":\"i1\"");
  CHECK(rig.service->InviteStatus(kFriendB) == InviteDelivery::kSent);
  CHECK(rig.service->InviteFailureReason(kFriendB).empty());

  rig.Feed("{\"ev\":\"friend.status\",\"friend\":" + FriendJson(kFriendB, "Zed", true, "online", "base", true, false) + "}");
  CHECK(!rig.service->InviteToParty(kFriendB));
  CHECK(rig.service->InviteFailureReason(kFriendB) == "not_in_game");
}

void TestARefusedInviteIsPresentedOnceAndLeavesTheSessionUsable() {
  Rig rig;
  InPartyAsHost(rig);
  const auto reasons = [&rig] {
    std::vector<std::string> codes;
    for (const auto& refusal : rig.invite_refusals) codes.push_back(refusal.second);
    return codes;
  };

  rig.Feed("{\"ev\":\"friend.status\",\"friend\":" + FriendJson(kFriendB, "Zed", true, "online", "tu6", false) + "}");
  const int before = rig.Count("invite.send");
  CHECK(!rig.service->InviteToParty(kFriendB));
  CHECK(rig.Count("invite.send") == before);
  CHECK(rig.service->InviteFailureReason(kFriendB) == "version_mismatch");
  CHECK(rig.service->InviteStatus(kFriendB) == InviteDelivery::kFailed);
  CHECK(reasons() == std::vector<std::string>{"version_mismatch"});
  CHECK(rig.invite_refusals[0].first == kFriendB);

  rig.Feed("{\"ev\":\"friend.status\",\"friend\":" + FriendJson(kFriendB, "Zed", true, "online", "base", true, false) + "}");
  CHECK(!rig.service->InviteToParty(kFriendB));
  CHECK(reasons().back() == "not_in_game" && reasons().size() == 2);

  rig.Feed("{\"ev\":\"friend.status\",\"friend\":" + FriendJson(kFriendB, "Zed", true) + "}");
  for (const char* code : {"content_missing", "content_mismatch", "getting_busy_mismatch", "content_unknown"}) {
    CHECK(rig.service->InviteToParty(kFriendB));
    rig.Reply("invite.send", {}, code);
    CHECK(reasons().back() == code && rig.service->InviteFailureReason(kFriendB) == code);
    CHECK(rig.service->InviteStatus(kFriendB) == InviteDelivery::kFailed);
  }
  CHECK(reasons().size() == 6);

  CHECK(rig.service->party().has_value() && rig.service->CanInvite());
  CHECK(rig.service->InviteToParty(kFriendB));
  rig.Reply("invite.send", "\"invite\":\"i2\"");
  CHECK(rig.service->InviteStatus(kFriendB) == InviteDelivery::kSent);
  CHECK(rig.service->InviteFailureReason(kFriendB).empty() && reasons().size() == 6);

  CHECK(rig.service->InviteToParty(kFriendB));
  rig.Reply("invite.send", {}, "already_invited");
  CHECK(rig.service->InviteStatus(kFriendB) == InviteDelivery::kSent && reasons().size() == 6);
}

void TestGameClosedEndsASentInviteWithAnExplanation() {
  Rig rig;
  InPartyAsHost(rig);
  CHECK(rig.service->InviteToParty(kFriendB));
  rig.Reply("invite.send", "\"invite\":\"i9\"");
  rig.Feed("{\"ev\":\"invite.ended\",\"invite\":\"i9\",\"reason\":\"game_closed\"}");
  CHECK(rig.service->snapshot().notice == "Your friend left the game before answering your invite.");
}

std::string SignInWithGamePresence(Rig& rig, bool announced) {
  rig.Enable();
  rig.Tick();
  rig.Event(ChannelEvent::Kind::kOpen);
  rig.Reply("hello", "\"player\":\"" + rig.me + "\",\"name\":\"Saulo\",\"friend_code\":\"" + rig.me + "\"," +
                         "\"capabilities\":{\"protocol_version\":1,\"worker_build\":\"test-worker-2\"" +
                         (announced ? ",\"game_presence\":true" : "") + ",\"content_mask\":15,\"max_party\":2}");
  return rig.me;
}

void TestGamePresenceFollowsTheGameAndResetsWithTheConnection() {
  Rig rig;
  SignInWithGamePresence(rig, true);
  rig.Tick(0.1);
  CHECK(rig.Count("presence.game") == 0);  // the launcher is the default: nothing to say

  rig.service->SetGameOpen(true);
  rig.Tick(0.1);
  const std::string open = rig.LastRequest("presence.game");
  CHECK(Contains(open, "\"open\":true"));
  rig.Tick(0.1);
  CHECK(rig.Count("presence.game") == 1);  // not repeated while the answer is awaited
  rig.Reply("presence.game", "\"open\":true");
  rig.Tick(0.1);
  CHECK(rig.Count("presence.game") == 1);

  rig.Event(ChannelEvent::Kind::kClosed, "closed");
  for (int i = 0; i < 20 && rig.channels.size() < 2; ++i) rig.Tick(5);
  CHECK(rig.channels.size() == 2);
  rig.Event(ChannelEvent::Kind::kOpen);
  rig.Reply("hello", "\"player\":\"" + rig.me + "\",\"name\":\"Saulo\",\"friend_code\":\"" + rig.me + "\"," +
                         "\"capabilities\":{\"game_presence\":true,\"max_party\":2}");
  rig.Tick(0.1);
  CHECK(rig.Count("presence.game") == 1 && Contains(rig.LastRequest("presence.game"), "\"open\":true"));
  rig.Reply("presence.game", "\"open\":true");

  rig.service->SetGameOpen(false);
  rig.Tick(0.1);
  CHECK(Contains(rig.LastRequest("presence.game"), "\"open\":false"));
}

void TestABuildChangeGreetsAgainAndKeepsTheGamePresence() {
  Rig rig;
  SignInWithGamePresence(rig, true);
  rig.service->SetGameOpen(true);
  rig.Tick(0.1);
  rig.Reply("presence.game", "\"open\":true");
  const auto greet = [&rig](const char* guest, uint32_t content) {
    const size_t links = rig.channels.size();
    rig.service->SetCompatibility(guest, content);
    rig.Tick(0.1);
    CHECK(rig.channels.size() == links + 1);
    rig.Event(ChannelEvent::Kind::kOpen);
    CHECK(Contains(rig.LastRequest("hello"), std::string("\"guest\":\"") + guest + "\""));
    rig.Reply("hello", "\"player\":\"" + rig.me + "\",\"name\":\"Saulo\",\"friend_code\":\"" + rig.me + "\"," +
                           "\"capabilities\":{\"game_presence\":true,\"max_party\":2}");
    rig.Tick(0.1);
    CHECK(Contains(rig.LastRequest("presence.game"), "\"open\":true"));
    rig.Reply("presence.game", "\"open\":true");
  };
  greet(kGuestTu6, kContentFreeForAll);  // Title Update 6 installed after signing in
  greet(kGuestBase, 0);                  // and removed again
}

void TestGamePresenceIsOnlySentToAServiceThatHasIt() {
  Rig rig;
  SignInWithGamePresence(rig, false);
  rig.service->SetGameOpen(true);
  for (int i = 0; i < 5; ++i) rig.Tick(0.5);
  CHECK(rig.Count("presence.game") == 0);

  Rig retry;
  SignInWithGamePresence(retry, true);
  retry.service->SetGameOpen(true);
  retry.Tick(0.1);
  retry.Reply("presence.game", {}, "limit");
  retry.Tick(1.0);
  CHECK(retry.Count("presence.game") == 1);
  retry.Tick(kLobbyRetrySeconds + 1);
  CHECK(retry.Count("presence.game") == 2);
}

void TestSlotsAreStableAndShownForEveryMember() {
  Rig rig;
  InPartyAsHost(rig);
  rig.Feed(std::string("{\"ev\":\"party.update\",\"party\":") +
           PartyJson({MemberJson(1, rig.me.c_str(), "Saulo", "connected"), MemberJson(2, kFriendB, "Zed", "joined")}) +
           "}");
  const std::vector<PartySlotView> slots = DescribePartySlots(rig.service->snapshot());
  CHECK(slots.size() == 2);
  CHECK(slots[0].occupied && slots[0].host && slots[0].you && slots[0].name == "Saulo");
  CHECK(slots[1].occupied && !slots[1].host && !slots[1].you && slots[1].name == "Zed" && slots[1].status == "Joining");
  CHECK(PartyHeadline(rig.service->snapshot()) == "Party 2/2");
  CHECK(DescribePartySlots(Snapshot{}).size() == 2 && PartyHeadline(Snapshot{}).empty());
  const auto peers = rig.service->Peers();
  CHECK(peers.size() == 1 && peers[0].slot == 2);
}

// A chosen transport only says the pair can reach each other; the game is connected once its traffic arrives.
void TestAPairIsConnectedOnlyOnceTheGameHearsItsPeer() {
  Snapshot state;
  state.party = Party{};
  state.party->members.push_back(Member(1, kFriendA, "Ann"));
  state.party->members.push_back(Member(2, "BBBB-2222", "Me"));
  state.my_slot = 2;
  PeerView peer;
  peer.slot = 1;
  peer.transport = MatchTransport::kDirect;
  peer.rtt_ms = 12;
  state.peers.push_back(peer);
  Friend ann;
  ann.player = kFriendA;
  ann.name = "Ann";
  ann.online = true;
  CHECK(DescribePartySlots(state)[0].status == "Connecting" && DescribePartySlots(state)[0].ping_ms == 12);
  CHECK(DescribeFriend(state, ann).status == "In your party \xC2\xB7 Connecting \xC2\xB7 Direct \xC2\xB7 12 ms");
  state.peers[0].link = NetplayLink::kConnected;
  CHECK(DescribePartySlots(state)[0].status == "Connected");
  CHECK(DescribeFriend(state, ann).status == "In your party \xC2\xB7 Connected \xC2\xB7 Direct \xC2\xB7 12 ms");
}

void TestGameSessionAdvertisementUsesTheParty() {
  Rig rig;
  rig.SignInWithFriends();
  rig.service->HostPlayerMatch({}, 2);
  CHECK(Contains(rig.LastRequest("pm.host"), "\"slots\":2"));
  // The advertisement made the party when there was none; its answer carries the access.
  rig.Reply("pm.host", std::string("\"session\":\"") + kSession + "\"," + AccessBody(1, PartyJson({MemberJson(1, rig.me.c_str(), "Saulo")})));
  CHECK(rig.service->party() && rig.service->snapshot().player_match.session == kSession && rig.service->my_slot() == 1);
  rig.service->HostPlayerMatch({}, 9);  // never above the party size
  CHECK(Contains(rig.LastRequest("pm.host"), "\"slots\":2"));
  rig.service->HostPlayerMatch({}, 1);  // never below two
  CHECK(Contains(rig.LastRequest("pm.host"), "\"slots\":2"));

  rig.service->SetPlayerMatchSearch(true);
  rig.Tick(3.5);
  rig.Reply("pm.search", SearchAnswerFor(4));
  CHECK(rig.service->PlayerMatchResults().size() == 1 && rig.service->PlayerMatchResults()[0].slots == 4);
  CHECK(rig.service->JoinPlayerMatch(kSession));
  CHECK(Contains(rig.LastRequest("pm.join"), std::string("\"session\":\"") + kSession + "\""));
  CHECK(!rig.service->JoinPlayerMatch("ffffffffffffffff"));
}

void TestGuestJoinsAFriendsHostedSessionWithoutAParty() {
  Rig rig;
  rig.SignInWithFriends();
  CHECK(!rig.service->party().has_value());
  rig.service->SetPlayerMatchSearch(true);
  rig.Tick(3.5);
  rig.Reply("pm.search", "\"sessions\":[]");
  CHECK(rig.service->PlayerMatchResults().empty());
  rig.Tick(3.5);
  rig.Reply("pm.search", SearchAnswerFor(4));
  CHECK(rig.service->PlayerMatchResults().size() == 1);
  CHECK(rig.service->JoinPlayerMatch(kSession));
  rig.Reply("pm.join", std::string("\"session\":\"") + kSession + "\"," +
                           AccessBody(2, PartyJson({MemberJson(1, kFriendA, "SauloB", "connected"), MemberJson(2, rig.me.c_str(), "Saulo")})));
  CHECK(rig.service->party().has_value() && rig.service->my_slot() == 2 && rig.service->party()->members.size() == 2);
  CHECK(rig.service->Peers().size() == 1 && rig.service->Peers()[0].host);
}

void TestHostedSessionStaysAdvertisedUntilTheGameDeletesIt() {
  Rig rig;
  rig.SignInWithFriends();
  rig.service->HostPlayerMatch({}, 4);
  rig.Reply("pm.host", std::string("\"session\":\"") + kSession + "\"," + AccessBody(1, PartyJson({MemberJson(1, rig.me.c_str(), "Saulo")})));
  for (int i = 0; i < 40; ++i) rig.Tick(5);
  CHECK(rig.Count("pm.cancel") == 0 && rig.service->snapshot().player_match.hosting);
  CHECK(rig.service->snapshot().player_match.session == kSession && rig.service->party().has_value());

  // A guest searching now sees it; the host's party fills as the guest joins.
  const std::string one = MemberJson(1, rig.me.c_str(), "Saulo", "connected");
  rig.Feed("{\"ev\":\"party.update\",\"party\":" + PartyJson({one, MemberJson(2, kFriendA, "SauloB")}) + "}");
  CHECK(rig.service->party()->members.size() == 2 && rig.service->Peers().size() == 1);

  rig.service->CancelPlayerMatch();
  CHECK(rig.Count("pm.cancel") == 1 && !rig.service->snapshot().player_match.hosting);
  CHECK(rig.service->party().has_value());
}

std::vector<std::string> Batches(Rig& rig) {
  std::vector<std::string> out;
  for (const std::shared_ptr<ChannelState>& channel : rig.channels) {
    for (const std::string& sent : channel->sent) {
      if (Contains(sent, "\"op\":\"telemetry.batch\"")) out.push_back(sent);
    }
  }
  return out;
}

std::vector<int> EventNumbers(const std::string& batch) {
  std::vector<int> out;
  const std::regex pattern("\"e\":\"[a-z_]+\",\"n\":([0-9]+)");
  for (std::sregex_iterator it(batch.begin(), batch.end(), pattern), end; it != end; ++it) {
    out.push_back(std::stoi((*it)[1]));
  }
  return out;
}

void TestTelemetryIsBatchedAndNeverCarriesSecrets() {
  Rig rig;
  InPartyAsHost(rig);
  OpenRoom(rig);
  rig.service->InviteToParty("BBBB-2222");
  rig.Reply("invite.send", {}, "offline");
  rig.Tick(20);
  const std::vector<std::string> sent = Batches(rig);
  CHECK(sent.size() == 1);
  const std::string batch = sent.empty() ? std::string() : sent[0];
  CHECK(Contains(batch, "\"seq\":") && Contains(batch, std::string("\"diag\":\"") + kDiag + "\""));
  CHECK(Contains(batch, "\"slot\":1") && Contains(batch, "\"invite_failed\"") && Contains(batch, "\"reason\":\"offline\""));
  CHECK(!Contains(batch, "\"party_created\"") && !Contains(batch, "\"invite_sent\""));
  for (const std::string& secret : {std::string(kJoinToken), std::string(kToken), std::string(rig.me), std::string(kFriendA),
                                    std::string("BBBB-2222"), std::string("Saulo")}) {
    CHECK(!Contains(batch, secret));
  }
  rig.Tick(1);
  CHECK(Batches(rig).size() == 1);  // a batch per interval, not one request per event

  rig.Reply("telemetry.batch");
  rig.service->InviteToParty("BBBB-2222");
  rig.Reply("invite.send", {}, "not_friends");
  rig.Tick(20);
  CHECK(Batches(rig).size() == 2);

  // The service never waits for telemetry: a refusal changes nothing.
  rig.Reply("telemetry.batch", {}, "limit");
  CHECK(rig.service->party().has_value() && rig.service->SignedIn());
}

void TestEventsBeforeAnyPartyUseTheLobbyContext() {
  Rig rig;
  rig.SignInWithFriends();
  rig.Feed("{\"ev\":\"invite\",\"invite\":\"i1\",\"from\":{\"player\":\"ABCD-2345\",\"name\":\"SauloB\"},\"expires_ms\":120000}");
  rig.Tick(20);
  std::vector<std::string> sent = Batches(rig);
  CHECK(sent.size() == 1);
  const std::string lobby = sent.empty() ? std::string() : sent[0];
  CHECK(Contains(lobby, "\"invite_received\"") && Contains(lobby, "\"slot\":0") && Contains(lobby, "\"party\":0"));
  CHECK(!Contains(lobby, std::string("\"diag\":\"") + kDiag + "\""));
  CHECK(!Contains(lobby, "\"session\":") && !Contains(lobby, "\"peers\":"));
  rig.Reply("telemetry.batch");

  CHECK(rig.service->AcceptPartyInvite("i1"));
  rig.Reply("invite.accept", AccessBody(2, PartyJson({MemberJson(1, kFriendA, "SauloB", "connected"),
                                                      MemberJson(2, rig.me.c_str(), "Saulo")})));
  rig.Reply("telemetry.batch");
  rig.Tick(20);
  sent = Batches(rig);
  CHECK(sent.size() >= 2);
  const std::string party = sent.empty() ? std::string() : sent.back();
  CHECK(Contains(party, std::string("\"diag\":\"") + kDiag + "\"") && Contains(party, "\"slot\":2"));
  CHECK(Contains(party, "\"join_started\"") || Contains(party, "\"join_completed\""));
  for (const std::string& batch : sent) {
    CHECK(!Contains(batch, kFriendA) && !Contains(batch, rig.me) && !Contains(batch, kJoinToken));
  }

  rig.Reply("telemetry.batch");
  rig.Feed("{\"ev\":\"party.ended\",\"match\":\"" + std::string(kMatch) + "\",\"reason\":\"host_left\"}");
  const std::vector<std::string> after = Batches(rig);
  CHECK(after.size() > sent.size());
  CHECK(Contains(after.back(), "\"session_end\"") && Contains(after.back(), "\"reason\":\"host_left\""));
  rig.Reply("telemetry.batch");
  rig.Feed("{\"ev\":\"invite\",\"invite\":\"i2\",\"from\":{\"player\":\"ABCD-2345\",\"name\":\"SauloB\"}}");
  rig.Tick(20);
  const std::vector<std::string> last = Batches(rig);
  CHECK(Contains(last.back(), "\"slot\":0") && !Contains(last.back(), "\"session\":") &&
        !Contains(last.back(), std::string("\"diag\":\"") + kDiag + "\""));
}

void TestARetriedBatchKeepsItsEventNumbers() {
  Rig rig;
  rig.SignInWithFriends();
  rig.Feed("{\"ev\":\"invite\",\"invite\":\"i1\",\"from\":{\"player\":\"ABCD-2345\",\"name\":\"SauloB\"}}");
  rig.Tick(20);
  std::vector<std::string> sent = Batches(rig);
  CHECK(sent.size() == 1);
  const std::vector<int> first = EventNumbers(sent[0]);
  CHECK(first.size() == 1);

  rig.Reply("telemetry.batch", {}, "limit");
  rig.Tick(20);
  sent = Batches(rig);
  CHECK(sent.size() == 2 && EventNumbers(sent[1]) == first && sent[1] != sent[0]);
  rig.Reply("telemetry.batch");

  rig.Feed("{\"ev\":\"invite\",\"invite\":\"i2\",\"from\":{\"player\":\"ABCD-2345\",\"name\":\"SauloB\"}}");
  rig.Tick(20);
  sent = Batches(rig);
  CHECK(sent.size() == 3);
  const std::vector<int> second = EventNumbers(sent[2]);
  CHECK(second.size() == 1 && second[0] > first[0]);

  rig.Event(ChannelEvent::Kind::kClosed, "closed");
  for (int i = 0; i < 20 && rig.channels.size() < 2; ++i) rig.Tick(5);
  CHECK(rig.channels.size() == 2);
  rig.Event(ChannelEvent::Kind::kOpen);
  rig.Reply("hello", "\"player\":\"" + rig.me + "\",\"name\":\"Saulo\",\"friend_code\":\"" + rig.me + "\"");
  rig.Tick(20);
  sent = Batches(rig);
  CHECK(sent.size() == 4);
  const std::vector<int> resent = sent.size() == 4 ? EventNumbers(sent[3]) : std::vector<int>();
  CHECK(resent.size() == 2 && resent[0] == second[0] && resent[1] > second[0]);  // the reconnect adds its own event
  rig.Reply("telemetry.batch");

  rig.Feed("{\"ev\":\"invite\",\"invite\":\"i3\",\"from\":{\"player\":\"ABCD-2345\",\"name\":\"SauloB\"}}");
  rig.Tick(20);
  rig.Tick(25);  // never answered: it is sent again
  sent = Batches(rig);
  CHECK(sent.size() == 6 && EventNumbers(sent[4]) == EventNumbers(sent[5]) && !EventNumbers(sent[4]).empty());
  rig.Reply("telemetry.batch", {}, "limit");  // refused after the retry: the events are dropped for good
  rig.Tick(20);
  sent = Batches(rig);
  CHECK(sent.size() == 7 && EventNumbers(sent[6]).empty() && Contains(sent[6], "\"dropped\":1"));
}

void TestConnectionTestSendsOneBeaconWithoutSecrets() {
  Rig rig;
  rig.SignIn();
  rig.test_result.worker_status = "ok";
  rig.test_result.ws_status = "ok";
  rig.test_result.stun_status = "failed";
  rig.test_result.router_kind = "none";
  rig.test_result.worker_reachable = true;
  rig.test_result.latency_ms = 42;
  rig.test_result.service_protocol = 1;
  rig.test_result.failure = "stun_failed";
  rig.service->TestConnection();
  rig.Tick();
  CHECK(rig.beacons.size() == 1);
  const std::string path = rig.beacons.empty() ? std::string() : rig.beacons[0];
  CHECK(path.rfind("/telemetry/test?diag=", 0) == 0);
  for (const char* part : {"&plat=Windows", "&proto=1", "&sproto=1", "&worker=ok", "&ws=ok", "&ms=42", "&stun=failed", "&usable=0",
                           "&fail=stun_failed", "&router=none", "&direct=0", "&relay=0"}) {
    CHECK(Contains(path, part));
  }
  for (const std::string& secret : {std::string(kToken), std::string(rig.me), std::string(kFriendA), std::string("Saulo"),
                                    std::string("example.test"), std::string("127.0.0.1")}) {
    CHECK(!Contains(path, secret));
  }
  CHECK(path.find(' ') == std::string::npos && path.find('/', 16) == std::string::npos);

  rig.beacon_throws = true;
  rig.test_result.failure.clear();
  rig.test_result.overall_usable = true;
  rig.service->TestConnection();
  rig.Tick();
  CHECK(rig.beacons.size() == 2 && !Contains(rig.beacons[1], "&fail=") && Contains(rig.beacons[1], "&usable=1"));
  CHECK(rig.service->snapshot().test.has_value() && !rig.service->snapshot().testing);
}

void TestConnectionTestBeaconNeedsNoSessionOrConnection() {
  Rig rig;
  rig.Enable();
  rig.test_result.worker_status = "unreachable";
  rig.test_result.ws_status = "skipped";
  rig.test_result.failure = "worker_unreachable";
  rig.service->TestConnection();
  rig.Tick();
  CHECK(rig.beacons.size() == 1 && Contains(rig.beacons[0], "&worker=unreachable") && Contains(rig.beacons[0], "&ws=skipped"));
  CHECK(Contains(rig.beacons[0], "&fail=worker_unreachable") && Batches(rig).empty());
}

void TestEveryReportedReasonIsAKnownCode() {
  Rig rig;
  InPartyAsHost(rig);
  OpenRoom(rig);
  rig.service->InviteToParty("BBBB-2222");
  rig.Reply("invite.send", {}, "version_mismatch");
  rig.service->LeaveParty();
  rig.Tick(20);
  std::string all;
  for (const std::string& batch : Batches(rig)) all += batch;
  CHECK(Contains(all, "\"session_end\"") && Contains(all, "\"reason\":\"left\""));
  size_t found = 0;
  const std::regex reasons("\"reason\":\"([a-z_]+)\"");
  for (std::sregex_iterator it(all.begin(), all.end(), reasons), end; it != end; ++it) {
    const std::string code = (*it)[1];
    ++found;
    CHECK(code != "other" && !ReasonCategory(code).empty());
  }
  CHECK(found >= 2);

  const char* endings[] = {"host_left", "kicked", "expired", "closed"};
  for (const char* ending : endings) {
    Rig other;
    InPartyAsHost(other);
    other.Feed(std::string("{\"ev\":\"party.ended\",\"match\":\"") + kMatch + "\",\"reason\":\"" + ending + "\"}");
    other.Tick(20);
    std::string text;
    for (const std::string& batch : Batches(other)) text += batch;
    CHECK(Contains(text, std::string("\"reason\":\"") + ending + "\""));
  }
  for (const char* refusal : {"unauthorized", "not_found", "party_full"}) {
    CHECK(!ReasonCategory(refusal).empty());
  }
}

void TestLobbyIsReadOnlyWhileItsPageIsShown() {
  Rig rig;
  rig.SignInLobby("Saulo", true);
  CHECK(rig.service->snapshot().lobby.supported);
  rig.Tick(30.0);
  rig.Reply("lobby.publish", "\"visible\":true");
  rig.Tick(0.1);
  CHECK(rig.Count("lobby.list") == 0);

  rig.service->NoteLobbyViewed();
  rig.Tick(0.1);
  CHECK(rig.Count("lobby.list") == 1);
  CHECK(rig.service->snapshot().lobby.refreshing);
  rig.Reply("lobby.list", "\"players\":[" + LobbyJson(kFriendA, "SauloB") + "],\"rev\":7,\"visible\":true");
  const Snapshot after = rig.service->snapshot();
  CHECK(after.lobby.fetched && !after.lobby.failed && !after.lobby.refreshing);
  CHECK(after.lobby.players.size() == 1 && after.lobby.players[0].name == "SauloB");
  CHECK(after.lobby.players[0].compatible && after.lobby.players[0].state == FriendState::kOnline);
  CHECK(after.lobby.updated_seconds_ago >= 0.0);

  // The 5-minute automatic read, the 5-second manual gap, and the revision answer.
  rig.Tick(299.0);
  rig.service->NoteLobbyViewed();
  rig.Tick(0.1);
  CHECK(rig.Count("lobby.list") == 1);
  rig.Tick(2.0);
  rig.service->NoteLobbyViewed();
  rig.Tick(0.1);
  CHECK(rig.Count("lobby.list") == 2);
  rig.Reply("lobby.list", "\"unchanged\":true,\"rev\":7,\"visible\":true");
  CHECK(rig.service->snapshot().lobby.players.size() == 1);
  CHECK(rig.service->snapshot().lobby.updated_seconds_ago < 1.0);

  rig.Tick(1.0);
  rig.service->RefreshLobby();
  rig.Tick(0.1);
  CHECK(rig.Count("lobby.list") == 2);
  rig.Tick(5.0);
  rig.service->RefreshLobby();
  rig.Tick(0.1);
  CHECK(rig.Count("lobby.list") == 3);
  rig.Reply("lobby.list", "\"players\":[],\"rev\":8,\"visible\":true");
  CHECK(rig.service->snapshot().lobby.players.empty());
}

void TestLobbyPublishFollowsTheSettingAndResetsWithTheConnection() {
  Rig rig;
  rig.SignInLobby();
  rig.service->NoteLobbyViewed();
  rig.Tick(0.1);
  CHECK(rig.Count("lobby.publish") == 0);
  CHECK(rig.Count("lobby.list") == 0);

  rig.EnableLobby("Saulo", true);
  rig.Tick(0.1);
  const std::string publish = rig.LastRequest("lobby.publish");
  CHECK(Contains(publish, "\"visible\":true"));
  rig.Feed("{\"re\":" + std::to_string(SeqOf(publish)) + ",\"code\":\"ok\",\"visible\":true}");
  CHECK(rig.service->snapshot().lobby.visible);
  rig.Tick(0.1);
  rig.Reply("lobby.list", "\"players\":[],\"rev\":4,\"visible\":true");
  CHECK(rig.service->snapshot().lobby.players.empty());

  rig.EnableLobby("Saulo", false);
  rig.Tick(0.1);
  const std::string hide = rig.LastRequest("lobby.publish");
  CHECK(Contains(hide, "\"visible\":false"));
  rig.Reply("lobby.publish", "\"visible\":false");
  rig.Tick(0.1);
  CHECK(rig.Count("lobby.list") == 1);

  rig.Event(ChannelEvent::Kind::kClosed, "closed");
  const Snapshot lost = rig.service->snapshot();
  CHECK(!lost.lobby.visible && !lost.lobby.fetched && lost.lobby.players.empty());
}

void TestLobbyPlayerRowsDriveTheFriendActions() {
  Rig rig;
  rig.JoinLobby();
  rig.service->NoteLobbyViewed();
  rig.Tick(0.1);
  rig.Reply("lobby.list", "\"players\":[" + LobbyJson(kFriendA, "SauloB", "online", false) + "," +
                              LobbyJson(kFriendB, "Zed") + "],\"rev\":9,\"visible\":true");
  const Snapshot state = rig.service->snapshot();
  const LobbyRowView a = DescribeLobbyPlayer(state, state.lobby.players[0]);
  const LobbyRowView b = DescribeLobbyPlayer(state, state.lobby.players[1]);
  CHECK(a.incompatible && !a.can_add && a.relation == LobbyRelation::kNone);
  CHECK(!b.incompatible && b.can_add);
  CHECK(a.status.empty());
  CHECK(LobbyMessage(state.lobby).empty());

  // A request from a Lobby row is Pending at once, before the next list read.
  CHECK(rig.service->AddFriend(kFriendB) == FriendRequestResult::kSent);
  const Snapshot pending = rig.service->snapshot();
  const LobbyRowView pending_row = DescribeLobbyPlayer(pending, pending.lobby.players[1]);
  CHECK(pending_row.relation == LobbyRelation::kOutgoing);

  // A refused request takes the optimistic Pending back.
  rig.Reply("friends.add", {}, "not_found");
  const Snapshot refused = rig.service->snapshot();
  const LobbyRowView refused_row = DescribeLobbyPlayer(refused, refused.lobby.players[1]);
  CHECK(refused_row.relation == LobbyRelation::kNone && refused_row.can_add);
}

void TestLobbyFriendRequestFeedbackIsStatusOnly() {
  Rig rig;
  rig.JoinLobby();
  rig.service->NoteLobbyViewed();
  rig.Tick(0.1);
  rig.Reply("lobby.list", "\"players\":[" + LobbyJson(kFriendB, "Zed") + "],\"rev\":9,\"visible\":true");
  rig.service->TakeNotices();

  CHECK(rig.service->AddFriend(kFriendB) == FriendRequestResult::kSent);
  rig.Reply("friends.add", "\"player\":\"" + std::string(kFriendB) + "\",\"name\":\"Zed\",\"state\":\"pending\"");
  const Snapshot after = rig.service->snapshot();
  CHECK(after.notice.empty());
  CHECK(after.lobby.players.size() == 1);
  CHECK(DescribeLobbyPlayer(after, after.lobby.players[0]).relation == LobbyRelation::kOutgoing);
  const std::vector<std::string> feedback = rig.service->TakeNotices();
  CHECK(std::count(feedback.begin(), feedback.end(), "Friend request sent.") == 1);

  // A refused request is still an inline Lobby problem.
  CHECK(rig.service->AddFriend("NPQR-7892") == FriendRequestResult::kSent);
  rig.Reply("friends.add", {}, "not_found");
  const Snapshot error = rig.service->snapshot();
  CHECK(Contains(error.notice, "No player has that friend code"));
  CHECK(HasNotice(rig.service->TakeNotices(), "No player has that friend code."));
}

void TestOnlineOffCreatesNoPartyOrRoom() {
  Rig rig;
  CHECK(!rig.service->CreateParty() && !rig.service->InviteToParty("BBBB-2222") && !rig.service->AcceptPartyInvite("i"));
  rig.service->LeaveParty();
  rig.service->KickFromParty("BBBB-2222");
  CHECK(rig.channels.empty() && !rig.service->party() && rig.service->Peers().empty() && rig.service->Assignments().empty());
}

void TestHelloCarriesContentAndHostCarriesSessionOptions() {
  Rig rig;
  rig.Enable();
  rig.service->SetCompatibility(kGuestBase, kContentFreeForAll);
  rig.Tick();
  rig.Event(ChannelEvent::Kind::kOpen);
  CHECK(Contains(rig.LastRequest("hello"), "\"content\":1"));
  rig.Reply("hello", "\"player\":\"" + rig.me + "\",\"name\":\"Saulo\",\"friend_code\":\"" + rig.me + "\"");
  SessionOptions options;
  options.privacy = kPrivacyPublic;
  options.mode = "street_race";
  options.required = 0x30;
  rig.service->HostPlayerMatch({}, 2, options);
  const std::string host = rig.LastRequest("pm.host");
  CHECK(Contains(host, "\"privacy\":\"public\"") && Contains(host, "\"mode\":\"street_race\"") &&
        Contains(host, "\"requires\":1") && Contains(host, "\"slots\":2"));
  rig.service->CancelPlayerMatch();
  rig.service->HostPlayerMatch({});
  CHECK(Contains(rig.LastRequest("pm.host"), "\"privacy\":\"friends\"") &&
        Contains(rig.LastRequest("pm.host"), "\"mode\":\"campaign\"") && Contains(rig.LastRequest("pm.host"), "\"requires\":1"));
  rig.service->CancelPlayerMatch();
  rig.service->HostPlayerMatch({}, 2, SessionOptions{kPrivacyFriends, "campaign", kContentFourPlay});
  CHECK(Contains(rig.LastRequest("pm.host"), "\"requires\":1"));
}

void TestChangedContentGreetsAgainOutsideALobby() {
  Rig rig;
  rig.SignIn();
  const size_t links = rig.channels.size();
  rig.service->SetCompatibility(kGuestBase, 0);
  rig.Tick();
  CHECK(rig.channels.size() == links);
  rig.service->SetCompatibility(kGuestTu6, kContentFreeForAll | kContentKeysToTheCity);
  rig.Tick();
  CHECK(rig.channels.size() == links + 1);
  rig.Event(ChannelEvent::Kind::kOpen);
  const std::string hello = rig.LastRequest("hello");
  CHECK(Contains(hello, "\"content\":9") && Contains(hello, "\"guest\":\"tu6\""));

  Rig party;
  InPartyAsHost(party);
  const std::shared_ptr<ChannelState> link = party.channels.front();
  party.service->SetCompatibility(kGuestBase, kContentFourPlay);
  party.Tick();
  CHECK(!link->closed);
  party.service->LeaveParty();
  party.Tick();
  CHECK(link->closed);
}

std::string SessionRow(const char* session, bool joinable, const char* content = "") {
  return std::string("{\"session\":\"") + session + "\",\"name\":\"Zed\",\"mode\":\"campaign\",\"privacy\":\"public\"," +
         "\"players\":1,\"capacity\":2,\"guest\":\"base\",\"build\":1,\"requires\":0,\"content\":\"" +
         content + "\",\"joinable\":" + (joinable ? "true" : "false") +
         ",\"friend\":false,\"age_ms\":1200,\"transport\":\"\"}";
}

void TestPublicSessionsAreReadWhileTheLobbyIsShownAndJoinedFromIt() {
  Rig rig;
  rig.SignInLobby();
  rig.Tick(1);
  CHECK(rig.Count("lobby.sessions") == 0);  // not while the page is hidden
  rig.service->NoteLobbyViewed();
  rig.Tick(0.1);
  CHECK(rig.Count("lobby.sessions") == 1);
  rig.Tick(1);
  CHECK(rig.Count("lobby.sessions") == 1);  // one read at a time
  rig.Reply("lobby.sessions", "\"sessions\":[" + SessionRow("1111222233334444", true) + "," +
                                  SessionRow("5555666677778888", false, "content_missing") + "]");
  Snapshot shown = rig.service->snapshot();
  CHECK(shown.lobby.sessions_supported && shown.lobby.sessions_fetched && shown.lobby.sessions.size() == 2);
  CHECK(shown.lobby.sessions[0].joinable && shown.lobby.sessions[0].capacity == 2 && shown.lobby.sessions[0].age_ms == 1200);
  CHECK(!shown.lobby.sessions[1].joinable && shown.lobby.sessions[1].content == "content_missing");
  CHECK(!rig.service->JoinLobbySession("5555666677778888"));  // not joinable
  CHECK(!rig.service->JoinLobbySession("9999999999999999"));  // not listed
  CHECK(rig.service->JoinLobbySession("1111222233334444"));
  CHECK(Contains(rig.LastRequest("pm.join"), "\"session\":\"1111222233334444\""));
  CHECK(!rig.service->JoinLobbySession("1111222233334444"));  // one join at a time
  CHECK(rig.delivered.empty());
  rig.Reply("pm.join", AccessBody(2, PartyJson({MemberJson(1, kFriendA, "Zed", "connected"), MemberJson(2, rig.me.c_str(), "Saulo")})));
  CHECK(rig.delivered.empty());
  ReadHostAd(rig, "1111222233334444");
  CHECK(rig.delivered.size() == 1 && rig.delivered[0].session == "1111222233334444" && rig.delivered[0].host.empty() &&
        rig.delivered[0].host_name == "Zed");
  // The game then joins the session the invite named, as for a friend's invite.
  CHECK(rig.service->JoinPlayerMatch("1111222233334444"));
}

void TestARefusedLobbyJoinIsExplainedAndRereadsTheList() {
  Rig rig;
  rig.SignInLobby();
  rig.service->NoteLobbyViewed();
  rig.Tick(0.1);
  rig.Reply("lobby.sessions", "\"sessions\":[" + SessionRow("1111222233334444", true) + "]");
  CHECK(rig.service->JoinLobbySession("1111222233334444"));
  rig.Reply("pm.join", {}, "content_missing");
  CHECK(rig.service->snapshot().notice == "That session needs downloadable content you do not have.");
  CHECK(rig.delivered.empty() && !rig.service->party() && !rig.service->AcceptedInviteInfo());
  rig.service->NoteLobbyViewed();
  rig.Tick(0.1);
  CHECK(rig.Count("lobby.sessions") == 2);
  // A malformed answer is a failed read, not an empty list.
  rig.Reply("lobby.sessions", "\"sessions\":[{\"session\":\"x\"}]");
  CHECK(rig.service->snapshot().lobby.sessions_failed);
  CHECK(rig.service->snapshot().lobby.sessions.size() == 1);
}

std::string AdWithContent(const std::string& requires_field) {
  return std::string("\"sessions\":[{\"session\":\"") + kSession + "\",\"player\":\"" + kFriendA +
         "\",\"name\":\"SauloB\",\"guest\":\"base\",\"build\":1,\"slots\":2,\"rules\":{},\"qos\":\"4352414b\"" +
         requires_field + "}]";
}

void TestJoinComparesTheHostsContentBeforeAnythingIsSent() {
  constexpr uint32_t kFfa = kContentFreeForAll | kContentKeysToTheCity;
  struct Case {
    uint32_t local;
    const char* requires_field;
    const char* refusal;  // empty: the join is sent
  };
  const Case cases[] = {
      {0, ",\"requires\":0", ""},
      {kFfa, ",\"requires\":9", ""},
      {kFfa | kContentGettingBusy, ",\"requires\":13", ""},
      {0, ",\"requires\":9", "content_missing"},
      {0, ",\"requires\":2", "content_missing"},
      {kContentFourPlay, ",\"requires\":9", "content_missing"},
      {kFfa, ",\"requires\":0", "content_mismatch"},
      {kContentFourPlay, ",\"requires\":0", "content_mismatch"},
      {kFfa | kContentFourPlay, ",\"requires\":9", "content_mismatch"},
      {kFfa | kContentGettingBusy, ",\"requires\":9", "getting_busy_mismatch"},
      {kFfa, ",\"requires\":13", "getting_busy_mismatch"},
      {0, "", "content_unknown"},
      {kFfa, "", "content_unknown"},
      {kContentUnverified, ",\"requires\":0", "content_unverified"},
      {kContentUnverified | kFfa, ",\"requires\":9", "content_unverified"},
  };
  for (const Case& test : cases) {
    Rig rig;
    rig.service->SetCompatibility(kGuestBase, test.local);
    rig.SignInWithFriends();
    rig.service->SetPlayerMatchSearch(true);
    rig.Tick(3.5);
    rig.Reply("pm.search", AdWithContent(test.requires_field));
    CHECK(rig.service->PlayerMatchResults().size() == 1);
    const std::string refusal = test.refusal;
    CHECK(rig.service->JoinPlayerMatch(kSession) == refusal.empty());
    CHECK(rig.Count("pm.join") == (refusal.empty() ? 1 : 0));
    if (refusal.empty()) continue;
    CHECK(!rig.service->JoinAnswer().pending && rig.service->JoinAnswer().refused == refusal);
    CHECK(rig.service->snapshot().notice == DescribeJoinError(refusal));
    CHECK(rig.CountLogs("player_match join refused code=" + refusal) == 1);
  }
}

void TestHostsAdvertiseTheirOwnContentAndUnverifiedContentNeverHostsOrInvites() {
  Rig rig;
  rig.service->SetCompatibility(kGuestBase, kContentFreeForAll | kContentKeysToTheCity | kContentGettingBusy);
  rig.SignInWithFriends();
  SessionOptions options;
  options.required = 0;
  rig.service->HostPlayerMatch({}, 2, options);
  CHECK(Contains(rig.LastRequest("pm.host"), "\"requires\":13"));

  Rig unverified;
  unverified.service->SetCompatibility(kGuestBase, kContentUnverified | kContentFourPlay);
  unverified.SignInWithFriends();
  CHECK(unverified.service->ContentUnverified());
  unverified.service->HostPlayerMatch({}, 2, {});
  CHECK(unverified.Count("pm.host") == 0);
  CHECK(unverified.service->snapshot().notice == DescribeServiceError("content_unverified"));
  CHECK(unverified.CountLogs("player_match host refused code=content_unverified") == 1);
  CHECK(Contains(unverified.LastRequest("hello"), "\"content\":2"));
  unverified.service->CreateParty();
  unverified.Reply("party.create", AccessBody(1, PartyJson({MemberJson(1, unverified.me.c_str(), "Saulo")})));
  CHECK(!unverified.service->InviteToParty(kFriendA));
  CHECK(unverified.service->InviteFailureReason(kFriendA) == "content_unverified" && unverified.Count("invite.send") == 0);

  Rig invited;
  invited.service->SetCompatibility(kGuestBase, kContentUnverified);
  invited.SignInWithFriends();
  invited.Feed(InviteWithSession("i1", kSession));
  CHECK(!invited.service->AcceptPartyInvite("i1") && invited.Count("invite.accept") == 0);
  CHECK(invited.service->snapshot().notice == DescribeServiceError("content_unverified"));
}

void TestAnAcceptedInviteIsJoinedOnlyWithTheContentItAdvertised() {
  Rig matching;
  matching.service->SetCompatibility(kGuestBase, kContentFreeForAll | kContentKeysToTheCity);
  matching.SignInWithFriends();
  matching.Feed(InviteWithSession("i1", kSession));
  CHECK(matching.service->AcceptPartyInvite("i1"));
  matching.Reply("invite.accept", AccessBody(2, PartyJson({MemberJson(1, kFriendA, "SauloB", "connected"), MemberJson(2, matching.me.c_str(), "Saulo")})));
  matching.Reply("pm.search", AdWithContent(",\"requires\":9"));
  CHECK(matching.service->AcceptedInviteInfo() && matching.service->AcceptedInviteInfo()->content_stated &&
        matching.service->AcceptedInviteInfo()->required == 9);
  CHECK(matching.service->JoinPlayerMatch(kSession));

  Rig lacking;
  lacking.SignInWithFriends();
  lacking.Feed(InviteWithSession("i1", kSession));
  CHECK(lacking.service->AcceptPartyInvite("i1"));
  lacking.Reply("invite.accept", AccessBody(2, PartyJson({MemberJson(1, kFriendA, "SauloB", "connected"), MemberJson(2, lacking.me.c_str(), "Saulo")})));
  lacking.Reply("pm.search", AdWithContent(",\"requires\":9"));
  CHECK(!lacking.service->JoinPlayerMatch(kSession));
  CHECK(lacking.service->JoinAnswer().refused == "content_missing" && lacking.Count("pm.join") == 0);
  CHECK(!lacking.service->AcceptedInviteInfo());
}

void TestRefusalsReachTheGameThroughTheRefusedCallback() {
  Rig rig;
  rig.service->SetCompatibility(kGuestBase, 0);
  rig.SignInWithFriends();
  rig.service->SetPlayerMatchSearch(true);
  rig.Tick(3.5);
  rig.Reply("pm.search", AdWithContent(",\"requires\":9"));
  CHECK(!rig.service->JoinPlayerMatch(kSession));
  CHECK(rig.refused == std::vector<std::string>({"content_missing"}));
  CHECK(rig.service->PlayerMatchResults().size() == 1);
  rig.service->RefuseJoin(kSession, "content_mismatch");
  CHECK(rig.refused.back() == "content_mismatch");
  CHECK(rig.service->JoinAnswer().refused == "content_mismatch");
}

}  // namespace

int main() {
  std::printf("online service tests\n");
  TestOnlineOffHasNoNetworkBehaviour();
  TestSignInSendsPresenceDetailsAndNeverTheTokenInLogs();
  TestFriendsAndPresenceAreShown();
  TestAddFriendValidatesBeforeSending();
  TestFriendRequestReachesTheServiceAndIsLogged();
  TestPendingAndReverseRequests();
  TestDisplayNameIsPreferredForFriendsAndRequests();
  TestLobbyHandleRelationAndActions();
  TestFriendRequestNeedsAConnection();
  TestCopiedFriendCodeCanBePastedByAnotherInstance();
  TestFriendRequestsAreAnswered();
  TestLobbyRequestsAreAnsweredByTheirId();
  TestLobbyRefreshIsOneReadAtATimeAndRetriesAfterAFailure();
  TestLobbyCountFollowsTheDisplayedCompatibleRows();
  TestLobbyRowsOfEveryRelationShowOnlySafeText();
  TestOldAndNewWorkerRequestShapesBothWork();
  TestUnreachableServiceRetriesWithoutLosingState();
  TestFatalSignInErrorsDoNotRetryAtOnce();
  TestMalformedServerMessagesAreIgnored();
  TestEveryConnectionReportCountsAsFinished();
  TestConnectionTestRunsOnlyWhenEnabled();
  TestTemporaryIdentityGetsASuffix();
  TestPartyIsCreatedByTheHostAndOpensItsRoom();
  TestInvitesAreSentForTheSameParty();
  TestInviteErrorsAreExplainedAndReported();
  TestInviteIsAcceptedAndJoinsTheHiddenMatch();
  TestAcceptedInviteIsDeliveredOnceItsPartyIsJoinedAndJoinsOnce();
  TestAcceptedInviteWithoutTheHostsAdvertisementLeavesItsParty();
  TestAcceptedInviteInfoIsTakenOnce();
  TestLauncherOnlyFriendIsOnlineButNotOffered();
  TestInviteToAFriendWhoseGameIsNotOpenIsRefusedHere();
  TestRefusedInviteKeepsTheServicesReason();
  TestARefusedInviteIsPresentedOnceAndLeavesTheSessionUsable();
  TestGameClosedEndsASentInviteWithAnExplanation();
  TestGamePresenceFollowsTheGameAndResetsWithTheConnection();
  TestABuildChangeGreetsAgainAndKeepsTheGamePresence();
  TestGamePresenceIsOnlySentToAServiceThatHasIt();
  TestTakenInviteStillExpires();
  TestInvitedGuestsOwnSessionStaysLocal();
  TestInviteWithoutAHostedSessionOnlyJoinsTheParty();
  TestRejectedInviteAcceptAndRejectedJoinEndOnlyThatInvite();
  TestEndedOrReplacedInviteFailsItsGeneration();
  TestInviteRefusalsAndEndings();
  TestInviteEndingsAreExplainedToTheirAudience();
  TestAcceptingWhileInAPartyIsExplained();
  TestTheGameLeavingItsSessionLeavesTheParty();
  TestAnAcceptedInviteSurvivesTheGamesOwnTeardown();
  TestAnAcceptedInviteOutlivesALinkLossButNotTheJoinDeadline();
  TestAJoinAnsweredAfterTheGameLeftIsUndone();
  TestAHostAnsweredAfterTheGameCancelledIsUndone();
  TestCancellingAnInvitedJoinLeavesTheHostsParty();
  TestASecondAcceptWaitsForTheFirst();
  TestAnInviteCarriesItsSessionsSlots();
  TestAnInviteWaitsForTheAdvertisement();
  TestInviteDeliveryIsReported();
  TestAdvertisementCarriesTheSessionValues();
  TestKnownPlayersNamesEachPlayerOnce();
  TestSearchEndsOnceTheGameStopsAsking();
  TestAPartyLeftBehindOnTheServiceIsLeftAfterSigningIn();
  TestAHostWhosePartyWasLostMovesToTheNewOne();
  TestARoomRefusalIsNotHeldAgainstTheNextParty();
  TestOnlyTheHelloAnswerIsTakenForTheHello();
  TestAnIdentityThatIsNotReadyNeverHoldsUpTheFrame();
  TestAnIdentityHeldByAnotherProcessIsWaitedForNotSubstituted();
  TestAnAcceptedInviteIsAnnouncedOutsideTheServiceLock();
  TestALimitedSignInBacksOff();
  TestALiveDirectGameOutlivesTheService();
  TestAKickEndsEvenALiveDirectGame();
  TestLinkStatesReachANewRoomConnection();
  TestJoinAnswerTellsTheGame();
  TestJoinComparesTheHostsContentBeforeAnythingIsSent();
  TestHostsAdvertiseTheirOwnContentAndUnverifiedContentNeverHostsOrInvites();
  TestAnAcceptedInviteIsJoinedOnlyWithTheContentItAdvertised();
  TestRefusalsReachTheGameThroughTheRefusedCallback();
  TestARefusedAdvertisementIsRetriedSoon();
  TestARelayedPairFollowsTheRoomBack();
  TestARelayedPairThatNeverGetsItsRoomBackFails();
  TestConnectionTestNamesThePortTheGameHolds();
  TestRoomHelloThatRacesTheRosterIsRetried();
  TestPartyEndsWhenTheServiceSaysSo();
  TestLeavingAndTurningOnlineOffLeavesTheParty();
  TestRoomLossReconnectsWithItsGeneration();
  TestSlotsAreStableAndShownForEveryMember();
  TestAPairIsConnectedOnlyOnceTheGameHearsItsPeer();
  TestInGameInviteListFollowsThePartyPlaces();
  TestGameSessionAdvertisementUsesTheParty();
  TestGuestJoinsAFriendsHostedSessionWithoutAParty();
  TestHostedSessionStaysAdvertisedUntilTheGameDeletesIt();
  TestTelemetryIsBatchedAndNeverCarriesSecrets();
  TestEventsBeforeAnyPartyUseTheLobbyContext();
  TestARetriedBatchKeepsItsEventNumbers();
  TestConnectionTestSendsOneBeaconWithoutSecrets();
  TestConnectionTestBeaconNeedsNoSessionOrConnection();
  TestEveryReportedReasonIsAKnownCode();
  TestLobbyIsReadOnlyWhileItsPageIsShown();
  TestLobbyPublishFollowsTheSettingAndResetsWithTheConnection();
  TestLobbyPlayerRowsDriveTheFriendActions();
  TestLobbyFriendRequestFeedbackIsStatusOnly();
  TestOnlineOffCreatesNoPartyOrRoom();
  TestHelloCarriesContentAndHostCarriesSessionOptions();
  TestChangedContentGreetsAgainOutsideALobby();
  TestPublicSessionsAreReadWhileTheLobbyIsShownAndJoinedFromIt();
  TestARefusedLobbyJoinIsExplainedAndRereadsTheList();
  std::printf("%d checks, %d failures\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}

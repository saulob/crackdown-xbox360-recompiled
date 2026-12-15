#include "online_bridge.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <memory>
#include <optional>
#include <thread>

#include <rex/kernel/object/event_object.h>
#include <rex/kernel/object/object_table.h>
#include <rex/kernel/thread_registry.h>
#include <rex/kernel/title_runtime.h>
#include <rex/kernel/types/io.h>
#include <rex/memory/mapped_ptr.h>
#include <rex/module.h>

#include "guest_memory.h"
#include "coop_fps.h"
#include "netplay/relay_frame.h"
#include "netplay/udp_transport.h"
#include "online_log.h"
#include "online_runtime.h"
#include "player_match.h"
#include "system_link.h"

namespace crackdown {
namespace {

namespace np = netplay;

// Where a System Link host listens for players joining.
constexpr uint16_t kSystemLinkHostPort = 1002;

// Transport: one mux per party generation on the gameplay socket; each participant joins it once its path is chosen.
std::mutex g_lobby_mutex;
std::unique_ptr<np::LobbyMux> g_mux;
np::LobbyHold g_hold;
uint32_t g_generation = 0;
uint32_t g_tag = 0;

std::mutex g_book_mutex;
SyntheticAddressBook g_addresses;

std::mutex g_sockets_mutex;
std::unique_ptr<np::GuestSockets> g_sockets;
std::vector<int> g_routed_slots;

std::atomic<bool> g_session_open{false};
std::atomic<bool> g_session_host{false};
std::atomic<bool> g_stopped{false};
std::mutex g_pump_mutex;

class MuxLink final : public np::PeerLink {
 public:
  bool Send(int slot, const np::LobbyDatagram& datagram) override {
    std::lock_guard<std::mutex> lock(g_lobby_mutex);
    if (g_mux && g_mux->HasPeer(slot)) return g_mux->SendLobby(slot, datagram);
    return g_tag && g_hold.Hold(g_tag, slot, datagram);
  }
  bool Take(int& slot, np::LobbyDatagram& out) override {
    std::lock_guard<std::mutex> lock(g_lobby_mutex);
    return g_mux && g_mux->TakeLobby(slot, out);
  }
};
MuxLink g_link;

void UpdateMatchTransport() {
  const std::vector<online::ActivePeer> peers = Online().Peers();
  const std::vector<online::NetplayAssignment> assignments = Online().Assignments();
  std::lock_guard<std::mutex> lock(g_lobby_mutex);
  if (peers.empty()) {
    if (g_mux) {
      g_mux.reset();
      g_hold.Clear();
      g_tag = 0;
      CRACKDOWN_ONLINE_EVENT("[NETPLAY]", "transport end generation={}", g_generation);
    }
    return;
  }
  const uint32_t tag = SessionTag(peers.front().match);
  const uint32_t generation = assignments.empty() ? g_generation : assignments.front().generation;
  if (!g_mux || tag != g_tag || (!assignments.empty() && generation != g_generation)) {
    g_mux = std::make_unique<np::LobbyMux>(GameSocket());
    g_mux->SetMatch(tag);
    g_tag = tag;
    g_generation = generation;
    CRACKDOWN_ONLINE_EVENT("[NETPLAY]", "transport begin tag={:08X} generation={}", tag, generation);
  }
  for (const online::NetplayAssignment& assignment : assignments) {
    const std::optional<np::Endpoint> endpoint =
        np::LobbyPeerEndpoint(assignment.slot, assignment.relay, assignment.peer_ip, assignment.peer_port);
    if (!endpoint) {
      CRACKDOWN_ONLINE_LOG("[NETPLAY]", "bad peer address slot={}", assignment.slot);
      continue;
    }
    if (!g_mux->HasPeer(assignment.slot)) {
      g_mux->SetPeer(assignment.slot, *endpoint);
      const std::vector<np::LobbyDatagram> held = g_hold.Take(tag, assignment.slot);
      for (const np::LobbyDatagram& datagram : held) g_mux->SendLobby(assignment.slot, datagram);
      CRACKDOWN_ONLINE_LOG("[NETPLAY]", "peer routed slot={} transport={} held={}", assignment.slot,
                           assignment.relay ? "relay" : "direct", held.size());
    }
    Online().SetPeerLink(assignment.slot, g_mux->lobby_received_from(assignment.slot) ? online::NetplayLink::kConnected
                                                                                       : online::NetplayLink::kConnecting);
  }
  for (int slot = 1; slot <= np::kMaxSlot; ++slot) {
    if (!g_mux->HasPeer(slot)) continue;
    const bool assigned = std::any_of(assignments.begin(), assignments.end(),
                                      [slot](const online::NetplayAssignment& a) { return a.slot == slot; });
    if (!assigned) {
      g_mux->ClearPeer(slot);
      CRACKDOWN_ONLINE_LOG("[NETPLAY]", "peer unrouted slot={}", slot);
    }
  }
}

void ApplyEventLevels(const std::vector<np::EventLevel>& levels) {
  for (const np::EventLevel& level : levels) SetGuestEvent(level.event, level.signaled);
}

void CreateSocketsLocked() {
  if (!g_sockets) g_sockets = std::make_unique<np::GuestSockets>(uint32_t(OnlineNowSeconds() * 1000) | 1);
}

void EndSocketSession() {
  std::lock_guard<std::mutex> lock(g_sockets_mutex);
  if (g_sockets) {
    g_sockets->EndSession();
    ApplyEventLevels(g_sockets->EventLevels());
  }
  g_routed_slots.clear();
}

// Called with g_sockets_mutex held.
void PumpSocketsLocked(const std::vector<PeerRoute>& routes) {
  if (!g_sockets) return;
  std::vector<int> slots;
  for (const PeerRoute& route : routes) slots.push_back(route.slot);
  for (const int slot : g_routed_slots) {
    if (std::find(slots.begin(), slots.end(), slot) == slots.end()) {
      g_sockets->LosePeer(slot);
      CRACKDOWN_ONLINE_EVENT("[XNET]", "peer lost slot={}", slot);
    }
  }
  g_routed_slots = slots;
  g_sockets->Pump(OnlineNowSeconds(), NetRoutesOf(routes), Link());
  ApplyEventLevels(g_sockets->EventLevels());
}

// Completions that wait on the online service run here, never on a guest thread or the runtime's dispatch thread.
class CompletionWorker {
 public:
  struct Task {
    uint32_t overlapped = 0;
    std::chrono::steady_clock::time_point deadline;
    std::function<bool()> ready;
    std::function<OverlappedAnswer()> result;
  };

  void Add(Task task) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stopping_) return;
    tasks_.push_back(std::move(task));
    if (!thread_.joinable()) thread_ = std::thread([this] { Run(); });
    wake_.notify_one();
  }

  void Forget(uint32_t overlapped) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::erase_if(tasks_, [overlapped](const Task& task) { return task.overlapped == overlapped; });
  }

  void Stop() {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      stopping_ = true;
      tasks_.clear();
    }
    wake_.notify_one();
    if (thread_.joinable()) thread_.join();
  }

 private:
  void Run() {
    std::unique_lock<std::mutex> lock(mutex_);
    while (!stopping_) {
      if (tasks_.empty()) {
        wake_.wait(lock, [this] { return stopping_ || !tasks_.empty(); });
        continue;
      }
      const auto now = std::chrono::steady_clock::now();
      const auto due = std::find_if(tasks_.begin(), tasks_.end(),
                                    [now](const Task& task) { return task.ready() || now >= task.deadline; });
      if (due == tasks_.end()) {
        wake_.wait_for(lock, std::chrono::milliseconds(10));
        continue;
      }
      // Other threads change the list while it is unlocked, so no iterator survives a completion.
      Task done = std::move(*due);
      tasks_.erase(due);
      lock.unlock();
      const OverlappedAnswer answer = done.result();
      CompleteOverlapped(done.overlapped, answer.result, answer.extended, answer.length);
      lock.lock();
    }
  }

  std::mutex mutex_;
  std::condition_variable wake_;
  std::vector<Task> tasks_;
  bool stopping_ = false;
  std::thread thread_;
};
CompletionWorker g_completions;

}  // namespace

LiveProfile CurrentLive() {
  LiveProfile live;
  if (!OnlineRunning()) return live;
  const online::OnlineProfile profile = Online().Profile();
  live.available = profile.signed_in && !profile.friend_code.empty();
  if (!live.available) return live;
  live.xuid = VirtualXuid(profile.friend_code);
  live.name = profile.name;
  return live;
}

bool LiveNow() { return CurrentLive().available; }

std::vector<PeerRoute> ActiveRoutes() {
  if (SystemLinkOpen()) return SystemLinkRoutes();
  if (!OnlineRunning()) return {};
  const std::vector<online::ActivePeer> peers = Online().Peers();
  const int my_slot = Online().my_slot();
  const std::string code = my_slot ? Online().Profile().friend_code : std::string();
  std::lock_guard<std::mutex> lock(g_book_mutex);
  return RoutesFor(peers, my_slot, code.empty() ? 0 : VirtualXuid(code), g_addresses);
}

uint32_t ActiveSyntheticAddress(uint64_t xuid) {
  if (SystemLinkOpen()) return SystemLinkAddress(xuid);
  ActiveRoutes();
  std::lock_guard<std::mutex> lock(g_book_mutex);
  return g_addresses.AddressOf(xuid);
}

// The cap the other party member announces; 0 until its first probe or when only one side is known.
int PeerCoopFrameRate() {
  if (SystemLinkOpen()) return SystemLinkPartnerRate();
  if (!OnlineRunning()) return 0;
  const std::vector<online::ActivePeer> peers = Online().Peers();
  int rate = 0;
  for (const online::ActivePeer& peer : peers) {
    if (peer.frame_rate != coop::kCompatibilityRate && peer.frame_rate != coop::kSharedRate) continue;
    rate = rate ? std::min(rate, peer.frame_rate) : peer.frame_rate;
  }
  return rate;
}

bool CoopPeerPresent() {
  if (SystemLinkOpen()) return SystemLinkPartner() != 0;
  return OnlineRunning() && !Online().Peers().empty();
}

const char* MultiplayerModeName() { return SystemLinkOpen() ? "System Link" : "Online"; }

void OpenLiveSession(bool host) {
  CloseSystemLinkSession("online session");
  {
    std::lock_guard<std::mutex> lock(g_sockets_mutex);
    CreateSocketsLocked();
  }
  g_session_host = host;
  if (!g_session_open.exchange(true)) {
    CRACKDOWN_ONLINE_EVENT("[XSESSION]", "open role={}", host ? "host" : "guest");
  }
}

void CloseLiveSession(const char* reason) {
  if (!g_session_open.exchange(false)) return;
  EndSocketSession();
  CRACKDOWN_ONLINE_EVENT("[XSESSION]", "closed reason={}", reason);
}

bool LiveSessionOpen() { return g_session_open; }
bool LiveSessionHost() { return g_session_host; }

void OpenSystemLinkSession() {
  if (g_stopped || SystemLinkOpen()) return;
  CloseLiveSession("System Link started");
  {
    std::lock_guard<std::mutex> lock(g_sockets_mutex);
    CreateSocketsLocked();
  }
  OpenSystemLink();
}

void CloseSystemLinkSession(const char* reason) {
  if (!SystemLinkOpen()) return;
  // The streams' last bytes and ends leave before the peers are told goodbye.
  PumpSockets();
  EndSocketSession();
  CloseSystemLink(reason);
}

bool SessionSocketsOpen() { return g_session_open || SystemLinkOpen(); }

std::unique_lock<std::mutex> SocketsLock() { return std::unique_lock<std::mutex>(g_sockets_mutex); }

np::GuestSockets& Sockets() {
  if (!g_sockets) g_sockets = std::make_unique<np::GuestSockets>(1);
  return *g_sockets;
}

np::PeerLink& Link() { return SystemLinkOpen() ? SystemLinkPeers() : g_link; }

void PumpSockets() {
  if (g_stopped) return;
  if (SystemLinkOpen()) {
    uint32_t busy = 0;
    bool hosting = false;
    {
      std::lock_guard<std::mutex> lock(g_sockets_mutex);
      if (g_sockets) {
        for (int slot = 1; slot <= np::kMaxSlot; ++slot) busy |= uint32_t(g_sockets->HasStream(slot)) << slot;
        hosting = g_sockets->Listening(kSystemLinkHostPort);
      }
    }
    PumpSystemLink(busy, hosting);
  }
  const std::vector<PeerRoute> routes = ActiveRoutes();
  std::lock_guard<std::mutex> lock(g_sockets_mutex);
  PumpSocketsLocked(routes);
}

void SetGuestEvent(uint32_t handle, bool signaled) {
  if (!handle) return;
  rex::kernel::TitleRuntime* runtime = REX_RUNTIME();
  if (!runtime) return;
  if (auto event = runtime->GetObjectTable().Get<rex::kernel::IGuestEvent>(handle)) {
    if (signaled) {
      event->Set();
    } else {
      event->Reset();
    }
  }
}

void MarkOverlappedPending(uint32_t overlapped) {
  uint8_t* base = guest::Membase();
  if (!base || !overlapped) return;
  rex::kernel::XOverlappedSetResult(rex::memory::GuestPtr<uint8_t*>(base, overlapped), rex::kernel::X_ERROR_IO_PENDING);
}

// As the runtime completes one, without the completion routine: the title's session callers poll instead.
void CompleteOverlapped(uint32_t overlapped, uint32_t result) {
  CompleteOverlapped(overlapped, result, result, result ? 0xFFFFFFFFu : 0);
}

void CompleteOverlapped(uint32_t overlapped, uint32_t result, uint32_t extended, uint32_t length) {
  uint8_t* base = guest::Membase();
  if (!base || !overlapped || g_stopped) return;
  uint8_t* block = rex::memory::GuestPtr<uint8_t*>(base, overlapped);
  const auto publish = [block, result, extended, length] {
    rex::kernel::XOverlappedSetExtendedError(block, extended);
    rex::kernel::XOverlappedSetLength(block, length);
    rex::kernel::XOverlappedSetResult(block, result);
    SetGuestEvent(rex::kernel::XOverlappedGetEvent(block), true);
  };
  if (auto* dispatcher = rex::AppInterfaces::Get<rex::kernel::IOverlappedDispatcher>()) {
    dispatcher->Publish(publish);
  } else {
    publish();
  }
}

void CompleteOverlappedWhen(uint32_t overlapped, std::chrono::milliseconds limit, std::function<bool()> ready,
                            std::function<OverlappedAnswer()> result) {
  if (!overlapped) return;
  MarkOverlappedPending(overlapped);
  g_completions.Add({overlapped, std::chrono::steady_clock::now() + limit, std::move(ready), std::move(result)});
}

void ForgetOverlappedWait(uint32_t overlapped) { g_completions.Forget(overlapped); }

void PumpOnlineNetwork() {
  if (g_stopped) return;
  std::unique_lock<std::mutex> pump(g_pump_mutex, std::try_to_lock);
  if (!pump.owns_lock()) return;
  PumpOnlineService();
  if (OnlineRunning()) UpdateMatchTransport();
  if (OnlineRunning() || SystemLinkOpen()) PumpSockets();
}

void PumpWhileWaiting() {
  PumpOnlineNetwork();
  std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

void StopOnlineNetwork() {
  if (g_stopped.exchange(true)) return;
  g_completions.Stop();
  CloseSystemLink("shutdown");
  {
    std::lock_guard<std::mutex> pump(g_pump_mutex);
    StopOnline();
  }
  std::lock_guard<std::mutex> lock(g_lobby_mutex);
  g_mux.reset();
  g_hold.Clear();
}

}  // namespace crackdown

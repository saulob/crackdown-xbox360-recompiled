#include "system_link.h"

#include <algorithm>
#include <atomic>
#include <format>
#include <mutex>

#include "be_bytes.h"
#include "guest_hooks.h"
#include "guest_image.h"
#include "netplay/lan_session.h"
#include "online/net_addr.h"
#include "online/random.h"
#include "online_bridge.h"
#include "online_log.h"
#include "online_refusal_text.h"
#include "online_runtime.h"
#include "player_match.h"

namespace crackdown {
namespace {

namespace np = netplay;

constexpr uint64_t kInterfaceRefreshMs = 5000;
constexpr uint32_t kSystemLinkReply = 1002;
constexpr uint16_t kSystemLinkSearchPort = 1001;

std::mutex g_mutex;
np::LanSession g_lan;
SyntheticAddressBook g_addresses;
std::atomic<bool> g_open{false};
uint64_t g_instance = 0;  // one per run, so the XUID the game is told stays the same from session to session
uint64_t g_refreshed_ms = 0;
std::vector<np::LanPeer> g_peers;
std::atomic<uint64_t> g_partner{0};
std::atomic<int> g_partner_rate{0};
std::atomic<int> g_partner_ping{-1};
uint32_t g_sessions_logged = 0;  // bit n: a game session of slot n was logged

uint64_t LanXuid(uint64_t instance) { return VirtualXuid(std::format("lan:{:016x}", instance)); }

class LanLink final : public np::PeerLink {
 public:
  bool Send(int slot, const np::LobbyDatagram& datagram) override {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_lan.Send(slot, datagram);
  }
  bool Broadcast(const np::LobbyDatagram& datagram) override {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_lan.Broadcast(datagram);
  }
  bool Take(int& slot, np::LobbyDatagram& out) override {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_lan.Take(slot, out)) return false;
    const bool reply = out.to_port == kSystemLinkSearchPort && out.data.size() >= 5 &&
                       out.data[0] == np::kChannelDatagram && LoadBE32(out.data.data(), 1) == kSystemLinkReply;
    if (reply && !(g_sessions_logged >> slot & 1)) {
      g_sessions_logged |= 1u << slot;
      CRACKDOWN_ONLINE_EVENT("[SYSLINK]", "session found slot={}", slot);
    }
    return true;
  }
};
LanLink g_link;

const np::LanPeer* PeerWith(const std::vector<np::LanPeer>& peers, uint64_t instance) {
  const auto it = std::find_if(peers.begin(), peers.end(),
                               [instance](const np::LanPeer& peer) { return peer.instance == instance; });
  return it == peers.end() ? nullptr : &*it;
}

void NotePeersLocked(uint32_t busy_slots, bool hosting) {
  const std::vector<np::LanPeer> peers = g_lan.Peers();
  for (const np::LanPeer& peer : peers) {
    if (!PeerWith(g_peers, peer.instance)) {
      CRACKDOWN_ONLINE_EVENT("[SYSLINK]", "peer found slot={} fps={}", peer.slot, peer.frame_rate);
    }
  }
  for (const np::LanPeer& peer : g_peers) {
    if (PeerWith(peers, peer.instance)) continue;
    g_sessions_logged &= ~(1u << peer.slot);
    CRACKDOWN_ONLINE_EVENT("[SYSLINK]", "peer gone slot={} reason={}", peer.slot, peer.leaving ? "left" : "silent");
  }
  g_peers = peers;
  // A third PC asking to join opens a stream too; the partner stays while its own is open.
  const auto busy = [busy_slots](const np::LanPeer& peer) { return (busy_slots >> peer.slot & 1) != 0; };
  auto partner = std::find_if(peers.begin(), peers.end(), [&busy](const np::LanPeer& peer) {
    return peer.instance == g_partner && busy(peer);
  });
  if (partner == peers.end()) partner = std::find_if(peers.begin(), peers.end(), busy);
  const bool found = partner != peers.end();
  const uint64_t instance = found ? partner->instance : 0;
  if (instance != g_partner) {
    if (found) {
      CRACKDOWN_ONLINE_EVENT("[SYSLINK]", "connected role={} slot={} peer_fps={} ping_ms={}", hosting ? "host" : "guest",
                             partner->slot, partner->frame_rate, partner->rtt_ms);
    } else {
      CRACKDOWN_ONLINE_EVENT("[SYSLINK]", "connection closed");
    }
  }
  g_partner_rate = found ? partner->frame_rate : 0;
  g_partner_ping = found ? partner->rtt_ms : -1;
  g_partner = instance;
}

}  // namespace

bool SystemLinkOpen() { return g_open; }

void SetSystemLinkOptions(const np::LanSession::Options& options) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_lan.SetOptions(options);
}

bool OpenSystemLink() {
  std::lock_guard<std::mutex> lock(g_mutex);
  if (g_lan.is_open()) return true;
  if (!g_instance && !online::RandomBytes(&g_instance, sizeof g_instance)) g_instance = 0;
  const LocalPlay local = CurrentLocalPlay();
  np::LanIdentity identity;
  identity.build = uint8_t(online::kOnlineBuild);
  identity.pool = local.guest == online::kGuestTu6 ? 1 : 0;
  identity.content = local.content;
  identity.frame_rate = local.frame_rate;
  if (!g_lan.Open(identity, g_instance, online::LanInterfaces())) {
    CRACKDOWN_ONLINE_EVENT("[SYSLINK]", "discovery failed to start port={}", g_lan.discovery_port());
    return false;
  }
  g_refreshed_ms = online::net::NowMs();
  g_open = true;
  CRACKDOWN_ONLINE_EVENT("[SYSLINK]", "discovery started port={} data_port={} guest={} content={} fps={}",
                         g_lan.discovery_port(), g_lan.data_port(), local.guest, local.content, identity.frame_rate);
  return true;
}

void CloseSystemLink(const char* reason) {
  std::lock_guard<std::mutex> lock(g_mutex);
  if (!g_lan.is_open()) return;
  g_open = false;
  g_lan.Close();
  g_addresses = {};
  g_peers.clear();
  g_partner = 0;
  g_partner_rate = 0;
  g_partner_ping = -1;
  g_sessions_logged = 0;
  CRACKDOWN_ONLINE_EVENT("[SYSLINK]", "closed reason={}", reason);
}

uint64_t SystemLinkXuid() {
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_lan.is_open() ? LanXuid(g_instance) : 0;
}

std::vector<PeerRoute> SystemLinkRoutes() {
  std::lock_guard<std::mutex> lock(g_mutex);
  if (!g_lan.is_open()) return {};
  const std::vector<np::LanPeer> peers = g_lan.Peers();
  std::vector<uint64_t> xuids{LanXuid(g_instance)};
  for (const np::LanPeer& peer : peers) xuids.push_back(LanXuid(peer.instance));
  // Every copy orders the members by XUID, so all of them give a shared address collision the same answer.
  std::sort(xuids.begin(), xuids.end());
  std::vector<AddressMember> roster;
  for (size_t i = 0; i < xuids.size(); ++i) roster.push_back({int(i) + 1, xuids[i]});
  g_addresses.Update(std::move(roster));
  std::vector<PeerRoute> routes;
  for (const np::LanPeer& peer : peers) {
    PeerRoute route;
    route.slot = peer.slot;
    route.xuid = LanXuid(peer.instance);
    route.address = g_addresses.AddressOf(route.xuid);
    routes.push_back(route);
  }
  return routes;
}

uint32_t SystemLinkAddress(uint64_t xuid) {
  SystemLinkRoutes();
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_addresses.AddressOf(xuid);
}

np::PeerLink& SystemLinkPeers() { return g_link; }

void PumpSystemLink(uint32_t busy_slots, bool hosting) {
  std::string refusal;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_lan.is_open()) return;
    const uint64_t now = online::net::NowMs();
    if (now - g_refreshed_ms >= kInterfaceRefreshMs) {
      g_lan.SetInterfaces(online::LanInterfaces());
      g_refreshed_ms = now;
    }
    g_lan.SetHosting(hosting);
    // A rate changed in the middle of a session reaches the next partner, not the one already playing.
    if (!g_partner) g_lan.SetFrameRate(CurrentLocalPlay().frame_rate);
    g_lan.Pump(now, busy_slots);
    NotePeersLocked(busy_slots, hosting);
    refusal = g_lan.TakeRefusal();
  }
  if (!refusal.empty()) {
    CRACKDOWN_ONLINE_EVENT("[SYSLINK]", "refused reason={}", refusal);
    ShowOnlineRefusal(refusal);
  }
}

uint64_t SystemLinkPartner() { return g_partner; }
int SystemLinkPartnerRate() { return g_partner_rate; }
int SystemLinkPing() { return g_partner_ping; }

// (HRESULT* result, manager, 1, uses LIVE keys, 1): the title's network start for every networked session.
void hooks::NetworkStart(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const uint32_t result = ctx.r3.u32;
  const bool live = (ctx.r6.u32 & 0xFF) != 0;
  if (live) {
    CloseSystemLinkSession("online session");
  } else {
    OpenSystemLinkSession();
  }
  original(ctx, base);
  if (!live && result && int32_t(LoadBE32(base + result, 0)) < 0) CloseSystemLinkSession("network start failed");
}

void hooks::NetworkStop(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  original(ctx, base);
  CloseSystemLinkSession("network shutdown");
}

const char* OnlineUnavailableReason(bool online_running, bool signed_in) {
  if (!online_running) return "online_off";
  return signed_in ? nullptr : "online_unavailable";
}

// r3 is a control's handler slot and r5 its click handler, a member function pointer whose high word is the address. The
// title attaches every button's handler as it builds a menu, so the Local Network button's marks the host/join popup.
void hooks::MultiplayerMenuBuilt(PPCContext& ctx, uint8_t* base, GuestFunction original) {
  const uint32_t handler = uint32_t(ctx.r5.u64 >> 32);
  original(ctx, base);
  const uint32_t lan_handler = SelectedGuest().calls->lan_menu_handler;
  if (!lan_handler || handler != lan_handler) return;
  const char* reason = OnlineUnavailableReason(OnlineRunning(), LiveNow());
  CRACKDOWN_ONLINE_EVENT("[SYSLINK]", "multiplayer menu online={}", reason ? reason : "available");
  if (reason) ShowOnlineRefusal(reason);
}

}  // namespace crackdown

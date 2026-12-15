#include "online_runtime.h"

#if !defined(_WIN32)
#include <csignal>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <random>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>

#include <rex/logging/log_category.h>

#include "diagnostics.h"
#include "coop_fps.h"
#include "netplay/online_game_socket.h"
#include "netplay_setting.h"
#include "online/identity.h"
#include "online/instance.h"
#include "online/local_addresses.h"
#include "launcher_l10n.h"
#include "notice_overlay.h"
#include "online_log.h"
#include "online_refusal_text.h"
#include "online_setting.h"
#include "player_match.h"
#include "service_endpoints.h"
#include "settings.h"

namespace crackdown {
namespace {

// Declared before the service, which taps it, so it is destroyed after.
netplay::OnlineGameSocket g_game_socket;
double g_next_bind_try = 0;
bool g_bind_failure_logged = false;

std::mutex g_mutex;
std::filesystem::path g_user_dir;
std::string g_guest = online::kGuestBase;
uint32_t g_content = 0;
bool g_configured = false;
bool g_stopped = false;
std::unique_ptr<online::OnlineService> g_service;
std::unique_ptr<online::InstanceLock> g_lock;
bool g_game_pumped = false;
bool g_runtime_signed_in = false;
LiveAnnouncer g_live_announcer;

// A launcher that held the lock in an earlier process may still be exiting.
constexpr double kLockWaitSeconds = 2.75;
constexpr double kBindRetrySeconds = 5.0;

double g_lock_deadline = 0;

std::string EnvironmentValue(const char* name);

// Asked once per retry from the presenting thread, which must not sleep here.
online::Identity ResolveIdentity() {
  if (!g_lock) g_lock = online::InstanceLock::TryAcquire(g_user_dir);
  if (!g_lock) {
    const bool named = !EnvironmentValue(kOnlineInstanceEnv).empty();
    if (online::ChooseWhenLocked(named, OnlineNowSeconds(), g_lock_deadline, kLockWaitSeconds) ==
        online::LockedOutChoice::kWait) {
      online::Identity pending;
      pending.pending = true;
      if (named && OnlineNowSeconds() >= g_lock_deadline) {
        pending.error = "Another Crackdown process is using this user folder.";
        static std::atomic<bool> reported{false};
        if (!reported.exchange(true)) {
          CRACKDOWN_ONLINE_EVENT("[ONLINE]", "user folder in use by another process: waiting, no temporary identity");
        }
      }
      return pending;
    }
    CRACKDOWN_ONLINE_EVENT("[ONLINE]", "second instance on this user folder: temporary identity");
    return online::MakeEphemeralIdentity();
  }
  return online::LoadOrCreateIdentity(g_user_dir);
}

const char* PlatformName() {
#if defined(_WIN32)
  return "Windows";
#else
  return "Linux";
#endif
}

std::string EnvironmentValue(const char* name) {
#if defined(_WIN32)
  char* value = nullptr;
  size_t size = 0;
  const auto error = _dupenv_s(&value, &size, name);
  const std::unique_ptr<char, decltype(&std::free)> owned(value, &std::free);
  return error == 0 && value ? std::string(value) : std::string();
#else
  const char* value = std::getenv(name);
  return value ? std::string(value) : std::string();
#endif
}

online::ServiceConfig MakeConfig() {
  online::ServiceConfig config;
  if (const std::string url = EnvironmentValue(kOnlineServiceEnv); !url.empty() && !IsRetiredServiceUrl(url)) {
    config.url = url;
  }
  if (const std::string stun = EnvironmentValue(kStunServersEnv); !stun.empty()) config.stun = stun;
  if (const std::string upnp = EnvironmentValue(kUpnpEnv); !upnp.empty()) config.upnp = upnp != "0";
  config.guest = g_guest;
  config.build = online::kOnlineBuild;
  config.content = g_content;
  config.version = CRACKDOWN_PORT_VERSION;
  config.platform = PlatformName();
  config.game_ports.assign(std::begin(kGameplayPorts), std::end(kGameplayPorts));
  config.game_ports.push_back(0);
  config.lan = online::LocalCandidates();
  config.game_socket = &g_game_socket;
  config.identity = ResolveIdentity;
  config.frame_rate = [] { return coop::RateForSetting(Settings().frame_rate.Get()); };
  config.log = [](const std::string& line) {
    static LogBudget budget(60, 500);
    WriteOnlineLog(budget, "[ONLINE]", line, OnlineLogKind::kDetail);
  };
  config.invite_accepted = DeliverAcceptedInvite;
  config.refused = [](const std::string& code) { ShowOnlineRefusal(code); };
  config.invite_refused = [](const std::string& player, const std::string& code) { ShowInviteRefusal(player, code); };
  return config;
}

online::UserSettings SavedSettings() {
  online::UserSettings settings;
  settings.enabled = Settings().online_enabled.Get();
  settings.name = Settings().online_name.Get();
  settings.lobby_visible = Settings().online_lobby_visible.Get();
  return settings;
}

}  // namespace

void ConfigureOnline(const std::filesystem::path& user_dir, const std::string& guest, uint32_t content) {
#if !defined(_WIN32)
  // OpenSSL writes with plain write(), so a link the peer reset would otherwise end the process without a crash report.
  std::signal(SIGPIPE, SIG_IGN);
#endif
  std::lock_guard<std::mutex> lock(g_mutex);
  if (g_configured) return;
  g_user_dir = user_dir;
  g_guest = guest;
  g_content = content & (online::kContentMask | online::kContentUnverified);
  g_configured = true;
}

LocalPlay CurrentLocalPlay() {
  const int frame_rate = coop::RateForSetting(Settings().frame_rate.Get());
  std::lock_guard<std::mutex> lock(g_mutex);
  return {g_guest, g_content, frame_rate};
}

void RefreshOnlineContent(const std::string& guest, uint32_t content) {
  online::OnlineService* service = nullptr;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_configured) return;
    g_guest = guest;
    g_content = content & (online::kContentMask | online::kContentUnverified);
    service = g_service.get();
  }
  // Unlocked: the service may call back into Online() as it releases its own lock.
  if (service) service->SetCompatibility(guest, content & (online::kContentMask | online::kContentUnverified));
}

online::OnlineService& Online() {
  std::lock_guard<std::mutex> lock(g_mutex);
  if (!g_service) g_service = std::make_unique<online::OnlineService>(MakeConfig());
  return *g_service;
}

bool OnlineServiceCreated() {
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_service != nullptr;
}

void TickOnline(const online::UserSettings& settings) {
  if (settings.enabled) EnsureOnlineGameSocket();
  online::OnlineService& service = Online();
  service.Apply(settings);
  service.Update(OnlineNowSeconds());
}

void PumpOnlineService() {
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_configured || g_stopped) return;
  }
  const online::UserSettings settings = SavedSettings();
  // Online play off never creates the service, so nothing connects.
  if (!settings.enabled && !g_service) return;
  if (!g_game_pumped && settings.enabled) {
    g_game_pumped = true;
    CRACKDOWN_ONLINE_EVENT("[ONLINE]", "runtime begin guest={} content={}", g_guest, g_content);
  }
  TickOnline(settings);
  Online().SetGameOpen(true);
  const bool signed_in = Online().SignedIn();
  if (signed_in != g_runtime_signed_in) {
    g_runtime_signed_in = signed_in;
    CRACKDOWN_ONLINE_EVENT("[ONLINE]", "runtime {}", signed_in ? "signed in" : "signed out");
  }
  if (const auto change = g_live_announcer.Update(signed_in, settings.enabled, OnlineNowSeconds())) {
    AnnounceLiveSignIn(*change);
  }
  if (signed_in) AnnounceFriendListChange();
}

bool OnlineRunning() {
  if (!Settings().online_enabled.Get()) return false;
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_configured && !g_stopped && g_service;
}

void StopOnline() {
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    const bool running = !g_stopped && g_service;
    g_stopped = true;
    if (!running) return;
  }
  online::UserSettings off = SavedSettings();
  off.enabled = false;
  g_service->SetGameOpen(false);
  g_service->Apply(off);
  g_service->Update(OnlineNowSeconds());
  CRACKDOWN_ONLINE_EVENT("[ONLINE]", "runtime stopped");
}

void WriteOnlineLog(LogBudget& budget, std::string_view prefix, std::string_view text, OnlineLogKind kind) {
  static const uint64_t salt = std::random_device{}() * 0x9E3779B97F4A7C15ull ^ std::random_device{}();
  const auto now = std::chrono::steady_clock::now().time_since_epoch();
  uint32_t dropped = 0;
  if (!budget.Take(uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(now).count()), dropped)) return;
  std::string line = RedactOnlineLogLine(text, salt);
  if (dropped > 0) line += std::format(" (+{} similar lines not logged)", dropped);
  REXLOG_INFO("{} {}", prefix, line);
  if (kind == OnlineLogKind::kEvent) {
    RecordDiagnosticEvent(DiagnosticCategory::kOnline, std::format("{} {}", prefix, line).c_str());
  }
}

double OnlineNowSeconds() {
  static const auto start = std::chrono::steady_clock::now();
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

bool EnsureOnlineGameSocket() {
  if (g_game_socket.is_open()) return true;
  const double now = OnlineNowSeconds();
  if (now < g_next_bind_try) return false;
  // A second instance on this PC finds the first port taken and takes the next; the advertised endpoint says which.
  if (g_game_socket.Open({kGameplayPorts[0], kGameplayPorts[1], kGameplayPorts[2], kGameplayPorts[3], 0})) {
    CRACKDOWN_ONLINE_LOG("[XNET]", "udp socket bound local=0.0.0.0:{} phase={}", g_game_socket.bound_port(),
                         g_game_pumped ? "game" : "launcher");
    return true;
  }
  g_next_bind_try = now + kBindRetrySeconds;
  if (!g_bind_failure_logged) {
    g_bind_failure_logged = true;
    CRACKDOWN_ONLINE_EVENT("[XNET]", "udp socket bind failed");
  }
  return false;
}

netplay::OnlineGameSocket& GameSocket() { return g_game_socket; }

}  // namespace crackdown

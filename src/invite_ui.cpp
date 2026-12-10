#include "invite_ui.h"

#include <algorithm>
#include <cfloat>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "agency_accent.h"
#include "cheat_menu_input.h"
#include "controller_glyphs.h"
#include "launcher_l10n.h"
#include "online/friend_view.h"
#include "online_bridge.h"
#include "online_log.h"
#include "online_runtime.h"
#include "player_match.h"
#include "window_host.h"

namespace crackdown {
namespace {

constexpr double kInviteCheckSeconds = 0.5;
constexpr float kPanelWidthEm = 26.0f;
constexpr float kRowHeightEm = 1.6f;

std::mutex g_host_mutex;
GuideHost g_host;
rex::ScopeGuard g_watcher_guard;
std::set<std::string> g_prompted;  // UI thread only

ImVec4 Accent() { return ImVec4(kAccentRed, kAccentGreen, kAccentBlue, 1.0f); }

bool Post(std::function<void()> work) {
  std::lock_guard<std::mutex> lock(g_host_mutex);
  if (!g_host.post || !g_host.open) return false;
  g_host.post(std::move(work));
  return true;
}

bool OpenGuide(const GuideFocus& focus) {
  std::function<bool(const GuideFocus&)> open;
  {
    std::lock_guard<std::mutex> lock(g_host_mutex);
    open = g_host.open;
  }
  return open && open(focus);
}

// Opens the Guide once per invite, whenever no other overlay is up and the player is not already in a party.
class InviteWatcher final : public rex::ui::DialogBase {
 public:
  bool Draw(ImGuiIO&) override {
    const double now = ImGui::GetTime();
    if (now < next_check_) return true;
    next_check_ = now + kInviteCheckSeconds;
    if (!OnlineRunning() || Online().party()) return true;
    for (const online::Invite& invite : Online().Invites()) {
      if (g_prompted.count(invite.id)) continue;
      Post([id = invite.id] {
        if (!g_prompted.count(id) && OpenGuide({.invite = id})) g_prompted.insert(id);
      });
      break;
    }
    return true;
  }

 private:
  double next_check_ = 0;
};

InviteWatcher g_watcher;

std::string FooterHint() {
  const ButtonPromptStyle style = CurrentButtonPromptStyle();
  return std::string(PromptButtonLabel(PromptButton::kA, style)) + " " + Tr("Select") + "  \xC2\xB7  " +
         PromptButtonLabel(PromptButton::kB, style) + " " + Tr("Close");
}

}  // namespace

GuideOverlay::GuideOverlay(Controls controls, GuideFocus focus)
    : controls_(std::move(controls)), focus_(std::move(focus)) {
  CRACKDOWN_ONLINE_LOG("[XSESSION]", "guide opened: game controller and keystrokes held");
}

std::vector<GuideOverlay::Entry> GuideOverlay::BuildGamercard() const {
  std::vector<Entry> entries;
  const auto heading = [&entries](std::string text) { entries.push_back({std::move(text), {}, true, false, nullptr}); };
  if (const LiveProfile live = CurrentLive(); live.available && live.xuid == focus_.gamercard) {
    heading(live.name);
    return entries;
  }
  const online::Snapshot state = OnlineRunning() ? Online().snapshot() : online::Snapshot{};
  for (const online::KnownPlayer& known : online::KnownPlayers(state)) {
    if (VirtualXuid(known.player) != focus_.gamercard) continue;
    heading(known.name);
    if (!known.status.empty()) heading(TrMessage(known.status));
    return entries;
  }
  heading(Tr("No information about this player."));
  return entries;
}

std::vector<GuideOverlay::Entry> GuideOverlay::BuildEntries() const {
  if (focus_.gamercard) return BuildGamercard();
  std::vector<Entry> entries;
  const auto heading = [&entries](std::string text) { entries.push_back({std::move(text), {}, true, false, nullptr}); };
  if (!OnlineRunning()) {
    heading(Tr("Online play is off. Turn it on in the launcher's Online page."));
    return entries;
  }
  const online::Snapshot state = Online().snapshot();
  std::vector<online::Invite> invites = state.invites;
  std::stable_partition(invites.begin(), invites.end(),
                        [this](const online::Invite& invite) { return invite.id == focus_.invite; });
  for (const online::Invite& invite : invites) {
    heading(TrFormat("%s invited you to an online match.", {invite.from_name}));
    const bool free = !state.party;
    entries.push_back({Tr("Accept"), free ? "" : Tr("Leave your party before joining another."), false, free,
                       [id = invite.id] {
                         CRACKDOWN_ONLINE_EVENT("[XSESSION]", "invite accepted in guide");
                         Online().AcceptPartyInvite(id);
                       },
                       true});
    entries.push_back({Tr("Decline"), "", false, true, [id = invite.id] { Online().DeclinePartyInvite(id); }, true});
  }
  for (const online::Request& request : state.incoming) {
    heading(TrFormat("%s wants to be your friend", {request.name}));
    const std::string key = online::RequestKey(request);
    entries.push_back({Tr("Accept"), "", false, true, [key] { Online().AcceptFriend(key); }});
    entries.push_back({Tr("Decline"), "", false, true, [key] { Online().DeclineFriend(key); }});
  }
  heading(Tr("Friends"));
  const bool hosting = state.party && state.my_slot == 1;
  if (state.friends.empty()) {
    heading(Tr("No friends yet. Add them on the launcher's Online page."));
  } else if (hosting) {
    for (const online::InviteChoice& choice : online::PartyInviteChoices(state)) {
      entries.push_back({choice.name, TrMessage(choice.status), false, choice.selectable,
                         [player = choice.player] { Online().InviteToParty(player); }});
    }
  } else {
    for (const online::Friend& f : state.friends) {
      entries.push_back({f.name, TrMessage(online::DescribeFriend(state, f).status), false, false, nullptr});
    }
    heading(Tr(state.party ? "Only the host of the match can invite friends."
                           : "Host a session from the game's online menu to invite friends."));
  }
  return entries;
}

// The keys and buttons that went down while the Guide was open, until they come up again.
void GuideOverlay::TrackKeys() {
  for (int key = ImGuiKey_NamedKey_BEGIN; key < ImGuiKey_NamedKey_END; ++key) {
    if (key >= ImGuiKey_MouseLeft && key <= ImGuiKey_MouseWheelY) continue;
    const size_t index = size_t(key - ImGuiKey_NamedKey_BEGIN);
    if (ImGui::IsKeyPressed(ImGuiKey(key), false)) pressed_.set(index);
    else if (!ImGui::IsKeyDown(ImGuiKey(key))) pressed_.reset(index);
  }
}

void GuideOverlay::ReadInput(const std::vector<Entry>& entries) {
  int step = 0;
  bool activate = false;
  bool close = false;
  while (const uint8_t event = cheats::TakeMenuNavEvent()) {
    step += event == cheats::kNavUp ? -1 : event == cheats::kNavDown ? 1 : 0;
    activate = activate || event == cheats::kNavActivate;
    close = close || event == cheats::kNavClose;
  }
  if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, true)) --step;
  if (ImGui::IsKeyPressed(ImGuiKey_DownArrow, true)) ++step;
  activate = activate || ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
  close = close || ImGui::IsKeyPressed(ImGuiKey_Escape, false);
  std::vector<int> rows;
  for (int i = 0; i < int(entries.size()); ++i) {
    if (!entries[size_t(i)].heading) rows.push_back(i);
  }
  if (rows.empty()) {
    selected_ = 0;
  } else {
    auto at = std::find(rows.begin(), rows.end(), selected_);
    int index = at == rows.end() ? 0 : int(at - rows.begin());
    index = std::clamp(index + step, 0, int(rows.size()) - 1);
    selected_ = rows[size_t(index)];
  }
  if (close) {
    close_.Request();
    return;
  }
  if (activate && selected_ < int(entries.size())) Activate(entries[size_t(selected_)]);
}

void GuideOverlay::Activate(const Entry& entry) {
  if (entry.heading || !entry.enabled || !entry.action) return;
  entry.action();
  if (entry.closes) close_.Request();
}

void GuideOverlay::DrawPanel(ImGuiIO& io, const std::vector<Entry>& entries) {
  const ImVec4 accent = Accent();
  const ImVec4 dim(0.64f, 0.66f, 0.76f, 1.0f);
  const ImVec4 focus(accent.x, accent.y, accent.z, 0.42f);
  const float base = ImGui::GetStyle().FontSizeBase;
  const float em = base * cheats::MenuScale(1.0f, io.DisplaySize.x, base);
  const float width = std::min(em * kPanelWidthEm, io.DisplaySize.x - 2.0f * em);
  ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(width, 0.0f), ImGuiCond_Always);
  ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(FLT_MAX, std::max(io.DisplaySize.y - 2.0f * em, em)));
  if (!focused_) {
    focused_ = true;
    ImGui::SetNextWindowFocus();
  }
  ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.04f, 0.05f, 0.11f, 0.94f));
  ImGui::PushStyleColor(ImGuiCol_Border, accent);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(em * 0.9f, em * 0.7f));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
  constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                      ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings |
                                      ImGuiWindowFlags_NoNav;
  if (ImGui::Begin("##crackdown_guide", nullptr, kFlags)) {
    ImGui::PushFont(nullptr, em);
    ImGui::TextColored(accent, "%s", Tr("Online"));
    ImGui::Separator();
    for (int row = 0; row < int(entries.size()); ++row) {
      const Entry& entry = entries[size_t(row)];
      if (entry.heading) {
        ImGui::Dummy(ImVec2(0.0f, em * 0.3f));
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextColored(dim, "%s", entry.label.c_str());
        ImGui::PopTextWrapPos();
        continue;
      }
      ImGui::PushID(row);
      const float height = em * kRowHeightEm;
      ImGui::Dummy(ImVec2(ImGui::GetContentRegionAvail().x, height));
      const ImVec2 min = ImGui::GetItemRectMin();
      const ImVec2 max = ImGui::GetItemRectMax();
      if (ImGui::IsItemClicked()) {
        selected_ = row;
        Activate(entry);
      }
      ImDrawList* draw = ImGui::GetWindowDrawList();
      if (selected_ == row) {
        draw->AddRectFilled(min, max, ImGui::GetColorU32(focus), em * 0.18f);
        if (!ImGui::IsRectVisible(min, max)) ImGui::SetScrollHereY();
      }
      const float pad = em * 0.5f;
      const float y = min.y + (height - em) * 0.5f;
      const float value_x = max.x - pad - ImGui::CalcTextSize(entry.value.c_str()).x;
      draw->PushClipRect(min, ImVec2(std::max(min.x + pad, value_x - pad), max.y), true);
      draw->AddText(ImVec2(min.x + pad, y), ImGui::GetColorU32(entry.enabled ? ImGuiCol_Text : ImGuiCol_TextDisabled),
                    entry.label.c_str());
      draw->PopClipRect();
      draw->AddText(ImVec2(value_x, y), ImGui::GetColorU32(dim), entry.value.c_str());
      ImGui::PopID();
    }
    ImGui::Dummy(ImVec2(0.0f, em * 0.3f));
    ImGui::Separator();
    ImGui::PushFont(nullptr, em * 0.8f);
    ImGui::TextColored(dim, "%s", FooterHint().c_str());
    ImGui::PopFont();
    ImGui::PopFont();
  }
  ImGui::End();
  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor(2);
}

bool GuideOverlay::Draw(ImGuiIO& io) {
  GateUnfocusedMouse(io);
  TrackKeys();
  const std::vector<Entry> entries = BuildEntries();
  if (!close_.requested()) ReadInput(entries);
  if (close_.requested()) {
    if (close_.Step(cheats::MenuInputHeld() || pressed_.any(), ImGui::GetTime())) {
      CRACKDOWN_ONLINE_LOG("[XSESSION]", "guide closed: game input released");
      controls_.finished();
    }
    return true;
  }
  DrawPanel(io, entries);
  return true;
}

void InstallInviteUi(rex::ui::IUISystem& ui, GuideHost host) {
  {
    std::lock_guard<std::mutex> lock(g_host_mutex);
    g_host = std::move(host);
  }
  g_watcher_guard = ui.AddDialog(g_watcher);
}

void UninstallInviteUi() {
  g_watcher_guard = {};
  std::lock_guard<std::mutex> lock(g_host_mutex);
  g_host = {};
}

bool OpenInvitePicker() {
  return Post([] {
    if (!OpenGuide({})) CRACKDOWN_ONLINE_LOG("[XSESSION]", "guide not shown: another overlay is open");
  });
}

bool OpenGamercard(uint64_t xuid) {
  return xuid && Post([xuid] {
    if (!OpenGuide({.gamercard = xuid})) CRACKDOWN_ONLINE_LOG("[XSESSION]", "guide not shown: another overlay is open");
  });
}

}  // namespace crackdown

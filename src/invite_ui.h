#pragma once

#include <bitset>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include <imgui.h>

#include <rex/ui/ui_system.h>

#include "cheat_menu_rules.h"

namespace crackdown {

// What the Guide was opened for: an arriving invite, or the gamercard of one player; empty when the game opened it.
struct GuideFocus {
  std::string invite{};
  uint64_t gamercard = 0;  // XUID
};

// The in-game stand-in for the Xbox Guide: party invites, friend requests, the friend list with an Invite action while
// hosting, and a player's gamercard. Opened by the game's own actions and by an arriving invite. Shown, driven and closed like the
// F10 cheat menu: the app owns it and destroys it from IUISystem::PostTask once `finished` runs.
class GuideOverlay final : public rex::ui::DialogBase {
 public:
  struct Controls {
    std::function<void()> finished;  // closed, and the game may read its input again; called during a frame
  };

  GuideOverlay(Controls controls, GuideFocus focus);

  void RequestClose() { close_.Request(); }
  bool Draw(ImGuiIO& io) override;

 private:
  struct Entry {
    std::string label;
    std::string value;
    bool heading = false;
    bool enabled = true;
    std::function<void()> action;
    bool closes = false;  // an answered invite closes the Guide, as the console's did
  };

  void Activate(const Entry& entry);

  std::vector<Entry> BuildEntries() const;
  std::vector<Entry> BuildGamercard() const;
  void TrackKeys();
  void ReadInput(const std::vector<Entry>& entries);
  void DrawPanel(ImGuiIO& io, const std::vector<Entry>& entries);

  Controls controls_;
  GuideFocus focus_;
  cheats::CloseGate close_;
  std::bitset<ImGuiKey_NamedKey_COUNT> pressed_;
  int selected_ = 0;
  bool focused_ = false;
};

struct GuideHost {
  std::function<void(std::function<void()>)> post;  // runs work on the UI thread
  // Opens the Guide, on the UI thread; false while another overlay is up or no title runs.
  std::function<bool(const GuideFocus& focus)> open;
};

// Watches for invites while a title runs, and lets the game's Invite Friends open the Guide.
void InstallInviteUi(rex::ui::IUISystem& ui, GuideHost host);
void UninstallInviteUi();

// For the game's Invite Friends call, from any thread. False when the Guide cannot be shown, so the game keeps its own
// behavior.
bool OpenInvitePicker();
// The same for the game's View Gamercard.
bool OpenGamercard(uint64_t xuid);

}  // namespace crackdown

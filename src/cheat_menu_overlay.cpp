#include "cheat_menu_overlay.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <string>
#include <utility>

#include <rex/logging/log_category.h>

#include "agency_accent.h"
#include "cheat_hooks.h"
#include "cheat_menu_input.h"
#include "cheats.h"
#include "controller_glyphs.h"
#include "frame_counter.h"
#include "launcher_l10n.h"
#include "settings.h"
#include "window_host.h"

namespace crackdown {
namespace {

ImVec4 Accent() { return ImVec4(kAccentRed, kAccentGreen, kAccentBlue, 1.0f); }

float TextWidth(float em, const char* text) { return ImGui::GetFont()->CalcTextSizeA(em, FLT_MAX, 0.0f, text).x; }

std::string FooterHint() {
  const ButtonPromptStyle style = CurrentButtonPromptStyle();
  return std::string(Tr(cheats::kMenuCloseHint)) + "  ·  " + PromptButtonLabel(PromptButton::kA, style) + " " +
         Tr("Toggle") + "  ·  " + PromptButtonLabel(PromptButton::kB, style) + " " + Tr("Back");
}

struct MenuMeasure {
  float longest_row = 0.0f;
  float footer = 0.0f;
};

// Every width is measured with the real font at this size, in the language the menu is shown in. A row needs its label
// beside the widest value it can show (or Unavailable).
MenuMeasure Measure(float em, const std::string& hint) {
  MenuMeasure measure;
  const float unavailable = TextWidth(em, Tr(cheats::kMenuUnavailable));
  for (const cheats::CheatInfo& info : cheats::kCheats) {
    float value = unavailable;
    for (const int option : info.values) {
      value = std::max(value, TextWidth(em, Tr(cheats::ValueLabel(info.kind, option))));
    }
    measure.longest_row = std::max(measure.longest_row, TextWidth(em, Tr(info.label)) + value);
  }
  const float footer_em = em * cheats::kMenuFooterShare;
  measure.footer = std::max(TextWidth(footer_em, hint.c_str()), TextWidth(footer_em, Tr(cheats::kMenuNote)));
  return measure;
}

void LogLayout(const ImGuiIO& io, float em, float width, float height, const MenuMeasure& measure) {
  static float logged_width = 0.0f;
  if (std::fabs(width - logged_width) < 0.5f) {
    return;
  }
  logged_width = width;
  REXLOG_INFO("UI_DIAG cheat menu: {:.0f}x{:.0f} px, em {:.1f} px (font base {:.1f}), widest row {:.0f}, footer {:.0f}, "
              "display {:.0f}x{:.0f}, framebuffer scale {:.2f}",
              width, height, em, ImGui::GetStyle().FontSizeBase, measure.longest_row, measure.footer, io.DisplaySize.x,
              io.DisplaySize.y, io.DisplayFramebufferScale.x);
}

}  // namespace

CheatMenuOverlay::CheatMenuOverlay(Controls controls) : controls_(std::move(controls)) {}

// The keys and buttons that went down while the menu was open, until they come up again.
void CheatMenuOverlay::TrackKeys() {
  for (int key = ImGuiKey_NamedKey_BEGIN; key < ImGuiKey_NamedKey_END; ++key) {
    if (key >= ImGuiKey_MouseLeft && key <= ImGuiKey_MouseWheelY) {
      continue;
    }
    const size_t index = size_t(key - ImGuiKey_NamedKey_BEGIN);
    if (ImGui::IsKeyPressed(ImGuiKey(key), false)) {
      pressed_.set(index);
    } else if (!ImGui::IsKeyDown(ImGuiKey(key))) {
      pressed_.reset(index);
    }
  }
}

void CheatMenuOverlay::ActivateSelected() {
  const cheats::Cheat cheat = cheats::kCheats[size_t(selected_)].cheat;
  if (!cheats::Available() || cheats::OnlineLocked() || !cheats::Supported(cheat)) {
    return;
  }
  const cheats::CheatInfo& info = cheats::InfoOf(cheat);
  const int value = cheats::Cycle(cheat);
  REXLOG_INFO("Cheats: {} {} (this session)", info.label, cheats::ValueLabel(info.kind, value));
}

void CheatMenuOverlay::ReadInput() {
  int step = 0;
  bool activate = false;
  bool close = false;
  while (const uint8_t event = cheats::TakeMenuNavEvent()) {
    step += event == cheats::kNavUp ? -1 : event == cheats::kNavDown ? 1 : 0;
    activate = activate || event == cheats::kNavActivate;
    close = close || event == cheats::kNavClose;
  }
  if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, true)) {
    --step;
  }
  if (ImGui::IsKeyPressed(ImGuiKey_DownArrow, true)) {
    ++step;
  }
  activate = activate || ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
  close = close || ImGui::IsKeyPressed(ImGuiKey_Escape, false);
  selected_ = cheats::MoveSelection(selected_, step);
  if (close) {
    close_.Request();
  } else if (activate) {
    ActivateSelected();
  }
}

void CheatMenuOverlay::DrawEntry(const cheats::MenuEntry& entry, int row, float em, const ImVec4& accent,
                                 const ImVec4& focus, const ImVec4& dim) {
  const float pad = em * cheats::kMenuRowPadXEm;
  if (entry.heading) {
    ImGui::Dummy(ImVec2(0.0f, em * (row == 0 ? cheats::kMenuFirstHeadingGapEm : cheats::kMenuHeadingGapEm)));
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + pad);
    ImGui::PushFont(nullptr, em * cheats::kMenuHeadingEm);
    ImGui::TextColored(dim, "%s", Tr(entry.label));
    ImGui::PopFont();
    return;
  }
  const cheats::CheatInfo& info = cheats::InfoOf(entry.cheat);
  const float height = em * cheats::kMenuRowHeightEm;
  ImGui::PushID(row);
  ImGui::Dummy(ImVec2(ImGui::GetContentRegionAvail().x, height));
  const ImVec2 min = ImGui::GetItemRectMin();
  const ImVec2 max = ImGui::GetItemRectMax();
  if (ImGui::IsItemClicked()) {
    selected_ = row;
    ActivateSelected();
  }
  ImDrawList* draw = ImGui::GetWindowDrawList();
  if (selected_ == row) {
    draw->AddRectFilled(min, max, ImGui::GetColorU32(focus), em * 0.18f);
    // On a window too short for every row, the panel scrolls to keep the selection in view.
    if (!ImGui::IsRectVisible(min, max)) {
      ImGui::SetScrollHereY();
    }
  }
  const float y = min.y + (height - em) * 0.5f;
  const bool available = cheats::Available() && !cheats::OnlineLocked() && cheats::Supported(entry.cheat);
  const int value = cheats::Value(entry.cheat);
  const char* state = Tr(available ? cheats::ValueLabel(info.kind, value) : cheats::kMenuUnavailable);
  const bool lit = available && value != 0;
  const float value_x = max.x - pad - ImGui::CalcTextSize(state).x;
  draw->PushClipRect(ImVec2(min.x, min.y), ImVec2(std::max(min.x + pad, value_x - pad), max.y), true);
  draw->AddText(ImVec2(min.x + pad, y), ImGui::GetColorU32(ImGuiCol_Text), Tr(entry.label));
  draw->PopClipRect();
  draw->AddText(ImVec2(value_x, y), ImGui::GetColorU32(lit ? accent : dim), state);
  ImGui::PopID();
}

void CheatMenuOverlay::DrawPanel(ImGuiIO& io) {
  const ImVec4 accent = Accent();
  const ImVec4 dim(0.64f, 0.66f, 0.76f, 1.0f);
  const ImVec4 focus(accent.x, accent.y, accent.z, 0.42f);
  const float base_size = ImGui::GetStyle().FontSizeBase;
  float em = base_size * cheats::MenuScale(1.0f, io.DisplaySize.x, base_size);
  const float room = io.DisplaySize.x - 2.0f * em * cheats::kMenuMarginEm;
  const std::string hint = FooterHint();
  MenuMeasure measure = Measure(em, hint);
  const bool below_counter = FrameCounterVisible(Settings().show_frame_counter.Get(), GetGuestFrameStats());
  const float counter_bottom = below_counter ? FrameCounterBottom(FrameCounterFontSize(io.DisplaySize.y)) : 0.0f;
  const float top_em = below_counter ? cheats::kMenuMarginEm * 0.5f : cheats::kMenuMarginEm;
  const float fit =
      std::min(cheats::MenuFitScale(cheats::MenuNeededWidth(em, measure.longest_row, measure.footer), room),
               cheats::MenuHeightFit(em, io.DisplaySize.y, counter_bottom, top_em));
  em *= fit;
  measure.longest_row *= fit;
  measure.footer *= fit;
  const float margin = em * cheats::kMenuMarginEm;
  const float top = counter_bottom + em * top_em;
  const float width = cheats::MenuPanelWidth(em, measure.longest_row, measure.footer, room);
  LogLayout(io, em, width, cheats::MenuNeededHeight(em), measure);
  ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x - margin, top), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
  ImGui::SetNextWindowSize(ImVec2(width, 0.0f), ImGuiCond_Always);
  ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(FLT_MAX, std::max(io.DisplaySize.y - top - margin, em)));
  if (!focused_) {
    focused_ = true;
    ImGui::SetNextWindowFocus();
  }
  ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.04f, 0.05f, 0.11f, 0.92f));
  ImGui::PushStyleColor(ImGuiCol_Border, accent);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(em * cheats::kMenuWindowPadXEm, em * cheats::kMenuPadYEm));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, em * cheats::kMenuItemSpacingEm));
  constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                      ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings |
                                      ImGuiWindowFlags_NoNav;
  if (ImGui::Begin("##crackdown_cheat_menu", nullptr, kFlags)) {
    ImGui::PushFont(nullptr, em);
    const float pad = em * cheats::kMenuRowPadXEm;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + pad);
    ImGui::TextColored(accent, "%s", Tr(cheats::kMenuTitle));
    ImGui::Separator();
    int row = 0;
    int heading = 0;
    for (const cheats::MenuEntry& entry : cheats::kMenuEntries) {
      DrawEntry(entry, entry.heading ? heading++ : row, em, accent, focus, dim);
      row += entry.heading ? 0 : 1;
    }
    ImGui::Dummy(ImVec2(0.0f, em * cheats::kMenuFooterGapEm));
    ImGui::Separator();
    ImGui::PushFont(nullptr, em * cheats::kMenuFooterShare);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + pad);
    ImGui::TextColored(dim, "%s", hint.c_str());
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + pad);
    ImGui::TextColored(dim, "%s", Tr(cheats::kMenuNote));
    ImGui::PopFont();
    ImGui::PopFont();
  }
  ImGui::End();
  ImGui::PopStyleVar(3);
  ImGui::PopStyleColor(2);
}

bool CheatMenuOverlay::Draw(ImGuiIO& io) {
  GateUnfocusedMouse(io);
  TrackKeys();
  if (!close_.requested()) {
    ReadInput();
  }
  if (close_.requested()) {
    if (close_.Step(cheats::MenuInputHeld() || pressed_.any(), ImGui::GetTime())) {
      controls_.finished();
    }
    return true;
  }
  DrawPanel(io);
  return true;
}

}  // namespace crackdown

#pragma once

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "launcher_bug_report.h"
#include "launcher_bug_report_client.h"
#include "imgui_internal.h"
#include "launcher_l10n.h"
#include "trg/launcher.h"

namespace crackdown::report_ui {

inline bool DrawSubmissionResult(trg::Ui& ui, bool uploading, bool sending, const std::string& ticket,
                                 const char* failure, bool remembered) {
    ui.EndRows();
    ui.Spacer(4);
    if (uploading) {
        ui.StatusCard(trg::Status::kBusy, Tr("Uploading the crash report..."),
                      Tr("This can take a little longer than the report itself."));
    } else if (sending) {
        ui.StatusCard(trg::Status::kBusy, Tr("Sending your report..."), Tr("This takes a few seconds."));
    } else if (!ticket.empty()) {
        const std::string id = std::string(Tr("Report ID:")) + " " + ticket;
        ui.StatusCard(trg::Status::kReady, Tr("Report sent successfully"), id.c_str());
        if (ImGui::SmallButton(Tr("Copy report ID"))) {
            ImGui::SetClipboardText(ticket.c_str());
            ui.SetStatus(Tr("Report ID copied."));
        }
        if (!remembered) ui.Help(Tr("The report was sent, but it could not be added to My reports on this PC."));
    } else if (failure) {
        ui.StatusCard(trg::Status::kAttention, Tr("The report was not sent"), failure);
    }
    const bool dismissed = !uploading && !sending && (!ticket.empty() || failure) &&
        ui.ButtonRow(Tr("Dismiss"), Tr("Hide this result."), Tr("Close"));
    ui.EndRows();
    return dismissed;
}

template <typename DrawDetails, typename DrawSummary>
bool DrawTrackedReportRow(trg::Ui& ui, const TrackedBugReport& report, bool open, bool enabled,
                          DrawDetails draw_details, DrawSummary draw_summary) {
    const char* id = report.client_key.empty() ? report.ticket.c_str() : report.client_key.c_str();
    if (report.status != "sending" && open) {
        ui.EndRows();
        ImGui::PushID(id);
        draw_details();
        ui.EndRows();
        ImGui::PopID();
        return false;
    }
    const bool pending = report.status == "sending";
    if (pending) {
        ui.RowLeft(Tr("Sending not confirmed"), report.description.c_str());
    } else {
        draw_summary();
    }
    ui.RowControl();
    ImGui::PushID(id);
    ImGui::BeginDisabled(pending && !enabled);
    const bool clicked = ImGui::Button(Tr(pending ? "Retry send" : "View details"), ImVec2(-FLT_MIN, 0));
    ImGui::EndDisabled();
    ImGui::PopID();
    return clicked;
}

inline ImGuiWindow* CurrentWindow() {
    // rexruntime.dll exports GetCurrentContext() but does not dllimport GImGui.
    ImGuiContext* ctx = ImGui::GetCurrentContext();
    if (!ctx || !ctx->CurrentWindow) return nullptr;
    ctx->CurrentWindow->WriteAccessed = true;
    return ctx->CurrentWindow;
}

inline bool InputTextKeptOnCancel(const char* label, char* buffer, size_t size, const ImVec2& box, ImGuiInputTextFlags flags,
                           ImGuiInputTextCallback callback, void* user_data = nullptr) {
    const ImGuiContext* ctx = ImGui::GetCurrentContext();
    const bool was_active = ctx != nullptr && ctx->ActiveId == ImGui::GetID(label);
    std::string typed;
    if (was_active) {
        typed = buffer;
    }
    const bool changed = ImGui::InputTextMultiline(label, buffer, size, box, flags, callback, user_data);
    if (!was_active || ImGui::IsItemActive() || typed == buffer) {
        return changed;
    }
    std::memcpy(buffer, typed.c_str(), typed.size() + 1);
    return false;
}

inline float SemiboldWidth(trg::Ui& ui, const char* text) {
    ImGui::PushFont(ui.fonts().semibold, trg::layout::kTextLabel);
    const float width = ImGui::CalcTextSize(Tr(text)).x;
    ImGui::PopFont();
    return width;
}

inline void FactLabel(trg::Ui& ui, const char* text) {
    ImGui::PushFont(ui.fonts().semibold, trg::layout::kTextLabel);
    ImGui::TextUnformatted(Tr(text));
    ImGui::PopFont();
}

inline void FactValue(trg::Ui& ui, const std::string& text) {
    ImGui::PushStyleColor(ImGuiCol_Text, ui.theme().dim);
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(text.c_str());
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
}

inline void DrawFactLine(trg::Ui& ui, float left, float right, float y) {
    const float top = std::floor(y);
    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(left, top), ImVec2(right, top + 1.0f), ImGui::GetColorU32(ui.theme().border_row));
}

inline bool DrawLogFacts(trg::Ui& ui, const BugReportLogEntry& log) {
    const float scale = ui.scale();
    const float padding = trg::layout::kInfoGridPadding * scale;
    const std::string written = LogDateText(log.written);
    const std::string size = LogSizeText(log.bytes);
    const float left = ImGui::GetCursorScreenPos().x;
    const float room = ImGui::GetContentRegionAvail().x;
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(0, padding));
    if (!ImGui::BeginTable("##selected_log", 4, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoClip)) {
        ImGui::PopStyleVar();
        return false;
    }
    const float weights[4] = {std::max(SemiboldWidth(ui, "Selected log"), SemiboldWidth(ui, "Size")),
                              std::max(ImGui::CalcTextSize(log.name.c_str()).x, ImGui::CalcTextSize(size.c_str()).x),
                              SemiboldWidth(ui, "Last written"), ImGui::CalcTextSize(written.c_str()).x};
    for (const float weight : weights) ImGui::TableSetupColumn(nullptr, ImGuiTableColumnFlags_WidthStretch, std::max(weight, 1.0f));
    ImGui::TableNextColumn();
    FactLabel(ui, "Selected log");
    ImGui::TableNextColumn();
    FactValue(ui, log.name);
    ImGui::TableNextColumn();
    FactLabel(ui, "Last written");
    ImGui::TableNextColumn();
    FactValue(ui, written);

    ImGui::TableNextColumn();
    const float second_row = ImGui::GetCursorScreenPos().y - padding;
    ImGui::AlignTextToFramePadding();
    FactLabel(ui, "Size");
    ImGui::TableNextColumn();
    ImGui::AlignTextToFramePadding();
    FactValue(ui, size);
    ImGui::TableNextColumn();
    const ImVec2 cell = ImGui::GetCursorScreenPos();
    const float width = std::min(trg::layout::ControlColumnWidth(room, scale), left + room - cell.x);
    ImGui::SetCursorScreenPos(ImVec2(left + room - width, cell.y));
    const bool pressed = ImGui::Button(Tr("View selected log"), ImVec2(width, 0));
    ImGui::EndTable();
    ImGui::PopStyleVar();
    DrawFactLine(ui, left, left + room, second_row);
    DrawFactLine(ui, left, left + room, ImGui::GetItemRectMax().y);
    return pressed;
}


constexpr float kSentReportHeight = 300.0f;
constexpr float kFramePadding = 12.0f;
constexpr float kFrameRounding = 12.0f;
constexpr float kDetailGap = 8.0f;
constexpr float kRefreshPadding = 16.0f;
constexpr float kActionShare = 0.4f;
constexpr float kFactLabelShare = 0.28f, kFactLabelMin = 130.0f, kFactLabelMax = 220.0f;
constexpr float kHeaderRoom = 140.0f;
constexpr float kScrollRatio = 0.1f;
constexpr float kMessagePadding = 12.0f, kMessageBar = 4.0f, kMessageRounding = 8.0f, kMessageGap = 6.0f;
constexpr float kMessageTint = 0.12f, kMessageBorderQuiet = 0.45f, kBadgePadding = 8.0f;
constexpr float kMarkerDot = 3.5f, kMarkerGap = 6.0f;
inline std::string DateText(int64_t milliseconds) {
    return LogDateText(std::time_t(milliseconds / 1000));
}

inline void HelpLine(const ImVec4& color, const std::string& text, bool wrap = false) {
    ImGui::PushFont(nullptr, trg::layout::kTextHelp);
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    if (wrap) ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(text.c_str());
    if (wrap) ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    ImGui::PopFont();
}


inline const char* ReportStatusText(std::string_view status) {
  if (status == "new") return "New";
  if (status == "investigating") return "Investigating";
  if (status == "awaiting_player_test") return "Awaiting player test";
  if (status == "fixed") return "Fixed";
  if (status == "cannot_reproduce") return "Cannot reproduce";
  if (status == "duplicate") return "Duplicate";
  if (status == "closed") return "Closed";
  return nullptr;
}

inline std::string StatusText(const TrackedBugReport& report) {
  const char* status = ReportStatusText(report.status);
  std::string text = status ? Tr(status) : report.status;
  if (report.unavailable) text += " \xC2\xB7 " + std::string(Tr("No longer available"));
  else if (report.unseen && !report.message_unseen) text += " \xC2\xB7 " + std::string(Tr("Updated"));
  return text;
}

inline std::string ReportPreview(std::string text) {
  std::replace(text.begin(), text.end(), '\n', ' ');
  std::replace(text.begin(), text.end(), '\r', ' ');
  return text;
}

inline ImU32 Tint(const ImVec4& color, float alpha) { return ImGui::GetColorU32(ImVec4(color.x, color.y, color.z, color.w * alpha)); }

inline void DrawFrame(trg::Ui& ui, const ImVec2& min, const ImVec2& max) {
    const float scale = ui.scale();
    const trg::Theme& theme = ui.theme();
    const float line = trg::layout::PanelBorderWidth(scale);
    const float rounding = kFrameRounding * scale;
    const ImVec2 outer(std::floor(min.x), std::floor(min.y)), outer_end(std::floor(max.x), std::floor(max.y));
    const ImVec2 inner(outer.x + line, outer.y + line), inner_end(outer_end.x - line, outer_end.y - line);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(outer, outer_end, Tint(theme.border_panel, 1.0f), rounding);
    draw->AddRectFilled(inner, inner_end, Tint(theme.panel, 1.0f), rounding - line);
    draw->AddRectFilled(inner, inner_end, Tint(theme.frame, 0.35f), rounding - line);
}

inline void KeepInView(float top, float scale) {
    const ImVec2 origin = ImGui::GetWindowPos();
    const ImVec2 region_min = ImGui::GetWindowContentRegionMin();
    const ImVec2 region_max = ImGui::GetWindowContentRegionMax();
    if (top < origin.y + region_min.y || top > origin.y + region_max.y - kHeaderRoom * scale) {
        ImGui::SetScrollHereY(kScrollRatio);
    }
}

inline void NewReplyMarker(trg::Ui& ui) {
    const float radius = kMarkerDot * ui.scale();
    ImGui::PushFont(ui.fonts().semibold, trg::layout::kTextHelp);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(at.x + radius, at.y + ImGui::GetTextLineHeight() * 0.5f), radius,
                                                ImGui::GetColorU32(ui.theme().accent));
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + radius * 2.0f + kMarkerGap * ui.scale());
    ImGui::PushStyleColor(ImGuiCol_Text, ui.theme().accent);
    ImGui::TextUnformatted(Tr("New reply"));
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

inline void DrawDeveloperMessage(trg::Ui& ui, const std::string& message, bool fresh) {
    const trg::Theme& theme = ui.theme();
    const float scale = ui.scale();
    const float pad = kMessagePadding * scale, bar = kMessageBar * scale, rounding = kMessageRounding * scale;
    const float width = ImGui::GetContentRegionAvail().x;
    const float text_width = std::max(width - pad * 2.0f - bar, 1.0f);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float left = origin.x + bar + pad;
    ImDrawList* draw = ImGui::GetWindowDrawList();

    ImGui::PushFont(ui.fonts().semibold, trg::layout::kTextHelp);
    const char* badge_text = Tr("New reply");
    const ImVec2 badge_size = ImGui::CalcTextSize(badge_text);
    ImGui::PopFont();
    const ImVec2 badge(badge_size.x + kBadgePadding * 2.0f * scale, badge_size.y + kBadgePadding * 0.5f * scale);

    ImGui::PushFont(ui.fonts().semibold, trg::layout::kTextLabel);
    const char* title = Tr("Message from developer");
    const float title_height = std::max(ImGui::GetTextLineHeight(), fresh ? badge.y : 0.0f);
    ImGui::PopFont();

    ImGui::PushFont(nullptr, trg::layout::kTextBody);
    ImFont* body_font = ImGui::GetFont();
    const float body_size = ImGui::GetFontSize();
    const float text_height = ImGui::CalcTextSize(message.c_str(), nullptr, false, text_width).y;
    ImGui::PopFont();

    const float title_top = origin.y + pad;
    const float text_top = title_top + title_height + kMessageGap * scale;
    const ImVec2 end(origin.x + width, text_top + text_height + pad);
    const float line = trg::layout::PanelBorderWidth(scale);
    const ImVec2 outer(std::floor(origin.x), std::floor(origin.y)), outer_end(std::floor(end.x), std::floor(end.y));

    draw->AddRectFilled(outer, outer_end, Tint(theme.accent, kMessageTint), rounding);
    draw->AddRect(outer, outer_end, Tint(theme.accent, fresh ? 1.0f : kMessageBorderQuiet), rounding, 0, line);
    draw->AddRectFilled(outer, ImVec2(outer.x + bar, outer_end.y), ImGui::GetColorU32(theme.accent), rounding, ImDrawFlags_RoundCornersLeft);

    ImGui::PushFont(ui.fonts().semibold, trg::layout::kTextLabel);
    draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(left, title_top + (title_height - ImGui::GetTextLineHeight()) * 0.5f),
                  ImGui::GetColorU32(theme.accent), title);
    ImGui::PopFont();
    if (fresh) {
        const ImVec2 badge_min(origin.x + width - pad - badge.x, title_top + (title_height - badge.y) * 0.5f);
        draw->AddRectFilled(badge_min, ImVec2(badge_min.x + badge.x, badge_min.y + badge.y), ImGui::GetColorU32(theme.accent), badge.y * 0.5f);
        ImGui::PushFont(ui.fonts().semibold, trg::layout::kTextHelp);
        draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(),
                      ImVec2(badge_min.x + kBadgePadding * scale, badge_min.y + (badge.y - badge_size.y) * 0.5f),
                      ImGui::GetColorU32(theme.on_accent), badge_text);
        ImGui::PopFont();
    }
    draw->AddText(body_font, body_size, ImVec2(left, text_top), ImGui::GetColorU32(theme.text), message.c_str(), nullptr, text_width);
    ImGui::Dummy(ImVec2(width, end.y - origin.y));
}

inline void QuestionLabel(trg::Ui& ui, const char* text) {
    ImGui::PushFont(ui.fonts().semibold, trg::layout::kTextLabel);
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(Tr(text));
    ImGui::PopTextWrapPos();
    ImGui::PopFont();
}

inline float ButtonWidth(const char* label) { return ImGui::CalcTextSize(Tr(label)).x + ImGui::GetStyle().FramePadding.x * 2.0f; }

inline void DrawSummary(trg::Ui& ui, const TrackedBugReport& report, std::string& toggled) {
    const float scale = ui.scale();
    const ImGuiStyle& style = ImGui::GetStyle();
    const float room = ImGui::GetContentRegionAvail().x;
    const float action = std::min(trg::layout::ControlColumnWidth(room, scale), room * kActionShare);
    if (!ImGui::BeginTable("##summary", 2, ImGuiTableFlags_SizingStretchProp)) return;
    ImGui::TableSetupColumn("summary", ImGuiTableColumnFlags_WidthStretch, 1.0f);
    ImGui::TableSetupColumn("action", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoResize, action);
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    const float top = ImGui::GetCursorPosY();
    ImGui::PushFont(ui.fonts().semibold, trg::layout::kTextLabel);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(style.ItemSpacing.x, trg::layout::kLabelGap * scale));
    ImGui::PushStyleColor(ImGuiCol_Text, ui.theme().text);
    ImGui::TextUnformatted(report.ticket.c_str());
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    ImGui::PopFont();
    HelpLine(ui.theme().dim, ReportPreview(report.description), true);
    HelpLine(ui.theme().accent, StatusText(report), true);
    HelpLine(ui.theme().dim, DateText(report.submitted_at), true);
    const float height = ImGui::GetCursorPosY() - style.ItemSpacing.y - top;
    ImGui::TableSetColumnIndex(1);
    const float spare = height - ImGui::GetFrameHeight();
    if (spare > 0.0f) ImGui::SetCursorPosY(ImGui::GetCursorPosY() + spare * 0.5f);
    if (ImGui::Button(Tr("Hide details"), ImVec2(-FLT_MIN, 0))) toggled = report.ticket;
    ImGui::EndTable();
}

inline void Fact(trg::Ui& ui, const char* label, const std::string& value, bool emphasized = false) {
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    ImGui::PushFont(ui.fonts().semibold, trg::layout::kTextBody);
    ImGui::TextUnformatted(Tr(label));
    ImGui::PopFont();
    ImGui::TableSetColumnIndex(1);
    ImGui::PushStyleColor(ImGuiCol_Text, emphasized ? ui.theme().text : ui.theme().dim);
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(value.c_str());
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
}

inline void DrawFacts(trg::Ui& ui, const TrackedBugReport& report) {
    const float scale = ui.scale();
    const float labels = std::clamp(ImGui::GetContentRegionAvail().x * kFactLabelShare, kFactLabelMin * scale, kFactLabelMax * scale);
    if (!ImGui::BeginTable("##facts", 2, ImGuiTableFlags_SizingStretchProp)) return;
    ImGui::TableSetupColumn("label", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoResize, labels);
    ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch, 1.0f);
    const char* status = ReportStatusText(report.status);
    Fact(ui, "Report ID", report.ticket);
    Fact(ui, "Submitted", DateText(report.submitted_at));
    Fact(ui, "Description", report.description);
    Fact(ui, "Selected log", report.log_file);
    Fact(ui, "Game build", report.game_build);
    Fact(ui, "Launcher version", report.launcher_version);
    Fact(ui, "Status", status ? Tr(status) : report.status);
    Fact(ui, "Status updated", DateText(report.status_updated_at));
    if (report.status == "fixed" && !report.fixed_version.empty()) Fact(ui, "Fixed in version", report.fixed_version, true);
    ImGui::EndTable();
}

inline bool ConfirmRemoval(trg::Ui& ui) {
    const float scale = ui.scale();
    if (ImGui::Button(Tr("Remove from this PC"))) ImGui::OpenPopup("##remove");
    bool confirmed = false;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24 * scale, 20 * scale));
    const bool open = ImGui::BeginPopupModal("##remove", nullptr,
                                             ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleVar();
    if (!open) return false;
    ImGui::PushFont(ui.fonts().semibold, 0.0f);
    ImGui::TextUnformatted(Tr("Remove this report from this PC?"));
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(320 * scale, 6 * scale));
    if (ui.AccentButton(Tr("Remove"), ImVec2(150 * scale, 0))) {
        confirmed = true;
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button(Tr("Cancel"), ImVec2(150 * scale, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    return confirmed;
}


}  // namespace crackdown::report_ui

#include "localization/xur_menu.h"

#include <array>
#include <string_view>

#include "localization/xur_text.h"

namespace crackdown::localization {
namespace {

constexpr std::string_view kSystemLink = "host_joinSystemLink";

// The shipped order, top to bottom, and the Up/Down targets of each entry (the list wraps).
struct Entry {
  std::string_view id;
  std::string_view up;
  std::string_view down;
};
constexpr std::array<Entry, 5> kEntries = {{
    {"inviteFriendButton", "host_joinSystemLink", "joinFriendButton"},
    {"joinFriendButton", "inviteFriendButton", "invitePlayerButton"},
    {"invitePlayerButton", "joinFriendButton", "JoinPlayerButton"},
    {"JoinPlayerButton", "invitePlayerButton", "host_joinSystemLink"},
    {"host_joinSystemLink", "JoinPlayerButton", "inviteFriendButton"},
}};

// The first row and the row distance of the game's other two-button popups (quick and custom match, System Link host
// and join); the shipped scene packs five rows 40.3 apart from 310.3.
constexpr float kFirstRow = 320.6f;
constexpr float kRowDistance = 47.0f;
constexpr float kOffCanvas = 4000.0f;

void PutBe16(std::vector<uint8_t>& d, size_t p, uint16_t v) {
  d[p] = uint8_t(v >> 8);
  d[p + 1] = uint8_t(v);
}

}  // namespace

std::optional<std::vector<uint8_t>> RemoveSystemLinkEntry(std::span<const uint8_t> xur) {
  const std::vector<XurElement> elements = ReadXurElements(xur);
  std::array<const XurElement*, kEntries.size()> found{};
  for (size_t i = 0; i < kEntries.size(); ++i) {
    for (const XurElement& element : elements) {
      if (element.id != kEntries[i].id) {
        continue;
      }
      if (found[i]) {
        return std::nullopt;
      }
      found[i] = &element;
    }
    const XurElement* e = found[i];
    if (!e || e->class_name != "XuiNavButton" || e->nav_up != kEntries[i].up || e->nav_down != kEntries[i].down ||
        !e->nav_up_offset || !e->nav_down_offset || !e->position_offset) {
      return std::nullopt;
    }
  }
  const XurElement& first = *found.front();
  const XurElement& last_kept = *found[found.size() - 2];

  std::vector<uint8_t> relinked(xur.begin(), xur.end());
  PutBe16(relinked, first.nav_up_offset, last_kept.id_index);
  PutBe16(relinked, last_kept.nav_down_offset, first.id_index);

  std::vector<XurGeometryEdit> moves;
  for (size_t i = 0; i < kEntries.size(); ++i) {
    XurGeometryEdit move;
    move.position_offset = found[i]->position_offset;
    move.x = found[i]->x;
    move.y = kEntries[i].id == kSystemLink ? kOffCanvas : kFirstRow + kRowDistance * float(i);
    moves.push_back(move);
  }
  return RewriteXurGeometry(relinked, moves);
}

}  // namespace crackdown::localization

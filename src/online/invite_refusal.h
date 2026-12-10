#pragma once

#include <string_view>

namespace crackdown::online {

// A refusal that retrying the same invitation cannot change: the players' game or content differ, or the friend is not in
// the game or not a friend.
inline bool IsPermanentInviteRefusal(std::string_view code) {
  return code == "version_mismatch" || code == "content_missing" || code == "content_mismatch" ||
         code == "getting_busy_mismatch" || code == "content_unknown" || code == "content_unverified" ||
         code == "not_in_game" || code == "not_friends";
}

}  // namespace crackdown::online

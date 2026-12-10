#pragma once

#include <string>

#include "cheats.h"

namespace crackdown::cheats {

// Writes every cheat in the store Off (false, or 0 for a multiplier or map choice) and returns whether any was on.
// Online Play calls this on the player's file and on the launcher's pending values, so a cheat that was on stays Off
// after Online Play is turned Off. A store is anything with Get(key, default) and Set(key, value).
template <typename Store>
bool TurnOffSavedCheats(Store& settings) {
  bool changed = false;
  for (const CheatInfo& cheat : kCheats) {
    const std::string value = settings.Get(cheat.key, "");
    if (!value.empty() && value != "false" && value != "0") {
      settings.Set(cheat.key, cheat.kind == Kind::Toggle ? "false" : "0");
      changed = true;
    }
  }
  return changed;
}

}  // namespace crackdown::cheats

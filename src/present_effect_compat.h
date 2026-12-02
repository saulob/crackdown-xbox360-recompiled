#pragma once

#include <algorithm>
#include <utility>

#include <rex/cvar.h>
#include <rex/logging.h>

namespace crackdown {

inline void InstallPresentEffectCompatibility() {
  auto& flags = rex::cvar::GetRegistry();
  const auto flag = std::ranges::find(flags, "present_effect", &rex::cvar::FlagEntry::name);
  if (flag == flags.end() || flag->constraints.allowed_values.size() != 1 ||
      flag->constraints.allowed_values.front() != "bilinear") return;

  constexpr std::string_view kFidelityFxEffects[] = {"cas", "fsr", "fsr2", "fsr3"};
  for (const std::string_view effect : kFidelityFxEffects) {
    flag->constraints.allowed_values.emplace_back(effect);
  }
  flag->setter = [set = std::move(flag->setter)](std::string_view value) {
    if (value == "cas" || value == "fsr" || value == "fsr2" || value == "fsr3") {
      REXLOG_INFO("Present effect {} is unavailable in this runtime; using bilinear for this session.", value);
      value = "bilinear";
    }
    return set(value);
  };
}

}  // namespace crackdown

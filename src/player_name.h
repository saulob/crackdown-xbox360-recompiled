#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace crackdown {

inline constexpr char kLocalPlayerNameKey[] = "local_player_1_name";
inline constexpr char kDefaultLocalPlayerName[] = "User";
inline constexpr size_t kPlayerNameMaxBytes = 15;

enum class PlayerNameValidation {
  kOk,
  kEmpty,
  kTooLong,
  kInvalidUtf8,
  kControlChar,
};

inline size_t PlayerNameUtf8SeqLen(std::string_view text, uint32_t* code_point) {
  if (text.empty()) {
    return 0;
  }
  const auto byte = [&](size_t i) { return static_cast<uint8_t>(text[i]); };
  size_t length = 0;
  uint32_t value = 0;
  uint32_t minimum = 0;
  if (byte(0) < 0x80) {
    *code_point = byte(0);
    return 1;
  } else if ((byte(0) & 0xE0) == 0xC0) {
    length = 2;
    value = byte(0) & 0x1F;
    minimum = 0x80;
  } else if ((byte(0) & 0xF0) == 0xE0) {
    length = 3;
    value = byte(0) & 0x0F;
    minimum = 0x800;
  } else if ((byte(0) & 0xF8) == 0xF0) {
    length = 4;
    value = byte(0) & 0x07;
    minimum = 0x10000;
  } else {
    return 0;
  }
  if (text.size() < length) {
    return 0;
  }
  for (size_t i = 1; i < length; ++i) {
    if ((byte(i) & 0xC0) != 0x80) {
      return 0;
    }
    value = (value << 6) | (byte(i) & 0x3F);
  }
  if (value < minimum || value > 0x10FFFF || (value >= 0xD800 && value <= 0xDFFF)) {
    return 0;
  }
  *code_point = value;
  return length;
}

inline PlayerNameValidation ValidatePlayerName(std::string_view text) {
  if (text.empty()) {
    return PlayerNameValidation::kEmpty;
  }
  size_t utf16_units = 0;
  size_t offset = 0;
  while (offset < text.size()) {
    uint32_t cp = 0;
    const size_t step = PlayerNameUtf8SeqLen(text.substr(offset), &cp);
    if (!step) {
      return PlayerNameValidation::kInvalidUtf8;
    }
    if (cp < 0x20 || cp == 0x7F || (cp >= 0x80 && cp <= 0x9F)) {
      return PlayerNameValidation::kControlChar;
    }
    utf16_units += cp > 0xFFFF ? 2 : 1;
    offset += step;
  }
  if (text.size() > kPlayerNameMaxBytes || utf16_units > kPlayerNameMaxBytes) {
    return PlayerNameValidation::kTooLong;
  }
  return PlayerNameValidation::kOk;
}

inline std::string_view TrimPlayerName(std::string_view raw) {
  while (!raw.empty() && raw.front() == ' ') {
    raw.remove_prefix(1);
  }
  while (!raw.empty() && raw.back() == ' ') {
    raw.remove_suffix(1);
  }
  return raw;
}

inline bool NormalizePlayerName(std::string_view raw, std::string* out) {
  raw = TrimPlayerName(raw);
  if (ValidatePlayerName(raw) != PlayerNameValidation::kOk) {
    return false;
  }
  if (out) {
    out->assign(raw);
  }
  return true;
}

inline std::string DisplayPlayerName(std::string_view configured) {
  std::string normalized;
  if (NormalizePlayerName(configured, &normalized)) {
    return normalized;
  }
  return kDefaultLocalPlayerName;
}

inline std::string AcceptPlayerNameEdit(std::string_view previous, std::string_view proposed,
                                        PlayerNameValidation* result = nullptr) {
  const PlayerNameValidation status =
      proposed.empty() ? PlayerNameValidation::kOk : ValidatePlayerName(proposed);
  if (result) {
    *result = status;
  }
  return std::string(status == PlayerNameValidation::kOk ? proposed : previous);
}

}  // namespace crackdown

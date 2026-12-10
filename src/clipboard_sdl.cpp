#include <SDL3/SDL.h>

#include "clipboard.h"

namespace crackdown {

ClipboardText ReadClipboardText(void*, const ClipboardLog&) {
  if (!SDL_HasClipboardText()) return {ClipboardText::Kind::kEmpty, {}};
  SDL_ClearError();
  char* text = SDL_GetClipboardText();
  if (!text) return {ClipboardText::Kind::kError, SDL_GetError()};
  std::string copy(text);
  SDL_free(text);
  if (copy.empty()) {
    const std::string error = SDL_GetError();
    return error.empty() ? ClipboardText{ClipboardText::Kind::kEmpty, {}} : ClipboardText{ClipboardText::Kind::kError, error};
  }
  return {ClipboardText::Kind::kText, copy};
}

bool WriteClipboardText(void*, const std::string& text, const ClipboardLog& log) {
  if (SDL_SetClipboardText(text.c_str())) return true;
  log("online clipboard set failed error=" + std::string(SDL_GetError()));
  return false;
}

}  // namespace crackdown

#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace rex::filesystem {
class IFileSystem;
}
namespace rex::hid {
class IInputSystem;
}

namespace crackdown {

// The folder the title reads as Local\<guest_folder>: `source` holds its files (the game's own language folder, or the
// prepared Brazilian Portuguese one), `cache_name` names the built font's cache folder.
struct GlyphLanguageFolder {
  std::string guest_folder;
  std::string cache_name;
  std::filesystem::path source;
  // Link only the two font files instead of redirecting the whole folder; the title keeps listing the original one.
  bool files_only = false;
};

// Modern button glyphs. Before the title starts, builds a copy of the language's font (Crackdown_Font.abc and .dds in
// `language.source`) with the atlas upscaled 2x, the 40 controller button glyphs replaced from glyphs\button_glyphs.dds
// next to the executable, and keyboard prompts for the current keybinds in the atlas's free rows. The copy is cached
// in <user data>\4D5307DC\glyphs\<cache_name> with the rest of the source folder, and the title's language folder is
// pointed at it; the game files stay untouched. Any failure leaves the original font in place and returns false.
// `file_system` is the title's guest file system (mount and link calls before launch); `input` is kept for the device
// check in UpdateButtonGlyphs and must outlive the title.
bool InstallGlyphOverlay(rex::filesystem::IFileSystem& file_system, rex::hid::IInputSystem* input,
                         const GlyphLanguageFolder& language, const std::filesystem::path& user_data_root);

// Game thread, once per frame: while keyboard and mouse is the device in use, the button glyphs show its keys, and
// the controller glyphs come back with a pad.
void UpdateButtonGlyphs(uint8_t* base);

}  // namespace crackdown

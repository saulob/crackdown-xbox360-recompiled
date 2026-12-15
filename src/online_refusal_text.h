#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace crackdown {

// The bundled fonts the runtime's overlays merge (SDK ImGui host): Latin Extended-A from the text font, and Japanese,
// Korean and Chinese from the CJK subset, which tools/make-cjk-font.py builds to hold every character of this table.
inline constexpr char kNoticeTextFont[] = "LiberationSans-Regular.ttf";
inline constexpr char kNoticeCjkFont[] = "NotoSansCJKjp-Regular-Subset.otf";

// Which scripts the in-game notice font draws beyond Latin-1.
struct NoticeFont {
  bool latin_extended = false;
  bool cjk = false;
};

// Whether the font can draw every character of the UTF-8 text.
bool NoticeFontCovers(std::string_view utf8, const NoticeFont& font);

// The language's own text for a reason code, whatever the font; null for an unknown code or language.
const char* RefusalText(std::string_view code, std::string_view language_key);

// The notice for a refusal reason code in the game language `language_key` (en-US, fr-FR, ... pt-BR). The language's own
// text when the font can draw it, English otherwise; empty for a code that has no notice.
std::string RefusalNotice(std::string_view code, std::string_view language_key, const NoticeFont& font);

// Shows the refusal notice in the game language; only content, version, online availability and ended-game reasons have one.
void ShowOnlineRefusal(std::string_view code);

// Whether a refusal notice is worth showing again: the game resends an invitation that failed for a transient reason, so
// the same reason for the same friend stays quiet for kRefusalRepeatSeconds once shown.
class RefusalRepeatGate {
 public:
  static constexpr double kRefusalRepeatSeconds = 30.0;
  bool Admit(std::string_view player, std::string_view code, double now_seconds);

 private:
  std::string last_key_;
  double last_at_ = 0;
  bool shown_ = false;
};

// The notice for a refused invitation: the table's text, else the service message in the game language when the font
// can draw it, else the English message.
std::string InviteRefusalNotice(std::string_view code, std::string_view language_key, const NoticeFont& font);

// Shows the notice of a refused invitation. A permanent refusal is always shown: the title does not resend it, so each is
// a new attempt; a transient one at most once per friend and reason in a row.
void ShowInviteRefusal(std::string_view player, std::string_view code);

// The notice font the runtime builds from the fonts in `folder`.
NoticeFont NoticeFontIn(const std::filesystem::path& folder);

// The notice font of this machine, as the runtime builds it.
NoticeFont CurrentNoticeFont();

}  // namespace crackdown

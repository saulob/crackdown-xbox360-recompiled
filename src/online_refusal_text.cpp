#include "online_refusal_text.h"

#include "launcher_l10n.h"
#include "notice_overlay.h"
#include "online/invite_refusal.h"
#include "online/protocol.h"
#include "platform.h"

#include <array>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <string_view>

namespace crackdown {
namespace {

constexpr std::string_view kCodes[] = {"version_mismatch",      "content_missing", "content_mismatch",
                                       "getting_busy_mismatch", "content_unknown", "content_unverified"};

struct LanguageText {
  std::string_view key;
  std::array<const char*, std::size(kCodes)> text;
};

constexpr LanguageText kTexts[] = {
    {"en-US",
     {"Game versions do not match.",
      "The session needs DLC you do not have.",
      "You have DLC the session does not use.",
      "Getting Busy differs between players.",
      "The session does not list its DLC.",
      "Your DLC could not be verified."}},
    {"fr-FR",
     {"Les versions du jeu ne correspondent pas.",
      "La session exige un DLC que vous n'avez pas.",
      "Vous avez un DLC que la session n'utilise pas.",
      "Getting Busy diff\xC3\xA8re entre les joueurs.",
      "La session n'indique pas ses DLC.",
      "Impossible de v\xC3\xA9rifier votre DLC."}},
    {"de-DE",
     {"Die Spielversionen stimmen nicht \xC3\xBC""berein.",
      "Die Sitzung braucht DLC, den du nicht hast.",
      "Du hast DLC, den die Sitzung nicht nutzt.",
      "Getting Busy unterscheidet sich zwischen den Spielern.",
      "Die Sitzung nennt ihre DLC nicht.",
      "Dein DLC konnte nicht \xC3\xBC""berpr\xC3\xBC""ft werden."}},
    {"it-IT",
     {"Le versioni del gioco non corrispondono.",
      "La sessione richiede DLC che non possiedi.",
      "Hai DLC che la sessione non usa.",
      "Getting Busy \xC3\xA8 diverso tra i giocatori.",
      "La sessione non indica i propri DLC.",
      "Impossibile verificare i tuoi DLC."}},
    {"es-ES",
     {"Las versiones del juego no coinciden.",
      "La sesi\xC3\xB3n necesita DLC que no tienes.",
      "Tienes DLC que la sesi\xC3\xB3n no usa.",
      "Getting Busy es distinto entre los jugadores.",
      "La sesi\xC3\xB3n no indica sus DLC.",
      "No se pudo verificar tu DLC."}},
    {"es-LA",
     {"Las versiones del juego no coinciden.",
      "La sesi\xC3\xB3n necesita DLC que no tienes.",
      "Tienes DLC que la sesi\xC3\xB3n no usa.",
      "Getting Busy es distinto entre los jugadores.",
      "La sesi\xC3\xB3n no indica sus DLC.",
      "No se pudo verificar tu DLC."}},
    {"cs-CZ",
     {"Verze hry se neshoduj\xC3\xAD.",
      "Relace vy\xC5\xBE""aduje DLC, kter\xC3\xA9 nem\xC3\xA1\xC5\xA1.",
      "M\xC3\xA1\xC5\xA1 DLC, kter\xC3\xA9 relace nepou\xC5\xBE\xC3\xADv\xC3\xA1.",
      "Getting Busy se mezi hr\xC3\xA1\xC4\x8Di li\xC5\xA1\xC3\xAD.",
      "Relace neuv\xC3\xA1""d\xC3\xAD sv\xC3\xA1 DLC.",
      "Tv\xC3\xA9 DLC se nepoda\xC5\x99ilo ov\xC4\x9B\xC5\x99it."}},
    {"pl-PL",
     {"Wersje gry nie s\xC4\x85 zgodne.",
      "Sesja wymaga DLC, kt\xC3\xB3rego nie masz.",
      "Masz DLC, kt\xC3\xB3rego sesja nie u\xC5\xBCywa.",
      "Getting Busy r\xC3\xB3\xC5\xBCni si\xC4\x99 mi\xC4\x99""dzy graczami.",
      "Sesja nie podaje swoich DLC.",
      "Nie uda\xC5\x82o si\xC4\x99 zweryfikowa\xC4\x87 twojego DLC."}},
    {"hu-HU",
     {"A j\xC3\xA1t\xC3\xA9kverzi\xC3\xB3k nem egyeznek.",
      "A munkamenethez olyan DLC kell, ami n\xC3\xA1lad nincs.",
      "Van egy DLC-d, amit a munkamenet nem haszn\xC3\xA1l.",
      "A Getting Busy elt\xC3\xA9r a j\xC3\xA1t\xC3\xA9kosok k\xC3\xB6z\xC3\xB6tt.",
      "A munkamenet nem jelzi a DLC-it.",
      "A DLC-det nem siker\xC3\xBClt ellen\xC5\x91rizni."}},
    {"ja-JP",
     {"\xE3\x82\xB2\xE3\x83\xBC\xE3\x83\xA0\xE3\x81\xAE\xE3\x83\x90\xE3\x83\xBC\xE3\x82\xB8\xE3\x83\xA7\xE3\x83\xB3\xE3\x81\x8C\xE4\xB8\x80\xE8\x87\xB4\xE3\x81\x97\xE3\x81\xBE\xE3\x81\x9B\xE3\x82\x93\xE3\x80\x82",
      "\xE3\x82\xBB\xE3\x83\x83\xE3\x82\xB7\xE3\x83\xA7\xE3\x83\xB3\xE3\x81\xAB\xE5\xBF\x85\xE8\xA6\x81\xE3\x81\xAA""DLC\xE3\x81\x8C\xE3\x81\x82\xE3\x82\x8A\xE3\x81\xBE\xE3\x81\x9B\xE3\x82\x93\xE3\x80\x82",
      "\xE3\x82\xBB\xE3\x83\x83\xE3\x82\xB7\xE3\x83\xA7\xE3\x83\xB3\xE3\x81\x8C\xE4\xBD\xBF\xE7\x94\xA8\xE3\x81\x97\xE3\x81\xA6\xE3\x81\x84\xE3\x81\xAA\xE3\x81\x84""DLC\xE3\x81\x8C\xE3\x81\x82\xE3\x82\x8A\xE3\x81\xBE\xE3\x81\x99\xE3\x80\x82",
      "Getting Busy\xE3\x81\xAE\xE8\xA8\xAD\xE5\xAE\x9A\xE3\x81\x8C\xE3\x83\x97\xE3\x83\xAC\xE3\x82\xA4\xE3\x83\xA4\xE3\x83\xBC\xE9\x96\x93\xE3\x81\xA7\xE7\x95\xB0\xE3\x81\xAA\xE3\x82\x8A\xE3\x81\xBE\xE3\x81\x99\xE3\x80\x82",
      "\xE3\x82\xBB\xE3\x83\x83\xE3\x82\xB7\xE3\x83\xA7\xE3\x83\xB3\xE3\x81\x8C\xE4\xBD\xBF\xE7\x94\xA8\xE3\x81\x99\xE3\x82\x8B""DLC\xE3\x81\x8C\xE4\xB8\x8D\xE6\x98\x8E\xE3\x81\xA7\xE3\x81\x99\xE3\x80\x82",
      "DLC\xE3\x82\x92\xE7\xA2\xBA\xE8\xAA\x8D\xE3\x81\xA7\xE3\x81\x8D\xE3\x81\xBE\xE3\x81\x9B\xE3\x82\x93\xE3\x81\xA7\xE3\x81\x97\xE3\x81\x9F\xE3\x80\x82"}},
    {"ko-KR",
     {"\xEA\xB2\x8C\xEC\x9E\x84 \xEB\xB2\x84\xEC\xA0\x84\xEC\x9D\xB4 \xEC\x9D\xBC\xEC\xB9\x98\xED\x95\x98\xEC\xA7\x80 \xEC\x95\x8A\xEC\x8A\xB5\xEB\x8B\x88\xEB\x8B\xA4.",
      "\xEC\x84\xB8\xEC\x85\x98\xEC\x97\x90 \xED\x95\x84\xEC\x9A\x94\xED\x95\x9C DLC\xEA\xB0\x80 \xEC\x97\x86\xEC\x8A\xB5\xEB\x8B\x88\xEB\x8B\xA4.",
      "\xEC\x84\xB8\xEC\x85\x98\xEC\x9D\xB4 \xEC\x82\xAC\xEC\x9A\xA9\xED\x95\x98\xEC\xA7\x80 \xEC\x95\x8A\xEB\x8A\x94 DLC\xEA\xB0\x80 \xEC\x9E\x88\xEC\x8A\xB5\xEB\x8B\x88\xEB\x8B\xA4.",
      "Getting Busy \xEC\x84\xA4\xEC\xA0\x95\xEC\x9D\xB4 \xED\x94\x8C\xEB\xA0\x88\xEC\x9D\xB4\xEC\x96\xB4\xEB\xA7\x88\xEB\x8B\xA4 \xEB\x8B\xA4\xEB\xA6\x85\xEB\x8B\x88\xEB\x8B\xA4.",
      "\xEC\x84\xB8\xEC\x85\x98\xEC\x9D\xB4 \xEC\x82\xAC\xEC\x9A\xA9\xED\x95\x98\xEB\x8A\x94 DLC\xEB\xA5\xBC \xEC\x95\x8C \xEC\x88\x98 \xEC\x97\x86\xEC\x8A\xB5\xEB\x8B\x88\xEB\x8B\xA4.",
      "DLC\xEB\xA5\xBC \xED\x99\x95\xEC\x9D\xB8\xED\x95\xA0 \xEC\x88\x98 \xEC\x97\x86\xEC\x8A\xB5\xEB\x8B\x88\xEB\x8B\xA4."}},
    {"zh-TW",
     {"\xE9\x81\x8A\xE6\x88\xB2\xE7\x89\x88\xE6\x9C\xAC\xE4\xB8\x8D\xE7\x9B\xB8\xE7\xAC\xA6\xE3\x80\x82",
      "\xE6\xAD\xA4\xE5\xB7\xA5\xE4\xBD\x9C\xE9\x9A\x8E\xE6\xAE\xB5\xE9\x9C\x80\xE8\xA6\x81\xE4\xBD\xA0\xE6\xB2\x92\xE6\x9C\x89\xE7\x9A\x84 DLC\xE3\x80\x82",
      "\xE4\xBD\xA0\xE6\x9C\x89\xE6\xAD\xA4\xE5\xB7\xA5\xE4\xBD\x9C\xE9\x9A\x8E\xE6\xAE\xB5\xE6\xB2\x92\xE6\x9C\x89\xE4\xBD\xBF\xE7\x94\xA8\xE7\x9A\x84 DLC\xE3\x80\x82",
      "\xE7\x8E\xA9\xE5\xAE\xB6\xE4\xB9\x8B\xE9\x96\x93\xE7\x9A\x84 Getting Busy \xE8\xA8\xAD\xE5\xAE\x9A\xE4\xB8\x8D\xE5\x90\x8C\xE3\x80\x82",
      "\xE6\xAD\xA4\xE5\xB7\xA5\xE4\xBD\x9C\xE9\x9A\x8E\xE6\xAE\xB5\xE6\x9C\xAA\xE8\xAA\xAA\xE6\x98\x8E\xE4\xBD\xBF\xE7\x94\xA8\xE7\x9A\x84 DLC\xE3\x80\x82",
      "\xE7\x84\xA1\xE6\xB3\x95\xE9\xA9\x97\xE8\xAD\x89\xE4\xBD\xA0\xE7\x9A\x84 DLC\xE3\x80\x82"}},
    {"pt-BR",
     {"As vers\xC3\xB5""es do jogo n\xC3\xA3o s\xC3\xA3o iguais.",
      "A sess\xC3\xA3o precisa de DLC que voc\xC3\xAA n\xC3\xA3o tem.",
      "Voc\xC3\xAA tem DLC que a sess\xC3\xA3o n\xC3\xA3o usa.",
      "Getting Busy \xC3\xA9 diferente entre os jogadores.",
      "A sess\xC3\xA3o n\xC3\xA3o informa seus DLC.",
      "N\xC3\xA3o foi poss\xC3\xADvel verificar seu DLC."}},
};

size_t CodeIndex(std::string_view code) {
  for (size_t i = 0; i < std::size(kCodes); ++i) {
    if (kCodes[i] == code) return i;
  }
  return std::size(kCodes);
}

// The next code point of well-formed UTF-8; the table is ours, so malformed input counts as uncovered.
bool NextCodePoint(std::string_view text, size_t& at, char32_t& out) {
  const unsigned char lead = static_cast<unsigned char>(text[at]);
  const size_t length = lead < 0x80 ? 1 : (lead >> 5) == 0x6 ? 2 : (lead >> 4) == 0xE ? 3 : (lead >> 3) == 0x1E ? 4 : 0;
  if (length == 0 || at + length > text.size()) return false;
  char32_t value = length == 1 ? lead : lead & (0xFF >> (length + 1));
  for (size_t i = 1; i < length; ++i) {
    const unsigned char next = static_cast<unsigned char>(text[at + i]);
    if ((next & 0xC0) != 0x80) return false;
    value = (value << 6) | (next & 0x3F);
  }
  out = value;
  at += length;
  return true;
}

bool CjkRange(char32_t c) {
  return (c >= 0x3000 && c <= 0x30FF) || (c >= 0x3130 && c <= 0x318F) || (c >= 0x4E00 && c <= 0x9FFF) ||
         (c >= 0xAC00 && c <= 0xD7A3) || (c >= 0xFF00 && c <= 0xFFEF);
}

}  // namespace

bool NoticeFontCovers(std::string_view utf8, const NoticeFont& font) {
  for (size_t at = 0; at < utf8.size();) {
    char32_t c = 0;
    if (!NextCodePoint(utf8, at, c)) return false;
    if (c >= 0x20 && c <= 0xFF) continue;
    if (!(font.latin_extended && c >= 0x100 && c <= 0x17F) && !(font.cjk && CjkRange(c))) return false;
  }
  return true;
}

const char* RefusalText(std::string_view code, std::string_view language_key) {
  const size_t index = CodeIndex(code);
  if (index == std::size(kCodes)) return nullptr;
  for (const LanguageText& language : kTexts) {
    if (language.key == language_key) return language.text[index];
  }
  return nullptr;
}

std::string RefusalNotice(std::string_view code, std::string_view language_key, const NoticeFont& font) {
  const char* english = RefusalText(code, "en-US");
  if (!english) return {};
  const char* own = RefusalText(code, language_key);
  return own && NoticeFontCovers(own, font) ? own : english;
}

void ShowOnlineRefusal(std::string_view code) {
  const std::string text = RefusalNotice(code, ActiveLanguageKey(), CurrentNoticeFont());
  if (!text.empty()) ShowNotice(text);
}

bool RefusalRepeatGate::Admit(std::string_view player, std::string_view code, double now_seconds) {
  const std::string key = std::string(player) + '|' + std::string(code);
  if (shown_ && last_key_ == key && now_seconds - last_at_ < kRefusalRepeatSeconds) return false;
  shown_ = true;
  last_key_ = key;
  last_at_ = now_seconds;
  return true;
}

std::string InviteRefusalNotice(std::string_view code, std::string_view language_key, const NoticeFont& font) {
  std::string text = RefusalNotice(code, language_key, font);
  if (!text.empty()) return text;
  const std::string english = online::DescribeServiceError(std::string(code));
  const std::string own = TrMessage(english);
  return NoticeFontCovers(own, font) ? own : english;
}

void ShowInviteRefusal(std::string_view player, std::string_view code) {
  static std::mutex gate_mutex;
  static RefusalRepeatGate gate;
  const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
  {
    std::lock_guard<std::mutex> lock(gate_mutex);
    if (!online::IsPermanentInviteRefusal(code) && !gate.Admit(player, code, now)) return;
  }
  ShowNotice(InviteRefusalNotice(code, ActiveLanguageKey(), CurrentNoticeFont()));
}

NoticeFont NoticeFontIn(const std::filesystem::path& folder) {
  std::error_code ec;
  NoticeFont font;
  font.latin_extended = !folder.empty() && std::filesystem::is_regular_file(folder / kNoticeTextFont, ec);
  font.cjk = !folder.empty() && std::filesystem::is_regular_file(folder / kNoticeCjkFont, ec);
  return font;
}

NoticeFont CurrentNoticeFont() { return NoticeFontIn(BundledFontFolder()); }

}  // namespace crackdown

#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "localization/text_catalog.h"
#include "localization/xur_layout.h"

// Brazilian Portuguese copies of the English text containers, built from the player's own files and the embedded
// catalogs. Records without a matching row keep the English; nothing else in a container changes.
namespace crackdown::localization {

struct BuiltResource {
  std::vector<uint8_t> bytes;
  ApplyStats stats;
  XurLayoutStats layout;
};

// GameStrings.str (kGameStrings) or GameStrings_DLC.str (kGameStringsDlc).
std::optional<BuiltResource> BuildStringTable(std::span<const uint8_t> english, const Catalog& catalog);

// Subtitle.xzp: the text of each <dialog>; timing, styles and comments stay.
std::optional<BuiltResource> BuildSubtitles(std::span<const uint8_t> english, const Catalog& catalog);

// XUIFrontEnd/Scene.xzp (or a DLC Scene_CommonDLC.xzp): scene string tables and credits headings. `spanish_scene`, the
// player's es-ES Scene.xzp, gives the "ELIMINADO" stamp, which reads the same in Portuguese, when its bytes are the
// known ones.
std::optional<BuiltResource> BuildScene(std::span<const uint8_t> english, const Catalog& scenes, const Catalog& credits,
                                        std::span<const uint8_t> spanish_scene = {});

// Free-For-All's en-US Scene_CommonDLC.xzp: the credits pages are translated as BuildScene does. Its scene tables ship
// empty because the English is in the XUR scenes (BuildNeutralScene), and stay empty: every native table lists
// a point size beside each text, so a table with texts alone is not one the title has been seen to read.
// Nothing for an English table that is not empty.
std::optional<BuiltResource> BuildFreeForAllScene(std::span<const uint8_t> english, const Catalog& credits);

// Free-For-All's language-neutral XUIFrontEnd/Scene_CommonDLC.xzp, which carries the English of its 18 scenes in the XUR
// files themselves: the `.Text` rows of each scene are written into its XUR, and the buttons and tabs the longer text
// overflows are widened (FitXurLayout). Other members stay as shipped.
std::optional<BuiltResource> BuildNeutralScene(std::span<const uint8_t> neutral, const Catalog& scenes);

// The game's language-neutral XUIFrontEnd/Scene.xzp with the multiplayer popup's System Link entry removed
// (RemoveSystemLinkEntry); `stats.replaced` is 1 when the popup was rewritten and 0 when it is not the shipped scene,
// which comes back unchanged. Every language reads the same archive.
std::optional<BuiltResource> BuildTrimmedNeutralScene(std::span<const uint8_t> neutral);

// The scene images taken from the es-ES archive: name and the SHA-256 the player's copy must have.
struct StampImage {
  std::u16string_view name;
  std::string_view sha256;
};
inline constexpr StampImage kStampImages[] = {
    {u"xui-assets-3\\deceased.png", "caab2cb3622b26a7d05f2371890a481e6061d04231995e85607b539fda1f2493"},
    {u"xui-assets-3\\deceased-dark.png", "b19f672c36079cd9db708f1183e4c25c4f13f2ed007b8debf730a1e4a2a17ea0"},
};

std::string Sha256Hex(std::span<const uint8_t> bytes);

}  // namespace crackdown::localization

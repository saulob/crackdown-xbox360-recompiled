#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "localization/pt_br_resources.h"

// The game's own menus call its online play Xbox Live. Online play here is not Xbox Live, so the text that names it
// is replaced, in the player's own language, with the word Online; System Link is named Local Network (LAN) the same
// way. Only the records listed in online_names_table.inc change; every other record and every byte outside the replaced
// strings stays as shipped.
namespace crackdown::localization {

// Whether the language has Online wording of its own. Brazilian Portuguese does not: its catalogs carry the same change.
bool HasOnlineNames(std::string_view language_key);

// GameStrings.str of the language with the Online wording. Nothing for a table that is not understood.
std::optional<BuiltResource> BuildOnlineStrings(std::span<const uint8_t> table, std::string_view language_key);

// XUIFrontEnd\Scene.xzp (or a pack's Scene_CommonDLC.xzp) of the language: the scene string tables with the Online
// wording. Nothing for an archive that is not understood.
std::optional<BuiltResource> BuildOnlineScenes(std::span<const uint8_t> archive, std::string_view language_key);

// The English of the Free-For-All pack's Settings tab lives in its language-neutral scenes, not in a string table; this
// catalog, for BuildNeutralScene, gives that label the English Online wording.
const Catalog& OnlineNeutralCatalog();

// A hash of the wording, for cache stamps.
std::string OnlineNamesDigest();

// What each record of the language reads after the change, for tests: the replaced text, or nothing for a record the
// language does not replace.
std::optional<std::u16string_view> OnlineText(std::string_view language_key, std::string_view key);

}  // namespace crackdown::localization

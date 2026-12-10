#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace rex::filesystem {
class IFileSystem;
}

namespace crackdown::localization {

// The Brazilian Portuguese language folder the title reads in place of Local\en-US: the translated GameStrings.str,
// Subtitle.xzp and XUIFrontEnd\Scene.xzp, and the English font, under <user data>\4D5307DC\localization\pt-BR\game.
// With Title Update 6 its GameStrings_DLC.str is built into ...\pt-BR\update. The player's files are only read.
struct PortugueseFolders {
  bool ready = false;
  std::filesystem::path game;    // stands in for game:\Local\en-US
  std::filesystem::path update;  // stands in for update:\Local\en-US; empty without the update's strings
  // Free-For-All's translated Local\en-US\XUIFrontEnd\Scene_CommonDLC.xzp, its translated language-neutral
  // XUIFrontEnd\Scene_CommonDLC.xzp and the Digest2.txt that lists both, which stand in for the installed package's own
  // (`free_for_all_package`) while it is mounted. Empty without the pack.
  std::filesystem::path free_for_all;
  std::filesystem::path free_for_all_package;
  std::string summary;  // for the log
};

// Builds (or reuses, when the stamp of inputs and catalogs matches) the folders. `update_root` is the title update
// folder in use, empty for the base game; `free_for_all_package` the installed Free-For-All folder, empty without it.
PortugueseFolders PreparePortugueseFolders(const std::filesystem::path& game_root,
                                           const std::filesystem::path& update_root,
                                           const std::filesystem::path& user_data_root,
                                           const std::filesystem::path& free_for_all_package = {});

// Starts PreparePortugueseFolders on a worker so the window stays responsive; TakePortuguesePreparation returns its
// result (waiting if it is still running), or prepares now when the arguments differ from the started ones.
void BeginPortuguesePreparation(const std::filesystem::path& game_root, const std::filesystem::path& update_root,
                                const std::filesystem::path& user_data_root,
                                const std::filesystem::path& free_for_all_package);
PortugueseFolders TakePortuguesePreparation(const std::filesystem::path& game_root,
                                            const std::filesystem::path& update_root,
                                            const std::filesystem::path& user_data_root,
                                            const std::filesystem::path& free_for_all_package);

// Links the prepared files over the title's English ones (the folders themselves stay as shipped, so the title's folder
// scan still sees everything), then reads them back the way the title does. Nothing stays linked, and false is
// returned, unless the game's and the update's string tables are all reachable.
bool LinkPortugueseFolders(rex::filesystem::IFileSystem& file_system, const PortugueseFolders& folders);

// Whether the title reads Brazilian Portuguese text this session (set by a successful link).
bool PortugueseTextActive();

// Points the content device that holds the Free-For-All package, if one does, at the prepared Free-For-All files. The
// device a package mounts on is only known once the title opens it, so the guest's DLC check calls this before it reads
// the package's digest.
void RouteFreeForAllText();

// The game's own text with the Online wording, for every language but Brazilian Portuguese (whose catalogs carry it):
// the language's GameStrings.str and XUIFrontEnd\Scene.xzp, and the Free-For-All pack's scenes while it is mounted.
// Built from the player's own files under <user data>\4D5307DC\localization\online\<language>, which are linked over
// the originals; nothing of the game's is changed.
struct OnlineNameFolders {
  bool ready = false;
  std::string language;
  std::filesystem::path game;  // stands in for game:\Local\<language>
  std::filesystem::path free_for_all;
  std::filesystem::path free_for_all_package;
  bool pack_language_scene = false;  // the pack's Local\<language> scenes changed
  bool pack_neutral_scene = false;   // the pack's language-neutral scenes changed (English only)
  std::string summary;               // for the log
};

OnlineNameFolders PrepareOnlineNameFolders(const std::filesystem::path& game_root,
                                           const std::filesystem::path& user_data_root,
                                           const std::filesystem::path& free_for_all_package,
                                           std::string_view language_key);

// Links the prepared files over the language's own and reads them back the way the title does. Nothing stays linked,
// and false is returned, unless the string table is reachable.
bool LinkOnlineNameFolders(rex::filesystem::IFileSystem& file_system, const OnlineNameFolders& folders);

// Whether the title reads the Online wording this session (set by a successful link).
bool OnlineWordingActive();

}  // namespace crackdown::localization

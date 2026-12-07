# Exclusive Brazilian Portuguese Translation (pt-BR)

**Exclusive to Crackdown Recompiled.** An original Brazilian Portuguese translation created exclusively for Crackdown Recompiled, bringing Portuguese game text, menus, subtitles, achievements and launcher localization to the PC port, while preserving the original English voice acting.

> Tradução exclusiva em português brasileiro, desenvolvida especialmente para o Crackdown Recompiled, com textos, menus, legendas, conquistas e interface do launcher em português, mantendo a dublagem original em inglês.

- **Original and unofficial.** It was written for this port from the game's original English text. It is not an official release and not a third-party fan translation. Microsoft and Realtime Worlds did not release Crackdown in Brazilian Portuguese, and the translation is not available for the original game.
- **Coverage.** Game text and menus, subtitles, achievement names and descriptions, achievement notifications, the launcher interface and the port's in-game overlays. It covers the base game and Title Update 6, and the supported DLC.
- **Voices.** The original English voices stay.
- **No separate installation.** Choose **Português Brasil** in the Language selector. Your original game files are never changed.

It needs further runtime validation after the latest corrections, so complete coverage of everything the game shows is not claimed. The checks below run on the text files, not on a running game.

## Choosing it

**Launcher > Gameplay > Language > Português Brasil**. It is the second entry of the selector, after English. This one setting controls the game, the launcher and the port's own screens (F7 achievements, F10 cheats, the main menu's quit entry). The launcher switches at once. The game uses the language at its next start.

What is translated:

| Part | Records | Translated | Kept in English on purpose |
|---|---:|---:|---:|
| Game text (`GameStrings.str`) | 1531 | 1410 | 121 |
| Title Update 6 text (`GameStrings_DLC.str`) | 308 | 287 | 21 |
| Subtitles (cutscenes and Agency radio) | 1074 | 1054 | 20 |
| Menus and screens (XUI scenes) | 448 | 399 | 49 |
| Free-For-All Pack menus and screens | 145 | 130 | 15 |
| Credits role headings and music credit phrases (Base and Free-For-All) | 166 | 161 | 5 |
| Achievements (Base 43, Title Update 6 50) | 150 | 149 | 1 |
| **Total** | **3822** | **3589** | **233** |

"Kept in English" covers names, brands, units and formats that read the same in Portuguese: gang and character names, `MPH` speed readouts, `MM/DD/YYYY`, button labels and similar.

The launcher, the F7 and F10 overlays, the game's own achievement list and the achievement unlock notification are translated too. The music credits in the Jukebox and credits screens keep the track, artist and label names and translate the wording around them (Interpretada por, Escrita por, cortesia de, Todos os direitos reservados, Usada com permissão).

## What stays in English

- **Voices.** There is no recorded Portuguese dialogue, so the original English voices play. Subtitles carry the translation. The game turns them on by default for a new profile; a profile that already chose **Off** keeps that choice, so turn them on in **Opções > Áudio > Legendas** if needed. The port never writes that option into your profile.
- **Images with text.** The legal, ESRB and logo screens stay as they are. Most other images with text, such as menu art, have no translated version in any of the game's languages. The one exception is the **DECEASED** stamp, which shows **ELIMINADO**, taken from your own Spanish (Spain) game files. ELIMINADO is written the same way in Portuguese. If those files are missing or different, the English stamp stays.
- **Diagnostics.** The graphics start-up error box, low-level install error details and bug report contents stay in English, so they can be matched against logs and reports.

## How it works

The game keeps running its own English locale. That is the only language every Base, Title Update 6 and DLC resource exists in, so English is also the safe fallback. At launch the port:

1. Reads your English `GameStrings.str`, `Subtitle.xzp`, the English and the language-neutral `XUIFrontEnd\Scene.xzp`, plus `GameStrings_DLC.str` when Title Update 6 is installed.
2. Writes translated copies to `<user data>\4D5307DC\localization\pt-BR\game\en-US` and `...\update\en-US`, and the translated neutral scenes beside them. When the sizes and write times of the inputs and the catalogs still match, the copies from the last launch are reused without reading the archives (about a second cold and no time warm in the regression test); the first launch (or one after a game update) builds them on a worker while the window starts.
3. Links the game's `GameStrings.str`, `Subtitle.xzp`, `Local\en-US\XUIFrontEnd\Scene.xzp`, the neutral `XUIFrontEnd\Scene.xzp` and the update's `GameStrings_DLC.str` to those copies, one file at a time. The game's own `Local\en-US` folder stays visible, so the game's scan for its `GameStrings*.str` tables and the font overlay's links of `Crackdown_Font.abc` and `.dds` keep working. Before the link is accepted the port runs the same scan, reads every linked file back and compares it with the copy, and checks that each table parses; if anything fails, every link is removed and the English text stays (`Portuguese text: English text kept, ...`). The session log reports what the scan finds (`Portuguese text: the title's scan of ...`).
4. With the Free-For-All Pack installed (Title Update 6), builds translated copies of the pack's `Local\en-US\XUIFrontEnd\Scene_CommonDLC.xzp`, of its language-neutral `XUIFrontEnd\Scene_CommonDLC.xzp` and of its `Digest2.txt` with both files' MD5, under `...\pt-BR\dlc`. The pack replaces 18 menus (main menu, pause menu, garage, controller settings and others) and its English text is inside the neutral scenes themselves, so the translation is written into those scenes (the pack's en-US string tables stay empty as shipped; only its credits pages are translated). The neutral copy is served under the original file name, in a folder of its own. The pack is mounted only when the game opens it, so the copies are served on the pack's device just before the game checks the pack's digest, and the session log lists each served file with its size and MD5 (`LOCALIZATION_ROUTE`). The files are read back through a link shaped like the game's own `save0:` root before they are served; if a read fails or a file does not match the digest, nothing is served and the log says which operation failed. The pack folder itself is never changed.
5. Widens the scenes' controls to the Portuguese text, only in the copies. Each single-line button and label is measured with the XUI label font (Arial Unicode MS advances at the size the menus use): buttons that share a menu get the width the longest label needs, tabs that overlap their neighbours get the width of their text and the tabs after them move right (limited to the 1280-pixel canvas), the panel that matched the old button width grows by the same amount, and labels grow to their text. Heights, font sizes, animations, borders and every other language's scenes are untouched. The session log reports how many controls were widened (`widened N buttons, ...`).
6. Translates the runtime's achievement list once, the first time the game asks for its language. The game's achievement screen, the unlock notification and F7 all read that list.

The Jukebox shows one block of music credits from its scene (the title takes the track names from the audio banks). Its attribution phrases (Performed by, Written by, Courtesy of, All Rights Reserved, Used by Permission) are translated; song titles, artists, composers, labels and copyright lines stay as written. Its heading reads **Músicas**.

Audio sliders (static reading): the audio screen sets each slider to the range 0..100 and its position to the truncated product of the range and the stored volume (0.5 shows 50); music and voice are separate fields of the options object. The port logs both values when the screen opens (`Audio screen: ...`). The truncation can show a position one lower than the one saved for some values (for example 53 or 99 stored as a float), which has not been confirmed in the running game.

Your game files are only read, never changed. Nothing is downloaded and no separate install is needed. The game font already has every Portuguese accent (á à â ã é ê í ó ô õ ú ç and capitals), and the button prompts keep working.

Each translation row records a fingerprint of the English text it was written for. If that text is different (another game release, a modified file), the row is skipped and the English text is shown. If the copies cannot be built, the game runs in English and the session log says why (`Portuguese text: ...`).

## Translation files

| File | Contents |
|---|---|
| `localization/pt-BR/game_strings.tsv`, `game_strings_dlc.tsv` | Game text by `IDS_` name |
| `localization/pt-BR/subtitles.tsv` | Subtitle lines by file, `_locID_text` and position |
| `localization/pt-BR/scenes.tsv` | XUI `.Text` and `.ItemsText` values by scene file and control |
| `localization/pt-BR/credits.tsv` | Credits role headings |
| `localization/pt-BR/achievements.tsv` | Achievement names, descriptions and locked descriptions by id |
| `localization/pt-BR/glossary.tsv` | Approved terms (Agência, Orbe, Ponto de Suprimentos, Trapaça and others) |
| `src/launcher_l10n.cpp` | The launcher and overlay text |

A catalog row is `key<TAB>source<TAB>text`:

- `source` is the first 16 hex digits of the SHA-256 of the English text (UTF-8).
- `text` is the translation. `=` keeps the English on purpose.
- Escapes are `\n`, `\r`, `\t` and `\\`. A space at the end of the text is written `\s`, so the files hold no trailing whitespace.

The build embeds the catalogs in the program. The glossary is not embedded.

## Tools

`tools/localization/ptbr.py` reads the installed game (`game/assets`, the Title Update 6 and Free-For-All Pack under `build/user_data`) and writes only under `out/localization/pt-BR`, which Git ignores. Game text and extracted files are never committed.

```
python tools/localization/ptbr.py extract      # corpus and batches of untranslated records
python tools/localization/ptbr.py check FILE   # a filled batch before merging (--width flags long labels)
python tools/localization/ptbr.py merge FILE   # batches into the catalogs
python tools/localization/ptbr.py validate     # every row: fingerprint, tokens, glyphs, length
python tools/localization/ptbr.py coverage     # counts per kind and game version (--strict fails on gaps, --json FILE writes the inventory)
python tools/localization/text_fit.py --game game/assets --dlc <Free-For-All folder> --font <ARIALUNI.TTF> --out FILE  # label widths
python tools/localization/ptbr.py generate     # translated containers for inspection
python tools/localization/launcher_audit.py    # launcher and overlay strings without a Portuguese row
```

`localization_tests` (in `tools/test.ps1`) checks the catalog rules, container round-trips, characters the font can draw and, when the game files are present, that every row applies to your English files with no stale rows and no lost tokens.

## Writing rules

- Use Brazilian Portuguese (você, tela, arquivo, salvar), never European Portuguese.
- Follow the glossary. Address the player as "Agente".
- Keep every `%d`, `%s`, `%NAME%` and button token (`<A>`, `<LB>`, ...) unchanged.
- The font has no `…`, `•` or `·`. Write `...` instead.
- Keep menu labels close to the English length. `check --width` flags long ones; `text_fit.py` measures them with the Arial Unicode widths the XUI labels use against each control's width.
- Write the translation from the English. Never copy text from other fan translations.

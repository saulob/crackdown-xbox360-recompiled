# Crackdown Recompiled v1.0.0

Crackdown for Xbox 360 as a native PC recompilation, with online co-op, enhanced graphics, high frame rates, modern display support, keyboard and mouse support, a full launcher, offline achievements and an exclusive Brazilian Portuguese translation. It runs natively on Windows, and experimentally on Linux and Steam Deck as an AppImage.

v1.0.0 is the biggest update since the first release. The game's original **online campaign co-op** works again, for the base game and Title Update 6. This release also brings **Free Aim**, much deeper keyboard and mouse controls, a **Native HD interface**, an **MSAA Off** mode, the **Getting Busy** content toggle, an **exclusive Brazilian Portuguese translation**, **Korean and Traditional Chinese**, in-launcher **bug reports**, and a large stability pass on ReXGlue SDK 0.14.

## Highlights
- **Online co-op multiplayer**: two-player campaign co-op with friends, invites, Quick Match, Custom Match and join in progress, through the port's own online service. Windows and Linux players share the same player pools.
- **Native Linux and Steam Deck support** (Experimental): a native x86_64 AppImage, without Proton or Wine.
- **ReXGlue SDK 0.14.0**: a new runtime underneath the whole game.
- **Native HD interface**: menus, HUD figures and text are drawn at the render resolution, and the game's font atlas follows the render height.
- **Free Aim** (#30): optional aiming without target lock-on, using the game's own over-the-shoulder aim camera.
- **Keyboard and mouse controls** (#29): several inputs per action, mouse buttons, mouse wheel weapon switching and optional PC-style driving keys.
- **Gameplay and cheats**: new **Infinite Grenades**, **Jump Height** up to 30x, a stronger **Vehicle Speed**, the **Getting Busy** toggle (#26) and a high frame rate fix (#28).
- **Exclusive Brazilian Portuguese translation**, plus **Korean** and **Traditional Chinese** text support.
- **Base game and Title Update 6**: both are supported, online co-op included.
- **Smoother frame pacing, better performance and many stability and bug fixes**, including **MSAA Off** (#17) and the **Four-Play Pack** (#23).

## Online Co-op Multiplayer
Crackdown's own online co-op is restored. The game's menus host, find and join sessions, and the game's own network code runs the match. The port replaces only what Xbox LIVE provided: identity, friends, sessions, invites and the connection between the two PCs. Microsoft's services are never contacted.

- **Modes**: Quick Match, Custom Match, Join Friend, Invite and Host, with session privacy (anyone, friends only, invited only) and joining a city that is already running. With Title Update 6 and the Free-For-All Pack, Street Race is available in co-op, and with Getting Busy on, the mini games too.
- **Base game and Title Update 6** both play online, each with its own players.
- **Matching content**: both players need the same DLC, and on Title Update 6 the same Getting Busy setting. When a session cannot be joined, the launcher and the game say why.
- **Launcher Online page**: Online play, Online name, Lobby visibility, ping display, a **Connection test**, friends by friend code, and a Lobby with the players and sessions the service advertises. Connections that need the relay still work behind strict NATs.
- **In game**: an overlay replaces the Xbox Guide for invites and friend requests, and **F3** shows the ping to your partner.
- One player per PC: there is no split screen, voice chat or System Link. The port's cheats are off while Online play is on.

How to play: turn **Online play** on in the launcher's **Online** page and run the **Connection test**, add your friend by friend code, press **PLAY**, then host from the game's multiplayer menu while your friend uses **Join Friend** or accepts your **Invite**.

## Gameplay
- **Free Aim** (#30, off by default): aim without lock-on, with smooth transitions in and out of the aim camera. With Free Aim off, the original lock-on is unchanged.
- **Cheats**: new **Infinite Grenades**, independent of Infinite Ammo. **Jump Height** now goes up to 30x, and **Vehicle Speed** raises engine torque and the rev limit, so acceleration and top speed both grow. Every cheat works in the base game and in Title Update 6.
- **Getting Busy** (#26): the Getting Busy content that comes with the Free-For-All Pack can be switched On or Off on the DLC page.
- **High frame rate fix** (#28): walking and panicked running citizens no longer speed up with the frame rate.
- **Title Update 6 at high frame rates**: the two Title Update 6 routines that counted a timer and a fade in 30 FPS steps now follow the frame rate, like the base game.

## Graphics and Performance
- **Native HD interface**: the interface is rasterized at the selected render resolution instead of 1280x720, and the game's text atlas follows the render height.
- **MSAA Off** (#17): a single-sample mode for slower GPUs, next to 2x (default) and 4x MSAA.
- **Ultrawide and aspect ratios**: the HUD, menus, minimap, markers, videos, backgrounds and fades fit every aspect ratio, and **Auto** matches the display.
- **Faster rendering**: less CPU work per draw, fewer redundant uploads, leaner graphics paths and better CPU scaling at high frame rates.
- **Shader compilation**: pipelines compile without stalling a frame indefinitely, worker memory is limited on low-memory systems, and compiled shaders are cached in `user_data`.
- **Smoother frame pacing** and presentation at every frame rate.
- **Sharp HUD text** (#14): a Graphics setting that can turn off the redrawn Arial HUD text and keep the game's own lettering. Where Arial is not installed, the bundled Liberation Sans is used, so the sharp text no longer depends on system fonts.

## Controls
- **Remapping** (#29): every control takes several inputs (keys, mouse buttons including the side buttons, and the mouse wheel), each of which can be replaced or added.
- **Mouse wheel weapon switching** while playing.
- **PC-style driving** (off by default): while you drive, the driving keys only drive.
- **Controllers**: better SDL3 support and hotplug, controller input only for the focused window, and a cursor that hides while you play with a pad.

## Launcher and Interface
- **Refreshed look**, with new city artwork.
- **Online page** with Settings, Friends and Lobby tabs.
- **Bug Report page**: describe a problem, pick a session log, preview exactly what will be sent, and send it. **My reports** shows the status and developer replies, and a crash dump can be attached when you choose.
- **Display**: the launcher and the game remember their own window position and size, handle monitors with different DPI, and switch fullscreen more cleanly.
- **Settings recovery** (#24): a renderer setting this build cannot use is removed at start instead of stopping the game, and the old F4 developer overlay is gone.

## Localization
- **Exclusive Brazilian Portuguese translation**: game text, menus, subtitles, achievements, achievement notifications, the launcher and the port's overlays, built at launch from your own English game files. Voices stay in English.
- **Korean and Traditional Chinese**: text support with their own fonts; voices stay in English.
- One **Language** setting now covers the game, the launcher and the port's screens.
- Japanese, Korean and Chinese online notices and overlay text use a bundled Noto Sans CJK font on Windows and Linux, so they no longer depend on MS Gothic or fall back to English on Linux.

## Linux and Steam Deck (Experimental)
Linux and Steam Deck support is **Experimental**; the release itself is not. It is a native x86_64 Vulkan build, shipped as an AppImage, and does not use Proton or Wine. This release adds Vulkan performance work, graphics card selection on Linux, online co-op, hang reports in the session log, and the same launcher, cheats, controls and localization as Windows. It has not yet been fully validated on real Linux PCs or Steam Deck hardware. Reports are welcome. See [docs/linux.md](https://github.com/saulob/crackdown-xbox360-recompiled/blob/main/docs/linux.md).

## Stability and Compatibility
- Moved to **ReXGlue SDK 0.14.0**, with the base game and Title Update 6 regenerated.
- Hardened guest memory, thread shutdown, GPU device loss, VRAM allocation, XMA audio decoding and the audio mixer.
- Safer game installation and save handling.
- Fixed crashes on shutdown, save compatibility problems and input deadlocks found during the SDK migration.
- **Diagnostics**: one session log per run, with crash reports (and a minidump on Windows) and hang reports appended to it.

## Issues Addressed
- #17 MSAA can be turned off.
- #23 The Four-Play Pack works in game, and existing installations are repaired.
- #24 Changing controls in the old F4 menu no longer breaks the launcher.
- #26 The Getting Busy content can be switched on or off.
- #28 Fleeing citizens no longer run faster at high frame rates.
- #29 Keyboard and mouse mapping improvements.
- #30 Lock-on can be disabled with Free Aim.

## Known Limitations
- Online co-op is new and has not yet been validated in a real match between two PCs. Please report problems with your session log.
- Background music may occasionally stop during gameplay while sound effects and voices continue.
- Still open: character speed-up downhill at high frame rates (#18), the chance-of-success notice placement (#20, #35), ledge grabs into walls (#37) and water surface seams (#36).
- Not yet checked in game: the Title Update 6 frame rate fix at 60 and 120 FPS, the Sharp HUD text setting, and CJK online notices with the bundled font.
- Português Brasil needs further runtime validation after its latest corrections, and Traditional Chinese needs runtime confirmation.

## Upgrading from v0.6.2
- **From the launcher**: start v0.6.2. When the update banner appears, choose **UPDATE NOW** and then **RESTART TO UPDATE**. Only the port's own program files are replaced. Game files, DLC, saves, settings, logs and caches are kept.
- **Manually on Windows**: extract the ZIP and copy the contents of its `Crackdown-v1.0.0-windows-x64` folder into your existing Crackdown folder, replacing the program files. The `game`, `user_data` and `logs` folders already there are kept.
- **Manually on Linux**: replace the old AppImage with the new one in the same folder. The `game` folder and user data next to it are kept.
- Your launcher settings are moved to the new setting names automatically, with every value and key binding kept. Turning **Online play** on switches your saved cheats off.

## Installation
You need your own supported Crackdown game files. **No copyrighted game data is included.** The launcher installs the game from your disc image or extracted files and checks that it is this exact version:

| | |
| --- | --- |
| Game | Crackdown, Xbox 360 retail disc (2007), original release without a title update |
| Title ID | `4D5307DC` |
| `Default.xex` | 14,270,464 bytes, SHA-256 `7AAA7A8920D1C3C737E58CF583DEBAFE6013BE0A96BEC3EC136E5DE7E3377E5A` |
| Game files | 196 files, 6,555,220,594 bytes, copied from the disc |

Title Update 6 and supported DLC are optional and installed the same way, from the launcher's DLC page, using your own update and DLC packages.

Requirements:
- **Windows**: Windows 10 or 11 (64-bit), a DirectX 12 graphics card and the latest Microsoft Visual C++ 2015-2022 Redistributable (x64).
- **Linux**: 64-bit x86 Linux with glibc 2.31 or newer (such as Ubuntu 20.04 or later), a Vulkan driver, an X11 or Wayland desktop, and `curl` for updates and bug reports.
- **Online co-op**: an internet connection.

## Security

Each file below was checked on VirusTotal before publication; each scan link names the file's exact SHA-256. The two executables are the ones inside the Windows ZIP.

VirusTotal is an additional verification signal, not an absolute guarantee of safety.

| File | SHA-256 | VirusTotal |
| --- | --- | --- |
| `Crackdown-v1.0.0-windows-x64.zip` | `3f1bed6bb980c99f355b97fb8112f29a8a95f99405dded5c710a51983726a8ee` | [VirusTotal](https://www.virustotal.com/gui/file/3f1bed6bb980c99f355b97fb8112f29a8a95f99405dded5c710a51983726a8ee?nocache=1) |
| `CrackdownRecompiled-v1.0.0-x86_64.AppImage` | `d4d7b6900c158582b36fb5600b38c80849a5674c60edc4dc94a67b50c3b48626` | [VirusTotal](https://www.virustotal.com/gui/file/d4d7b6900c158582b36fb5600b38c80849a5674c60edc4dc94a67b50c3b48626?nocache=1) |
| `crackdown.exe` | `05297c6740c4f63ca5fefa366289489a1c0370f3434e8759d1cdf1de8d43354e` | [VirusTotal](https://www.virustotal.com/gui/file/05297c6740c4f63ca5fefa366289489a1c0370f3434e8759d1cdf1de8d43354e?nocache=1) |
| `trg-updater.exe` | `8e50713d731fd043a38283f15cc34b4b0a7bd9fd1260518cbdcc1334d1c10cbd` | [VirusTotal](https://www.virustotal.com/gui/file/8e50713d731fd043a38283f15cc34b4b0a7bd9fd1260518cbdcc1334d1c10cbd?nocache=1) |

The `.sha256` files attached to the release hold the ZIP and AppImage hashes as `<sha256>  <file name>`.

## Downloads

- [Crackdown-v1.0.0-windows-x64.zip](https://github.com/saulob/crackdown-xbox360-recompiled/releases/download/v1.0.0/Crackdown-v1.0.0-windows-x64.zip)
  ([SHA-256](https://github.com/saulob/crackdown-xbox360-recompiled/releases/download/v1.0.0/Crackdown-v1.0.0-windows-x64.sha256))
- [CrackdownRecompiled-v1.0.0-x86_64.AppImage](https://github.com/saulob/crackdown-xbox360-recompiled/releases/download/v1.0.0/CrackdownRecompiled-v1.0.0-x86_64.AppImage)
  ([SHA-256](https://github.com/saulob/crackdown-xbox360-recompiled/releases/download/v1.0.0/CrackdownRecompiled-v1.0.0-x86_64.sha256))

**Windows**: **Crackdown-v1.0.0-windows-x64.zip**
1. Unzip it anywhere you can write to. It contains one folder, `Crackdown-v1.0.0-windows-x64`.
2. Run **crackdown.exe** from that folder.
3. On the launcher's **Play** page click **Install from disc image...** and pick your own Crackdown `.iso`, or **Install from folder...** for extracted disc files.
4. Press **PLAY**.

**Linux and Steam Deck (Experimental)**: **CrackdownRecompiled-v1.0.0-x86_64.AppImage**
1. Put it in a folder you can write to and mark it executable (right-click > **Properties** > **Permissions** > **Is executable**, or `chmod +x`).
2. Run it and install your own disc image from the **Play** page, as on Windows. The game files go in a `game` folder next to the AppImage.
3. On a Steam Deck, do this in **Desktop Mode**, then add the AppImage with **Games > Add a Non-Steam Game to My Library** and play it from **Game Mode**.

## Reporting Problems
Use the launcher's **Bug Report** page, or open an [issue](https://github.com/saulob/crackdown-xbox360-recompiled/issues) and attach the newest `crackdown_*.log` file from the `logs` folder next to the program (next to the AppImage on Linux), with a line about what you were doing. Crash and hang reports are written into that log. The launcher's **About** page opens the folder. For Linux reports, please also say your distribution and graphics card, and whether you start the AppImage from Steam.

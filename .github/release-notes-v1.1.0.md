# Crackdown Recompiled v1.1.0

v1.1.0 adds a **Field of View slider**, **Local Network (LAN) co-op** and **60 FPS co-op**, fixes the Linux startup crash and the broken text at 4K, and moves the whole port to **ReXGlue SDK 0.15.0**. Your settings, saves, profiles, DLC and game files carry over from v1.0.0.

## Highlights
- **Field of View slider** ([#43](https://github.com/saulob/crackdown-xbox360-recompiled/issues/43)): 60 to 110 degrees, in the base game and Title Update 6.
- **Local Network (LAN) co-op**: the game's original System Link, for two PCs on one network, without the internet.
- **60 FPS co-op**: online and LAN co-op run at a shared 30 or 60 FPS.
- **Linux startup crash** ([#39](https://github.com/saulob/crackdown-xbox360-recompiled/issues/39)): the cause found in the reports is fixed. Waiting for confirmation from affected players.
- **Broken menu and HUD text at 3x / 4K** ([#45](https://github.com/saulob/crackdown-xbox360-recompiled/issues/45), [#38](https://github.com/saulob/crackdown-xbox360-recompiled/issues/38)): fixed.
- **Shimmering ground textures** ([#41](https://github.com/saulob/crackdown-xbox360-recompiled/issues/41)): reduced. Waiting for visual confirmation.
- **Direct3D 12 crash during long sessions** ([#46](https://github.com/saulob/crackdown-xbox360-recompiled/issues/46)): GPU memory handling is safer, and a lost graphics device is now reported in detail.
- **Game language**: the language you select is now used with discs from every region.
- **Base game and Title Update 6**: both remain supported on the new SDK, and each was regenerated for it.

## New features
- **Field of View** ([#43](https://github.com/saulob/crackdown-xbox360-recompiled/issues/43)): a slider on the launcher's Graphics page. 70 is the original view, unchanged. Aiming, sniper zoom and vehicle cameras keep their own zoom relative to it, ultrawide formats add their sides on top, and cinematics, menus and the HUD keep their framing. Higher values draw more of the city and can cost frame rate.
- **Local Network (LAN) co-op**: choose **Host/Join Local Network Game** in the game's multiplayer menu on both PCs. No internet connection, account or router setup is needed, and Online play can be on or off.

## Multiplayer improvements
- **Shared 30 or 60 FPS**: both PCs agree on one rate before the session starts. If either player selects 30, both play at 30; otherwise both play at 60, with the same game speed. In v1.0.0 co-op always ran at 30. Your own frame rate setting returns afterwards.
- **Different visual settings can play together**: field of view, aspect ratio, resolution, graphics settings and language change only your own picture.
- **Fewer sync errors**: the ocean surface, the crowd, vehicles and the game's per-frame work now run the same way on both PCs.
- **Better recovery**: leaving a session, a host that quits and a refused join return to a working menu, with a message that says why.
- **Both players need v1.1.0**: a v1.1.0 player and a v1.0.0 player are not matched with each other.

## Graphics improvements
- **Ground and road textures** ([#41](https://github.com/saulob/crackdown-xbox360-recompiled/issues/41)): the game's own sharpening of the terrain layers was too strong at PC resolutions and made distant ground shimmer. It is now limited for those surfaces only.
- **Vulkan texture sampling**: two differences from the Direct3D 12 renderer were corrected.
- **Text at 3x / 4K** ([#45](https://github.com/saulob/crackdown-xbox360-recompiled/issues/45), [#38](https://github.com/saulob/crackdown-xbox360-recompiled/issues/38)): the font atlas is built in a size the game loads correctly, and a damaged one from an earlier version is replaced automatically.
- **In-game overlays** now match the launcher's look.

## Performance and stability
- **Direct3D 12 readback memory** ([#46](https://github.com/saulob/crackdown-xbox360-recompiled/issues/46)): buffers are released only after the GPU has finished with them, on Direct3D 12 and Vulkan. The report does not say why the graphics device was lost, so please send the new log if it happens again.
- **Crash reports** name the cause, the game function and the build more precisely, on Windows and Linux.
- **Shaders compile once more** after the update, because the compiled pipeline format changed. The first minutes can stutter; nothing has to be deleted.

## Linux compatibility
- **Startup crash** ([#39](https://github.com/saulob/crackdown-xbox360-recompiled/issues/39)): the port and its runtime libraries were built against two different versions of the C++ library, which crashed while writing a log line. Everything is now built against one version and checked before packaging. If v1.0.0 crashed on your system, please try this version without a workaround and report the result.
- The AppImage still runs on glibc 2.31 and newer (such as Ubuntu 20.04).
- When `curl` is missing, the updater now says so instead of reporting that you are offline.
- Linux and Steam Deck support remains **Experimental**.

## Bug fixes
- The selected game language is used with discs from every region.
- Update checks are remembered between launcher starts, so opening the launcher often no longer runs into GitHub's limits.
- More updater messages are translated to Brazilian Portuguese.

## ReXGlue SDK upgrade
- Moved from ReXGlue SDK 0.14.0 to **0.15.0**, with the base game and Title Update 6 regenerated. The port's own fixes and optimizations were carried over one by one; the two the new SDK already includes were removed.

## Issues addressed
| Issue | Status |
| --- | --- |
| [#39](https://github.com/saulob/crackdown-xbox360-recompiled/issues/39) Linux crash at startup | Cause fixed; waiting for confirmation |
| [#41](https://github.com/saulob/crackdown-xbox360-recompiled/issues/41) Noise in textures | Reduced; waiting for visual confirmation |
| [#43](https://github.com/saulob/crackdown-xbox360-recompiled/issues/43) Field of View slider | Added |
| [#45](https://github.com/saulob/crackdown-xbox360-recompiled/issues/45), [#38](https://github.com/saulob/crackdown-xbox360-recompiled/issues/38) Broken text at 3x / 4K | Fixed |
| [#46](https://github.com/saulob/crackdown-xbox360-recompiled/issues/46) Direct3D 12 crash | Memory handling fixed; the original cause is not confirmed |

## Known limitations
- Online co-op, LAN co-op and 60 FPS co-op have automated tests but have not yet been validated in a real match between two PCs. If something looks wrong, try 30 FPS and send the session logs of both players.
- In co-op with a wide aspect ratio or a high field of view, characters near the edges of the picture can show less detail.
- Background music may occasionally stop during gameplay while sound effects and voices continue.
- Still open: character speed-up downhill at high frame rates ([#18](https://github.com/saulob/crackdown-xbox360-recompiled/issues/18)), the chance-of-success notice placement ([#20](https://github.com/saulob/crackdown-xbox360-recompiled/issues/20), [#35](https://github.com/saulob/crackdown-xbox360-recompiled/issues/35)), ledge grabs into walls ([#37](https://github.com/saulob/crackdown-xbox360-recompiled/issues/37)) and water surface seams ([#36](https://github.com/saulob/crackdown-xbox360-recompiled/issues/36)).
- Português Brasil and Traditional Chinese need further runtime validation.

## Upgrading from v1.0.0
- **From the launcher**: when the update banner appears, choose **UPDATE NOW** and then **RESTART TO UPDATE**. Only the port's own program files are replaced.
- **Manually on Windows**: copy the contents of the ZIP's `Crackdown-v1.1.0-windows-x64` folder into your existing Crackdown folder, replacing the program files.
- **Manually on Linux**: replace the old AppImage with the new one in the same folder.
- Game files, DLC, saves, profiles, settings and logs are kept, and outdated caches are rebuilt automatically.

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

Both release packages were scanned by VirusTotal. The latest analysis of each package reported zero detections.

VirusTotal is an additional verification signal, not an absolute guarantee of safety. A result applies only to the exact SHA-256 beside it.

| File | SHA-256 | VirusTotal |
| --- | --- | --- |
| `Crackdown-v1.1.0-windows-x64.zip` | `bd46f3bee0c33af88c690f2e260bf8245cf06b0156f511deba158c158a690fc7` | [0/63](https://www.virustotal.com/gui/file/bd46f3bee0c33af88c690f2e260bf8245cf06b0156f511deba158c158a690fc7?nocache=1) |
| `CrackdownRecompiled-v1.1.0-x86_64.AppImage` | `e4dbb4740fcbae1fe3a65c43d825f433e2fa523068492621b5875a1eb4413ff9` | [0/64](https://www.virustotal.com/gui/file/e4dbb4740fcbae1fe3a65c43d825f433e2fa523068492621b5875a1eb4413ff9) |

The `.sha256` files attached to the release hold the ZIP and AppImage hashes as `<sha256>  <file name>`.

## Downloads

- [Crackdown-v1.1.0-windows-x64.zip](https://github.com/saulob/crackdown-xbox360-recompiled/releases/download/v1.1.0/Crackdown-v1.1.0-windows-x64.zip)
  ([SHA-256](https://github.com/saulob/crackdown-xbox360-recompiled/releases/download/v1.1.0/Crackdown-v1.1.0-windows-x64.sha256))
- [CrackdownRecompiled-v1.1.0-x86_64.AppImage](https://github.com/saulob/crackdown-xbox360-recompiled/releases/download/v1.1.0/CrackdownRecompiled-v1.1.0-x86_64.AppImage)
  ([SHA-256](https://github.com/saulob/crackdown-xbox360-recompiled/releases/download/v1.1.0/CrackdownRecompiled-v1.1.0-x86_64.sha256))

**Windows**: **Crackdown-v1.1.0-windows-x64.zip**
1. Unzip it anywhere you can write to. It contains one folder, `Crackdown-v1.1.0-windows-x64`.
2. Run **crackdown.exe** from that folder.
3. On the launcher's **Play** page click **Install from disc image...** and pick your own Crackdown `.iso`, or **Install from folder...** for extracted disc files.
4. Press **PLAY**.

**Linux and Steam Deck (Experimental)**: **CrackdownRecompiled-v1.1.0-x86_64.AppImage**
1. Put it in a folder you can write to and mark it executable (right-click > **Properties** > **Permissions** > **Is executable**, or `chmod +x`).
2. Run it and install your own disc image from the **Play** page, as on Windows. The game files go in a `game` folder next to the AppImage.
3. On a Steam Deck, do this in **Desktop Mode**, then add the AppImage with **Games > Add a Non-Steam Game to My Library** and play it from **Game Mode**.

## Reporting Problems
Use the launcher's **Bug Report** page, or open an [issue](https://github.com/saulob/crackdown-xbox360-recompiled/issues) and attach the newest `crackdown_*.log` file from the `logs` folder next to the program (next to the AppImage on Linux), with a line about what you were doing. Crash and hang reports are written into that log. The launcher's **About** page opens the folder. For Linux reports, please also say your distribution and graphics card, and whether you start the AppImage from Steam.

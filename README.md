<div align="center">

# Crackdown - PC Port

### Crackdown for Xbox 360, running natively on Windows, and experimentally on Linux and Steam Deck, through static recompilation, with the full single-player campaign, optional online co-op, the TRG launcher and modern PC options

[![Latest release](https://img.shields.io/github/v/release/saulob/crackdown-xbox360-recompiled?style=for-the-badge&label=release&color=40a6f2&labelColor=07101f&include_prereleases&cacheSeconds=300)](https://github.com/saulob/crackdown-xbox360-recompiled/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/saulob/crackdown-xbox360-recompiled/total.svg?style=for-the-badge&color=1565c0&labelColor=07101f&cacheSeconds=300)](https://github.com/saulob/crackdown-xbox360-recompiled/releases)
![Platforms](https://img.shields.io/badge/platforms-Windows%20%7C%20Linux%20experimental%20%7C%20Steam%20Deck%20experimental-00acc1?style=for-the-badge&labelColor=07101f)

<sub>The original Xbox 360 game code, statically recompiled to native PC code with the <a href="https://github.com/rexglue/rexglue-sdk">ReXGlue SDK</a>. <b>No game files included</b>: bring your own Crackdown disc.</sub>

</div>

<img width="2133" height="1147" alt="2026-10-16_23-35" src="https://github.com/user-attachments/assets/b5b7f3d7-1a8d-419c-8339-43b244cda1e2" />


Crackdown Recompiled is a modern native PC port of Crackdown for Xbox 360, with substantial enhancements beyond the original Xbox 360 release. Play the full single-player campaign offline, or play it with a friend in the game's original two-player online co-op, restored without Xbox LIVE. The game's own code is translated to native PC code, not emulated, and comes with high frame rates, high-resolution rendering, true ultrawide support, controller and keyboard and mouse support, an exclusive Brazilian Portuguese translation, offline achievements, DLC support and a full launcher. It runs natively on Windows, with experimental Linux and Steam Deck support.

## Game Modes and Input Support

**Game modes**

- **Full single-player campaign** of the base game or Title Update 6, with your installed DLC.
- **Offline play**: single-player needs no internet connection and no online account. **Online play** is off by default.
- **Optional two-player online campaign co-op** with a friend. It needs an internet connection and **Online play** turned on in the launcher, but no Xbox LIVE or Microsoft account ([details](#online-co-op-multiplayer)).

- **Local Network (LAN) co-op**, the game's original System Link, for two PCs on the same network, from the game's own menu, with no internet connection or account ([details](#local-network-lan-co-op)). New in v1.1.0; not yet validated in a real game on two PCs.

Multiplayer is completely optional. Local split-screen is not supported.

**Input**

- **Xbox controllers**
- **PlayStation DualShock and DualSense**
- **Generic USB and Bluetooth controllers**
- **Steam Input**
- **Controller hotplug**: connect or disconnect a controller while you play.
- **Keyboard and mouse**, enabled on the launcher's **Controls** page (off by default).
- **Fully remappable keyboard and mouse controls**: keys, mouse buttons and the mouse wheel, with several inputs per action.

Controllers recognized by SDL3 work without additional configuration. See [Controls and driving](#controls-and-driving), and [Controllers](#controllers) if yours is not recognized.

## Highlights

- **Full Offline Single-Player Campaign**: the whole campaign plays offline, with no internet connection or online account ([details](#game-modes-and-input-support)).
- **Optional Online Co-op Multiplayer**: the game's own two-player online campaign co-op works again, with friends, invites, Quick Match, Custom Match and join in progress, through the port's own online service instead of Xbox LIVE. Both players share a 30 or 60 FPS rate ([details](#online-co-op-multiplayer)).
- **Local Network (LAN)**: the game's original System Link co-op, for two PCs on one network without the internet, at the same shared 30 or 60 FPS ([details](#local-network-lan-co-op)).
- **Exclusive Brazilian Portuguese Translation**: an original pt-BR translation made only for this port, with game text, menus, subtitles, achievements and the launcher in Portuguese ([details](#exclusive-brazilian-portuguese-translation-pt-br)).
- **Native 4K Rendering**: render at 1x, 2x, 3x or 4x the original 1280x720 picture. 3x is 3840x2160 at 16:9.
- **120 FPS and Beyond**: 30, 60, 90, 120, 144, 165, 240 or Unlimited, with game speed kept the same at every rate.
- **True Ultrawide and Super Ultrawide Support**: 21:9 and 32:9, plus Auto. The game renders extra scene to the sides instead of stretching a 16:9 image.
- **Field of View Slider**: 60 to 110 degrees through the game's own camera, with 70 as the original view. Zooms keep their magnification and cinematics keep their framing.
- **Properly Scaled HUD and Menus**: the HUD, menus, text, circular minimap and markers keep their proportions, and backgrounds, videos and fades cover the full frame.
- **Native HD Interface**: menus, HUD figures and text are drawn at the render resolution instead of being stretched up from 1280x720, and the game's font atlas follows the render height.
- **Free Aim with Native Over-the-Shoulder Camera**: optional aiming without target lock-on, using the game's own aim camera. The original lock-on stays when Free Aim is off.
- **Native Controller Support**: Xbox, PlayStation DualShock and DualSense, generic USB and Bluetooth gamepads, and Steam Input work without setup, with hotplug ([details](#controllers)).
- **Enhanced Keyboard and Mouse Controls**: direct mouse aiming, adjustable sensitivity, several inputs per action, remappable keys, mouse wheel weapon switching and mouse buttons.
- **PC-style Driving Controls**: optional driving keys that only drive while you are in a vehicle.
- **Modern Xbox and PlayStation Button Prompts**: sharp prompts for Xbox, PlayStation and keyboard, switching automatically with the input you use.
- **Base Game and Title Update 6 Support**: both game versions in one program, with saves kept apart for each.
- **DLC Support**: Four-Play Pack and Free-For-All Pack, installed from your own packages, including the Getting Busy content and Keys to the City.
- **13 Game Language Options**: twelve from your own game files plus the exclusive Português Brasil.
- **Offline Achievements**: original icons and Gamerscore, unlock notifications and an in-game list on **F7**.
- **Collectible Orb Tracking**: optional agility and hidden orb markers on the minimap and the pause menu's map.
- **Built-in Cheats**: ten optional cheats on the launcher and an in-game menu on **F10**.
- **Modern PC Launcher**: game and content installer, display, graphics, gameplay and controls pages, achievements, and bug reports.
- **Automatic Updates**: the launcher checks for new releases and installs one only when you choose.
- **Native Windows Support**: a native Direct3D 12 build, not an emulator.
- **Experimental Native Linux and Steam Deck Support**: a native Vulkan AppImage, not Proton or Wine. Not yet validated on real Linux PCs or Steam Deck hardware.

Also included: a **Skip intro** option, an **FPS counter** and the frame rate and render resolution in the window title, a portable `user_data` folder, graphics card selection, MSAA Off/2x/4x, texture filtering, and detailed logs with crash and hang reports.

## FAQ

**Can I play offline?** Yes. The whole single-player campaign plays offline, and Online play is off until you turn it on. See [Game Modes and Input Support](#game-modes-and-input-support).

**Can two players play without the internet?** Yes, with Local Network (LAN) co-op on the same network. It is new in v1.1.0 and not yet validated in a real game on two PCs. See [Local Network (LAN) co-op](#local-network-lan-co-op).

**Do I need to play co-op?** No. Co-op is optional, and single-player needs no internet connection or online account. See [Online co-op multiplayer](#online-co-op-multiplayer).

**Does co-op run at 60 FPS?** Co-op uses one shared rate for both players: 30 FPS, or 60 FPS when both players select 60 or higher. 60 FPS co-op is new in v1.1.0 and not yet validated in a real match. See [Frame rate in co-op](#frame-rate-in-co-op).

**Can I use a controller?** Yes. Xbox, PlayStation and other controllers recognized by SDL3 work without setup. See [Controllers](#controllers).

**Can I play with keyboard and mouse?** Yes. Turn on **Keyboard and mouse** on the launcher's **Controls** page; every control can be remapped. See [Controls and driving](#controls-and-driving).

**Does the game support Steam Deck?** Experimentally. The native Linux AppImage runs on Steam Deck, but it has not been validated on real Steam Deck hardware yet. See [Linux and Steam Deck](#linux-and-steam-deck).

**Are the original game files included?** No. You need your own Crackdown disc for Xbox 360. See [What you need](#what-you-need).

## Online co-op multiplayer

Crackdown's original online campaign co-op is back. The game's own menus host, find and join sessions, and the game's own network code runs the match. The port replaces only what Xbox LIVE provided (identity, friends, sessions, invites and connecting the two PCs) with its own online service. Microsoft's services are never contacted.

- **What works**: two-player campaign co-op with **Quick Match**, **Custom Match**, **Join Friend**, **Invite** and **Host**, session privacy (anyone, friends only, invited only) and joining a city that is already running. With Title Update 6 and the Free-For-All Pack, Street Race is also available in co-op, and with Getting Busy on, the mini games too.
- **Base game and Title Update 6**: both versions play online, each with its own players. A Base player and a Title Update 6 player never meet.
- **Matching content**: both players need the same DLC, and the same Getting Busy setting on Title Update 6. The launcher and the game say what differs when a session cannot be joined.
- **Windows and Linux** players share the same player pools; the renderer, resolution and language of each player are not compared.

### How to play with a friend

1. Open the launcher's **Online** page, turn **Online play** on and run the **Connection test**. A connection that needs the relay still works, so strict NATs are fine.
2. On the **Friends** tab, add your friend by their friend code and have them accept the request, or the other way around.
3. Press **PLAY**. One player hosts from the game's multiplayer menu; the other uses **Join Friend**, or accepts the host's **Invite** in the in-game overlay that replaces the Xbox Guide.
4. Press **F3** in the game to show the ping to your partner.

The **Lobby** tab lists the players and sessions the service advertises. One player per PC; there is no split screen and no voice chat. While Online play is on, the port's cheats are off. Details and limits are in [docs/online.md](docs/online.md).

### Frame rate in co-op

- Both players share one frame rate, **30 or 60 FPS**, negotiated automatically before the session starts.
- If either player selects 30 FPS, both play at 30 FPS.
- If both players select 60 FPS or higher, including Unlimited, both play at 60 FPS.
- If one PC cannot hold the shared rate, both players slow down to its pace, as on the console.
- Each player's own frame rate setting is restored when the co-op session ends.

**60 FPS in co-op is new in v1.1.0** and has not yet been validated in a real two-PC match. If something looks wrong, have one player select 30 FPS and please report it.

## Local Network (LAN) co-op

The game's original Xbox 360 System Link is back, named **Local Network (LAN)** in the menus: two PCs on the same local network play the campaign together. No internet connection, account, friend code, server or router setup is needed. It does not replace online co-op: both are in the same menu, and **Online play** can be on or off. It is new in v1.1.0: it is covered by automated tests, but has not been validated in a real game on two PCs yet.

1. Start the game on both PCs.
2. In the game's multiplayer menu, choose **Host/Join Local Network Game** on both.
3. One player hosts; the other joins and picks the host from the list.

With Online play off or not connected, the online options stay in the menu but cannot be chosen, and a notice says why; the Local Network option still works.

- Both PCs need the same build of the port, the same game version (Base or Title Update 6), the same DLC and, on Title Update 6, the same Getting Busy setting. A host that cannot be joined is reported on screen.
- The frame rate is shared, as described under [Frame rate in co-op](#frame-rate-in-co-op).
- The port's cheats and Free Aim are off during a co-op game.
- The first time, Windows may ask to let Crackdown use the network: allow it on **Private networks**. A Linux firewall must let UDP ports 31001 to 31005 in from the local network.

How it works and how to test it are in [docs/online.md](docs/online.md#local-network-lan).

## Exclusive Brazilian Portuguese Translation (pt-BR)

**Exclusive to Crackdown Recompiled.** An original Brazilian Portuguese translation created exclusively for Crackdown Recompiled, bringing Portuguese game text, menus, subtitles, achievements and launcher localization to the PC port, while preserving the original English voice acting.

> Tradução exclusiva em português brasileiro, desenvolvida especialmente para o Crackdown Recompiled, com textos, menus, legendas, conquistas e interface do launcher em português, mantendo a dublagem original em inglês.

- **Original and unofficial**: written for this port. It is not an official release and not a third-party fan translation.
- **What it covers**: game text and menus, subtitles, achievement names and descriptions, achievement notifications, the launcher interface and the port's in-game overlays (F7 achievements and F10 cheats).
- **Game versions**: the base game and Title Update 6, plus the supported DLC.
- **Voices**: the original English voices stay.
- **Nothing to install**: choose **Português Brasil** in **Launcher > Gameplay > Language**. The translation is built at launch from your own English game files, and your original game files are never changed.

The translation needs further runtime validation after its latest corrections, so complete Portuguese coverage is not claimed. See [docs/localization-pt-br.md](docs/localization-pt-br.md) for how it works and what stays in English.

## Graphics and display

- **Native high-resolution rendering**: **Render resolution** Original (1280x720 at 16:9), 2x (2560x1440, recommended for 1440p), 3x (3840x2160) or 4x (5120x2880). This is the resolution the GPU draws, not a scaled-up image. 4x is above 4K, so it needs a strong GPU.
- **Internal render resolution**: 100% Native, 75% Performance or 50% Low-end. The GPU draws at that share of the render resolution and the picture is scaled up to it, for more speed on slower GPUs. This is presentation scaling, separate from the native render resolution above.
- **Aspect ratio**: 16:9 Original, 16:10, **21:9 Ultrawide**, **32:9 Super Ultrawide**, 4:3, 5:4 or **Auto (match display)**. Wider formats use a true Hor+ view: the game renders more of the scene to the sides, and the 16:9 picture is not stretched. Auto follows the monitor in Borderless Fullscreen and the window in Windowed mode. In co-op the aspect ratio changes only your own picture, so players can use different ones; on wider formats, characters near the edges of the picture may show less detail there.
- **Field of View**: 60 to 110 degrees, 70 by default, which is the game's original view unchanged. The number is the horizontal angle of a 4:3 picture, the way the game counts it: 70 shows about 86 degrees across at 16:9, and 110 about 125. Wider aspect ratios add their sides on top of it. Aiming, sniper zoom and vehicles keep their own zoom relative to the normal view; cinematics, the front end and the HUD do not change. The game's visibility tests follow the wider view, so higher values draw more of the city and can cost frame rate. In co-op it changes only your own picture, so players can use different values; at high values, characters near the edges of the picture may show less detail there.
- **HUD, menus and videos**: the HUD, menus, text, circular minimap and markers keep their proportions in every format, and full-screen backgrounds, videos and fades cover the whole frame.
- **Presentation**: Letterbox keeps the picture's proportions in a window of another shape; Stretch fills the window.
- **Windowed or Borderless Fullscreen**, with **F11** to switch while playing, and monitor selection. The launcher and the game remember their own window position and size separately, and the port handles monitors with different DPI.
- **Graphics card selection**: choose which compatible GPU renders the game (Direct3D 12 adapters on Windows, Vulkan devices on Linux).
- **Anti-aliasing**: Off, FXAA or FXAA Extreme. **Multisampling**: 2x MSAA (default), Off (single-sample, for performance) or 4x MSAA (Compatibility) if 2x shows graphics problems on your GPU or driver.
- **Texture filtering**: Game, Off, 2x, 4x, 8x or 16x.
- **Modern button prompts**: the HUD's old Xbox 360 button glyphs are replaced by sharp modern ones, and the HUD text is redrawn from Arial (the game's own typeface) at twice the original atlas resolution. Where Arial is not installed, the bundled Liberation Sans, which has the same letter widths, is used. **Sharp HUD text** on the Graphics page turns this off and keeps the game's own lettering.
- **Corrected exposure and brightness**: scenes where the exposure stayed stale or wrong now adapt properly, without the frame rate cost of a full readback.

## Performance

- **Frame rates**: 30 (Original), 60 (Recommended, the default), 90, 120, 144, 165, 240 and **Unlimited**. Game speed stays the same at every rate.
- **Online co-op frame rate**: co-op uses a shared 30 or 60 FPS for both players. See [Frame rate in co-op](#frame-rate-in-co-op).
- **High frame rate corrections**: above 30 FPS, no more launches on slopes or off ledges, fewer characters stuck in walls, walking and panicked running citizens no longer get faster with the frame rate, and rockets and grenade rounds explode on impact again. The explosion and ragdoll crash in the camera and audio engine is fixed.
- **Frame pacing**: at 30 and 60 FPS the game catches up when the PC misses a frame, so game time keeps its normal speed. 90 FPS and higher, including Unlimited, are paced by the host for even frame delivery; when the PC cannot hold the selected rate, the game steps by a smoothed measure of the real frame time, so a dip keeps the game at normal speed without upsetting its physics.
- **Lower CPU overhead and better scaling** at high frame rates, with improved performance in demanding city scenes and better use of modern CPUs.
- **Faster graphics command processing**, with less repeated GPU state work, fewer redundant memory uploads, and less render-target and texture-sampler work per draw. Compiled shaders are cached in `user_data`, so they are not rebuilt at every start.
- **Direct3D 12 submission on its own thread** (Windows): graphics submission runs independently of the main GPU command processor thread. On CPUs with eight or more logical processors, the heavy graphics host threads are also scheduled away from the first two.
- **Less waiting on the GPU**, with reduced synchronization and fence overhead on both platforms.
- **Improved audio synchronization** and audio worker thread behavior.
- **Xbox 360 vector math**: multiply-adds and dot products round once, as on the console.

How high a frame rate and resolution you reach depends on your PC. Neither 4K nor 120 FPS is guaranteed on every system.

## Controls and driving

- **Controllers**: Xbox, PlayStation (DualShock and DualSense), generic USB and Bluetooth gamepads, and Steam Input controllers recognized by SDL3 work without setup, with hotplug. Any connected pad can press Start.
- **Keyboard and mouse** (off by default, enable it on the launcher's **Controls** page): direct mouse look, not an emulated stick, so there is no stick deadzone or speed curve, with configurable **Mouse sensitivity** from 0.10x to 10.00x (default 1.00x). A click in gameplay captures the mouse, and **Esc** always releases it. It works together with any connected controller.
- **Remappable controls**: every control, including Start and Back, takes several inputs. Click one to replace it, or add another: keys, mouse buttons (left, right, middle and the side buttons) and the mouse wheel. **Reset to defaults** restores the default keys and sensitivity.
- **Defaults**: **W A S D** move, the mouse turns the camera and aims, the **left mouse button** fires and the **right mouse button** aims and locks on. The **mouse wheel** switches weapons and equipment while playing. Arrow keys also turn the camera, and menus use **W A S D** or **Shift + arrow** keys.
- **Free Aim** (Gameplay page, off by default): aiming does not lock on to targets, and the game's own over-the-shoulder aim camera is used. With Free Aim off, the original lock-on is unchanged.
- **PC-style driving** (Controls page, off by default): while you drive, the driving keys (**W** accelerate, **S** brake and reverse, **A** and **D** steer, all remappable) only drive and stop doing anything else. Controllers do not change.
- **Button prompts**: choose **Auto**, **Xbox** or **PlayStation** for the port's overlays. The HUD shows the modern Xbox glyphs, or your bound keys while a keyboard and mouse are in use, and switches back to controller glyphs as soon as a pad is used.

If a controller is not recognized automatically, see [Controllers](#controllers).

## Game versions and content

Crackdown Recompiled runs the original disc version of the game or **Title Update 6**, in the same program. The launcher picks the version from what you installed. Saves of each version are kept apart in `user_data`, and switching versions never overwrites the other's saves ([docs/title-update-6.md](docs/title-update-6.md)).

Everything comes from your own files. The port includes no game files, updates or DLC, and you install them from the launcher's **Play** and **DLC** pages:

| Content | What it is |
| --- | --- |
| **Base game** | Your Crackdown disc image or its extracted files |
| **Title Update 6** | The update's Xbox 360 package. Adds its game fixes and content. Every cheat works with it |
| **Four-Play Pack** | The DLC's Xbox 360 package |
| **Free-For-All Pack** | The DLC's Xbox 360 package. It needs Title Update 6, which cannot be removed while the pack is installed |
| **Getting Busy** | Its weapons, Agency vehicles and activities, such as Street Racing, come with the Free-For-All Pack. Switch it **On** or **Off** on the DLC page; it is on by default |
| **Keys to the City** | A cheat-mode game type that exists in the Title Update 6 game code. Its loading screen text ships with the Free-For-All Pack. The game disables saving, loading, achievements and leaderboards in it |

The launcher checks every package and file before installing it, marks what it installed, and refuses anything it cannot verify. **Remove** and **Reinstall** repair or remove only the content the port installed, and keep your settings and saves.

## Languages

The **Language** setting on the Gameplay page offers thirteen choices, in this order: English, Português Brasil, Chinese (Traditional), Czech, French, German, Hungarian, Italian, Japanese, Korean, Polish, Spanish (Latin America) and Spanish (Spain). English is the default.

- **Twelve languages come from your own game files**: their text, subtitles, menus and fonts are the game's own. Korean and Chinese (Traditional) are text-only.
- **Português Brasil** is the [exclusive translation](#exclusive-brazilian-portuguese-translation-pt-br) made for this port. Selecting it also switches the launcher and the port's overlays to Portuguese. The other languages use the English launcher.
- **English voices**: the disc has no Portuguese, Korean or Chinese dialogue, so Português Brasil, Korean and Chinese (Traditional) keep the English voices. The other ten languages have recorded dialogue of their own.
- **Missing files**: if the game folder lacks the files of the chosen language, the game starts in English and the session log says why.

Chinese (Traditional) still needs runtime confirmation, and Português Brasil needs further runtime validation after its latest corrections.

## Quality of life

- **Offline achievements** with the original icons and Gamerscore. See [Offline achievements](#offline-achievements).
- **Cheats**: ten optional cheats, set on the launcher's **Cheats** page and changed for the session with **F10** in the game. See [Cheats](#cheats).
- **Orb markers**: agility and hidden orbs you have not collected appear on the minimap and, if you choose, on the pause menu's city and district maps, with the correct marker visibility.
- **Skip intro**: starts directly at the title screen, without the startup videos. Off by default.
- **FPS counter** in the corner (**F2**), and the frame rate and render resolution in the window title.
- **Portable `user_data` folder** for saves, settings, achievements and caches, and the **Player name** shown for your local profile. The game uses its own native profile and save format, so the saves are compatible with the original.
- **Content management**: install, verify, reinstall and remove the game, Title Update 6 and DLC from the launcher.
- **Automatic updates**: the launcher checks the project's GitHub releases once per start. When a newer release exists, a banner appears; nothing is installed until you choose **UPDATE NOW** and then **RESTART TO UPDATE**. Only the port's own program files are replaced, and your game files, DLC, `user_data`, saves, settings and logs are kept.
- **Bug Report** page with a preview of exactly what will be sent. See [Reporting problems](#reporting-problems).
- **Save-load fix**: the crash that could happen after Loading Saved Game is fixed.

## What you need

- **Windows**: Windows 10 or 11, 64-bit, a DirectX 12 graphics card and the latest Microsoft Visual C++ 2015-2022 Redistributable (x64), **or**
- **Linux / Steam Deck**: 64-bit x86 Linux with glibc 2.31 or newer, a Vulkan driver and an X11 or Wayland desktop
- **Your own Crackdown disc** for Xbox 360, this exact game version:

| | |
| --- | --- |
| Game | Crackdown, Xbox 360 retail disc (2007), original release without a title update |
| Title ID | `4D5307DC` |
| `Default.xex` | 14,270,464 bytes, SHA-256 `7AAA7A8920D1C3C737E58CF583DEBAFE6013BE0A96BEC3EC136E5DE7E3377E5A` |
| Game files | 196 files, 6,555,220,594 bytes (about 6.1 GiB), copied from the disc |

The launcher accepts the disc image (`.iso`) or a folder holding the files extracted from the disc, and checks `Default.xex` and every required file against this table. Any other version is refused, because the port is built for this exact game code. The `$SystemUpdate` folder on the disc is not needed and is not copied.

**Optional, for Title Update 6**: your own Title Update 6 package for Crackdown. The launcher verifies it and installs its `Default.xexp` (1,853,440 bytes, SHA-256 `A0D4FE06D6A4A2FD96D18F5DE426F761FE1B8CCE5D5BC7F981D738C3519C819E`). Any other update is refused. The Four-Play Pack and Free-For-All Pack are your own Xbox 360 packages too, verified the same way.

## Installing

### Windows

1. Download the Windows ZIP from the [latest release](https://github.com/saulob/crackdown-xbox360-recompiled/releases/latest) and extract it anywhere you can write to.
2. Run **crackdown.exe**. The launcher opens.
3. On the **Play** page click **Install from disc image...** and pick your Crackdown `.iso`, or click **Install from folder...** for extracted disc files. You can also drop either on the launcher window.
4. Wait until **Ready to play** appears. The game files are copied into the `game` folder next to the program.
5. Optional: on the **DLC** page, install Title Update 6, the Four-Play Pack and the Free-For-All Pack from your own packages.
6. Press **PLAY**.

**Reinstall from disc image...** repairs the game files and keeps your settings and saves.

Windows may warn the first time you run the program, because the release is not digitally signed. If you downloaded it from this repository's releases page, choose **More info**, then **Run anyway**.

### Linux and Steam Deck

**Experimental.** Crackdown Recompiled includes a native Linux x86_64 build using ReXGlue's Vulkan backend. It does not use Proton or Wine, and the AppImage contains the same platform-neutral game and launcher features as the Windows build, including the keyboard and mouse implementation. It is built and checked by automated scripts and tests, but this release has not yet been fully validated on real Linux PCs or Steam Deck hardware, and keyboard and mouse input has been tested manually on Windows only. Reports are welcome.

1. Download the AppImage from the [latest release](https://github.com/saulob/crackdown-xbox360-recompiled/releases/latest) and mark it executable (right-click > **Properties** > **Permissions** > **Is executable**, or `chmod +x`).
2. Run it, then install your disc image from the **Play** page as on Windows. The game files go in a `game` folder next to the AppImage.
3. On a Steam Deck, do this in **Desktop Mode**, then add the AppImage with **Games > Add a Non-Steam Game to My Library** and play it from **Game Mode**.

If the system cannot mount AppImages with FUSE, the AppImage unpacks itself into a temporary folder and runs from there. Settings and saves are in `user_data`, and logs in `logs`, both next to the AppImage. Requirements, the startup behavior and building the AppImage are in [docs/linux.md](docs/linux.md).

**No game files are included** in either download.

## Hotkeys

| Key | Action |
| --- | --- |
| **F11** | Switch between Windowed and Borderless Fullscreen while playing |
| **F7** | Open the achievements list |
| **F10** | Open the Cheats menu (single player) |
| **F2** | Show or hide the FPS counter |
| **F3** | Show or hide the ping to your co-op partner |
| **Shift** (held while starting) | Bring the launcher back |

## The launcher

The launcher opens before the game. Your choices are saved to `settings.toml` in the `user_data` folder. To turn the launcher off, set **Show this launcher** to **Off** on the Play page. Hold **Shift** while starting to bring it back.

### Play
- **Install from disc image...**, **Install from folder...** and **Reinstall from disc image...**, with the game version checks
- The **Ready to play** status, and the **Show this launcher** setting

### DLC
- **Four-Play Pack**, **Title Update 6** and **Free-For-All Pack**: install, verify and remove them from your own Xbox 360 packages
- **Getting Busy Bonus Pack**: On or Off, once Title Update 6 and the Free-For-All Pack are installed

### Display
- **Display mode**: Windowed or Borderless Fullscreen. Press **F11** while playing to switch between them.
- **Window size** and **Monitor**. The launcher reopens at its last position and size, maximized or in its own F11 fullscreen if it was. This is separate from the game's Display mode.
- **Aspect Ratio**: 16:9 Original, 16:10, 21:9 Ultrawide, 32:9 Super Ultrawide, 4:3, 5:4 or Auto (match display). It sets the game's target rendering format, and the Window size choices follow it.
- **VSync** on or off
- **Presentation**: Letterbox or Stretch

Window size, monitor, VSync and graphics card take effect when you press **PLAY**. If one differs from the launcher's window, the game restarts once in a new window.

### Graphics
- **Graphics card**: the GPU that renders the game; the first detected one is the default
- **Render resolution**: Original (1280x720 at 16:9), 2x (recommended for 1440p), 3x or 4x
- **Internal render resolution**: 100% Native, 75% Performance or 50% Low-end
- **Field of View**: 60 to 110 degrees; 70 (default) is the original view, and **Original (70°)** goes back to it
- **Anti-aliasing**: Off, FXAA or FXAA Extreme
- **Multisampling**: 2x MSAA (default), Off, or 4x MSAA (Compatibility). Applies at the next start
- **Texture filtering**: Game, Off, 2x, 4x, 8x or 16x
- **Sharp HUD text**: On (default) redraws the HUD's text in Arial at the render resolution; Off enlarges the game's own lettering

### Gameplay
- **Language**: the one language setting for the game, the launcher and the port's own screens. See [Languages](#languages). The launcher switches as soon as you choose; the game uses the language when it starts.
- **Player name**: the name shown for your local profile, up to 15 bytes. Empty means User.
- **Skip intro**: starts directly at the title screen, without the startup videos. Off by default.
- **Free Aim**: aim without target lock-on. Off by default.
- **Frame rate**: 30 (Original), 60 (Recommended), 90, 120, 144, 165, 240 or Unlimited
- **Frame counter**: shows the frame rate and frame time (`60 FPS  16.7 ms`) in the top-right corner. Hidden by default. Press **F2** while playing to show or hide it for the session.
- **Frame rate in title**: shows the frame rate in the window title, for example `Crackdown Recompiled | FPS: 60.00`. On by default.
- **Render resolution in title**: shows the render resolution in the window title, for example `Crackdown Recompiled | 2560x1440 | FPS: 60.00`. Off by default.

### Cheats
Optional gameplay modifiers, all off by default. They start with the values saved here, and **F10** in the game changes them for that session only, without touching the launcher settings (keyboard: **Up** / **Down**, **Enter**, **Esc**; controller: D-pad or left stick, **A**, **B**). Cheats apply to the local player in single player only.
- **Infinite Health**, **No Fall Damage**, **Infinite Ammo**, **Infinite Grenades** (independent of Infinite Ammo) and **Infinite Vehicle Health** (the vehicle you drive): Off or On
- **Movement Speed**: Off, 2x, 4x, 6x, 8x or 10x.
- **Jump Height**: Off, 2x, 4x, 6x, 8x, 10x, 15x, 20x, 25x or 30x. It multiplies the apex height in the base game and in Title Update 6.
- **Vehicle Speed**: Off, 2x, 4x or 6x. Raises the engine torque and the engine rev limit of the vehicle you drive, so both acceleration and top speed grow
- **Agility Orbs on Map** and **Hidden Orbs on Map**: Off, Minimap, or Minimap + World. Marks the orbs you have not collected yet, green for agility and magenta for hidden, on the minimap and, with Minimap + World, on the pause menu's city and district maps.

### Controls
- **Button prompts**: Auto, Xbox or PlayStation
- **Keyboard and mouse**: on or off (off by default), and **Mouse sensitivity**
- **Keyboard controls**: every control takes several inputs (keys, mouse buttons and the mouse wheel), and can be replaced or added to. **Reset to defaults** restores them.
- **Vehicle controls**: **PC-style driving** on or off, and the accelerate, brake and reverse, and steering keys

### Online
- **Settings**: Online play, Online name, Show me in Lobby, Ping display and the Connection test
- **Friends**: add friends by friend code, accept or decline requests, and see who is online
- **Lobby**: the players and sessions the service advertises. Joining happens in the game's own menu.

### Achievements
- Every achievement with its icon, description, Gamerscore and unlock status. It shows the same progress as the in-game **F7** list.

### Bug Report
- Describe a problem, pick a session log, and send a report. See [Reporting problems](#reporting-problems).

### About
- The port version, game version and library versions
- Open the game folder, or the saves and settings folder
- **Show settings file**, and **Reset all settings**

## Controllers

Xbox, PlayStation (DualShock / DualSense), generic USB/Bluetooth gamepads, and Steam Input controllers recognized by SDL3 work without setup in both the launcher and gameplay. Multiple connected controllers all feed Player 1, and unfocused instances ignore controller input so one controller never drives two windows at once.

If a controller is not recognized automatically, check the latest log in `logs/` for `Controller: unmapped joystick:` — the line includes the device's name, GUID, and VID:PID. Add a standard [SDL GameControllerDB](https://github.com/mdqinc/SDL_GameControllerDB) mapping line for that GUID to `user_data/gamecontrollerdb.txt` (or `gamecontrollerdb.txt` next to the executable / AppImage; `user_data/gamecontrollerdb.txt` takes precedence, and `SDL_GAMECONTROLLERCONFIG` keeps SDL's environment priority) and restart the game. The file is optional and never overwritten by updates.

## Offline achievements

Crackdown includes offline achievement tracking with the original achievement icons and Gamerscore. Press **F7** while the game is running to open the achievement list, which shows each achievement's icon, description, Gamerscore, unlock status and progress, and can be scrolled and closed with the keyboard or a controller. An unlock notification appears when you earn one. Unlock progress is saved automatically on this PC, and the launcher's **Achievements** page shows the same list without starting the game.

Everything stays offline: there is no Xbox Live connection, Microsoft sign-in or online achievement synchronization, and nothing about offline achievements is sent anywhere.

## Known issues

- Background music may occasionally stop during gameplay while sound effects and voices continue.
- Português Brasil needs further runtime validation after its latest corrections, and Chinese (Traditional) needs runtime confirmation.
- Online co-op multiplayer is new and has not been validated in a real match yet. See [docs/online.md](docs/online.md).
- Local Network (LAN) co-op and co-op at 60 FPS have not been validated in a real game on two PCs yet.
- Linux and Steam Deck are experimental. The fix for the startup crash in v1.0.0 (#39) waits for confirmation from the affected systems.
- The cause of a Direct3D 12 crash after a long session (#46) is not confirmed. The session log now records why the graphics device was lost.
- At high frame rates the character can still speed up going downhill (#18) and sometimes ends up inside a wall after grabbing a ledge (#37).
- The chance-of-success notice can sit off screen or be cut off at some resolutions (#20, #35), and water surfaces can show texture seams (#36).
- Not yet checked in game: Title Update 6's two timer and fade routines that now follow the frame rate ([docs/title-update-6.md](docs/title-update-6.md)), the **Sharp HUD text** setting, and Japanese, Korean and Chinese online notices drawn from the bundled Noto Sans CJK font.

## Screenshots

<img width="2553" height="1426" alt="gameplay" src="https://github.com/user-attachments/assets/d14c97f8-2f76-40b6-aafe-295d382e9dd0" />

<img width="2556" height="1437" alt="gameplay" src="https://github.com/user-attachments/assets/1e8867e4-a351-4c86-b9b5-edeb35645009" />

## Reporting problems

The launcher's **Bug Report** page builds a report from a problem description and a selected session log, shows an exact preview of what will be sent, and sends it and gives you a private receipt. **My reports** tracks the status, developer messages and test requests, and can resend a crash dump. Reports and crash dumps are always sent only when you choose to send them. See [docs/bug-reports.md](docs/bug-reports.md) for the workflow, the private receipt, the local history, the administrative dashboard, rate limits and retention.

If the game does not start or crashes, you can also open an [issue](https://github.com/saulob/crackdown-xbox360-recompiled/issues). Attach the newest `crackdown_*.log` file from the `logs` folder next to the program (next to the AppImage on Linux), and say what you were doing when the problem happened. The launcher's **About** page opens that folder. **Detailed logging** is on by default; turned off, a normal session still writes a shorter log but discards it on exit, while a crash keeps it.

- **Crash (Windows)**: the session log ends with a `CRASH REPORT` section, and a paired minidump (`<log name>.dmp`) is written next to it. The dump stays on your PC unless you choose to attach it to a bug report.
- **Crash (Linux)**: the session log ends with a `CRASH REPORT` section. No dump file is written.
- **Freeze**: when the game stops producing frames, the hang watchdog appends a delimited hang report to the same session log; on Windows it holds every thread's call stack. There is no separate hang file.

For Linux reports, please also say your distribution and graphics card, and whether you start the AppImage from Steam.

## Building it yourself

The recompiled C++ is generated from your own game files, so the repository does not contain it. Clone with submodules, so the TRG launcher is included:

```powershell
git clone --recurse-submodules https://github.com/saulob/crackdown-xbox360-recompiled.git
```

In an existing clone, run `git submodule update --init --recursive`.

1. Install Visual Studio with the C++ and LLVM/Clang components (Clang 22 or newer).
2. Extract the files of your disc into `game\assets`, so that `game\assets\Default.xex` exists.
3. `.\tools\build.ps1` builds `build\crackdown.exe` (Release), one executable with both guests. It prepares what it needs: it installs the pinned ReXGlue SDK 0.15.0 in `tools\rexglue` (another version is kept beside it as `win-amd64-<version>`), rebuilds ReXGlue's runtime and Xenos GPU plugin from this project's patches (`patches\rexglue-sdk`, pinned by its `baseline.env`) when their hashes do not match (network access the first time), and generates the base game's C++ into `generated\default` from your `game\assets\Default.xex` when it is stale. The same applies to `generated\tu6` once it exists. A missing input is named, with the folder where it goes.
4. `.\tools\test.ps1` builds and runs every automated headless test: unit, runtime, patch, ABI, script and packaging tests. A group that cannot run is BLOCKED and says why; a run with a BLOCKED group is never a success.
5. `.\tools\package-release.ps1` makes the release ZIP in `dist\`. It builds the same way, builds the update helper `trg-updater.exe` with MSYS2 CLANG64 (`pacman -S mingw-w64-clang-x86_64-toolchain`), refuses to package a runtime that does not match the patches, and publishes nothing.

Each of them shows one progress area and a short report, and keeps the complete output under `out\logs\validation\run_NNN` with a single ZIP (`crackdown-validation.zip`) to share, also after a failure. `.\tools\build.ps1 -ValidateAll` builds and tests Windows and Linux in one run and one ZIP. For Title Update 6, run `.\tools\codegen-tu6.ps1 -UpdatePackage <package>` once: it makes `generated\tu6`, and without it the build carries the base game only.

The Linux commands also run from PowerShell on Windows. They pick a WSL distribution that has the build tools (the oldest glibc, so the build matches what ships), convert the paths and pass the arguments through, so no `wsl.exe` command, distribution name, user or Linux path is needed:

```powershell
.\tools\build.ps1 -Linux            # Release build in out/build/linux-amd64-release
.\tools\test.ps1 -Linux            # every automated Linux headless test
.\tools\test.ps1 -Linux -Filter 'crash_report_tests elf_abi_tests'   # words or commas are alternatives
.\tools\test.ps1 -Incremental        # a native test unchanged since it passed is CACHED PASS, not run (-Linux -Incremental too); -Fresh runs everything
.\tools\package-linux.ps1          # the AppImage, in dist\
```

If no WSL distribution can run the step, the run is BLOCKED (exit code 2) and says why; it is never reported as a success. On Linux itself the same commands are `bash tools/build.sh`, `bash tools/test.sh` and `bash tools/package-linux.sh`. Codegen only runs on Windows: the Linux tree reads `generated/` from the same checkout, checks it and says what is stale.

The Linux AppImage is packaged in a distribution with glibc 2.31 (Ubuntu 20.04) and keeps that baseline. See [docs/linux.md](docs/linux.md), [docs/build-workflow.md](docs/build-workflow.md), [docs/title-update-6.md](docs/title-update-6.md) and [docs/rexglue-patches.md](docs/rexglue-patches.md).

Settings are in `user_data/settings.toml`, and logs in `logs/crackdown_NNN.log`, beside the program (a per-user folder is used if that folder is read-only).

## Sponsoring

Crackdown Recompiled is maintained and developed in my free time. If you enjoy the project or find it useful, consider supporting its continued development.

<p align="center">
<a href="https://github.com/sponsors/saulob" target="_blank"><img src="https://img.shields.io/badge/GitHub%20Sponsors-Sponsor-EA4AAA?style=for-the-badge&logo=githubsponsors&logoColor=white" alt="GitHub Sponsors"></a>
</p>

## Credits

- Crackdown by Realtime Worlds, published by Microsoft Game Studios (2007). This is an unofficial fan-made PC port. It is not affiliated with or endorsed by Microsoft or Realtime Worlds, and it contains none of their files.
- [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk) for the recompiler and runtime (BSD 3-Clause)
- [TRG Launcher](https://github.com/TekRantGaming/trg-launcher), the launcher interface, pinned at v1.1.0, licensed under the MIT License
- [Liberation Sans](https://github.com/liberationfonts/liberation-fonts) 2.1.5 and a subset of [Noto Sans CJK JP](https://github.com/notofonts/noto-cjk) 2.004, both under the SIL Open Font License 1.1, ship in the `fonts` folder with their license texts
- The licenses of the libraries the release includes are in the `licenses` folder of the ZIP and in the AppImage

## AI disclosure

AI tools were used to assist with code analysis, development, debugging and documentation. Changes were directed, tested and reviewed by the maintainer.

## License

Original code in this project is licensed under the GNU General Public License v2.0 only (GPL-2.0-only). See [LICENSE](LICENSE).

Third-party components retain their respective licenses and notices. See [packaging/licenses/ReXGlue-LICENSE.txt](packaging/licenses/ReXGlue-LICENSE.txt) and [packaging/licenses/THIRD-PARTY-LICENSES.txt](packaging/licenses/THIRD-PARTY-LICENSES.txt).

No game files are included. Crackdown and its assets are not covered by this project's license.

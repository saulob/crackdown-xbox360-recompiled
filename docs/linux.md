# Linux and Steam Deck

The Linux build is a native x86_64 program, not a Windows build under Proton or Wine. It uses the same code and the same
launcher as the Windows build: ReXGlue SDK 0.15.0's Linux runtime and the Xenos GPU plugin's Vulkan backend, both built
with the project's patches. It ships as one AppImage, which is also the Steam Deck build.

**Experimental.** The AppImage is built and checked by the project's scripts and the automated tests pass on Linux, but
this release has not yet been fully validated on real Linux PCs or Steam Deck hardware. Reports are welcome.

Every launcher setting works on Linux, including **Graphics card**, which enumerates hardware Vulkan physical devices
(excluding software rasterizers) and selects `vulkan_device`. When no specific card is chosen, the runtime prefers the
dedicated GPU, and the usual selection variables (`DRI_PRIME`, `MESA_VK_DEVICE_SELECT`, `VK_LOADER_DEVICE_SELECT`,
`__NV_PRIME_RENDER_OFFLOAD`) take precedence when set. RenderDoc is detected only when already loaded in the process
(for example via `renderdoccmd` or explicit `ENABLE_VULKAN_RENDERDOC_CAPTURE=1`); normal execution never loads RenderDoc
automatically.

## Requirements

- 64-bit x86 Linux with glibc 2.31 or newer, such as Ubuntu 20.04 or later (`ldd --version` shows it)
- A Vulkan driver (Mesa RADV on a Steam Deck and most AMD and Intel PCs)
- An X11 or Wayland desktop (the runtime loads `libX11`, `libX11-xcb`, `libxcb` and `libwayland-client`)
- `zenity` or `kdialog` for the launcher's file picker, and `xdg-open` for its folder buttons
- `curl` for the update check, update downloads and bug reports
- Your own Crackdown disc image or its extracted files (see the README for the exact version)

The AppImage carries the C++ runtime of its build machine (GCC 13 or newer). It is used only when the system's own copy
is older than GCC 13.

## Installing

1. Download **CrackdownRecompiled-v…-x86_64.AppImage** and put it in a folder you can write to.
2. Make it executable: right-click it > **Properties** > **Permissions** > **Is executable**, or
   `chmod +x CrackdownRecompiled-v*-x86_64.AppImage`.
3. Run it. The launcher opens.
4. On the **Play** page click **Install from disc image...** and pick your Crackdown `.iso` (or **Install from folder...**
   for extracted files). The game files, about 6 GB, are copied into a `game` folder next to the AppImage.
5. Press **PLAY**.

### Steam Deck

This is the intended flow. It has not been tried on a Steam Deck itself.

1. In **Desktop Mode**, do steps 1 to 5 above. Copy your disc image to the Deck first (USB stick, SD card or network).
2. In Steam: **Games** > **Add a Non-Steam Game to My Library**, and pick the AppImage.
3. Return to **Game Mode** and start it from your library.

Use the touchscreen or the trackpads in the launcher. A controller's **Start** button presses Play, and the D-pad, left
stick, A and B move through the launcher.

### If the AppImage does not start

An AppImage mounts itself with FUSE before any of its own code runs. Where that mount is not possible, for example when
Steam starts a non-Steam AppImage in an environment without a working FUSE helper, the AppImage unpacks itself into a
private folder under `/tmp` (about 70 MB), runs the game from there with the same arguments, returns the game's exit
status and removes the folder afterwards. Nothing has to be set in Steam. A restart of the game from the launcher starts
the original AppImage again and goes through the same steps. Where FUSE works, the AppImage is mounted and nothing is
unpacked. Only a failed mount triggers this: a damaged AppImage is still reported as damaged. `game`, `logs` and
`user_data` stay next to the AppImage in both cases.

In that case a line such as `Error: $FUSERMOUNT_PROG not set` can still appear in the terminal or Steam's log; it is
expected and harmless. To force the unpacking, set the game's Steam **Launch Options** to

```
APPIMAGE_EXTRACT_AND_RUN=1 %command%
```

(`%command% --appimage-extract-and-run` does the same). `VERBOSE=1` makes the AppImage print which path it took.

### If Vulkan is unavailable

When the Vulkan graphics system cannot start, the program opens a small launcher window drawn without the GPU. It shows
the game files and graphics status; **Play** explains that a working Vulkan driver is needed and points at the `logs`
folder next to the AppImage, and **Quit** closes it. It does not need zenity or any other helper.

## Where things are

| What | Where |
| --- | --- |
| Game files | `game` next to the AppImage |
| Logs | `logs` next to the AppImage (`user_data/logs` if that folder is not writable) |
| Settings, saves, shader cache | `user_data` next to the AppImage |

A build run outside an AppImage keeps `game`, `logs` and `user_data` next to the program instead. `--game_data_root` and
`--user_data_root` override the folders, as on Windows.

- **Window icon.** The program sets its window icon from the AppImage's own icon file, so it does not depend on the
  AppImage being integrated into the desktop.
- **Application ID.** The program tells the desktop it is `io.github.saulob.crackdown` (the Wayland app_id and the X11
  window class). The `.desktop` file in `packaging/linux` has the same name and sets it as `StartupWMClass`, and
  `tools/package-linux.sh` stops if they differ.
- **Crash reports.** Fatal POSIX signals (`SIGSEGV`, `SIGBUS`, `SIGILL`, `SIGFPE`, `SIGABRT`) append a structured crash
  report block to the active session log via an alternate signal stack: the signal and its code, what is mapped at the
  faulting address, module-relative addresses, the build IDs of the modules involved and the last startup step. The stack
  trace lists return addresses found on the stack, so some may be stale. Windows minidump (`.dmp`) attachments are
  Windows-only and are not fabricated on Linux.
- **Hang reports.** When the game produces no frame for 10 seconds while its window is focused, a hang report block is
  appended to the session log. Unlike on Windows, it carries no thread call stacks.
- **Pipeline cache.** Writable Vulkan pipeline cache files stay under `user_data` outside the read-only AppImage and are
  never packaged into releases.

## Known limits

- Little testing on real hardware: rendering, audio, controllers and performance are largely unconfirmed on Linux.
- [Local Network (LAN)](online.md#local-network-lan) co-op needs UDP ports 31001 to 31005 open to the local network
  in the firewall (with ufw: `sudo ufw allow from 192.168.0.0/16 to any port 31001:31005 proto udp`, with your
  network's own range). It needs no internet connection and has not been played on Linux or Steam Deck.
- Holding **Shift** to bring the launcher back works only if the window gets keyboard focus while Shift is still held,
  because SDL cannot read the keyboard before the window has focus. Keep Shift held until the launcher appears.
- The VSync setting maps to Vulkan's present mode: **Off** allows immediate presentation (tearing), **On** uses mailbox or
  FIFO.
- On a Wayland desktop with display scaling above 100%, window sizes can come out larger than chosen. ReXGlue sizes its
  window this way on Linux.
- The window title shows the frame rate and render resolution where the window system displays titles.

## Building the AppImage

From PowerShell on Windows, `.\tools\package-linux.ps1` does everything below in a suitable WSL distribution (glibc 2.31 or
older) and reports the AppImage path. On Linux or WSL by hand, from a clone with the TRG launcher submodule, after `tools/codegen.ps1` has generated
`generated/default` on Windows and with your own `game/assets/Default.xex` in place (it is only read to check that the
generated code is current). The SDK, the patched runtime, the AppImage tools and the runtime are prepared by the script,
which also keeps its logs and one ZIP to share under `out/logs/validation/run_NNN`, also after a failure:

```sh
tools/package-linux.sh            # package the Release build tools/build.sh makes (or finds current)
tools/package-linux.sh --clean    # clean Release build first
```

It needs `clang-20`, `clang++-20`, `lld-20` (the game links with ThinLTO), CMake 3.25+, Ninja, git, wget or curl,
unzip or python3, binutils, the GCC 13 or newer C++ runtime and headers, and the X11/Wayland client libraries.

The AppImage needs the glibc of the machine that built it, so releases are built on Ubuntu 20.04 (glibc 2.31). The script
warns when the build machine's glibc is newer and stops if any packaged library needs more than 2.31.
`tools/setup-linux-build-env.sh` prepares a clean Ubuntu 20.04 machine for it, as root: clang 20 from
[apt.llvm.org](https://apt.llvm.org), the GCC 13 runtime from the `ubuntu-toolchain-r/test` PPA, CMake 3.31.8 and the
SDK's build dependencies. libdecor 0.2.2 and PipeWire 0.3.48 are not packaged for 20.04, so the script builds them from
their pinned commits into `/usr/local`; SDL loads both at run time and needs only their headers to build the Wayland
decoration and PipeWire audio backends, so the AppImage does not carry them. This is for a fresh, separate machine (CI or
another PC); in `UbuntuBuild` (below) the script prints a pointer to `ub-doctor` and exits unless `UB_FORCE_SETUP=1`. To make
such an environment in WSL:

```sh
wsl --import <name> <folder> ubuntu-base-20.04.5-base-amd64.tar.gz
wsl -d <name> -u root -- bash tools/setup-linux-build-env.sh
```

The base image is `ubuntu-base-20.04.5-base-amd64.tar.gz` from cdimage.ubuntu.com (SHA-256
`60e216b60947653dc8989be3821380268315b99b2959c29882781541bfe5a426`); a Docker `ubuntu:20.04` container works the same way.

The script runs `tools/build.sh release`, the build `build.ps1 -Linux` makes: the SDK in `tools/rexglue/linux-amd64`, the
patched Release runtime and the `linux-amd64-release` build tree are the same ones, so whatever is current there is not
prepared, cloned, configured or compiled again, and no RelWithDebInfo runtime is built (a development build of that
configuration builds its own, on request). The AppDir is assembled in `/var/lib/ubuntu-build/work/crackdown/release` in
`UbuntuBuild` (`~/crackdown-linux-build` where `ub-run` does not exist; `CRACKDOWN_WORK` overrides both). The script downloads
appimagetool with its SHA-256 check (kept in the shared download cache `UB_DL_CACHE` when set), builds the AppImage runtime
(below), checks the AppDir with `tools/check-appdir-files.sh` (no game files, saves, logs, local paths, RenderDoc or Vulkan
layers, Windows binaries or `DEBUG_SAULO`), and writes `dist/CrackdownRecompiled-v<version>-x86_64.AppImage` with its `.sha256` (`--out-dir DIR` writes them to
DIR instead of `dist`). It publishes nothing. It prints the commit it was run on and says when the working tree has
uncommitted changes.

### WSL build environment (UbuntuBuild)

- Every Linux/AppImage build of this project runs in the shared WSL distribution `UbuntuBuild` (Ubuntu 20.04, glibc 2.31, in
  `M:\WSL\UbuntuBuild`), shared with the other projects; `.\tools\package-linux.ps1` finds it by itself. The old
  per-project distributions (`*FocalBuild`, `HcuJammyBuild`) are retired.
- `tools/package-linux.sh` enters `ub-run --project crackdown --config release` by itself: its own build directory per
  project and configuration (`$UB_WORK`, `/var/lib/ubuntu-build/work/crackdown/release`), a private `TMPDIR` removed when it
  ends, at most 4 workers (`UB_JOBS`) and one build per project and configuration; different projects build in parallel.
- The patched ReXGlue SDK source of the Linux builds and tests is its own checkout (`$UB_PROJECT_CACHE/rexglue-sdk-<version>-<commit>`,
  else `out/rexglue-sdk-<version>-<commit>-linux`), never the Windows one in `out/`: the two patch series differ, and one
  tree cannot hold both. `tools/build-patched-rexruntime.sh --prepare-source [DIR]` creates or re-patches it, and does nothing
  when the series stamp is current.
- A build tree under `$UB_WORK/crackdown/<config>` is accepted by `--reconcile-staged` only for the run that `ub-run` started
  (`UB_RUN_ID`, `UB_PROJECT=crackdown`, matching `UB_CONFIG`), when it is owned by the current user, has no symbolic link on its
  path, is not inside the repository and its `CMakeCache.txt` points at this repository. Any other folder outside the
  repository is refused.
- The Worker integration test needs Node.js 22.13 or newer. It is taken from `PATH`, else from `CRACKDOWN_NODE_DIR`, else from
  a shared tool folder (`/opt/stonekeep-test/node/bin`) that is not writable by group or others. Nothing is installed; without
  Node.js the group is reported BLOCKED, never passed.
- Do not install packages or toolchains in `UbuntuBuild`: it is provisioned once for all projects (`ub-doctor` checks it). Do
  not change `Ubuntu-24.04`.
- Clean up only with `ub-gc` (dry run by default, respects the locks of other builds). Do not delete directories of
  `/var/lib/ubuntu-build` or a global `/tmp`, and do not use `wsl --shutdown`, `--terminate` or `--unregister`.
- `ub-run` is not an authorisation: building, including in WSL and in the background, still needs the user's explicit request.

### The AppImage runtime

The runtime is the small program at the front of every AppImage that mounts it and starts AppRun. The project builds its
own from the upstream [AppImage/type2-runtime](https://github.com/AppImage/type2-runtime) source, because the released
runtime stops when FUSE cannot mount the AppImage:

- `patches/appimage-runtime/baseline.env` pins the upstream commit (`dd6cebe`, tag `20251108`), the Alpine 3.21.0 root file
  system the build runs in, and the SHA-256 of the reviewed result.
- `patches/appimage-runtime/0001-extract-and-run-when-fuse-fails.patch` is the whole change: when the FUSE mount fails the
  runtime uses its own extract-and-run code instead (the one `APPIMAGE_EXTRACT_AND_RUN` selects); each run gets a private
  extraction folder, termination signals reach the game, and the folder is really removed afterwards.
- `tools/build-appimage-runtime.sh` fetches that commit, checks it, applies the patch and runs upstream's own chroot build
  (needs root or sudo, git, tar and network access). The result is checked (type 2 magic, static, the version string) and
  compared with the pinned SHA-256; if the checksum differs, packaging stops: review the new build and update
  `RUNTIME_SHA256`. `--check FILE` verifies a runtime or a finished AppImage.

A build prints, and saves next to the runtime as `<runtime>.manifest`, what produced it. The runtime's static components and
their licenses are listed in `THIRD-PARTY-LICENSES-LINUX.txt` inside the AppImage. The runtime is rebuilt only when the
pins or the patch change. The pinned Alpine packages are no longer served, so the reviewed runtime cannot be rebuilt: when
`UB_RUNTIME_STORE` is set, `tools/build-appimage-runtime.sh` first takes `<RUNTIME_SHA256>/runtime-x86_64` (and
`runtime.manifest`) from that store, still checks it against the pinned SHA-256 and the version string, and keeps a verified
runtime there with the same layout.

For a plain build without packaging, `tools/build.sh` (`release`, `relwithdebinfo` or `debug`) installs the pinned SDK in
`tools/rexglue/linux-amd64` (another version is kept as `linux-amd64-<version>`), builds the patched ReXGlue libraries when
they are missing or out of date and then the `linux-amd64-<config>` preset into `out/build/<preset>`. `tools/test.sh`
prepares the same things and runs every automated headless test; a test filter may be several words or a comma list.
`tools/build.sh --validate-all` is the build and then the tests in one run. From PowerShell,
`.\tools\test.ps1 -Linux -Filter 'crash_report_tests crackdown_log_abi_runtime_tests'` runs them from PowerShell.

`tools/test.sh`, `tools/run-sdk-internal-test.sh` and `tools/run-sdk-benchmarks.sh` are compact runs: one progress area, the
whole output in `out/logs/validation/run_NNN` and, when they end (also on failure, a block, a timeout or Ctrl+C),
`crackdown-validation.zip` there, which the report ends by naming as `Share this file:`. The ZIP is made with `zip`, or
`python3` when `zip` is missing. `tools/run-sdk-benchmarks.sh --repeat N --affinity auto|pcores|none` repeats a measurement
and, on a hybrid CPU, pins only the benchmark command to the performance cores with `taskset`; `tools/benchmark_env.py` writes
the record beside each CSV. Comparing CSV files needs `pwsh`: `tools/run-sdk-benchmarks.ps1 -Compare`.

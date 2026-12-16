# Building Crackdown

Normal development, with guest code that is current:

    .\tools\build.ps1          # build
    .\tools\build.ps1 -Run     # build, then launch the game

When `build.ps1` prints `Guest code: stale`, regenerate the guest code once, then build:

    .\tools\codegen.ps1
    .\tools\build.ps1 -Run

- **Guest code** (`generated\default`) is regenerated only by `tools\codegen.ps1`. `build.ps1` never runs codegen. It
  compares content hashes of the XEX, `crackdown_manifest.toml` and every include with
  `generated\codegen-inputs.stamp`, and stops when they differ. A patch that touches `src/codegen/` changes the
  codegen tool too: `codegen.ps1` then builds `rexglue.exe` from the patches into `out\rexglue-codegen` and uses it,
  and the stamp records that tool, so adding or editing such a patch makes the guest code stale. The tool identity
  includes the SDK commit of the active stack, so a new SDK makes the guest code stale even when the codegen patches
  are the same. When `tools\rexglue\win-amd64` holds another SDK version, `codegen.ps1` moves it aside to
  `win-amd64-<version>` and extracts the pinned release.
- **ReXGlue runtime and GPU plugin** (`tools\rexglue\win-amd64`) are checked by content hash on every build. The
  fingerprint covers the baseline of the active stack (`patches\rexglue-sdk-stack.env` names it, currently
  `patches\rexglue-sdk-v0.14\baseline.env`), the build settings in
  `tools\rexruntime-patch.ps1`, the toolchain and every `*.patch` file. When it does not match, `build.ps1` rebuilds
  the runtime itself, or restores the stock files when there are no patches. Adding, editing, renaming or removing a
  patch is enough; nothing else needs to change.
- **DLLs next to `crackdown.exe`** are compared with the installed files by hash after every build and before `-Run`.
  `-Run` does not start a stale or mismatched build.

Manual, for diagnosis only:

    .\tools\build-patched-rexruntime.ps1 -Check     # report the installed runtime and GPU plugin
    .\tools\build-patched-rexruntime.ps1 -Restore   # put the stock release files back

Only the requested `-Config` is built and installed (default: `RelWithDebInfo`), for targets `rexruntime` and
`rexgpu-xenos`. Debug and Release keep separate runtime stamps; all configurations use the same patch set.
Pass the same `-Config` to manual `-Check` or `-Restore` commands.

One build folder can be built as Release and as RelWithDebInfo in turn. After each build the staging step deletes the
runtime DLLs of the other configurations next to `crackdown.exe` (names from the baseline, never anything else) and
restages the installed ones, then runs the unchanged mixed-configuration and SHA-256 checks. It refuses any folder that
is not a CMake build folder strictly inside the repository, outside `tools\rexglue`, with no link in its path. Packaging
and `-Run` keep the strict check. Linux does the same through `tools/build-patched-rexruntime.sh --reconcile-staged`.

Toolchain detection restores `.EXE` to `PATHEXT` when missing before invoking `vswhere.exe`. This is needed when
a Windows PowerShell process inherits an incomplete environment from WSL; builds still use native Windows paths
and Visual Studio's Clang, LLD, CMake, Ninja and x64 SDK environment.

## Profile-guided optimization of the GPU plugin

The GPU plugin (`rexgpu-xenos.dll`, which holds the command processor) is built with profile-guided optimization in
Release when `patches\rexglue-sdk-pgo\rexgpu-xenos.profdata` exists (patch 0102). The profile's SHA-256 is part of the
runtime fingerprint, so replacing it rebuilds the runtime, and deleting it builds the plugin without the profile. The
profile was recorded with an instrumented build of the plugin (clang `-fprofile-generate`) during five minutes of city
driving and combat on foot, and merged with Visual Studio's `llvm-profdata`.

Functions whose code changed since the profile was made are optimized without it (clang matches functions by name and
control-flow hash, and the build silences the out-of-date warnings), so a stale profile only means less optimization,
never a failed build. Static functions are named with their source path, so their part of the profile only applies to a
clone at the same path as the one it was made in; member and other external functions match anywhere.

## Tests, launcher and packaging

    .\tools\test.ps1                         # pure-logic headless tests (backward-compatible default)
    .\tools\test.ps1 -Group all              # all headless tests (pure + patches + runner + runtime; graphical tests reported SKIPPED)
    .\tools\test.ps1 -Lote1                  # focused Lote 1 headless regression suite (pure + patches + runtime)
    .\tools\test.ps1 -RuntimeTests           # headless runtime-linked tests against the patched ReXGlue runtime
    .\tools\test.ps1 -Group patches          # SDK patch guards and Windows/Linux patch series + fingerprint validation
    .\tools\test.ps1 -Group runner           # test runner infrastructure self-tests
    .\tools\test.ps1 -Filter <regex>         # filter tests by regex (combinable with -Group / -Lote1 / -RuntimeTests)
    .\tools\test.ps1 -ListGroups             # list all available test groups and member tests without building
    .\tools\test.ps1 -Jobs <N>               # override memory-aware compile concurrency (or CRACKDOWN_TEST_JOBS)
    .\tools\build.ps1 -Target <names>        # build specific targets (e.g. crackdown_shutdown_order_tests for manual run)
    .\tools\test-release-check.ps1           # the release scanner accepts a clean folder and refuses player data and game files
    .\tools\package-release.ps1              # local Release build and dist\Crackdown-v<version>-windows-x64.zip
    .\tools\stamp-release-hashes.ps1         # writes the artifacts' SHA-256 into the release notes

`tools\test.ps1` compiles only the affected test targets incrementally (never triggering a full game build), scales
compilation concurrency conservatively based on available physical RAM (`-Jobs` or `CRACKDOWN_TEST_JOBS` overrides it;
`-Sequential` forces 1 job), runs tests sequentially, displays live progress with elapsed time and ETA, and persists
per-group timing history in `out\test-history\timings.json`. Runtime tests validate the installed ReXGlue runtime
fingerprint and stage the verified `rexruntime*.dll` before running. Tests that create windows or require graphics,
audio, or interactive input (the real-window `crackdown_shutdown_order_tests`) are never executed automatically and are
reported separately as `MANUAL/SKIPPED`; `crackdown_shutdown_order_headless_tests` runs the same shutdown sequence on
SDL's offscreen video driver and does run.

`update_helper_tests` is manual as well: it copies, replaces and relaunches itself, and Windows Defender quarantines that
fresh unsigned binary (`Trojan:Win32/Bearfoos.A!ml`). It is neither built nor run automatically, and no exclusion is added
for it. `update_tests` covers the install transaction, the helper's exit paths up to the restart, the restart command line
and environment, the parent wait and the helper's imports without starting a program. Only the manual test covers a real
replace and restart through `trg-updater.exe`.

`crackdown_lote1_runtime_tests` and `crackdown_lote3_audio_runtime_tests` need classes the ReXGlue modules do not export
(`APU`, `XMADecoder`, `TitleState`, `SocketObject`). `tools\run-sdk-internal-test.ps1` builds each one inside the
patched SDK build tree (`tests\sdk_internal\include.cmake`, injected through `CMAKE_PROJECT_INCLUDE` for that
configure only) against the SDK's own module object files, the way the SDK's unit tests link them, so they test the
sources the installed runtime was built from. The shared libraries stay unchanged and nothing is exported for the tests.
The linker reports each `stbi_*` symbol that `rexxam` and `rexui` both define; the script counts and filters exactly
those notices and fails on any other warning.

On Linux, `tools/run-sdk-internal-test.sh <name> [Release|RelWithDebInfo]` does the same against the workspace
`tools/build-patched-rexruntime.sh` built (`CRACKDOWN_SDK_SOURCE` selects another). `tools/test.sh` runs the pure-logic
tests, then, when the linux-amd64 SDK and the codegen output are present, the headless runtime tests of the guests'
session code (`CRACKDOWN_TEST_RUNTIME=0` skips them). Run it as an ordinary user: the tests that simulate failures do not work as root. Its standalone
`online_integration_tests` and `online_websocket_tls_tests` entries report skipped because they need a server; the
`online_integration_loopback` and `online_websocket_tls_front` entries run the same binaries against one.

### Mandatory Testing Workflow for All Future Lotes

Every future modernization lote must:

- Add or update focused regression tests for its changes.
- Register new test targets in `tests/CMakeLists.txt` or `tests/cmake/*.cmake` and update `tools/test.ps1` test groups when necessary.
- Compile all new and affected test targets (never leave new tests uncompiled).
- Execute focused headless regression tests (never launch the game, launcher, GUI, or graphical tests automatically, and avoid full game builds unless explicitly requested).
- Report actual pass, fail, and skip counts, compiler warnings, exit codes, and execution durations.
- Preserve memory-aware concurrency limits, progress reporting, elapsed time, ETA, and persistent timing history.

`package-release.ps1` builds into `build-release\`, stages only the allow-listed files and refuses to continue if
the staging folder holds game files, saves, logs, settings or local paths. Nothing is published or uploaded.
The packaged `trg-updater.exe` is built by `tools\build-updater.ps1` with MSYS2 CLANG64 (static, Windows system DLLs
only); its `trg-updater.debug` goes to `dist\Crackdown-v<version>-windows-x64-symbols\`, outside the ZIP.

The launcher is the TRG library in `third_party/trg-launcher` (git submodule, pinned commit). CMake copies it to
`<build dir>/trg-launcher-patched`, applies `patches/trg-launcher` to that copy, and builds it there, so the submodule
checkout stays clean. It has no upstream license file; get one from its author before distributing a package.

Patches with a `.windows` or `.linux` suffix apply only on that platform; unsuffixed patches apply everywhere.
See `docs/rexglue-patches.md` for what each patch is for.

## Linux

Codegen only runs on Windows. The Linux scripts use the `generated\default` it wrote, and
`tools/check-guest-code.sh` stops them when `generated/codegen-inputs.stamp` no longer matches the manifest, the XEX,
the includes and the codegen patches.

    tools/build.sh [release|relwithdebinfo|debug]   # build into out/build/linux-amd64-<config>
    tools/test.sh                                    # tests that need no game files
    tools/package-linux.sh [--clean] [--out-dir DIR] # Release build and AppImage in dist/
    tools/build-patched-rexruntime.sh --check tools/rexglue/linux-amd64 --config Release   # report the installed runtime

`tools/build-patched-rexruntime.sh` is the Linux counterpart of `tools\build-patched-rexruntime.ps1`: the same pinned
source and patches, the Linux patch set, and a stamp checked before every build and after staging. The CMake build runs
the same check. See `docs/linux.md` for the build environment and the AppImage.

## Incremental Builds, CPU Baseline, and Release Hardening (Lote 16)

- **Incremental stability and PCH**: `src/embed_files.cmake`, `CMakeLists.txt` (`file(CONFIGURE ...)`), `cmake/crackdown_guests.cmake`, and `tools/build-common.ps1` (`Copy-IfChanged`) preserve timestamps when generated or staged outputs are byte-identical. Base and TU6 guests keep separate PCH artifacts because their generated symbol-renaming headers (`crackdown_guest_symbols.h`) differ; `-DCRACKDOWN_ENABLE_PCH=OFF` disables guest PCH cleanly when needed.
- **Memory-aware concurrency**: Both `tools\build.ps1` and `tools\test.ps1` share `Get-BuildJobLimit` in `tools\build-common.ps1`, capping automatic compile jobs from available physical RAM while honoring explicit `-Jobs N` and `-Sequential` overrides (compatible with Windows PowerShell 5.1 and PowerShell 7). Use `.\tools\test.ps1 -Lote16 -Jobs 1` for the Lote 16 regression suite.
- **CPU compatibility (non-AVX2)**: ReXGlue runtimes and GPU plugins are built with `-march=x86-64-v2` (SSSE3, SSE4.1, SSE4.2, POPCNT, CMPXCHG16B; no AVX/AVX2/FMA required). `crackdown` compiles with `-msse4.1` and runtime-dispatches FMA3 via CPUID + OSXSAVE + XGETBV (`0095-fused-vector-multiply-add.patch`) with an IEEE-754 double-precision round-to-odd fallback on non-FMA/non-AVX2 CPUs. Startup CPU capability detection (`src/cpu_features.cpp`) is compiled with `-mno-avx -mno-avx2 -mno-fma`. Physical non-AVX2 hardware execution still requires manual testing on suitable hardware.
- **Release packaging transactions and scanning**: `tools\package-release.ps1` (`Crackdown-v<version>-windows-x64.zip`) and `tools/package-linux.sh` (`CrackdownRecompiled-v<version>-x86_64.AppImage`) derive versions from `project(crackdown VERSION ...)` in `CMakeLists.txt`, scan for forbidden game data, saves, logs, receipts, test history, shader caches, debug symbols, RenderDoc/Vulkan layers, `DEBUG_SAULO` markers, and ASCII/UTF-16 local path leaks, and replace final archives and `.sha256` files atomically only after full verification passes.

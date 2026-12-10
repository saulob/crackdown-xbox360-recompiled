# ReXGlue SDK Migration Guide (`v0.10.0` -> `v0.12.0`)

Reusable pilot migration procedure for Xbox 360 recompilation projects migrating from ReXGlue SDK `v0.10.0` to `v0.12.0`.
The active baseline is now `v0.14.0`; see `docs/rexglue-v0.14-migration-ledger.md` for that migration and its rollback to
`v0.13.0`, and `docs/rexglue-v0.13-migration-ledger.md` for the one before it.

## 1. Selected Upstream Baseline

| Field | Previous Baseline | Selected Target Baseline |
| :--- | :--- | :--- |
| **SDK Version** | `0.10.0` (`v0.10.0`) | `0.12.0` (`v0.12.0`, released 2026-11-28) |
| **Full Commit SHA** | `f5337cdc947ff6d4c4196737e2c807a48f2a1fc2` | `80d48f47ea2e68a5edcc8aec8ba758d8de07fefe` |
| **Upstream Commits** | baseline | +458 commits (`358` in `v0.11.0`, `100` in `v0.12.0`) |
| **Windows Archive SHA-256** | `AD4485DA853FBE932E9F5DBB643F9B5FE85DC73775EBBAD4DF6879FE6DF0C11B` | `5883139e3309ae0591e180cd3c1a1b54496ead24322994669afda795da02a87d` |
| **Linux Archive SHA-256** | `0388EDB3F8FB1444F1B0AD5D440CB02D9690AC20A76B04FD6B7DCC19F59328A6` | `684ccdb0d2b7e27c467282fe1d7e9ea278559bdc7290a3a235609ee22e1101f2` |
| **Toolchain Floor** | Clang 20+, CMake 3.25+ | Clang 20+, CMake 3.25+ (matches Ubuntu 20.04 `clang++-20` 20.1.8) |

### Rejected Candidates
- **`v0.10.1`** (`bd833a2ab69d305f99ddf57418fc38ffec8af93d`): Only 24 commits past `v0.10.0`; omits the `v0.11.0`/`v0.12.0` kernel, GPU, codegen, and shader-cache fixes.
- **`v0.11.0`** (`a3e1d82678ca20d68d4837a8e9ee4652ff073745`): Superseded 14 days later by `v0.12.0`, which adds 100 critical fixes (`cdc0d04` shader storage flush, `d8a93be` FP control word masking, `5b8e119` physical alias view protection, `f4ed3d7` XMA loop end fix, `eae80aa` parallel codegen `--threads`, `0ea9f3b` Vulkan fence chunking, `a7cae75` POSIX wakeups).
- **`v0.13.0-dev` nightlies** (`c49dae94`, `26f9a5cf`, `f160828d`, `20341d0e`): Pre-release development snapshots; unsuitable as a stable pinned baseline.

## 2. Breaking Architecture & API Changes (`v0.10.0` -> `v0.12.0`)

1. **Monorepo Directory & Header Restructure**:
   - `src/core/` -> `src/base/`, `include/rex/core/` -> `include/rex/`
   - `src/system/` -> `src/kernel/`, `include/rex/system/` -> `include/rex/kernel/`
   - `src/kernel/xam/` -> `src/xam/`, `include/rex/xam/`
   - `src/graphics/` -> `src/gpu/`, `include/rex/graphics/` -> `include/rex/gpu/`
   - `src/audio/` -> `src/apu/`, `include/rex/audio/` -> `include/rex/apu/`
   - `src/input/` -> `src/hid/`, `include/rex/input/` -> `include/rex/hid/`
   - `src/codegen/builders/` -> `src/codegen/builder/`
2. **Modular CMake Targets**:
   - Monolithic `rex::runtime` + `rex::gpu-xenos` replaced by modular `rex::sdk`, `rex::base`, `rex::kernel`, `rex::gpu`, `rex::apu`, `rex::hid`, `rex::ui`, `rex::app` (`REXGLUE_IMPORTED_MODULES` via `rexglueModules-*.cmake`).
3. **Settings API Rewrite**:
   - `include/rex/cvar.h` (`REXCVAR_DEFINE_*`, `REXCVAR_GET`, `rex::cvar::GetFlagByName` / `SetFlagByName`) replaced by typed `rex::Setting<T>` and `rex::SettingsRegistry` (`include/rex/setting.h`, `include/rex/settings_registry.h`).
4. **Application Entry Point**:
   - `include/rex/rex_app.h` (`rex::ReXApp`) replaced by `include/rex/app/app.h` and `include/rex/app/title_app.h`.
5. **Generated Guest Code Symbols (`resources/templates/codegen/pch_h.inja`)**:
   - `PPCImageConfig` -> `kPPCImageConfig` (`rex::ppc::PPCImage`)
   - `PPCFuncMappings` -> `kPPCFuncMappings`
   - New `kPPCCallUsage` (`rex::ppc::PPCCallUsage[]`)
   - `REX_PHYSICAL_OFFSET_IN_CODE` required from `rex::base` / `rex::sdk`.
6. **Kernel & Audio Rewrites**:
   - `XObject` classes replaced by handle table + `KernelThread` (`a07615e`).
   - XMA decoder moved to `std::jthread` (`35291b4`) and `src/apu/`.

## 3. Staged Cutover Procedure (Reusable Across Projects)

1. **Stage 1 — Baseline & Patch Ledger** (completed for Crackdown in `docs/rexglue-v0.12-migration-ledger.md`):
   - Capture exact current function counts, binary sizes, and patch counts.
   - Audit every local patch against `v0.12.0` (`A`–`H`). Treat classifications as hypotheses until the source comparison and applicable verification are recorded.
2. **Stage 2 — Patch Stack Rebase & Sequential Verification** (see section 4 for the per-patch method):
   - Keep the active series in `patches/rexglue-sdk` and the candidate in `patches/rexglue-sdk-v0.12`. Keep the original numbering and the shared, `.windows.patch` and `.linux.patch` filters where practical.
   - Decide every original patch on evidence from the pinned tree. A patch is removed only when the behavior, the failure paths, the platform differences, the interactions with other patches and the memory ordering have been compared and recorded; a textual match, a commit message or a line count is never enough.
   - Record every decision in the ledger with one of the evidence classes of section 4.3. Correct the Stage 1 classification when the comparison proves it wrong.
   - Replay both series, in order, against clean copies of the pinned tree with `git apply --check --whitespace=error` before each `git apply --whitespace=error` (no fuzz, no rejects). Inspect the files touched by more than one patch, the final tree and the platform filters.
   - The SDK source workspace is resolved from the active baseline by `tools\sdk-workspace.ps1` (`rexglue_sdk_workspace` in `tools/rexglue-stack.sh`): `out\rexglue-sdk-<version>-<commit>` unless the optional `-WorkDir` or `CRACKDOWN_SDK_SOURCE` override is given. `tools\build.ps1` fetches the pinned tag there, applies the patches and rebuilds when the fingerprint is stale, so no setup is needed; a folder of that name that holds something else is skipped for a numbered sibling. A legacy `out\rexglue-sdk-src` is reused only when it is already at the pinned commit. A folder at another commit is refused and never modified, so earlier SDK checkouts stay intact. Point `TEMP` and `TMP` at a verified test workspace outside the repository. Run `.\tools\test.ps1 -Lote17_5 -Jobs 1` with `-BuildDir` targeting a new directory in that workspace. The candidate replay reads Git objects and extracts each tree without a Git worktree or SDK staging.
   - Compile every changed unit and the units that include a changed header, with warnings, and require zero new warnings in changed code. A successful replay verifies the current files and their order only; it does not verify behavior. The Stage 2 completion gate also requires that no decision is pending.
3. **Stage 3 — Build Scripts, Runtime Staging & Native C++ API Port**:
   - Update `patches/rexglue-sdk/baseline.env` to `v0.12.0` (`80d48f47...`) and new stock SHA-256s.
   - Update `CMakeLists.txt`, `cmake/*`, `tools/rexruntime-patch.ps1`, `tools/build-patched-rexruntime.{ps1,sh}`, and packaging scripts for `v0.12.0` modular shared libraries and `rexglue_project.cmake`.
   - Port native `src/` and `tests/` from `rex::cvar` -> `rex::Setting` / `rex::SettingsRegistry`, `rex::ReXApp` -> `TitleApp`, and renamed `<rex/*>` headers.
   - Preserve TRG Launcher submodule staging (`third_party/trg-launcher` has zero `<rex/*>` coupling).
4. **Stage 4 — Codegen Build & Guest Regeneration**:
   - Build `v0.12.0` `rexglue` (with any remaining codegen patches).
   - Regenerate Base and Title Update guest code via official `tools/codegen.ps1` / `tools/codegen-tu6.ps1`.
   - Update `cmake/crackdown_guests.cmake` symbol-renaming list for `kPPCImageConfig`, `kPPCFuncMappings`, `kPPCCallUsage`.
   - Compare before/after function counts, imports, and hook symbols.
5. **Stage 5 — Focused SDK Build, Linux glibc 2.31 & CPU Baseline Audit**:
   - Build Windows (`-march=x86-64-v2`) and Linux (`CrackdownFocalBuild`, Ubuntu 20.04, glibc 2.31, `clang++-20`) runtimes.
   - Verify ELF `GLIBC_<=2.31`, `GLIBCXX`/`CXXABI` providers, `$ORIGIN` RPATH, and `x86-64-v2` instruction baseline.
   - Compile and run all headless tests (`-Lote17_5` and affected regression groups) with zero new warnings.

## 4. Per-Patch Migration Method (Reusable)

### 4.1 Decide each patch in this order

1. Read the original patch for what it changes in behavior, not for its text: normal path, failure paths, platform differences, threading and memory ordering, and the settings it adds or reads.
2. Find the same code in the pinned tree. Directories, namespaces and APIs moved (`graphics` -> `gpu/xenos`, `system` -> `kernel`/`xam`, `core` -> `base`, `uint32_t` -> `u32`, `REXCVAR_*` -> `rex::Setting<T>`), so search by symbol and behavior.
3. Compare the pinned implementation with the original delta. Check each branch, each early return, each lock and each store ordering. Compare the emitted text for code generators.
4. Decide: adapt the whole patch, adapt the part that is missing, or remove it when the pinned tree is equivalent. A removal needs the evidence of section 4.3 in the ledger.
5. Port by hand into the v0.12 layout. Never transplant old files and never apply a blind search and replace.
6. Check the interactions: patches that touch the same file, header changes that other patches or the application consume, and the order they apply in.

### 4.2 Tooling that keeps a long series honest

- Keep one scratch Git tree per platform series, one commit per patch with the patch file name as its subject. To change patch N, branch at the commit before N, edit, commit, write the diff of that commit as the new patch file and cherry-pick the later commits back onto it. A conflict in the replay means a later patch depended on text you changed; resolve it deliberately and record it.
- Export the series from the commits (`git diff <commit>~1 <commit>`) so every file is generated the same way, and keep the descriptive preamble of each patch in front of the first `diff --git` line.
- Compile syntax-only with the SDK's compile definitions per module (`REX_BUILDING_<MODULE>`, `REX_BUILDING_GPU_XENOS` for the xenos base) and warnings enabled. Compile the changed files and the units that include changed headers.
- Replay the exported files, not the commits, on a pristine archive of the pinned commit for the final check.

### 4.3 Evidence classes for the ledger

| Class | Meaning | Required evidence |
| --- | --- | --- |
| Confirmed upstream equivalence | The pinned tree has the same behavior; no patch needed. | The upstream commit or function, the source files, and a comparison of behavior and failure paths. Emitted text for generators. |
| Partial candidate | Upstream covers part of the behavior. | What upstream covers, what remains, and the ported delta. |
| Adapted local | The pinned tree lacks the behavior, or the project needs different behavior; the patch is ported. | What changed in the API, what stayed the same, compile result. |
| Game specific | Only the title needs it. | The reason and the interfaces it uses. |
| Obsolete | A technical reason makes it unnecessary. | The reason. |
| Unverified | A claim that cannot be checked without running the title, a GPU, or the other platform. | State what remains and who runs it. |

Never write a candidate fingerprint as a compiled or staged runtime fingerprint, and never report a test that was not run as passing.

### 4.4 Settings

- A v0.10 `REXCVAR_DEFINE_*` becomes a member `REX_SETTING(type, name, default, "description", Range{...}, flags)` of the owning `SettingOwner`. Keep the default, the range and the description. A setting that took effect when changed at runtime stays hot reloadable; use `kRequiresRestart`, `kInitOnly` or `kLockedInGame` only where the original code read the value once.
- The setting is read through the owner's accessor (`GetXenosSettings()`, `GetVulkanSettings()`, `GetRuntimeSettings()`, ...). Code that cannot reach an owner receives the value through a virtual or a parameter, as the owner's thread rules require; `Setting<T>::Get()` can be read from any thread.
- Keep every key a title, a launcher or a saved file can still carry through `src/base/settings/aliases.cpp`: `{"old_key", "owner.new_key"}`. Do not add a compatibility layer for the old API; port the callers.
- The ledger lists every alias in the table `Legacy setting aliases`. The candidate test checks each pair in the final tree and checks that the target setting is declared.

### 4.5 What the replay and the tests prove

| Check | Proves | Does not prove |
| --- | --- | --- |
| Sequential `git apply --whitespace=error` on the pinned tree | Every patch applies to the state its predecessors leave, without fuzz or rejects. | Behavior. |
| Final tree checks (targets, aliases, cited files, invariants) | The candidate keeps the contracts the ledger relies on. | Runtime behavior. |
| Syntax-only compile | Types, names and signatures resolve; warnings. | Linking, runtime. |
| Ledger accounting tests | Every original patch has one decision, evidence and a candidate where one is claimed. | That the evidence is right; that is the reviewer's job. |

## 5. Stage 3 SDK Link and Staging Contract

The pinned source declares the following in `cmake/rexglue_export_targets.cmake`,
`cmake/rexglue_sdk.cmake`, `cmake/rexglue_install.cmake` and `cmake/rexglue_target.cmake`.
This inventory is based on CMake declarations. Check binary exports and native dependencies after compilation.

| Role | Pinned SDK files or targets |
| --- | --- |
| Host link interface | `rex::sdk` is an interface target linking `rexbase`, `rexppc`, `rexxenos`, `rexkernel`, `rexxam`, `rexxbdm` and `rexapp`. `rexppc` and `rexxenos` are static. |
| Host shared libraries | `rexbase`, `rexkernel`, `rexxam`, `rexxbdm`, `rexapp`, plus `TracyClient` when enabled. |
| Runtime modules on both platforms | `rexfilesystem`, `rexapu`, `rexhid`, `rexui`, `rexgpu`, `rexui-sdl3`, `rexapu-sdl3`, `rexhid-sdl3`, `rexgpu-xenos-null` and `rexgpu-xenos-vulkan`. |
| Windows runtime modules | `rexhid-xinput` and `rexgpu-xenos-d3d12`, in addition to the common modules. |
| Runtime dependency | SDL3 shared on both platforms. Use the SDK's staging function to include its SONAME on Linux and the DLL on Windows. |

Windows installs DLLs in `bin` and host import libraries in `lib`. Linux installs
shared objects in `lib` and stages the runtime dependencies with the SDK's
`$ORIGIN` layout. Library postfixes are `d` for Debug and `rd` for RelWithDebInfo.
Use the installed CMake targets and `rexglueModules-<CONFIG>.cmake` locations as
the source of truth for filenames and provider staging.

Port the launch path to `rex::app::TitleApp` and move title setup and hooks to
`OnTitleLaunch`, `GetTitleRuntime` and the module-owned interfaces. Port settings
to `rex::Setting<T>` under the owner registered through the application's
`ISettingsRegistry`. Check saved value names and layers, command-line overrides,
registration order and watcher lifetimes. Update ImGui integration against each
UI drawer's owning context and the UI provider that owns the frame. Port
runtime-linked tests to the same public interfaces and use the upstream runtime
staging functions in both build and packaging paths. Generated guest changes
belong to Stage 4.

## 6. Rollback Procedure to `v0.10.0`

`patches/rexglue-sdk-stack.env` selects the patch stack, the baseline pins and the runtime layout for the scripts only.
It does not restore the application: the sources, the CMake files and the generated guest code of the v0.12 migration call
v0.12 APIs and do not compile against the v0.10 runtime. A rollback therefore moves every item below together. It is a
procedure for the owner to run; nothing here is run automatically.

Rollback point: the commit before the Lote 17.5 branch work (`3c8dbb8`, the tip of `main` the branch started from) holds
a complete, consistent v0.10 state: application source, CMake, `patches/rexglue-sdk`, generated Base/TU6 code and stamps.

1. Player data. `user_data/` (settings, saves, profiles, achievements, logs), the launcher settings and the shader caches are
   never part of a rollback. Do not delete or reset them. The v0.12 build reads and writes the same files and names; the
   stored v0.10 setting names stay valid because of the alias table (`src/setting_access.cpp`). Settings the v0.12 build
   wrote under new names are ignored by v0.10 as unknown keys.
2. Application source and CMake. Check out the rollback point into a separate worktree or branch (never over uncommitted
   work), or revert the migration commits: `src/`, `tests/`, `tools/`, `cmake/`, `CMakeLists.txt`, `CMakePresets.json`,
   `docs/`. Reverting only the patch stack leaves sources that call `rex::app::TitleApp`, `rex::Setting` and the modular
   `rex::sdk` target, which a v0.10 runtime does not provide.
3. Patch stack and baseline. `patches/rexglue-sdk` (146 patches, `v0.10.0`, `f5337cdc947ff6d4c4196737e2c807a48f2a1fc2`) is
   untouched in the tree. Set `ACTIVE_SDK_STACK=rexglue-sdk` in `patches/rexglue-sdk-stack.env`, or restore the file from
   the rollback point (where the file does not exist and the v0.10 stack is the only one). `patches/rexglue-sdk-v0.12`
   may stay, it is not read while the other stack is active.
4. SDK binaries and headers. `tools/rexglue/win-amd64` (and `linux-amd64` in the Linux build tree) hold either runtime, never
   both. Restore the v0.10.0 files with `.	oolsuild-patched-rexruntime.ps1 -Restore` or by rebuilding with the v0.10
   stack, which replaces the v0.12 libraries, import libraries and headers. The v0.12 install has modular `bin` and `lib`
   files the v0.10 manifest does not list; the v0.10 install check reports them as unknown, so remove the `tools/rexglue/win-amd64`
   folder (a generated, git-ignored folder) and let the build reinstall it. Previous compiled v0.10 artifacts under
   `out\` and `build*\` stay valid; keep them.
5. Codegen tool and stamps. The v0.10 codegen identity is `patched-8cb689bb06cc`; the v0.12 one is derived from the codegen
   patches of the active stack (`Get-CodegenToolIdentity`), so each stack has its own tool under `outexglue-codegen\<identity>`.
   The stamps (`codegen*.stamp`, `rexruntime-patch*.txt`) record the identity and SDK version. A stamp is never edited by hand:
   a stamp that does not match the selected stack is stale and the tools regenerate or rebuild.
6. Generated guest code. The Base and TU6 generated C++ differs between the SDKs (`kPPCImageConfig`, `kPPCFuncMappings`,
   `kPPCCallUsage` against `PPCImageConfig`, `PPCFuncMappings`). The rollback point holds the v0.10 generated code; with
   the v0.12 generated code in the tree, run `.	ools\codegen.ps1` and `.	ools\codegen-tu6.ps1` under the v0.10 stack to
   regenerate it. Do not mix generated code of one SDK with the runtime of the other.
7. Verify: `.	oolsuild-patched-rexruntime.ps1 -Check` reports the v0.10 install as current, the fingerprints are
   `1A913E83236B` (Windows) and `8904eb0b2505` (Linux), the codegen identity is `patched-8cb689bb06cc`, and
   `.	ools	est.ps1` passes on the rollback point.

## 7. Manual SDK Build Commands (`v0.12.0`, modular runtime)

These are the steps the build scripts run. The migration tooling has not executed them. The patched runtime is
"not built yet" until they are run; patched hashes are never written to `baseline.env` ahead of a real build.
Source: the pinned zip from `patches/rexglue-sdk-v0.12/baseline.env` (SDK_COMMIT `80d48f47ea2e68a5edcc8aec8ba758d8de07fefe`)
with `patches/rexglue-sdk-v0.12` applied. Always `-march=x86-64-v2` (SSE4.1 is the only baseline raise; never `-mavx` or
`-march=native`) and `-DREXGLUE_BUILD_TESTS=OFF`. `SDL3-shared` is SDL's own shared target (alias `SDL3::SDL3-shared`, file `SDL3.dll` / `libSDL3.so.0`), confirmed in the pinned `thirdparty/sdl3/CMakeLists.txt`.

Windows (clang, lld-link, ninja; from the patched source root):

    cmake --preset win-amd64 -DCMAKE_C_COMPILER:FILEPATH=<clang.exe> -DCMAKE_CXX_COMPILER:FILEPATH=<clang++.exe> `
      -DCMAKE_LINKER:FILEPATH=<lld-link.exe> -DCMAKE_MAKE_PROGRAM:FILEPATH=<ninja.exe> `
      "-DCMAKE_C_FLAGS=-march=x86-64-v2" "-DCMAKE_CXX_FLAGS=-march=x86-64-v2" -DREXGLUE_BUILD_TESTS=OFF
    cmake --build out/build/win-amd64 --config Release --target rexbase rexppc rexkernel rexxam rexxbdm rexapp rexfilesystem rexapu rexhid rexui rexgpu rexgpu-xenos-null rexgpu-xenos-vulkan rexgpu-xenos-d3d12 rexapu-sdl3 rexhid-sdl3 rexui-sdl3 rexhid-xinput SDL3-shared TracyClient rexxenos tlsf --parallel
    # repeat with --config Debug and --config RelWithDebInfo; then build target rexglue (Release) for the codegen tool

or run `\tools\build-patched-rexruntime.ps1` (does all of it, installs into `tools\rexglue\win-amd64`, writes the stamp).

Linux (Ubuntu 20.04 host for glibc 2.31 compatibility, clang++-20; no d3d12 or xinput modules):

    cmake --preset linux-amd64 -DCMAKE_C_COMPILER=clang-20 -DCMAKE_CXX_COMPILER=clang++-20 \
      "-DCMAKE_C_FLAGS=-march=x86-64-v2" "-DCMAKE_CXX_FLAGS=-march=x86-64-v2" -DREXGLUE_BUILD_TESTS=OFF
    cmake --build out/build/linux-amd64 --config Release --target rexbase rexppc rexkernel rexxam rexxbdm rexapp rexfilesystem rexapu rexhid rexui rexgpu rexgpu-xenos-null rexgpu-xenos-vulkan rexapu-sdl3 rexhid-sdl3 rexui-sdl3 SDL3-shared TracyClient rexxenos tlsf --parallel

or run `tools/build-patched-rexruntime.sh` (`--list` prints its target list). Then verify with
`tools/build-patched-rexruntime.sh --check` and the `Get-RexglueInstallProblems` check in `tools\rexruntime-patch.ps1`.

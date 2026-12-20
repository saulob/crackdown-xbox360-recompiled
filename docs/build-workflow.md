# Building Crackdown

## Normal flow

Everything runs from PowerShell 7 or Windows PowerShell 5.1, from the repository root. Nothing has to be configured first:
no environment variable, no renamed folder, no SDK path, no `wsl.exe`, distribution name, user or Linux path.

    .\tools\build.ps1              Windows build (Release)
    .\tools\test.ps1               every automated Windows headless test
    .\tools\build.ps1 -Linux       Linux build (Release)
    .\tools\test.ps1 -Linux        every automated Linux headless test
    .\tools\build.ps1 -ValidateAll Windows build and tests, then Linux build and tests: one run, one ZIP
    .\tools\package-release.ps1    the Windows release ZIP
    .\tools\package-linux.ps1      the AppImage in dist\

On Linux itself the equivalents are `bash tools/build.sh`, `bash tools/test.sh` and `bash tools/package-linux.sh`; the
PowerShell commands only choose a WSL distribution and call those scripts, so the Linux logic exists once (`tools\_wsl.ps1`).
The distribution is chosen by what it has: the build tools (clang-20, lld-20, cmake, ninja, git, binutils), the
oldest glibc (the AppImage needs 2.31 or older, and packaging refuses anything newer), and the shared build runner when
present. `CRACKDOWN_WSL_DISTRO` selects one on purpose; it is still checked and never replaced silently. When no distribution
fits, the Linux step is BLOCKED with the reason and the run exits 2, never 0.

Each command prepares what it needs, reuses what is current and builds only the rest:

- **The ReXGlue SDK** (version, commit and archive hash from `patches\rexglue-sdk\baseline.env`). A missing or incomplete
  `tools\rexglue\win-amd64` or `linux-amd64` is extracted from the official archive (downloaded once and checked against
  the hash); another version is renamed to `win-amd64-<version>` or `linux-amd64-<version>`, never deleted, so a rollback
  can reuse it and an interrupted run leaves nothing half-installed.
- **The patched runtime** (libraries and GPU plugin built from `patches\rexglue-sdk`), rebuilt when its fingerprint does
  not match the patches, the toolchain or the SDK. On Linux it is built against the same libstdc++ release the SDK package
  records (13), so the executable and the libraries share one `std::format` layout, and `tools/check-elf-abi.sh` refuses
  a build in which they do not.
- **The guest code** (`generated\default`, `generated\tu6`). On Windows, `build.ps1` runs `tools\codegen.ps1` or
  `tools\codegen-tu6.ps1` when the stamp does not match the inputs, and only then; a missing input is named with the
  folder it goes in (`game\assets\Default.xex`; `out\tu6\game\Default.xexp`, made once by
  `codegen-tu6.ps1 -UpdatePackage <package>`). On Linux the guest code is only checked: codegen runs on Windows, and the
  result is copied over.
- **The tests' own inputs**: the runtime tests build the patched runtime and the SDK source workspace when they are not
  there. A group whose input cannot be prepared (the local codegen output) is BLOCKED with the reason, never silently
  skipped, and a run with a BLOCKED group exits 2.

Every command shows one progress area (phase, bar, percent, groups done, PASS/FAIL, elapsed, ETA) and a short report:
result, counts, compiler and linker warnings, runtime diagnostics, slowest groups, the reason of each failure, the artifact
and the absolute path of the ZIP to share. The whole output is under `out\logs\validation\run_NNN` (`summary.txt`,
`summary.json`, one log per group). The ZIP `crackdown-validation.zip` there is written for every run, also when the
SDK preparation, configure, build or packaging fails. `-Verbose` (`--verbose`) and `CI=1` print every line instead.

    .\tools\build.ps1 -ValidateAll             Windows and Linux, build and tests (four steps), one ZIP
    .\tools\build.ps1 -Linux -ValidateAll      Linux only        (bash tools/build.sh --validate-all on Linux)

A phase with no known percentage (SDK download and extraction, patches, configure, the link) shows an activity bar, the time
spent in the phase and, in a compact run, what the silent operation is doing (heartbeat); the Ninja count gives a real
percentage while compiling. The Linux scripts' output reaches the same area as the Windows ones.

On Linux the SDK source and the build trees are kept on the Linux filesystem when the shared build runner (`ub-run`) provides
one: the SDK source in its project cache, `build.sh` and `test.sh` trees in its work folder (the executable is then
`<work>/build/linux-amd64-release/crackdown`, printed at the end). A Windows drive mounted in WSL measured 2.8 ms per file
created, 1.7 ms per `stat` and 2.7 ms per file read against 12 microseconds, 2 microseconds and 7 microseconds on the Linux
filesystem, so the 18-minute first preparation of run_041 is mostly that. Without the runner the repository's `out/` is used.

Test selection: `-Group`, `-Filter` (`tools/test.sh [FILTER...]`). A filter is a regular expression on the group name;
words and commas are alternatives (`crash_report_tests,crackdown_log_abi_runtime_tests`), so no pipe has to pass through
a shell, PowerShell or `wsl.exe`. `test.ps1 -Linux` takes `-Filter`, `-Incremental` and `-Fresh`. `-Group issue39`, `-Group issue43` and `-Group issue45` select the regression suites of those issues.
Benchmarks are separate: `.\tools\test.ps1 -Benchmark`, `bash tools/test.sh --benchmark`.

## Advanced

`.\tools\build.ps1 -Config Debug|RelWithDebInfo`, `bash tools/build.sh debug|relwithdebinfo`, `-Clean`, `-Target`, `-Jobs`.
`-Run` (Windows only) builds and starts the game with the plain output.

- **Guest code** (`generated\default`) is regenerated by `tools\codegen.ps1`, which `build.ps1` runs when needed. It
  compares content hashes of the XEX, `crackdown_manifest.toml` and every include with
  `generated\codegen-inputs.stamp`. A patch that touches `src/codegen/` changes the
  codegen tool too: `codegen.ps1` then builds `rexglue.exe` from the patches into `out\rexglue-codegen` and uses it,
  and the stamp records that tool, so adding or editing such a patch makes the guest code stale. The tool identity
  includes the SDK commit `patches\rexglue-sdk\baseline.env` pins, so a new SDK makes the guest code stale even when the
  codegen patches are the same. The CMake build graph never runs codegen.
- **ReXGlue runtime and GPU plugin** (`tools\rexglue\win-amd64`) are checked by content hash on every build. The
  fingerprint covers the baseline (`patches\rexglue-sdk\baseline.env`, ReXGlue 0.15.0), the build settings in
  `tools\rexruntime-patch.ps1`, the toolchain and every `*.patch` file. When it does not match, `build.ps1` rebuilds
  the runtime itself, or restores the stock files when there are no patches. Adding, editing, renaming or removing a
  patch is enough; nothing else needs to change.
- **DLLs next to `crackdown.exe`** are compared with the installed files by hash after every build and before `-Run`.
  `-Run` does not start a stale or mismatched build.

Manual, for diagnosis only:

    .\tools\build-patched-rexruntime.ps1 -Check     # report the installed runtime and GPU plugin
    .\tools\build-patched-rexruntime.ps1 -Restore   # put the stock release files back

Only the requested `-Config` is built and installed for targets `rexruntime` and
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

The current profile was recorded before SDK v0.12 renamed `rex::graphics` to `rex::gpu`. None of its SDK functions match
any more, so today it optimizes almost nothing; it needs a new recording on the current runtime.

## Tests, launcher and packaging

    .\tools\test.ps1                         # pure-logic headless tests (backward-compatible default)
    .\tools\test.ps1 -Group all              # all headless tests (pure + patches + runner + runtime; graphical tests reported SKIPPED)
    .\tools\test.ps1 -Lote1                  # focused Lote 1 headless regression suite (pure + patches + runtime)
    .\tools\test.ps1 -RuntimeTests           # headless runtime-linked tests against the patched ReXGlue runtime
    .\tools\test.ps1 -Group patches          # SDK patch guards and Windows/Linux patch series + fingerprint validation
    .\tools\test.ps1 -Group runner           # test runner infrastructure self-tests
    .\tools\test.ps1 -Filter <regex>         # filter tests by regex (combinable with -Group / -Lote1 / -RuntimeTests)
    .\tools\test.ps1 -ListGroups             # list all available test groups and member tests without building
    .\tools\test.ps1 -Jobs <N>               # override memory-aware compile concurrency (or CRACKDOWN_TEST_JOBS); also caps the groups that run at once
    .\tools\test.ps1 -Incremental            # a native test whose program, tree and settings are unchanged since it passed is CACHED PASS, not run
    .\tools\test.ps1 -Fresh                  # every group runs, nothing is reused (what a run without a switch does)
    .\tools\test.ps1 -Linux -Incremental     # the same for the Linux native tests
    .\tools\test.ps1 -Group all -Verbose     # every build and test line in the terminal, as plain lines
    .\tools\build.ps1 -Target <names>        # build specific targets (e.g. crackdown_shutdown_order_tests for manual run)
    .\tools\test-release-check.ps1           # the release scanner accepts a clean folder and refuses player data and game files
    .\tools\package-release.ps1              # local Release build and dist\Crackdown-v<version>-windows-x64.zip
    .\tools\stamp-release-hashes.ps1         # audits the released files: one report of every file, and the Security table of the release notes
    .\tools\stamp-release-hashes.ps1 -Lookup        # also reads existing VirusTotal reports, with an API key in VT_API_KEY
    .\tools\stamp-release-hashes.ps1 -RequireScans   # publication gate, see release-security.md

`tools\test.ps1` compiles only the affected test targets incrementally (never triggering a full game build), scales
compilation concurrency conservatively based on available physical RAM (`-Jobs` or `CRACKDOWN_TEST_JOBS` overrides it;
`-Sequential` forces 1 job and one group at a time), runs independent groups at the same time, displays live progress with elapsed time and ETA, and persists
per-group timing history in `out\test-history\timings.json`. Runtime tests validate the installed ReXGlue runtime
fingerprint and stage the verified `rexruntime*.dll` before running. Tests that create windows or require graphics,
audio, or interactive input (the real-window `crackdown_shutdown_order_tests`) are never executed automatically and are
reported separately as `MANUAL/SKIPPED`; `crackdown_shutdown_order_headless_tests` runs the same shutdown sequence on
SDL's offscreen video driver and does run.

## Parallel groups and the result cache

Groups that cannot disturb each other run at once: up to a quarter of the logical CPUs and four at most, fewer when free
memory is short (`-Jobs <N>` or `CRACKDOWN_TEST_WORKERS=<N>` lowers it, `-Sequential` is one). A group holds the resources it
shares and no other group that needs one starts while it runs: `net` (fixed UDP/TCP ports and the local servers: the
`online_*`, `netplay_*`, `worker_tests` groups), `runtime` (one patched ReXGlue runtime), `session` (the fixed folder of the
session lifecycle tests) and `repo` (scripts that inspect the checkout and the SDK workspace). Groups that measure time, stress
threads or memory, or run inside the runner itself (`validation_tests`, `test_runner_tests`, the benchmarks, the shutdown and
memory-budget tests) run alone, after the others. The group expected to take longest starts first. A group that cannot be
proven isolated stays exclusive; the audit is in `tools\_test_scheduler.ps1`. The progress area names the first running group and
how many more run. On Linux `tools/test.sh` does the same for the native tests (`CRACKDOWN_TEST_WORKERS`, half the CPUs, four at
most); the `net` groups, the runtime tests and the scripts run one at a time.

`-Incremental` reuses the result of a group that passed before with the same inputs; everything else runs. A reused group is
reported `CACHED PASS`, is counted apart from `PASS` (which is only what ran now), writes no timing and never counts as executed
in this run. Only a native test program of one process whose source reaches nothing outside the tracked tree is eligible: scripts,
runtime, online, timing, thread, process and environment groups run every time, and so do the benchmarks. The key is made of the
runner, the program's SHA-256, the digest of the working tree (tracked and untracked files by content, so uncommitted changes
count), the `CRACKDOWN_` settings and the host. Where an input cannot be read, the group runs. Records are kept under
`build\test-cache` (Linux: `test-cache/linux` in the project cache) with a digest line, written atomically under a lock; a damaged,
truncated or foreign record is ignored and removed, and the leftover of an interrupted write is removed after an hour. Only a group
that passed in full is recorded, so a failed, crashed, timed out or interrupted group always runs again, and an interrupted run
can be resumed with `-Incremental`. On Windows, a tree that changed while the run was going leaves no record. `CRACKDOWN_TEST_CACHE_MODE=off`
turns the cache off, `CRACKDOWN_TEST_CACHE` moves it. `-Linux -Incremental` takes the tree digest from the Windows side
(hashing the tree over the Windows file system from Linux takes minutes); `bash tools/test.sh --incremental` alone has none and
runs everything. `.\tools\build.ps1 -ValidateAll` never reuses a result: it is the final release validation.

### SDK benchmarks

    .\tools\run-sdk-benchmarks.ps1                              # the pinned ReXGlue 0.15.0, validated
    .\tools\run-sdk-benchmarks.ps1 -Baseline out\benchmarks\x.csv # then compared with an earlier CSV
    .\tools\run-sdk-benchmarks.ps1 -Compare a.csv,b.csv           # two existing CSV files, nothing runs
    .\tools\run-sdk-benchmarks.ps1 -Filter '[clock]'              # a Catch2 filter
    .\tools\run-sdk-benchmarks.ps1 -Repeat 3 -Affinity PCores    # three runs, pinned to the performance cores
    .\tools\run-sdk-benchmarks.ps1 -Compare "a1.csv;a2.csv,b1.csv;b2.csv"   # several runs a side
    bash tools/run-sdk-benchmarks.sh [--verbose] [--repeat N] [--affinity auto|pcores|none] [CATCH2_FILTER]    # Linux

The benchmarks use the same compact run as the tests: one progress area (phase, bar when the compile gives a count, current
benchmark, elapsed time, ETA only when it can be computed) and the whole output in `benchmark.log` of the run's folder
`out\logs\validation\run_NNN`, with the share file (below). The CSV files are kept in `out\benchmarks` and printed with their
absolute paths; a comparison writes `comparison-<time>.md` beside the newer CSV, with the confidence intervals of both runs
and a verdict per benchmark only when the intervals do not overlap. Two runs of the same SDK (before and after a patch) are
compared the same way with `-Baseline` or `-Compare`. Exit codes: 0 done, 1 a failure, 2 a workspace that cannot be
measured. `-Verbose` prints every line as well. Nothing is built by `tools\test.ps1`, and no test group runs benchmarks; the
first benchmark run builds the SDK tests in the SDK workspace.

Each CSV is kept with the conditions it was made under, beside it: `<csv>.environment.json` (CPU, performance and efficient
cores, affinity, power plan or governor, clock, processor load and the busiest programs when the run started, Release
flags and their hash, LTO/PGO targets, instrumentation, whether the harness compiles like the shipped code, Catch2 seed,
samples, SDK commit, patch fingerprint and times) and the Catch2 XML. The compile commands are read from the build tree
while the tests are on, since the configuration is restored afterwards. `-Repeat N` configures once, builds `unit_tests`
once and runs the target N times. `-Affinity Auto` (the default) pins only this process and the tools it starts, and only
while the benchmarks run, to the performance cores of a hybrid CPU, and restores it; other processes, the power plan and
every global setting are left alone. `None` never pins. On Linux the same record comes from `tools/benchmark_env.py` and
`taskset` pins only the benchmark command.

A comparison is marked **potentially compromised**, with its reasons, when the whole run moved together (the median ratio
is outside x0.8 to x1.25 and half of the cases left their intervals the same way), when the empty `baseline:` reference
benchmarks, which run no SDK code, moved by that much, when the two records differ in affinity, power plan, priority,
optimisation, flags hash, instrumentation, topology, CPU or samples, when a harness is not equivalent, when a run started on
a busy machine (50% load or more), or when the runs come from different machines. A different SDK commit or patch series is
the change under test and is only said. The report then shows the raw result and the cases that moved beyond the shift of
the run, as candidates to repeat, never as findings. Without a record, only a note says what cannot be compared. Several
runs a side (`;` joins them) give each case the median mean and the widest interval, so it counts only when every
candidate run lies beyond every baseline run. The terminal and `summary.txt` show the verdict (`COMPROMISED:` lines).

`unit_tests` links the object files of several SDK modules into one program, while the shipped modules are DLLs whose
`REX_*_API` symbols are `dllimport` outside their own module, and both `rexxam` and `rexui` compile `stb_image`. The
configure includes `tests\sdk_internal\unit_tests_objects.cmake`, which links test-only copies of the object libraries
that need it, compiled as the owner of the modules they import from and with a file-local `stb_image` in the rexui copy.
The shipped objects and DLLs are unchanged, and no linker option forces multiple definitions or hides a warning.
`tools\run-sdk-internal-test.ps1` uses the same copies and fails on any compiler or linker warning. Run directly it is a
compact run as well: one progress area (configure, compile with the ninja count, test) and `run_NNN` with the whole SDK
output, the test's assertions and the share file; a build error is shown as it happens. Started by `tools\test.ps1` it is a
quiet group of that run instead and starts no run of its own. `-Verbose` prints every line.

### Compact run and logs

The report counts four kinds of diagnostic apart (`tools\_diagnostics.ps1`, `tools/_diagnostics.sh`): compiler warnings,
linker warnings, benchmark diagnostics (the `<file>(<line>): warning:` messages that Catch2 prints while the benchmarks run) and
runtime diagnostics (the same, or a warning printed by a running test). Only the first two are build warnings; none is hidden or
suppressed, and every line stays in the logs.

By default `tools\test.ps1` (and `tools/test.sh` on Linux) runs itself as one captured step and the terminal shows a progress
area of four lines that is redrawn in place: phase (Configure, Compile, Tests), bar, percent, groups done of total (or the ninja
task count while compiling), the running group, `PASS`/`FAIL`/`SKIPPED`/`BLOCKED` counters with the compiler warnings, and
elapsed time, ETA and predicted finish time. A failing, crashed, timed out or blocked group is printed on a line of its own
above the area the moment it ends. Passing groups are never listed. At the end one report shows the counters, the
configure+build, execution and total times, the comparison with the previous comparable run, the failed, blocked and skipped
groups with their reasons and the five slowest groups.

Everything else is in the run's own folder, `out\logs\validation\run_NNN` (claimed atomically, so concurrent runs never share
one, and earlier runs are never touched; `out\` is not in Git):

| File | Content |
| --- | --- |
| `tests.log` | The script's whole output: command line, concurrency, SDK, CMake and Ninja output with the compiler warnings, the exit codes |
| `suites\windows\<group>.log`, `suites\linux\<group>.log` | Standard output and standard error of each test group, with its result; a group of the same name on both platforms has one log per platform |
| `steps\<step>.log` | Output of a step that is not a test group |
| `validation.log` | Everything above in one stream, each line tagged with its step, plus the setup and the per-group results with durations |
| `summary.txt`, `summary.json` | The report, and the same data for tools, with every group's result and time (`latest\` holds a copy of the last run) |

| `crackdown-validation.zip` | The one file to share, see below |

Credentials in the environment are masked in every log. `-ListGroups` and a test runner started by a test print plain lines;
`-Verbose` and `CI=1` print every line as well and still keep the run folder and the share file; `CRACKDOWN_PROGRESS=0` (forced plain lines, one status line every 30 s) and `=1` (forced
area), `NO_COLOR=1`, `CRACKDOWN_VALIDATION_ROOT` (another log folder) and `CRACKDOWN_TEST_TIMEOUT_SECONDS` (stops a group that
runs longer; the default is four times its expected time, at least 30 minutes, and on Linux 30 minutes) adjust it. Ctrl+C
stops only this run's processes and leaves a partial report marked INTERRUPTED. Exit codes: 0 all passed, 1 a failure or an
interruption, 2 blocked groups with no failure. `tests\validation_tests.ps1` and `tests\validation_sh_tests.sh` test the
framework on synthetic processes in temporary folders.

**Share file.** Every compact run (tests, SDK-internal tests, benchmarks; Windows and Linux) writes
`out\logs\validation\run_NNN\crackdown-validation.zip` when it ends, also when it failed, was blocked, timed out or was
interrupted, and the report ends with `Share this file:` and its absolute path. It holds `validation.log`, `summary.txt`,
`summary.json`, the logs of the steps and groups, the full compiler output, `environment.txt` (OS, CPU, shell version,
the setup of the run and the `CRACKDOWN_*`, `CI`, `NO_COLOR` and `TERM` variables), `commands.txt` (each command and its
exit code), `artifacts\` (the benchmark CSV, XML and records, the baseline and the comparison report) and `manifest.txt`,
which also lists what was left out and why. Only `.csv`, `.md`, `.json`, `.txt`, `.log` and `.xml` files of at most 64 MB are
added; anything under `user_data`, `game`, `.git`, `.claude`, `saves` or `profiles` is refused, credentials are masked in
every file and the user profile path is written as `~`. A problem writing the file is reported and never changes the result of
the run; nothing opens a folder. Earlier runs are never overwritten.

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
tests, the headless runtime tests (it prepares the linux-amd64 SDK and the patched runtime for them), the tests of the
scripts themselves (`elf_abi_tests`, `sdk_prepare_tests`, ...) and the session tests of the guests; those need the codegen
output and are BLOCKED while it is missing (`CRACKDOWN_TEST_RUNTIME=0` leaves the runtime tests out on purpose). Run it as an ordinary user: the tests that simulate failures do not work as root. Its standalone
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
    tools/package-linux.sh [--clean] [--out-dir DIR] # AppImage in dist/, from the Release build tools/build.sh makes
    tools/build-patched-rexruntime.sh --check tools/rexglue/linux-amd64 --config Release   # report the installed runtime
    tools/build-patched-rexruntime.sh tools/rexglue/linux-amd64 --config RelWithDebInfo     # build one configuration

`tools/build-patched-rexruntime.sh` is the Linux counterpart of `tools\build-patched-rexruntime.ps1`: the same pinned
source and patches, the Linux patch set, and a stamp checked before every build and after staging. The CMake build runs
the same check. See `docs/linux.md` for the build environment and the AppImage.

The stamp records the libraries of each configuration that was built. `--config` (Release by default) builds and checks one
configuration; the other keeps its recorded libraries while its files and the inputs are unchanged, and is built when something
asks for it. A Release-only AppImage therefore never builds RelWithDebInfo, and the fingerprint (the SDK, patches, compiler,
flags and library layout) is the same either way.

Two reports of the pinned SDK sources are handled where they start, on the Linux host only. glslang calls
`find_host_package(PythonInterp ...)`, which CMake's CMP0148 removes, and resets the policies right after `project()`; the
hook `CMAKE_PROJECT_glslang_INCLUDE` loads defines that macro with the old behaviour for that one call. SDL3's Wayland protocol
files use attributes (`deprecated-since`, `frozen`, `type` on events) that wayland-scanner older than 1.23 does not declare;
`tools/wayland-scanner-compat.sh` runs the host's scanner and drops its DTD report only when every error in it is one of
those. The scanner reads only the attributes it knows: the generated code is byte-identical with and without them (checked on
every SDL3 protocol file and in `tests/release_hardening_sh_tests.sh`). Wayland support is unchanged and the wrapper is used
only where the host has the scanner. A boxed `* WARNING: ... *` line is the banner of such a tool, never a compiler warning.

## Incremental Builds, CPU Baseline, and Release Hardening (Lote 16)

- **Incremental stability and PCH**: `src/embed_files.cmake`, `CMakeLists.txt` (`file(CONFIGURE ...)`), `cmake/crackdown_guests.cmake`, and `tools/build-common.ps1` (`Copy-IfChanged`) preserve timestamps when generated or staged outputs are byte-identical. Base and TU6 guests keep separate PCH artifacts because their generated symbol-renaming headers (`crackdown_guest_symbols.h`) differ; `-DCRACKDOWN_ENABLE_PCH=OFF` disables guest PCH cleanly when needed.
- **Memory-aware concurrency**: Both `tools\build.ps1` and `tools\test.ps1` share `Get-BuildJobLimit` in `tools\build-common.ps1`, capping automatic compile jobs from available physical RAM while honoring explicit `-Jobs N` and `-Sequential` overrides (compatible with Windows PowerShell 5.1 and PowerShell 7). Use `.\tools\test.ps1 -Lote16 -Jobs 1` for the Lote 16 regression suite.
- **CPU compatibility (non-AVX2)**: ReXGlue runtimes and GPU plugins are built with `-march=x86-64-v2` (SSSE3, SSE4.1, SSE4.2, POPCNT, CMPXCHG16B; no AVX/AVX2/FMA required). `crackdown` compiles with `-msse4.1` and runtime-dispatches FMA3 via CPUID + OSXSAVE + XGETBV (`0095-fused-vector-multiply-add.patch`) with an IEEE-754 double-precision round-to-odd fallback on non-FMA/non-AVX2 CPUs. Startup CPU capability detection (`src/cpu_features.cpp`) is compiled with `-mno-avx -mno-avx2 -mno-fma`. Physical non-AVX2 hardware execution still requires manual testing on suitable hardware.
- **Release packaging transactions and scanning**: `tools\package-release.ps1` (`Crackdown-v<version>-windows-x64.zip`) and `tools/package-linux.sh` (`CrackdownRecompiled-v<version>-x86_64.AppImage`) derive versions from `project(crackdown VERSION ...)` in `CMakeLists.txt`, scan for forbidden game data, saves, logs, receipts, test history, shader caches, debug symbols, RenderDoc/Vulkan layers, `DEBUG_SAULO` markers, and ASCII/UTF-16 local path leaks, and replace final archives and `.sha256` files atomically only after full verification passes.

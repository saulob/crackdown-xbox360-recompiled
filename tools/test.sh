#!/usr/bin/env bash
# Builds and runs the tests in tests/ with clang++-20 on Linux: the pure-logic tests, then the headless runtime tests
# that run the guests' own session code when the codegen output and the linux-amd64 SDK are present.
#
#   tools/test.sh                  prepare what is needed, then build and run every automated test
#   tools/test.sh user_data        only tests whose name matches
#   tools/test.sh a b c            or a,b,c or 'a|b|c': tests matching any of them (several words need no quoting)
#   tools/test.sh --incremental    a native test whose program, tree and settings are unchanged since it passed is CACHED PASS, not run
#   tools/test.sh --fresh          every group runs and nothing is reused (the default; passing results are still recorded)
#   tools/test.sh --verbose        every build and test line in the terminal (CI=1 does the same)
#   tools/test.sh --benchmark [--repeat N] [--affinity auto|pcores|none] [FILTER]   the SDK's headless CPU benchmarks (tools/run-sdk-benchmarks.sh), no tests
#
# By default the terminal shows one progress area (phase, bar, percent, groups done, running group, PASS/FAIL/SKIPPED/
# BLOCKED, elapsed, ETA, predicted finish) and a compact report; the whole output is under out/logs/validation/run_NNN
# (tests.log, suites/linux/<group>.log, validation.log, summary.txt, summary.json; latest/ has a copy of the last run).
# CRACKDOWN_PROGRESS=0 forces plain lines, CRACKDOWN_PROGRESS=1 the animated area, NO_COLOR=1 removes colors.
#
# The runtime tests need the pinned ReXGlue SDK and the runtime built from patches/rexglue-sdk: both are prepared here
# (see tools/rexglue-stack.sh). Guest code (generated/default, generated/tu6) comes from tools/codegen.ps1 on Windows; the
# tests that need it are BLOCKED, never skipped, while it is missing.
#
# CRACKDOWN_TEST_BUILD sets the build folder (default tests-linux in the build runner's work folder, else out/tests-linux); CRACKDOWN_SDK_DIR another unpacked linux-amd64 SDK
# (it is then used as it is); CRACKDOWN_TEST_RUNTIME=0 leaves the runtime tests out on purpose;
# CRACKDOWN_TEST_TIMEOUT_SECONDS stops a group that runs longer (default 1800).
set -euo pipefail
[[ -z ${UB_RUN_ID:-} && -x /opt/ubuntu-build/bin/ub-run ]] && exec /opt/ubuntu-build/bin/ub-run --project crackdown --config test -- bash "$0" "$@"

root="$(cd "$(dirname "$0")/.." && pwd)"
SDK="${CRACKDOWN_SDK_DIR:-$root/tools/rexglue/linux-amd64}"
# shellcheck source=rexglue-stack.sh
. "$root/tools/rexglue-stack.sh"
BUILD="${CRACKDOWN_TEST_BUILD:-$(rexglue_build_tree "$root" tests-linux)}"

[ "$(uname -s)" = Linux ] || { echo "ERROR: runs on Linux only (tools/test.ps1 is the Windows script)" >&2; exit 1; }

verbose=0
args=()
pass_args=()
want_incremental=0 want_fresh=0
tree_digest=''
for argument in "$@"; do
  case $argument in
    --verbose) verbose=1 ;;
    --incremental) want_incremental=1; pass_args+=("$argument") ;;
    --fresh) want_fresh=1; pass_args+=("$argument") ;;
    --tree-digest=*) tree_digest=${argument#*=}; pass_args+=("$argument") ;;
    *) args+=("$argument"); pass_args+=("$argument") ;;
  esac
done
((want_incremental + want_fresh < 2)) || { echo 'ERROR: --incremental and --fresh exclude each other.' >&2; exit 1; }
cache_requested=fresh
((!want_incremental)) || cache_requested=incremental
FILTER=""
if [ "${args[0]:-}" = --benchmark ]; then FILTER=--benchmark; else FILTER="$(rexglue_filter ${args[@]+"${args[@]}"})"; fi
if [ "$FILTER" = --benchmark ]; then exec bash "$root/tools/run-sdk-benchmarks.sh" $([ "$verbose" = 1 ] && echo --verbose) "${args[@]:1}"; fi

# The compact run: this script again as one captured step, unless it already is one or the run is plain.
if [[ -z ${CRACKDOWN_VALIDATION_CHILD:-} ]]; then
  # shellcheck source=_validation.sh
  . "$root/tools/_validation.sh"
  validation_verbose=$verbose
  [[ -z ${CI:-} ]] || validation_verbose=1
  trap validation_abort EXIT
  command="tools/test.sh${args[*]:+ ${args[*]}}"
  code=0
  validation_start 'Crackdown tests' "$command"
  validation_step LINUX Tests 28800 tests.log bash "$0" ${pass_args[@]+"${pass_args[@]}"}
  validation_finish || code=$?
  trap - EXIT
  exit "$code"
fi

suites=${CRACKDOWN_VALIDATION_SUITES:-}
[ -z "$suites" ] || suites=${suites%/}/linux
marker() { [ -z "$suites" ] || printf '%s\n' "$1"; }
[ -z "$suites" ] || mkdir -p "$suites"
limit=${CRACKDOWN_TEST_TIMEOUT_SECONDS:-1800}
now_ms() { date +%s%3N; }
began=$(now_ms)
# shellcheck source=_test_cache.sh
. "$root/tools/_test_cache.sh"
cache_mode=$cache_requested
cache_prepare "$tree_digest"
cache_clean_temps
marker "@@crackdown-meta|Result cache: $([ "$cache_ready" = 1 ] && echo "$cache_mode" || echo "off ($cache_why)")"
# The Worker integration test of the bug report client needs Node.js 22.13+: the one on PATH, else a trusted one this process
# may use (CRACKDOWN_NODE_DIR, or the one UbuntuBuild keeps for another project). Without any, that group is BLOCKED.
if node_dir=$(rexglue_node_dir); then
  [ "$node_dir" = - ] || export PATH="$node_dir:$PATH"
  marker "@@crackdown-meta|Node.js $(node --version) for the Worker protocol test ($([ "$node_dir" = - ] && echo 'on PATH' || echo "$node_dir"))"
else
  marker "@@crackdown-meta|Node.js 22.13 or newer not found: the Worker protocol integration test is BLOCKED (set CRACKDOWN_NODE_DIR, or provide it as the other projects do)"
fi

matches() { [ -z "$FILTER" ] || [[ $1 =~ $FILTER ]]; }
BASELINE="$(rexglue_patch_dir "$root")/baseline.env" || exit 1
RUNTIME_TARGETS=()
BLOCKED_GUESTS=()
if [ "${CRACKDOWN_TEST_RUNTIME:-1}" != 0 ]; then
  for target in crackdown_texture_translation_tests crackdown_netwait_runtime_tests crackdown_log_abi_runtime_tests crackdown_title_thread_shutdown_tests crackdown_session_base_runtime_tests crackdown_session_tu6_runtime_tests; do
    matches "$target" || continue
    case $target in
      crackdown_session_base_runtime_tests) [ -f "$root/generated/default/crackdown_pch.h" ] || { BLOCKED_GUESTS+=("$target|generated/default is missing: run tools\\codegen.ps1 on Windows and copy generated/ here"); continue; } ;;
      crackdown_session_tu6_runtime_tests) [ -f "$root/generated/tu6/crackdown_pch.h" ] || { BLOCKED_GUESTS+=("$target|generated/tu6 is missing: run tools\\codegen-tu6.ps1 on Windows and copy generated/ here"); continue; } ;;
    esac
    RUNTIME_TARGETS+=("$target")
  done
  if [ "${#RUNTIME_TARGETS[@]}" -gt 0 ] && [ -z "${CRACKDOWN_SDK_DIR:-}" ]; then
    echo "==> Preparing the ReXGlue SDK $(rexglue_baseline "$BASELINE" SDK_VERSION)"
    rexglue_prepare_linux_sdk "$root" "$BASELINE" || { echo "ERROR: the ReXGlue SDK could not be prepared in $root/tools/rexglue" >&2; exit 1; }
    if ! bash "$root/tools/build-patched-rexruntime.sh" --check "$SDK" >/dev/null 2>&1; then
      echo "==> Building the patched ReXGlue runtime"
      bash "$root/tools/build-patched-rexruntime.sh" "$SDK"
    fi
  fi
fi

# The patched SDK source the tests read is the one baseline.env pins; a cached path from another SDK must never be used.
sdk_version=$(sed -n 's/^SDK_VERSION=//p' "$root/patches/rexglue-sdk/baseline.env" | tr -d '\r')
sdk_commit=$(sed -n 's/^SDK_COMMIT=//p' "$root/patches/rexglue-sdk/baseline.env" | tr -d '\r')
# It is the Linux workspace (the project cache of the build runner, else out/<name>-linux): the one the Windows tools patch with
# their own series is never read here, and the Linux series is applied first when something else is in it.
SDK_SRC="$(rexglue_sdk_workspace "$root" "$BASELINE")" || exit 1
echo "==> Preparing the patched ReXGlue source"
bash "$root/tools/build-patched-rexruntime.sh" --prepare-source "$SDK_SRC" ||
  { echo "ERROR: the patched ReXGlue $sdk_version source could not be prepared in $SDK_SRC" >&2; exit 1; }
CONFIG_ARGS=(-DCRACKDOWN_SDK_DIR="$SDK" -DCRACKDOWN_SDK_SRC_DIR="$SDK_SRC")
[ ${#RUNTIME_TARGETS[@]} -eq 0 ] || CONFIG_ARGS+=(-DCRACKDOWN_BUILD_RUNTIME_TESTS=ON)
selection='all groups'
[ -z "$FILTER" ] || selection="filter '$FILTER'"
marker "@@crackdown-meta|Selection: $selection, ${#RUNTIME_TARGETS[@]} runtime target(s), build folder $BUILD"
marker "@@crackdown-meta|ReXGlue $sdk_version at ${sdk_commit:0:12}, patched source $SDK_SRC"
echo "==> Configuring CMake in $BUILD"
cmake -S "$root/tests" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DCMAKE_C_COMPILER=clang-20 -DCMAKE_CXX_COMPILER=clang++-20 "${CONFIG_ARGS[@]}"
# The groups: every registered pure test that matches, then the runtime tests.
pure=()
listing="$(ctest --test-dir "$BUILD" -N ${FILTER:+-R "$FILTER"})" || { echo 'ERROR: ctest could not list the native tests' >&2; exit 1; }
while IFS= read -r name; do
  [ -n "$name" ] || continue
  case " ${RUNTIME_TARGETS[*]-} " in *" $name "*) continue ;; esac
  pure+=("$name")
done < <(sed -n 's/^ *Test *#[0-9]*: *//p' <<<"$listing")
if [ -z "$FILTER" ] && [ ${#pure[@]} -eq 0 ]; then echo 'ERROR: no native test is registered' >&2; exit 1; fi
if [ -z "$FILTER" ]; then pure_targets=(crackdown_tests); else pure_targets=(${pure[@]+"${pure[@]}"}); fi
if [ ${#pure_targets[@]} -gt 0 ]; then
  echo "==> Building ${#pure_targets[@]} test target(s) in $BUILD"
  cmake --build "$BUILD" --target "${pure_targets[@]}"
fi
for target in ${RUNTIME_TARGETS[@]+"${RUNTIME_TARGETS[@]}"}; do
  [ -z "$FILTER" ] || [[ "$target" =~ $FILTER ]] || continue
  echo "==> Building $target"
  cmake --build "$BUILD" --target "$target"
done
build_seconds=$(( ($(now_ms) - began) / 1000 ))

runtime=()
for target in ${RUNTIME_TARGETS[@]+"${RUNTIME_TARGETS[@]}"}; do
  [ -z "$FILTER" ] || [[ "$target" =~ $FILTER ]] || continue
  runtime+=("$target")
done
# The compact run's own tests (tools/_validation.sh on synthetic steps) are a group of every Linux run that selects them.
scripts=()
for script_name in validation_sh_tests sdk_benchmark_runner_tests sdk_internal_runner_tests diagnostics_tests elf_abi_tests sdk_prepare_tests test_cache_sh_tests release_hardening_sh_tests staging_reconcile_tests node_env_tests sdk_source_series_tests; do
  if [ -z "$FILTER" ] || [[ $script_name =~ $FILTER ]]; then scripts+=("$script_name"); fi
done
total=$((${#pure[@]} + ${#runtime[@]} + ${#scripts[@]} + ${#BLOCKED_GUESTS[@]}))
if [ "${CRACKDOWN_TEST_RUNTIME:-1}" = 0 ] && [ -z "$FILTER" ]; then
  echo "Runtime tests left out on purpose: CRACKDOWN_TEST_RUNTIME=0"
fi
marker "@@crackdown-plan|$total"
[ "$total" -gt 0 ] || { echo "ERROR: no tests matched${FILTER:+ filter '$FILTER'}" >&2; exit 1; }

failed=() blocked_groups=() passed=0 cached_count=0 exec_began=$(now_ms)
resdir=$(mktemp -d "${TMPDIR:-/tmp}/crackdown-groups-XXXXXX")
trap stop_groups EXIT

serial_pure=() parallel_pure=()
for name in ${pure[@]+"${pure[@]}"}; do
  if [[ $name =~ ^(online_|netplay_|worker_tests|connection_persistence|sync_checksum) ]]; then serial_pure+=("$name"); else parallel_pure+=("$name"); fi
done
workers=$(test_workers)
marker "@@crackdown-meta|Test workers: $workers"
run_pure "$workers" ${parallel_pure[@]+"${parallel_pure[@]}"}
run_pure 1 ${serial_pure[@]+"${serial_pure[@]}"}
for target in ${runtime[@]+"${runtime[@]}"}; do
  run_group "$target" "$BUILD/$target"
done

for name in ${scripts[@]+"${scripts[@]}"}; do
  run_group "$name" bash "$root/tests/$name.sh" "$root"
done

blocked=${#blocked_groups[@]}
for entry in ${BLOCKED_GUESTS[@]+"${BLOCKED_GUESTS[@]}"}; do
  blocked=$((blocked + 1))
  echo "BLOCKED ${entry%%|*} (${entry#*|})"
  marker "@@crackdown-result|linux|blocked|0.0|${entry%%|*}||${entry#*|}"
done

exec_seconds=$(( ($(now_ms) - exec_began) / 1000 ))
marker "@@crackdown-fact|build_seconds|$build_seconds"
marker "@@crackdown-fact|exec_seconds|$exec_seconds"
cached_text=''
((cached_count == 0)) || cached_text=", $cached_count CACHED PASS (not run now)"
echo "Groups: $passed passed${cached_text} of $total in ${exec_seconds}s (configure and build ${build_seconds}s)"
if [ ${#blocked_groups[@]} -gt 0 ]; then echo "BLOCKED: ${blocked_groups[*]%%|*}"; fi
if [ ${#failed[@]} -gt 0 ]; then
  echo "FAILED: ${failed[*]}"
  exit 1
fi
if [ "$blocked" -gt 0 ]; then
  echo "BLOCKED: $blocked group(s) could not run; the other selected headless tests passed."
  exit 2
fi
echo 'All selected headless tests passed.'

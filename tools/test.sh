#!/usr/bin/env bash
# Builds and runs the tests in tests/ with clang++-20 on Linux: the pure-logic tests, then the headless runtime tests
# that run the guests' own session code when the codegen output and the linux-amd64 SDK are present.
#
#   tools/test.sh                  build and run every test
#   tools/test.sh user_data        only tests whose name matches
#   tools/test.sh --verbose        every build and test line in the terminal (CI=1 does the same)
#   tools/test.sh --benchmark [--repeat N] [--affinity auto|pcores|none] [FILTER]   the SDK's headless CPU benchmarks (tools/run-sdk-benchmarks.sh), no tests
#
# By default the terminal shows one progress area (phase, bar, percent, groups done, running group, PASS/FAIL/SKIPPED/
# BLOCKED, elapsed, ETA, predicted finish) and a compact report; the whole output is under out/logs/validation/run_NNN
# (tests.log, suites/<group>.log, validation.log, summary.txt, summary.json; latest/ has a copy of the last run).
# CRACKDOWN_PROGRESS=0 forces plain lines, CRACKDOWN_PROGRESS=1 the animated area, NO_COLOR=1 removes colors.
#
# CRACKDOWN_TEST_BUILD sets the build folder (default out/tests-linux); CRACKDOWN_SDK_DIR the unpacked linux-amd64 SDK
# (default tools/rexglue/linux-amd64); CRACKDOWN_TEST_RUNTIME=0 skips the runtime tests; CRACKDOWN_TEST_TIMEOUT_SECONDS
# stops a group that runs longer (default 1800).
set -euo pipefail
[[ -z ${UB_RUN_ID:-} && -x /opt/ubuntu-build/bin/ub-run ]] && exec /opt/ubuntu-build/bin/ub-run --project crackdown --config test -- bash "$0" "$@"

root="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="${CRACKDOWN_TEST_BUILD:-$root/out/tests-linux}"
SDK="${CRACKDOWN_SDK_DIR:-$root/tools/rexglue/linux-amd64}"

[ "$(uname -s)" = Linux ] || { echo "ERROR: runs on Linux only (tools/test.ps1 is the Windows script)" >&2; exit 1; }

verbose=0
args=()
for argument in "$@"; do
  case $argument in
    --verbose) verbose=1 ;;
    *) args+=("$argument") ;;
  esac
done
FILTER="${args[0]:-}"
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
  validation_step LINUX Tests 28800 tests.log bash "$0" ${args[@]+"${args[@]}"}
  validation_finish || code=$?
  trap - EXIT
  exit "$code"
fi

suites=${CRACKDOWN_VALIDATION_SUITES:-}
marker() { [ -z "$suites" ] || printf '%s\n' "$1"; }
[ -z "$suites" ] || mkdir -p "$suites"
limit=${CRACKDOWN_TEST_TIMEOUT_SECONDS:-1800}
now_ms() { date +%s%3N; }
began=$(now_ms)

RUNTIME_TARGETS=()
if [ "${CRACKDOWN_TEST_RUNTIME:-1}" != 0 ] && [ -d "$SDK/lib/cmake" ]; then
  RUNTIME_TARGETS+=(crackdown_netwait_runtime_tests)
  [ -f "$root/generated/default/crackdown_pch.h" ] && RUNTIME_TARGETS+=(crackdown_session_base_runtime_tests)
  [ -f "$root/generated/tu6/crackdown_pch.h" ] && RUNTIME_TARGETS+=(crackdown_session_tu6_runtime_tests)
fi

# The patched SDK source the tests read is the one baseline.env pins; a cached path from another SDK must never be used.
sdk_version=$(sed -n 's/^SDK_VERSION=//p' "$root/patches/rexglue-sdk/baseline.env" | tr -d '\r')
sdk_commit=$(sed -n 's/^SDK_COMMIT=//p' "$root/patches/rexglue-sdk/baseline.env" | tr -d '\r')
SDK_SRC="${CRACKDOWN_SDK_SOURCE:-$root/out/rexglue-sdk-$sdk_version-${sdk_commit:0:12}}"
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
while IFS= read -r name; do
  [ -n "$name" ] || continue
  case " ${RUNTIME_TARGETS[*]-} " in *" $name "*) continue ;; esac
  pure+=("$name")
done < <(ctest --test-dir "$BUILD" -N ${FILTER:+-R "$FILTER"} | sed -n 's/^ *Test *#[0-9]*: *//p')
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
for script_name in validation_sh_tests sdk_benchmark_runner_tests sdk_internal_runner_tests diagnostics_tests; do
  if [ -z "$FILTER" ] || [[ $script_name =~ $FILTER ]]; then scripts+=("$script_name"); fi
done
total=$((${#pure[@]} + ${#runtime[@]} + ${#scripts[@]}))
if [ ${#RUNTIME_TARGETS[@]} -eq 0 ] && [ -z "$FILTER" ]; then
  echo "Runtime tests skipped: no linux-amd64 SDK in $SDK or CRACKDOWN_TEST_RUNTIME=0"
fi
marker "@@crackdown-plan|$total"
[ "$total" -gt 0 ] || { echo "ERROR: no tests matched${FILTER:+ filter '$FILTER'}" >&2; exit 1; }

failed=() passed=0 exec_began=$(now_ms)
# run_group <name> <command...>: its output goes to its own log, and a failure to the terminal as it happens.
run_group() {
  local name=$1 log="/dev/null" start status=passed detail='' code=0 seconds
  shift
  [ -z "$suites" ] || log="$suites/$(printf '%s' "$name" | tr -c 'A-Za-z0-9._-' '_').log"
  marker "@@crackdown-running|$name"
  start=$(now_ms)
  if command -v timeout >/dev/null 2>&1; then timeout --kill-after=10 "$limit" "$@" >"$log" 2>&1 || code=$?
  else "$@" >"$log" 2>&1 || code=$?
  fi
  seconds=$(( ($(now_ms) - start) ))
  if [ "$code" -eq 124 ]; then status=timeout detail="no result within $limit s; the process was stopped"
  elif [ "$code" -ne 0 ]; then
    status=failed detail="exit code $code"
    [ "$code" -lt 128 ] || status=crashed
    grep -aqE '\*\*\*Exception|SEGFAULT|Segmentation fault' "$log" 2>/dev/null && status=crashed
  fi
  if [ -z "$suites" ]; then
    [ ! -s "$log" ] || cat "$log"
  fi
  if [ "$status" = passed ]; then passed=$((passed + 1)); echo "PASS $name ($((seconds / 1000)).$((seconds % 1000 / 100))s)"
  else failed+=("$name"); echo "$(printf '%s' "$status" | tr a-z A-Z) $name ($detail)"; [ -z "$suites" ] || tail -n 12 "$log" 2>/dev/null || true; fi
  marker "$(printf '@@crackdown-result|linux|%s|%d.%d|%s|%s|%s' "$status" $((seconds / 1000)) $((seconds % 1000 / 100)) "$name" "${log/\/dev\/null/}" "$detail")"
}

for name in ${pure[@]+"${pure[@]}"}; do
  run_group "$name" ctest --test-dir "$BUILD" --output-on-failure -R "^${name}\$"
done
for target in ${runtime[@]+"${runtime[@]}"}; do
  run_group "$target" "$BUILD/$target"
done

for name in ${scripts[@]+"${scripts[@]}"}; do
  run_group "$name" bash "$root/tests/$name.sh" "$root"
done

exec_seconds=$(( ($(now_ms) - exec_began) / 1000 ))
marker "@@crackdown-fact|build_seconds|$build_seconds"
marker "@@crackdown-fact|exec_seconds|$exec_seconds"
echo "Groups: $passed passed of $total in ${exec_seconds}s (configure and build ${build_seconds}s)"
if [ ${#failed[@]} -gt 0 ]; then
  echo "FAILED: ${failed[*]}"
  exit 1
fi
echo 'All selected headless tests passed.'

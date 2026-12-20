#!/usr/bin/env bash
# Runs the ReXGlue SDK's own headless benchmarks (rextest_benchmark_all: SDK and GPU driver code on the CPU alone, no GPU,
# title, window or audio) in the Linux SDK source workspace and keeps the CSV in out/benchmarks. The workspace must hold
# the Linux patch series, as tools/build-patched-rexruntime.sh leaves it. The SDK tests are turned on for the run and off
# again afterwards. unit_tests links the object files of several modules together; the configure links test-only copies
# of the ones that need it (tests/sdk_internal/unit_tests_objects.cmake), so there is one stb_image, and the option is
# removed again. A run counts only when it wrote a new CSV that is Release, of the pinned SDK version and commit, with
# numeric intervals. Each CSV is kept with a record of the conditions (<csv>.environment.json: CPU and its performance and
# efficient cores, affinity, governor, load, build flags and their hash, whether the harness compiles like the shipped
# code, Catch2 seed, samples) and the Catch2 XML. --repeat N measures N times under one configuration; --affinity pins
# only the benchmark run itself, with taskset, to the performance cores of a hybrid CPU (auto, the default) or never
# (none). The terminal shows one progress area; the whole output and one ZIP to share, crackdown-validation.zip, are in
# out/logs/validation/run_NNN; --verbose prints every line as well. Exit codes: 0 done, 1 a failure, 2 the workspace
# cannot be measured.
# tools/run-sdk-benchmarks.ps1 (pwsh) compares CSV files and marks a comparison compromised when the conditions differ.
#
#   bash tools/run-sdk-benchmarks.sh [--verbose] [--repeat N] [--affinity auto|pcores|none] [CATCH2_FILTER]
#   tools/test.sh --benchmark [CATCH2_FILTER]
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
root=$ROOT
# shellcheck source=rexglue-stack.sh
. "$ROOT/tools/rexglue-stack.sh"
# shellcheck source=_benchmark.sh
. "$ROOT/tools/_benchmark.sh"
fail() { echo "ERROR: $*" >&2; exit 1; }
blocked() { echo "BLOCKED: $*"; exit 78; }

verbose=0
repeat=1
affinity=auto
ARGS=()
while [ "$#" -gt 0 ]; do
  case $1 in
    --verbose) verbose=1 ;;
    --repeat) repeat="${2:-}"; ARGS+=("$1" "$2"); shift ;;
    --affinity) affinity="${2:-}"; ARGS+=("$1" "$2"); shift ;;
    *) ARGS+=("$1") ;;
  esac
  shift
done
case $repeat in '' | *[!0-9]* | 0) fail "--repeat takes 1 to 20" ;; esac
[ "$repeat" -le 20 ] || fail "--repeat takes 1 to 20"
case $affinity in auto | pcores | none) ;; *) fail "--affinity takes auto, pcores or none" ;; esac
POSITIONAL=()
skip=0
for argument in "${ARGS[@]+"${ARGS[@]}"}"; do
  if [ "$skip" = 1 ]; then skip=0; continue; fi
  case $argument in --repeat | --affinity) skip=1 ;; *) POSITIONAL+=("$argument") ;; esac
done
ARGS_ALL=("${ARGS[@]+"${ARGS[@]}"}")
ARGS=("${POSITIONAL[@]+"${POSITIONAL[@]}"}")
FILTER="${ARGS[0]:-}"
PATCH_DIR="$(rexglue_patch_dir "$ROOT")" || exit 1
BASELINE_FILE="$PATCH_DIR/baseline.env"
SDK_COMMIT="$(rexglue_baseline "$BASELINE_FILE" SDK_COMMIT)"
SDK_VERSION="$(rexglue_baseline "$BASELINE_FILE" SDK_VERSION)"

# The compact run: this script again as one captured step, unless it already is one or the run is plain.
if [[ -z ${CRACKDOWN_VALIDATION_CHILD:-} ]]; then
  # shellcheck source=_validation.sh
  . "$ROOT/tools/_validation.sh"
  validation_verbose=$verbose
  trap validation_abort EXIT
  code=0
  validation_start 'SDK benchmarks' "tools/run-sdk-benchmarks.sh${ARGS_ALL[*]:+ ${ARGS_ALL[*]}}"
  validation_step LINUX "Benchmark ReXGlue $SDK_VERSION" 28800 benchmark.log bash "$0" ${ARGS_ALL[@]+"${ARGS_ALL[@]}"}
  # The files of the run go into the share file; the CSV list is the one the child reported.
  if csvs=$(validation_fact_value csv); then
    IFS=';' read -ra files <<<"$csvs"
    for csv in "${files[@]}"; do
      validation_artifact "$csv"
      validation_artifact "${csv%.csv}.environment.json"
      validation_artifact "${csv%.csv}.xml"
    done
  fi
  validation_finish || code=$?
  trap - EXIT
  exit "$code"
fi

meta() { if [ -n "${CRACKDOWN_VALIDATION_CHILD:-}" ]; then echo "@@crackdown-meta|$1"; else echo "$1"; fi; }
fact() { if [ -n "${CRACKDOWN_VALIDATION_CHILD:-}" ]; then echo "@@crackdown-fact|$1|$2"; fi; }

SRC="$(rexglue_sdk_workspace "$ROOT" "$BASELINE_FILE")" || exit 1
[ -d "$SRC/.git" ] && [ "$(git -C "$SRC" rev-parse HEAD 2>/dev/null)" = "$SDK_COMMIT" ] ||
  blocked "$SRC is not a ReXGlue checkout at $SDK_COMMIT; tools/build-patched-rexruntime.sh fetches it"

mapfile -t PATCHES < <(find "$PATCH_DIR" -maxdepth 1 -name '*.patch' ! -name '*.windows.patch' -printf '%f\n' | LC_ALL=C sort)
[ "${#PATCHES[@]}" -gt 0 ] || fail "no patches in patches/rexglue-sdk"
# The series is applied to a scratch index seeded from HEAD and compared with the tracked files; the workspace and its
# index are left as they are.
INDEX="$(mktemp)"
rm -f "$INDEX"
series_held() {
  GIT_INDEX_FILE="$INDEX" git -C "$SRC" read-tree HEAD || return 1
  local name
  for name in "${PATCHES[@]}"; do
    GIT_INDEX_FILE="$INDEX" git -C "$SRC" apply --cached "$PATCH_DIR/$name" 2>/dev/null || return 1
  done
  GIT_INDEX_FILE="$INDEX" git -C "$SRC" diff --quiet
}
held=0
series_held || held=1
rm -f "$INDEX"
[ "$held" = 0 ] ||
  blocked "$SRC does not hold the Linux patch series; tools/build-patched-rexruntime.sh applies it"

SERIES="$(for name in "${PATCHES[@]}"; do printf '%s\n' "$name"; cat "$PATCH_DIR/$name"; done | sha256sum | cut -d' ' -f1)"
TREE="$SRC/out/build/linux-amd64"
[ -f "$TREE/CMakeCache.txt" ] || blocked "$TREE has no configured build; tools/build-patched-rexruntime.sh builds the runtime there"
OBJECTS_INCLUDE="$ROOT/tests/sdk_internal/unit_tests_objects.cmake"
[ -f "$OBJECTS_INCLUDE" ] || fail "$OBJECTS_INCLUDE is missing"
meta "ReXGlue $SDK_VERSION at ${SDK_COMMIT:0:12}, Release"
meta "Workspace: $SRC"

RESULTS="$TREE/rextest"
mkdir -p "$RESULTS"
restore() {
  local args=(-DREXGLUE_BUILD_TESTS=OFF -UCMAKE_PROJECT_INCLUDE)
  [ -z "$FILTER" ] || args+=(-UREXTEST_BENCHMARK_FILTER)
  cmake -S "$SRC" -B "$TREE" "${args[@]}" >/dev/null
}
trap restore EXIT
SINCE="$(date -u +%Y%m%d%H%M%S)"
STARTED="$(date -u +%Y-%m-%dT%H:%M:%SZ)"
CONFIGURE=(-DREXGLUE_BUILD_TESTS=ON "-DCMAKE_PROJECT_INCLUDE=$OBJECTS_INCLUDE")
[ -z "$FILTER" ] || CONFIGURE+=("-DREXTEST_BENCHMARK_FILTER=$FILTER")
echo "==> Configuring the SDK tests (ReXGlue $SDK_VERSION)"
cmake -S "$SRC" -B "$TREE" "${CONFIGURE[@]}"

# The compile commands exist only while the tests are on, so they are read before the configuration is restored.
IDENTITY_FILE=''
if command -v python3 >/dev/null 2>&1 && [ -f "$TREE/build.ninja" ]; then
  IDENTITY_FILE="$TREE/build.ninja"
  IDENTITY="$(python3 "$ROOT/tools/benchmark_env.py" identity "$IDENTITY_FILE" Release)"
  field() { python3 -c 'import json, sys; v = json.load(sys.stdin)[sys.argv[1]]; print(v if not isinstance(v, list) else (v[0] if v else ""))' "$1" <<<"$IDENTITY"; }
  meta "Build: $(field optimization); flags $(field flags_hash); $(field commands) objects in $(field targets) targets"
  [ -z "$(field lto_or_pgo_targets)" ] || meta "LTO or PGO: $(field lto_or_pgo_targets)"
  [ -z "$(field instrumentation)" ] || echo "NOTE: instrumentation is on in this build: $(field instrumentation)"
  [ "$(field equivalent)" = True ] || echo "NOTE: the benchmark harness is not equivalent to the shipped code ($(field problems)); a comparison with this run is marked compromised"
else
  echo "NOTE: the compile commands of the build were not read (python3 or build.ninja is missing); the build flags are not recorded"
fi

echo "==> Building the benchmark executable (ReXGlue $SDK_VERSION)"
cmake --build "$TREE" --config Release --target unit_tests --parallel

# Only the benchmark run is pinned, and only on a hybrid CPU: taskset affects the command it starts and nothing else.
PIN=()
AFFINITY_TEXT=none
AFFINITY_REASON='not requested'
if [ "$affinity" != none ]; then
  PCPUS="$(tr -d '\n' </sys/devices/cpu_core/cpus 2>/dev/null || true)"
  if [ -z "$PCPUS" ] || [ ! -r /sys/devices/cpu_atom/cpus ]; then AFFINITY_REASON='the CPU has one kind of core'
  elif ! command -v taskset >/dev/null 2>&1; then AFFINITY_REASON='taskset is not installed'
  else PIN=(taskset -c "$PCPUS"); AFFINITY_TEXT="performance cpus $PCPUS"; AFFINITY_REASON='performance cores'; fi
fi
meta "Affinity: $AFFINITY_TEXT ($AFFINITY_REASON)"

EXPECTED=0
if [ -z "$FILTER" ]; then
  LATEST="$(find "$ROOT/out/benchmarks" -maxdepth 1 -name "rexglue-sdk-v$SDK_VERSION-*.csv" -printf '%T@ %p\n' 2>/dev/null | sort -rn | head -n 1 | cut -d' ' -f2-)"
  [ -z "$LATEST" ] || EXPECTED=$(($(wc -l <"$LATEST") - 1))
fi
mkdir -p "$ROOT/out/benchmarks"
KEPT=()
for ((run = 1; run <= repeat; run++)); do
  BEFORE="$(find "$RESULTS" -maxdepth 1 -name '*.csv' -printf '%f\n' | LC_ALL=C sort)"
  RUN_STARTED="$(date -u +%Y-%m-%dT%H:%M:%SZ)"
  [ "$repeat" -eq 1 ] || echo "==> Benchmark run $run of $repeat"
  [ "$EXPECTED" -le 0 ] || { [ -z "${CRACKDOWN_VALIDATION_CHILD:-}" ] || echo "@@crackdown-bench|$EXPECTED"; }
  "${PIN[@]+"${PIN[@]}"}" cmake --build "$TREE" --config Release --target rextest_benchmark_all --parallel

  NEW="$(comm -13 <(echo "$BEFORE") <(find "$RESULTS" -maxdepth 1 -name '*.csv' -printf '%f\n' | LC_ALL=C sort))"
  [ "$(printf '%s\n' "$NEW" | grep -c .)" -eq 1 ] || fail "expected one new benchmark CSV in $RESULTS; an earlier CSV is never reused"
  PROBLEMS="$(benchmark_csv_problems "$RESULTS/$NEW" "$SDK_VERSION" "$SDK_COMMIT" "$SINCE")"
  if [ -n "$PROBLEMS" ]; then
    while IFS= read -r line; do echo "ERROR: $line"; done <<<"$PROBLEMS"
    fail "the benchmark CSV is not valid: $(head -n 1 <<<"$PROBLEMS")"
  fi
  DEST="$ROOT/out/benchmarks/rexglue-sdk-v$SDK_VERSION-$NEW"
  cp "$RESULTS/$NEW" "$DEST"
  cmp -s "$RESULTS/$NEW" "$DEST" || fail "the copy of $NEW differs from the CSV that the benchmarks wrote"
  XML="$RESULTS/${NEW%.csv}.xml"
  [ ! -f "$XML" ] || cp "$XML" "${DEST%.csv}.xml"
  ROWS=$(($(wc -l <"$DEST") - 1))
  if [ "${#KEPT[@]}" -gt 0 ] && [ "$ROWS" -ne "$FIRST_ROWS" ]; then fail "run $run lists $ROWS benchmarks, the first run listed $FIRST_ROWS"; fi
  FIRST_ROWS=$ROWS
  if command -v python3 >/dev/null 2>&1; then
    python3 "$ROOT/tools/benchmark_env.py" record --out "${DEST%.csv}.environment.json" --csv "$DEST" --xml "${DEST%.csv}.xml" \
      --sdk-version "$SDK_VERSION" --sdk-commit "$SDK_COMMIT" --series "$SERIES" \
      --affinity "$AFFINITY_TEXT" --affinity-reason "$AFFINITY_REASON" ${IDENTITY_FILE:+--ninja "$IDENTITY_FILE"} \
      --filter "$FILTER" --repeat "$repeat" --started "$RUN_STARTED" || echo "NOTE: the environment of the run could not be recorded"
  fi
  KEPT+=("$DEST")
  [ "$repeat" -eq 1 ] || echo "Run $run of $repeat: $DEST"
  [ "$EXPECTED" -gt 0 ] || EXPECTED=$ROWS
done
CSV_LIST="$(IFS=';'; echo "${KEPT[*]}")"
for csv in "${KEPT[@]}"; do meta "CSV: $csv"; done
fact csv "$CSV_LIST"
fact rows "$ROWS"
for csv in "${KEPT[@]}"; do echo "Benchmark CSV: $csv ($ROWS benchmarks, validated)"; done

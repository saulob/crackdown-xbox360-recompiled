#!/usr/bin/env bash
# Linux counterpart of tools/run-sdk-internal-test.ps1. APU, XMADecoder, TitleState and SocketObject are hidden in the
# shipped modules, so crackdown_lote1_runtime_tests and crackdown_lote3_audio_runtime_tests link the module object files of
# the patched SDK build (tests/sdk_internal/include.cmake) instead, with test-only copies of the object files that import
# from another linked module (tests/sdk_internal/monolithic_objects.cmake). Any compiler or linker warning fails the build. The SDK source workspace is the one
# tools/build-patched-rexruntime.sh builds; CRACKDOWN_SDK_SOURCE selects another.
#
#   tools/run-sdk-internal-test.sh crackdown_lote1_runtime_tests [Release|RelWithDebInfo]
#   tools/run-sdk-internal-test.sh crackdown_lote3_audio_runtime_tests
# Run directly, the terminal shows one progress area and the whole output is in out/logs/validation/run_NNN, with the share
# file; --verbose prints every line as well. Exit codes: 0 passed, 1 failed, 2 blocked (the workspace cannot build it).
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
verbose=0
positional=()
for argument in "$@"; do
  case $argument in
    --verbose) verbose=1 ;;
    *) positional+=("$argument") ;;
  esac
done
NAME="${positional[0]:-}"
CONFIG="${positional[1]:-Release}"
case "$NAME" in crackdown_lote1_runtime_tests | crackdown_lote3_audio_runtime_tests) ;; *)
  echo "usage: $0 crackdown_lote1_runtime_tests|crackdown_lote3_audio_runtime_tests [Release|RelWithDebInfo]" >&2; exit 2 ;;
esac
case "$CONFIG" in Release | RelWithDebInfo) ;; *) echo "ERROR: unknown configuration $CONFIG" >&2; exit 2 ;; esac
[ "$(uname -s)" = Linux ] || { echo "ERROR: runs on Linux only (tools/run-sdk-internal-test.ps1 is the Windows script)" >&2; exit 1; }

# The compact run: this script again as one captured step, unless it already is one.
if [[ -z ${CRACKDOWN_VALIDATION_CHILD:-} ]]; then
  # shellcheck source=_validation.sh
  . "$ROOT/tools/_validation.sh"
  validation_verbose=$verbose
  trap validation_abort EXIT
  code=0
  validation_start 'SDK internal test' "tools/run-sdk-internal-test.sh $NAME $CONFIG"
  validation_step LINUX "$NAME" 28800 sdk-internal.log bash "$0" "$NAME" "$CONFIG"
  validation_finish || code=$?
  trap - EXIT
  exit "$code"
fi

# shellcheck source=rexglue-stack.sh
. "$ROOT/tools/rexglue-stack.sh"
# shellcheck source=_sdk_internal.sh
. "$ROOT/tools/_sdk_internal.sh"
PATCH_DIR="$(rexglue_patch_dir "$ROOT")"
SRC="${CRACKDOWN_SDK_SOURCE:-$ROOT/out/$(rexglue_sdk_workspace_name "$PATCH_DIR/baseline.env")}"
BUILD="$SRC/out/build/linux-amd64"
if [ ! -f "$BUILD/CMakeCache.txt" ]; then
  echo "BLOCKED: the patched SDK build tree $BUILD does not exist (run tools/build.sh or tools/build-patched-rexruntime.sh first)"
  exit 78
fi
[ -f "$SRC/out/linux-amd64/$CONFIG/librexkernel.so" ] || { echo "BLOCKED: $CONFIG libraries are not built in $SRC"; exit 78; }

JOBS="${CMAKE_BUILD_PARALLEL_LEVEL:-$(( $(nproc) / 2 > 0 ? $(nproc) / 2 : 1 ))}"
OUT="$SRC/out/linux-amd64/$CONFIG"
export LD_LIBRARY_PATH="$OUT${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
reported=0
[ -z "${CRACKDOWN_VALIDATION_SUITES:-}" ] || reported=1
sdk_internal_run "$NAME" "$CONFIG" "$SRC" "$BUILD" "$ROOT/tests/sdk_internal/include.cmake" "$JOBS" "$reported" "$OUT" "./$NAME"
exit "$sdk_internal_exit"

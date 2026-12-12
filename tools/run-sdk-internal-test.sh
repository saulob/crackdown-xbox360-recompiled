#!/usr/bin/env bash
# Linux counterpart of tools/run-sdk-internal-test.ps1. APU, XMADecoder, TitleState and SocketObject are hidden in the
# shipped modules, so crackdown_lote1_runtime_tests and crackdown_lote3_audio_runtime_tests link the module object files of
# the patched SDK build (tests/sdk_internal/include.cmake) instead. The SDK source workspace is the one
# tools/build-patched-rexruntime.sh builds; CRACKDOWN_SDK_SOURCE selects another.
#
#   tools/run-sdk-internal-test.sh crackdown_lote1_runtime_tests [Release|RelWithDebInfo]
#   tools/run-sdk-internal-test.sh crackdown_lote3_audio_runtime_tests
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
NAME="${1:-}"
CONFIG="${2:-Release}"
case "$NAME" in crackdown_lote1_runtime_tests | crackdown_lote3_audio_runtime_tests) ;; *)
  echo "usage: $0 crackdown_lote1_runtime_tests|crackdown_lote3_audio_runtime_tests [Release|RelWithDebInfo]" >&2; exit 2 ;;
esac
case "$CONFIG" in Release | RelWithDebInfo) ;; *) echo "ERROR: unknown configuration $CONFIG" >&2; exit 2 ;; esac
[ "$(uname -s)" = Linux ] || { echo "ERROR: runs on Linux only (tools/run-sdk-internal-test.ps1 is the Windows script)" >&2; exit 1; }

# shellcheck source=rexglue-stack.sh
. "$ROOT/tools/rexglue-stack.sh"
STACK="$(rexglue_stack_name "$ROOT")"
SRC="${CRACKDOWN_SDK_SOURCE:-$ROOT/out/$(rexglue_sdk_workspace_name "$ROOT/patches/$STACK/baseline.env")}"
BUILD="$SRC/out/build/linux-amd64"
if [ ! -f "$BUILD/CMakeCache.txt" ]; then
  echo "BLOCKED: the patched SDK build tree $BUILD does not exist (run tools/build.sh or tools/build-patched-rexruntime.sh first)"
  exit 78
fi
[ -f "$SRC/out/linux-amd64/$CONFIG/librexkernel.so" ] || { echo "BLOCKED: $CONFIG libraries are not built in $SRC"; exit 78; }

JOBS="${CMAKE_BUILD_PARALLEL_LEVEL:-$(( $(nproc) / 2 > 0 ? $(nproc) / 2 : 1 ))}"
unset_include() { cmake -S "$SRC" -B "$BUILD" -UCMAKE_PROJECT_INCLUDE >/dev/null; }
trap unset_include EXIT

cmake -S "$SRC" -B "$BUILD" "-DCMAKE_PROJECT_INCLUDE=$ROOT/tests/sdk_internal/include.cmake" >/dev/null
cmake --build "$BUILD" --config "$CONFIG" --target "$NAME" --parallel "$JOBS"
echo "Built $NAME ($CONFIG) against the patched SDK objects"

OUT="$SRC/out/linux-amd64/$CONFIG"
cd "$OUT"
LD_LIBRARY_PATH="$OUT${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" "./$NAME"

#!/usr/bin/env bash
# Builds and runs the tests in tests/ with clang++-20 on Linux: the pure-logic tests, then the headless runtime tests
# that run the guests' own session code when the codegen output and the linux-amd64 SDK are present.
#
#   tools/test.sh                  build and run every test
#   tools/test.sh user_data        only tests whose name matches
#
# CRACKDOWN_TEST_BUILD sets the build folder (default out/tests-linux); CRACKDOWN_SDK_DIR the unpacked linux-amd64 SDK
# (default tools/rexglue/linux-amd64); CRACKDOWN_TEST_RUNTIME=0 skips the runtime tests.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="${CRACKDOWN_TEST_BUILD:-$ROOT/out/tests-linux}"
SDK="${CRACKDOWN_SDK_DIR:-$ROOT/tools/rexglue/linux-amd64}"
FILTER="${1:-}"

[ "$(uname -s)" = Linux ] || { echo "ERROR: runs on Linux only (tools/test.ps1 is the Windows script)" >&2; exit 1; }

RUNTIME_TARGETS=()
if [ "${CRACKDOWN_TEST_RUNTIME:-1}" != 0 ] && [ -d "$SDK/lib/cmake" ]; then
  RUNTIME_TARGETS+=(crackdown_netwait_runtime_tests)
  [ -f "$ROOT/generated/default/crackdown_pch.h" ] && RUNTIME_TARGETS+=(crackdown_session_base_runtime_tests)
  [ -f "$ROOT/generated/tu6/crackdown_pch.h" ] && RUNTIME_TARGETS+=(crackdown_session_tu6_runtime_tests)
fi

CONFIG_ARGS=(-DCRACKDOWN_SDK_DIR="$SDK")
[ ${#RUNTIME_TARGETS[@]} -eq 0 ] || CONFIG_ARGS+=(-DCRACKDOWN_BUILD_RUNTIME_TESTS=ON)
cmake -S "$ROOT/tests" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DCMAKE_C_COMPILER=clang-20 -DCMAKE_CXX_COMPILER=clang++-20 "${CONFIG_ARGS[@]}"
cmake --build "$BUILD" --target crackdown_tests
if [ -n "$FILTER" ]; then
  ctest --test-dir "$BUILD" --output-on-failure -R "$FILTER"
else
  ctest --test-dir "$BUILD" --output-on-failure
fi

[ ${#RUNTIME_TARGETS[@]} -gt 0 ] || { echo "Runtime tests skipped: no linux-amd64 SDK in $SDK or CRACKDOWN_TEST_RUNTIME=0"; exit 0; }
for target in "${RUNTIME_TARGETS[@]}"; do
  [ -z "$FILTER" ] || [[ "$target" =~ $FILTER ]] || continue
  cmake --build "$BUILD" --target "$target"
  echo "==> $target"
  "$BUILD/$target"
done

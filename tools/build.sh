#!/usr/bin/env bash
# The normal Linux build. Prepares what it needs (the pinned ReXGlue SDK in tools/rexglue/linux-amd64 and the ReXGlue
# runtime built from patches/rexglue-sdk; git and network access the first time), then configures and builds the matching
# preset into out/build/<preset>, or into the shared build runner's work folder (UB_WORK) when there is one. The Debug
# libraries stay stock.
#
#   tools/build.sh                        linux-amd64-release
#   tools/build.sh relwithdebinfo         linux-amd64-relwithdebinfo (or debug)
#   tools/build.sh --validate-all         the build, then every automated test (tools/test.sh), in one run and one ZIP
#   tools/build.sh --verbose              every line in the terminal instead of the progress area (CI=1 does the same)
#
# By default the terminal shows one progress area and a report; the whole output is under out/logs/validation/run_NNN, with
# one ZIP to share (also after a failure). Guest code (generated/default and generated/tu6) comes from tools/codegen.ps1
# on Windows; it is only checked here. See docs/linux.md.
set -euo pipefail
if [[ -z ${UB_RUN_ID:-} && -x /opt/ubuntu-build/bin/ub-run ]]; then
  runner_config=release
  for argument in "$@"; do case "$argument" in relwithdebinfo | debug) runner_config="$argument" ;; esac; done
  exec /opt/ubuntu-build/bin/ub-run --project crackdown --config "$runner_config" -- bash "$0" "$@"
fi

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
PATCHED="$ROOT/tools/build-patched-rexruntime.sh"
# shellcheck source=rexglue-stack.sh
. "$ROOT/tools/rexglue-stack.sh"

fail() { echo "ERROR: $*" >&2; exit 1; }

NAME=release
VERBOSE=0
VALIDATE_ALL=0
ARGS=("$@")
for argument in "$@"; do
  case "$argument" in
    release | relwithdebinfo | debug) NAME="$argument" ;;
    --verbose) VERBOSE=1 ;;
    --validate-all) VALIDATE_ALL=1 ;;
    *) fail "usage: $0 [release|relwithdebinfo|debug] [--verbose] [--validate-all]" ;;
  esac
done
case "$NAME" in
  release) CONFIG=Release ;;
  relwithdebinfo) CONFIG=RelWithDebInfo ;;
  debug) CONFIG=Debug ;;
esac
PRESET="linux-amd64-$NAME"
[ "$(uname -s)" = Linux ] || fail "builds on Linux only (tools\\build.ps1 is the Windows script)"

if [[ -z ${CRACKDOWN_VALIDATION_CHILD:-} && ( $VERBOSE = 1 || $VALIDATE_ALL = 1 || -z ${CI:-} ) ]]; then
  root="$ROOT"
  # shellcheck source=_validation.sh
  . "$ROOT/tools/_validation.sh"
  validation_verbose=$VERBOSE
  [ -z "${CI:-}" ] || validation_verbose=1
  trap validation_abort EXIT
  trap 'exit 130' INT TERM HUP
  child_args=()
  for argument in "${ARGS[@]}"; do
    case "$argument" in --verbose | --validate-all) ;; *) child_args+=("$argument") ;; esac
  done
  code=0
  if [ "$VALIDATE_ALL" = 1 ]; then
    validation_start 'Linux validation' "tools/build.sh ${ARGS[*]}"
    validation_step LINUX "Linux build ($CONFIG)" 28800 linux-build.log bash "$0" ${child_args[@]+"${child_args[@]}"}
    validation_step LINUX 'Linux tests' 28800 linux-tests.log bash "$ROOT/tools/test.sh"
  else
    validation_start 'Linux build' "tools/build.sh${ARGS[*]:+ ${ARGS[*]}}"
    validation_step LINUX "Linux build ($CONFIG)" 28800 linux-build.log bash "$0" ${child_args[@]+"${child_args[@]}"}
  fi
  validation_finish || code=$?
  trap - EXIT
  exit "$code"
fi

BASELINE="$(rexglue_patch_dir "$ROOT")/baseline.env" || exit 1
SDK="$ROOT/tools/rexglue/linux-amd64"

echo "==> Preparing the ReXGlue SDK $(rexglue_baseline "$BASELINE" SDK_VERSION)"
rexglue_prepare_linux_sdk "$ROOT" "$BASELINE" || fail "the ReXGlue SDK could not be prepared in $ROOT/tools/rexglue"
bash "$ROOT/tools/check-guest-code.sh" "$ROOT" || fail "generated/default is not current"
[ ! -f "$ROOT/generated/tu6/sources.cmake" ] || bash "$ROOT/tools/check-guest-code.sh" "$ROOT" tu6 || fail "generated/tu6 is not current"

if [ "$CONFIG" != Debug ] && ! bash "$PATCHED" --check "$SDK" --config "$CONFIG" >/dev/null 2>&1; then
  echo "==> Building the patched ReXGlue runtime"
  bash "$PATCHED" "$SDK" --config "$CONFIG"
fi

cd "$ROOT"
TREE="$(rexglue_build_tree "$ROOT" "build/$PRESET")"
echo "==> Configuring $PRESET"
rexglue_with_heartbeat "configuring $PRESET" cmake --preset "$PRESET" -B "$TREE"
echo "==> Building $PRESET"
rexglue_with_heartbeat "building $PRESET (the link prints nothing)" cmake --build "$TREE"
bash "$ROOT/tools/check-elf-abi.sh" "$TREE/crackdown" "$TREE"/lib*.so* ||
  fail "crackdown and the ReXGlue libraries in $TREE were compiled against different C++ library headers"
echo "Built $TREE/crackdown"
[ -z "${CRACKDOWN_VALIDATION_CHILD:-}" ] || echo "@@crackdown-note|Executable: $TREE/crackdown"

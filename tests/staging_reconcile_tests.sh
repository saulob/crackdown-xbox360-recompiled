#!/usr/bin/env bash
# Linux counterpart of tests/build_staging_reconcile_tests.ps1: tools/build-patched-rexruntime.sh --reconcile-staged on
# isolated temporary folders. Prints "FAIL <check>" lines and exits non-zero when a check fails.
set -u

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
# shellcheck source=../tools/rexglue-stack.sh
. "$ROOT/tools/rexglue-stack.sh"
BASELINE="$(rexglue_patch_dir "$ROOT")/baseline.env" || exit 1
TOOL="$ROOT/tools/build-patched-rexruntime.sh"

WORK="$(realpath -e "$(mktemp -d "${TMPDIR:-/tmp}/crackdown-staging-reconcile.XXXXXX")")"
trap 'rm -rf -- "$WORK"' EXIT
case "$WORK" in "$ROOT"/* | "$ROOT") echo "FAIL the scratch folder is inside the repository"; exit 1 ;; esac

checks=0
failures=0
check() {  # DESCRIPTION CONDITION_EXIT_CODE
  checks=$((checks + 1))
  if [ "$2" != 0 ]; then failures=$((failures + 1)); echo "FAIL $1"; fi
}
refused() {  # DESCRIPTION PATTERN COMMAND...: the command fails and says why
  local what="$1" pattern="$2" out
  shift 2
  out="$("$@" 2>&1)" && { check "$what" 1; return; }
  case "$out" in *"$pattern"*) check "$what" 0 ;; *) check "$what ($out)" 1 ;; esac
}
reconcile() { bash "$TOOL" --reconcile-staged "$SDK" "$1" "$2" --root "$TREE"; }
names() { rexglue_staged_names "$BASELINE" "$1"; }
folder() {  # DIR CONFIG: a build folder of CONFIG with its program, settings, saves and logs
  local name
  mkdir -p "$1/user_data/saves" "$1/logs"
  echo cache > "$1/CMakeCache.txt"
  for name in crackdown crackdown.toml nvngx_dlss.so user_data/saves/profile.bin logs/session.log; do echo "$name" > "$1/$name"; done
  for name in $(names "$2"); do cp "$SDK/lib/$name" "$1/$name"; done
}
kept() {  # DIR DESCRIPTION
  local name ok=0
  for name in crackdown crackdown.toml nvngx_dlss.so user_data/saves/profile.bin logs/session.log CMakeCache.txt; do
    [ -f "$1/$name" ] || ok=1
  done
  check "$2" "$ok"
}
has() { [ -e "$1/$2" ]; }

TREE="$WORK/tree"
SDK="$TREE/tools/rexglue/linux-amd64"
mkdir -p "$SDK/lib"
for config in Debug RelWithDebInfo Release; do
  for name in $(names "$config"); do echo "SDK-$name" > "$SDK/lib/$name"; done
done

BUILD="$TREE/build"
folder "$BUILD" Release
reconcile RelWithDebInfo "$BUILD" > /dev/null
check "the RelWithDebInfo set replaces the Release set" "$(has "$BUILD" librexbaserd.so && ! has "$BUILD" librexbase.so; echo $?)"
check "the Tracy client is staged for RelWithDebInfo" "$(has "$BUILD" libTracyClientrd.so; echo $?)"
kept "$BUILD" "the switch keeps the program, settings, saves and logs"
bash "$TOOL" --reconcile-staged "$SDK" Release "$BUILD" --root "$TREE" > /dev/null
check "the way back leaves the Release set only" "$(has "$BUILD" librexbase.so && ! has "$BUILD" librexbaserd.so && ! has "$BUILD" libTracyClientrd.so; echo $?)"
kept "$BUILD" "the way back keeps the program, settings, saves and logs"

echo STALE > "$BUILD/librexbase.so"
reconcile Release "$BUILD" > /dev/null
check "a stale expected library is replaced by the installed one" "$([ "$(cat "$BUILD/librexbase.so")" = SDK-librexbase.so ]; echo $?)"
out="$(reconcile Release "$BUILD")"
check "a second reconcile changes nothing" "$([ -z "$out" ]; echo $?)"

victim() { mkdir -p "$1"; echo cache > "$1/CMakeCache.txt"; echo VICTIM > "$1/librexbaserd.so"; }
victim "$WORK/outside"
victim "$TREE/.git/inner"
victim "$TREE/.claude/inner"
mkdir -p "$TREE/plain"; echo VICTIM > "$TREE/plain/librexbaserd.so"
victim "$TREE/tools/rexglue"
refused "an empty folder is refused" "path is empty" reconcile Release ""
refused "a relative folder is refused" "not absolute" reconcile Release build
refused "the repository root is refused" "outside the repository" reconcile Release "$TREE"
refused "an ancestor of the repository is refused" "outside the repository" reconcile Release "$WORK"
refused "a folder outside the repository is refused" "outside the repository" reconcile Release "$WORK/outside"
refused "a folder inside .git is refused" "protected folder" reconcile Release "$TREE/.git/inner"
refused "a folder inside .claude is refused" "protected folder" reconcile Release "$TREE/.claude/inner"
refused "the SDK folder is refused" "SDK folder" reconcile Release "$SDK/lib"
refused "an ancestor of the SDK folder is refused" "SDK folder" reconcile Release "$TREE/tools/rexglue"
refused "a folder without CMakeCache.txt is refused" "not a CMake build folder" reconcile Release "$TREE/plain"
refused "a missing folder is refused" "missing folder" reconcile Release "$TREE/missing"
for dir in "$WORK/outside" "$TREE/.git/inner" "$TREE/.claude/inner" "$TREE/plain" "$TREE/tools/rexglue"; do
  check "a refused folder is left alone: ${dir#"$WORK"/}" "$([ "$(cat "$dir/librexbaserd.so")" = VICTIM ]; echo $?)"
done

mkdir -p "$WORK/target"; echo cache > "$WORK/target/CMakeCache.txt"; echo VICTIM > "$WORK/target/librexbaserd.so"
if ln -s "$WORK/target" "$TREE/linked" 2> /dev/null && [ -L "$TREE/linked" ]; then
  refused "a build folder that is a link is refused" "behind a link" reconcile Release "$TREE/linked"
  check "the target of a refused link is left alone" "$([ "$(cat "$WORK/target/librexbaserd.so")" = VICTIM ]; echo $?)"
fi

folder "$TREE/dirbuild" Release
mkdir -p "$TREE/dirbuild/librexbaserd.so"
refused "a folder named like a runtime library is refused" "not a regular file" reconcile Release "$TREE/dirbuild"
check "a refused entry deletes nothing else" "$([ -f "$TREE/dirbuild/crackdown" ]; echo $?)"

# The work folder of the shared build runner (UB_WORK, on the Linux filesystem) is the one authorized place outside the repository.
WS="$WORK/ubroot/work/crackdown/release"
UB_ENV=(UB_RUN_ID=1 UB_PROJECT=crackdown UB_CONFIG=release UB_WORK="$WS")
mkdir -p "$WS"
ws_folder() {  # DIR CONFIG [HOME]: a build folder of the workspace whose CMake cache belongs to the repository (or HOME)
  folder "$1" "$2"
  echo "CMAKE_HOME_DIRECTORY:INTERNAL=${3:-$TREE}" > "$1/CMakeCache.txt"
}
ws_reconcile() { env "${UB_ENV[@]}" bash "$TOOL" --reconcile-staged "$SDK" "$1" "$2" --root "$TREE"; }
no_runner() { env -u UB_RUN_ID -u UB_WORK -u UB_PROJECT -u UB_CONFIG bash "$TOOL" --reconcile-staged "$SDK" "$1" "$2" --root "$TREE"; }

WSB="$WS/build/linux-amd64-release"
ws_folder "$WSB" Release
ws_reconcile RelWithDebInfo "$WSB" > /dev/null
check "a build folder in the build workspace is switched to RelWithDebInfo" "$(has "$WSB" librexbaserd.so && ! has "$WSB" librexbase.so; echo $?)"
ws_reconcile Release "$WSB" > /dev/null
check "and back to Release" "$(has "$WSB" librexbase.so && ! has "$WSB" librexbaserd.so; echo $?)"
kept "$WSB" "the workspace switch keeps the program, settings, saves and logs"
out="$(ws_reconcile Release "$WSB")"
check "a second workspace reconcile changes nothing" "$([ -z "$out" ]; echo $?)"
refused "the same folder is refused without the build runner" "outside the repository" no_runner Release "$WSB"
refused "the same folder is refused for another project" "outside the repository" env \
  UB_RUN_ID=1 UB_PROJECT=other UB_CONFIG=release UB_WORK="$WS" bash "$TOOL" --reconcile-staged "$SDK" Release "$WSB" --root "$TREE"
refused "the same folder is refused when the work folder is not the configuration's" "outside the repository" \
  env UB_RUN_ID=1 UB_PROJECT=crackdown UB_CONFIG=debug UB_WORK="$WS" bash "$TOOL" --reconcile-staged "$SDK" Release "$WSB" --root "$TREE"
refused "the same folder is refused without a run id" "outside the repository" \
  env -u UB_RUN_ID UB_PROJECT=crackdown UB_CONFIG=release UB_WORK="$WS" bash "$TOOL" --reconcile-staged "$SDK" Release "$WSB" --root "$TREE"

ws_folder "$WS/foreign" Release /somewhere/else
echo VICTIM > "$WS/foreign/librexbaserd.so"
refused "a workspace folder of another project's CMake cache is refused" "does not belong" ws_reconcile Release "$WS/foreign"
check "and is left alone" "$([ "$(cat "$WS/foreign/librexbaserd.so")" = VICTIM ]; echo $?)"
refused "the workspace itself is refused" "outside the repository" ws_reconcile Release "$WS"
refused "the work root is refused" "outside the repository" ws_reconcile Release "$WORK/ubroot/work/crackdown"
mkdir -p "$WORK/ubroot/work/crackdown/debug/build"; echo "CMAKE_HOME_DIRECTORY:INTERNAL=$TREE" > "$WORK/ubroot/work/crackdown/debug/build/CMakeCache.txt"
echo VICTIM > "$WORK/ubroot/work/crackdown/debug/build/librexbaserd.so"
refused "another configuration's work folder is refused" "outside the repository" ws_reconcile Release "$WORK/ubroot/work/crackdown/debug/build"
refused "a path that climbs out of the workspace is refused" "outside the repository" ws_reconcile Release "$WS/build/../../debug/build"
check "the folders refused above are left alone" "$([ "$(cat "$WORK/ubroot/work/crackdown/debug/build/librexbaserd.so")" = VICTIM ]; echo $?)"
mkdir -p "$WS/.git/inner"; echo "CMAKE_HOME_DIRECTORY:INTERNAL=$TREE" > "$WS/.git/inner/CMakeCache.txt"
refused "a .git folder in the workspace is refused" "protected folder" ws_reconcile Release "$WS/.git/inner"
if ln -s "$WSB" "$WS/linked" 2> /dev/null && [ -L "$WS/linked" ]; then
  refused "a workspace build folder that is a link is refused" "behind a link" ws_reconcile Release "$WS/linked"
fi
if ln -s "$WS" "$WORK/ubroot/linked-work" 2> /dev/null && [ -L "$WORK/ubroot/linked-work" ]; then
  refused "a work folder that is a link is refused" "outside the repository" \
    env UB_RUN_ID=1 UB_PROJECT=crackdown UB_CONFIG=release UB_WORK="$WORK/ubroot/linked-work" bash "$TOOL" --reconcile-staged "$SDK" Release "$WSB" --root "$TREE"
fi
refused "the file system root as a work folder is refused" "outside the repository" \
  env UB_RUN_ID=1 UB_PROJECT=crackdown UB_CONFIG=release UB_WORK=/ bash "$TOOL" --reconcile-staged "$SDK" Release "$WSB" --root "$TREE"
refused "a work folder inside the repository does not widen what is allowed" "outside the repository" \
  env UB_RUN_ID=1 UB_PROJECT=crackdown UB_CONFIG=release UB_WORK="$TREE/work/crackdown/release" bash "$TOOL" --reconcile-staged "$SDK" Release "$WSB" --root "$TREE"
mkdir -p "$TREE/work/crackdown/release"
refused "a relative work folder is refused" "outside the repository" \
  env UB_RUN_ID=1 UB_PROJECT=crackdown UB_CONFIG=release UB_WORK=ubroot/work/crackdown/release bash "$TOOL" --reconcile-staged "$SDK" Release "$WSB" --root "$TREE"
check "the repository still refuses its own root and an ancestor with the runner variables set" \
  "$(! ws_reconcile Release "$TREE" > /dev/null 2>&1 && ! ws_reconcile Release "$WORK" > /dev/null 2>&1; echo $?)"

if [ "$failures" -gt 0 ]; then echo "staging_reconcile_tests: FAILED ($checks checks, $failures failed)"; exit 1; fi
echo "staging_reconcile_tests: passed ($checks checks)"

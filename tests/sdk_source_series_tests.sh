#!/usr/bin/env bash
# tools/build-patched-rexruntime.sh --prepare-source: the Linux source workspace is the pinned commit with the Linux patch
# series applied, and it is put back to that when another series or a manual change left something else in it. A fixture
# "SDK" repository and a fixture copy of the scripts in a temporary folder; nothing of the checkout or of a real SDK
# workspace is read or written, and nothing is fetched from the network.
set -uo pipefail
root=$(cd -- "${1:-$(dirname -- "$0")/..}" && pwd)

checks=0 failures=0
check() {
    checks=$((checks + 1))
    if ! eval "$1"; then failures=$((failures + 1)); echo "FAIL $2"; fi
}

work=$(mktemp -d "${TMPDIR:-/tmp}/crackdown-source-series-XXXXXX")
trap 'case $work in "${TMPDIR:-/tmp}"/crackdown-source-series-?*) rm -rf -- "$work" ;; esac' EXIT
[[ -d $work && $work != / && $work != "$root"* ]] || exit 1
export GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_SYSTEM=/dev/null
git_t() { git -c user.name=t -c user.email=t@example.invalid -c commit.gpgsign=false -c core.autocrlf=false "$@"; }

# The fixture SDK: two files, one commit, one tag.
upstream="$work/upstream"
mkdir -p "$upstream/src" "$upstream/include"
printf 'one\ntwo\n' >"$upstream/src/a.txt"
printf 'alpha\nbeta\n' >"$upstream/include/b.h"
git_t -C "$upstream" init -q
export GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0=protocol.file.allow GIT_CONFIG_VALUE_0=always
git_t init -q "$work/dependency"
echo pinned >"$work/dependency/dep.h"
git_t -C "$work/dependency" add -A
git_t -C "$work/dependency" commit -q -m pinned
git_t -C "$upstream" submodule --quiet add "file://$work/dependency" thirdparty/dep
git_t -C "$upstream" add -A
git_t -C "$upstream" commit -q -m base
git_t -C "$upstream" tag v9.9.9
commit=$(git -C "$upstream" rev-parse HEAD)

# The fixture patches: the shared and the Linux one apply here, the Windows one must not.
patch_of() {  # FILE OLD NEW: a patch that replaces a line of FILE
    local scratch="$work/scratch"
    rm -rf "$scratch"
    git clone -q "$upstream" "$scratch"
    sed -i "s/^$2\$/$3/" "$scratch/$1"
    git -C "$scratch" diff
}
repo="$work/repo"
mkdir -p "$repo/tools" "$repo/patches/rexglue-sdk"
cp "$root/tools/build-patched-rexruntime.sh" "$root/tools/rexglue-stack.sh" "$repo/tools/"
patch_of src/a.txt two TWO-LINUX >"$repo/patches/rexglue-sdk/0001-shared-edit.patch"
patch_of include/b.h beta BETA-LINUX >"$repo/patches/rexglue-sdk/0002-linux-edit.linux.patch"
patch_of src/a.txt two TWO-WINDOWS >"$repo/patches/rexglue-sdk/0003-windows-edit.windows.patch"
cat >"$repo/patches/rexglue-sdk/baseline.env" <<EOF
SDK_VERSION=9.9.9
SDK_TAG=v9.9.9
SDK_COMMIT=$commit
SDK_REPO=file://$upstream
SDK_LINUX_MODULES=rexbase
SDK_LINUX_PATCHED_MODULES=rexbase
SDK_RELEASE_OMITS=
EOF
tool="$repo/tools/build-patched-rexruntime.sh"
prepare() { bash "$tool" --prepare-source "$@" 2>&1; }

ws="$work/ws"
out=$(prepare "$ws"); code=$?
check '[[ $code == 0 && $out == *"Applying 2 ReXGlue patches"* ]]' 'a missing workspace is fetched and the two Linux patches are applied'
check '[[ $(sed -n 2p "$ws/src/a.txt") == TWO-LINUX && $(sed -n 2p "$ws/include/b.h") == BETA-LINUX ]]' 'the shared and the Linux patch are in the tree'
check '! grep -q TWO-WINDOWS "$ws/src/a.txt"' 'the Windows patch is not'
check '[[ -s $ws/out/crackdown-patch-series.linux.stamp ]] && [[ ! -e $ws/out/crackdown-patch-series.stamp ]]' 'the stamp has its own name, apart from the one the Windows tools write'

before=$(stat -c %Y.%y "$ws/src/a.txt")
sleep 1.1
out=$(prepare "$ws"); code=$?
check '[[ $code == 0 && $out == *"already has the 2 patches applied"* && $out != *"Applying"* ]]' 'a workspace that is right is left alone'
check '[[ $(stat -c %Y.%y "$ws/src/a.txt") == "$before" ]]' 'and its files keep their time, so nothing is rebuilt'

# The state the Windows tools leave: the pinned commit with the Windows series.
git -C "$ws" checkout -q -- .
git -C "$ws" apply "$repo/patches/rexglue-sdk/0003-windows-edit.windows.patch"
check '[[ $(sed -n 2p "$ws/src/a.txt") == TWO-WINDOWS ]]' 'the fixture is in the Windows state'
out=$(prepare "$ws"); code=$?
check '[[ $code == 0 && $out == *"Applying 2 ReXGlue patches"* ]]' 'a workspace in the other platform'"'"'s state is patched again'
check '[[ $(sed -n 2p "$ws/src/a.txt") == TWO-LINUX && $(sed -n 2p "$ws/include/b.h") == BETA-LINUX ]]' 'and holds the Linux series again'

printf 'stray\n' >>"$ws/include/b.h"
printf 'new\n' >"$ws/src/new.txt"
out=$(prepare "$ws"); code=$?
check '[[ $code == 0 && $out == *"Applying 2"* ]] && ! grep -q stray "$ws/include/b.h"' 'a manual change to a tracked file is undone'
check '[[ ! -e $ws/src/new.txt ]]' 'a file added by hand under src is removed'
mkdir -p "$ws/out/build/keep"
echo kept >"$ws/out/build/keep/object.o"
printf 'stray\n' >>"$ws/include/b.h"
prepare "$ws" >/dev/null
check '[[ $(cat "$ws/out/build/keep/object.o") == kept ]]' 'the build tree under out is never touched'

dep="$ws/thirdparty/dep"
pinned_dep=$(git -C "$work/dependency" rev-parse HEAD)
check '[[ $(git -C "$dep" rev-parse HEAD) == "$pinned_dep" ]]' 'the workspace holds the pinned dependency'
echo other >"$dep/dep.h"
git_t -C "$dep" commit -q -a -m other
out=$(prepare "$ws")
check '[[ $out == *"Applying 2"* && $(git -C "$dep" rev-parse HEAD) == "$pinned_dep" && $(cat "$dep/dep.h") == pinned ]]' 'a dependency at another commit goes back to the pinned one'
echo planted >"$dep/planted.h"
echo planted >"$ws/thirdparty/planted.h"
prepare "$ws" >/dev/null
check '[[ ! -e $dep/planted.h && ! -e $ws/thirdparty/planted.h ]]' 'files added to a dependency or beside it are removed'

hand="$work/hand"
git clone -q --recurse-submodules "$upstream" "$hand"
echo mine >>"$hand/src/a.txt"
out=$(prepare "$hand"); code=$?
check '[[ $code != 0 && $out == *"was not prepared by this build"* && $(tail -n1 "$hand/src/a.txt") == mine && ! -e $hand/out ]]' 'a hand-edited checkout is refused and keeps its edit'
git -C "$hand" checkout -q -- .
echo hand >>"$hand/thirdparty/dep/dep.h"
out=$(prepare "$hand"); code=$?
check '[[ $code != 0 && $(tail -n1 "$hand/thirdparty/dep/dep.h") == hand ]]' 'and so is a hand-edited dependency'
git -C "$hand/thirdparty/dep" checkout -q -- .
out=$(prepare "$hand"); code=$?
check '[[ $code == 0 && $out != *"Resetting"* ]]' 'a clean checkout is patched without a warning'
echo late >>"$hand/include/b.h"
out=$(prepare "$hand")
check '[[ $out == *"Resetting the SDK workspace: "*" files differ from the pinned commit"* ]]' 'a reset of a prepared workspace says what it discards'

# Refusals leave the folder as it is.
other="$work/other"
git clone -q "$upstream" "$other"
printf 'extra\n' >"$other/src/extra.txt"
git_t -C "$other" add -A
git_t -C "$other" commit -q -m moved
out=$(prepare "$other"); code=$?
check '[[ $code != 0 && $out == *"expected v9.9.9"* && $out == *"Nothing was changed"* ]]' 'a workspace at another commit is refused'
check '[[ -f $other/src/extra.txt && $(sed -n 2p "$other/src/a.txt") == two ]]' 'and left untouched'
foreign="$work/foreign"
mkdir -p "$foreign"
echo precious >"$foreign/file.txt"
out=$(prepare "$foreign"); code=$?
check '[[ $code != 0 && $out == *"not a git checkout"* && $(cat "$foreign/file.txt") == precious ]]' 'a folder that holds something else is refused and left untouched'
out=$(prepare "$repo"); code=$?
check '[[ $code != 0 && $out == *"repository or one of its ancestors"* ]]' 'the repository itself is refused'
out=$(prepare "$repo/.git/ws"); code=$?
check '[[ $code != 0 && $out == *"not allowed"* ]]' 'a folder inside .git is refused'

# The default places: the build runner's project cache, else out/<name>-linux, never the folder the Windows tools patch.
cache="$work/cache"
mkdir -p "$cache"
out=$(UB_PROJECT_CACHE="$cache" prepare)
check '[[ -d $cache/rexglue-sdk-9.9.9-${commit:0:12}/.git ]]' 'in the build runner the workspace is in its project cache'
out=$(unset UB_PROJECT_CACHE; prepare)
check '[[ -d $repo/out/rexglue-sdk-9.9.9-${commit:0:12}-linux/.git && ! -e $repo/out/rexglue-sdk-9.9.9-${commit:0:12} ]]' 'without it the workspace is out/<name>-linux and the Windows folder is not created'
check 'grep -q "prepare-source" "$root/tools/test.sh" && grep -q "rexglue_sdk_workspace \"\$root\"" "$root/tools/test.sh"' 'tools/test.sh reads the Linux workspace it prepares'
check '! grep -qE "out/rexglue-sdk-\\\$|\\\$root/out/rexglue-sdk" "$root/tools/test.sh" "$root/tools/run-sdk-internal-test.sh" "$root/tools/run-sdk-benchmarks.sh"' 'no Linux script reads the Windows workspace by name'

echo "$checks checks, $failures failed"
[[ $failures -eq 0 ]]

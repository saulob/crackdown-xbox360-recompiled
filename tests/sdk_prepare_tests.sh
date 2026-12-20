#!/usr/bin/env bash
# tools/rexglue-stack.sh: the preparation of the pinned linux-amd64 SDK (absent, old, incomplete, mixed and current folders,
# a wrong archive, an interrupted extraction, unusable base folders) and the test filter that needs no pipe. Everything
# happens in a temporary folder with a fixture archive; the network functions are replaced, nothing is downloaded.
set -uo pipefail
root=$(cd -- "${1:-$(dirname -- "$0")/..}" && pwd)

checks=0 failures=0
check() {
    checks=$((checks + 1))
    if ! eval "$1"; then failures=$((failures + 1)); echo "FAIL $2"; fi
}

work=$(mktemp -d "${TMPDIR:-/tmp}/crackdown-sdk-prepare-tests-XXXXXX")
trap 'case $work in "${TMPDIR:-/tmp}"/crackdown-sdk-prepare-tests-?*) rm -rf -- "$work" ;; esac' EXIT
[[ -d $work && $work != / ]] || exit 1
cd "$work" || exit 1
unset UB_DL_CACHE

# shellcheck source=../tools/rexglue-stack.sh
. "$root/tools/rexglue-stack.sh"
network="$work/network.log"
wget() { echo "wget $*" >>"$network"; return 1; }
curl() { echo "curl $*" >>"$network"; return 1; }

make_sdk() {  # folder version [package config header]
    local folder=$1 version=$2
    mkdir -p "$folder/lib/cmake/rexglue" "$folder/include/rex"
    printf 'set(PACKAGE_VERSION "%s")\n' "${3:-$version}" >"$folder/lib/cmake/rexglue/rexglueConfigVersion.cmake"
    printf 'set(REXGLUE_VERSION_STRING "%s")\n' "${4:-$version}" >"$folder/lib/cmake/rexglue/rexglueConfig.cmake"
    printf '#define REXGLUE_VERSION_STRING "%s"\n' "${5:-$version}" >"$folder/include/rex/version.h"
}

want=9.9.9
mkdir -p "$work/archive/linux-amd64"
make_sdk "$work/archive/linux-amd64" $want
echo fixture >"$work/archive/linux-amd64/MARKER-NEW"
(cd "$work/archive" && python3 -I -c 'import sys, zipfile
with zipfile.ZipFile(sys.argv[1], "w") as z:
    for p in ("linux-amd64/lib/cmake/rexglue/rexglueConfigVersion.cmake", "linux-amd64/lib/cmake/rexglue/rexglueConfig.cmake", "linux-amd64/include/rex/version.h", "linux-amd64/MARKER-NEW"):
        z.write(p)' "$work/good.zip")
good_sha=$(sha256sum "$work/good.zip" | cut -d' ' -f1)
baseline="$work/baseline.env"
printf 'SDK_VERSION=%s\nSDK_LINUX_ZIP_SHA256=%s\n' $want "$(echo "$good_sha" | tr a-f A-F)" >"$baseline"

fresh_base() {  # a build folder whose tools/rexglue holds the fixture archive
    base=$(mktemp -d "$work/base-XXXXXX")
    mkdir -p "$base/tools/rexglue"
    cp "$work/good.zip" "$base/tools/rexglue/rexglue-sdk-$want-linux-amd64.zip"
    : >"$network"
}
sdk_of() { echo "$base/tools/rexglue/linux-amd64"; }

# Absent: installed from the archive, no download.
fresh_base
rexglue_prepare_linux_sdk "$base" "$baseline" >prepare.out 2>&1; code=$?
check '[[ $code -eq 0 && -f $(sdk_of)/MARKER-NEW ]]' 'an absent SDK is installed from the archive'
check '[[ ! -s $network ]]' 'a verified archive is not downloaded again'
check '[[ $(rexglue_sdk_state "$(sdk_of)") == "$want" ]]' 'the installed folder states the pinned version'
check '! compgen -G "$base/tools/rexglue/.extract-*" >/dev/null' 'no scratch folder is left behind'

# Current: left untouched, nothing moved.
echo keep >"$(sdk_of)/MARKER-USER"
rexglue_prepare_linux_sdk "$base" "$baseline" >prepare.out 2>&1; code=$?
check '[[ $code -eq 0 && -f $(sdk_of)/MARKER-USER ]]' 'a current SDK is reused as it is'
check '! compgen -G "$base/tools/rexglue/linux-amd64-*" >/dev/null' 'a current SDK moves nothing aside'

# Another release: kept under its version, the pinned one installed.
fresh_base
make_sdk "$(sdk_of)" 0.14.0
echo old >"$(sdk_of)/MARKER-OLD"
rexglue_prepare_linux_sdk "$base" "$baseline" >prepare.out 2>&1; code=$?
check '[[ $code -eq 0 && -f $(sdk_of)/MARKER-NEW && ! -e $(sdk_of)/MARKER-OLD ]]' 'an older SDK is replaced by the pinned release'
check '[[ -f $base/tools/rexglue/linux-amd64-0.14.0/MARKER-OLD ]]' 'the older SDK is kept as linux-amd64-<version>'
check 'grep -q "keeping it as linux-amd64-0.14.0" prepare.out' 'the move is announced'

# A second old SDK of the same version gets a numbered name.
mv "$(sdk_of)" "$base/tools/rexglue/linux-amd64-keep"
make_sdk "$(sdk_of)" 0.14.0
rexglue_prepare_linux_sdk "$base" "$baseline" >prepare.out 2>&1
check '[[ -d $base/tools/rexglue/linux-amd64-0.14.0-2 && -f $base/tools/rexglue/linux-amd64-0.14.0/MARKER-OLD ]]' 'an earlier aside is never overwritten'

# Incomplete: no config file.
fresh_base
make_sdk "$(sdk_of)" $want
rm "$(sdk_of)/lib/cmake/rexglue/rexglueConfig.cmake"
echo partial >"$(sdk_of)/MARKER-PARTIAL"
rexglue_prepare_linux_sdk "$base" "$baseline" >prepare.out 2>&1; code=$?
check '[[ $code -eq 0 && -f $base/tools/rexglue/linux-amd64-$want-incomplete/MARKER-PARTIAL && -f $(sdk_of)/MARKER-NEW ]]' 'an incomplete SDK is kept aside and replaced'

# Mixed versions in one folder.
fresh_base
make_sdk "$(sdk_of)" $want $want 0.14.0 $want
rexglue_prepare_linux_sdk "$base" "$baseline" >prepare.out 2>&1; code=$?
check '[[ $code -eq 0 && -d $base/tools/rexglue/linux-amd64-$want-incomplete && -f $(sdk_of)/MARKER-NEW ]]' 'an SDK whose files disagree is replaced'

# Another SDK where the package is not usable and nothing can be fetched: the old folder stays where it is.
fresh_base
rm "$base/tools/rexglue/rexglue-sdk-$want-linux-amd64.zip"
make_sdk "$(sdk_of)" 0.14.0
rexglue_prepare_linux_sdk "$base" "$baseline" >prepare.out 2>&1; code=$?
check '[[ $code -ne 0 && -f $(sdk_of)/lib/cmake/rexglue/rexglueConfigVersion.cmake && ! -e $base/tools/rexglue/linux-amd64-0.14.0 ]]' 'a failed download leaves the old SDK in place'
check 'grep -q "^wget\|^curl" "$network"' 'the missing archive is fetched'

# An archive that is not the pinned one.
fresh_base
cp "$work/good.zip" "$work/other.zip"
printf 'tampered' >>"$base/tools/rexglue/rexglue-sdk-$want-linux-amd64.zip"
rexglue_prepare_linux_sdk "$base" "$baseline" >prepare.out 2>&1; code=$?
check '[[ $code -ne 0 && ! -e $(sdk_of) ]]' 'an archive with another hash is refused'

# An archive with the right hash that is not a complete SDK.
mkdir -p "$work/hollow/linux-amd64/include"
echo x >"$work/hollow/linux-amd64/include/readme"
(cd "$work/hollow" && python3 -I -c 'import sys, zipfile
with zipfile.ZipFile(sys.argv[1], "w") as z: z.write("linux-amd64/include/readme")' "$work/hollow.zip")
hollow_sha=$(sha256sum "$work/hollow.zip" | cut -d' ' -f1)
printf 'SDK_VERSION=%s\nSDK_LINUX_ZIP_SHA256=%s\n' $want "$hollow_sha" >"$work/hollow.env"
fresh_base
cp "$work/hollow.zip" "$base/tools/rexglue/rexglue-sdk-$want-linux-amd64.zip"
make_sdk "$(sdk_of)" 0.14.0
rexglue_prepare_linux_sdk "$base" "$work/hollow.env" >prepare.out 2>&1; code=$?
check '[[ $code -ne 0 && -f $(sdk_of)/lib/cmake/rexglue/rexglueConfigVersion.cmake && ! -e $base/tools/rexglue/linux-amd64-0.14.0 ]]' 'an archive that is not a full SDK changes nothing'
check '! compgen -G "$base/tools/rexglue/.extract-*" >/dev/null' 'a refused archive leaves no scratch folder'

# Residue of an interrupted extraction is cleared, nothing else.
fresh_base
mkdir -p "$base/tools/rexglue/.extract-99999/linux-amd64" "$base/tools/rexglue/unrelated"
rexglue_prepare_linux_sdk "$base" "$baseline" >prepare.out 2>&1; code=$?
check '[[ $code -eq 0 && ! -e $base/tools/rexglue/.extract-99999 && -d $base/tools/rexglue/unrelated ]]' 'an interrupted extraction is cleaned up and unrelated folders are kept'

# Unusable base folders are refused before anything is touched.
for bad in '' / . ..; do
    rexglue_prepare_linux_sdk "$bad" "$baseline" >prepare.out 2>&1; code=$?
    check '[[ $code -ne 0 ]]' "the base folder '$bad' is refused"
done
check '[[ ! -e /tools/rexglue && ! -e ./tools/rexglue ]]' 'a refused base folder creates nothing'

# A baseline without the pin is refused.
printf 'SDK_VERSION=%s\n' $want >"$work/nopin.env"
fresh_base
rexglue_prepare_linux_sdk "$base" "$work/nopin.env" >prepare.out 2>&1; code=$?
check '[[ $code -ne 0 && ! -e $(sdk_of) ]]' 'a baseline without the archive hash is refused'

# The real pin: this checkout's baseline names an archive hash and a version.
real="$root/patches/rexglue-sdk/baseline.env"
check '[[ -n $(rexglue_baseline "$real" SDK_VERSION) && $(rexglue_baseline "$real" SDK_LINUX_ZIP_SHA256 | tr -d "\n" | wc -c) -eq 64 ]]' 'baseline.env pins the Linux archive'

# The filter: words, commas and pipes are the same alternatives, so no caller needs a pipe.
check '[[ $(rexglue_filter a b c) == "a|b|c" ]]' 'several words are alternatives'
check '[[ $(rexglue_filter "a,b" c) == "a|b|c" ]]' 'commas are alternatives'
check '[[ $(rexglue_filter "a|b") == "a|b" ]]' 'a pipe stays a pipe'
check '[[ $(rexglue_filter "crash_report_tests|crackdown_log_abi_runtime_tests") == "crash_report_tests|crackdown_log_abi_runtime_tests" ]]' 'a pipe-separated test list is kept'
check '[[ -z $(rexglue_filter) && -z $(rexglue_filter "") ]]' 'no filter selects everything'
check '[[ $(rexglue_filter "^a{1,2}$") == "^a{1,2}\$" ]]' 'a repetition count is not split'
check '[[ $(rexglue_filter "*") == "*" ]]' 'a glob character is not expanded'
# The command the documentation gives, spelled without a pipe, reaches bash as separate words even through wsl.exe.
printf '%s\n' 'printf "%s|" "$@"' >"$work/args.sh"
check '[[ $(bash "$work/args.sh" crash_report_tests crackdown_log_abi_runtime_tests elf_abi_tests) == "crash_report_tests|crackdown_log_abi_runtime_tests|elf_abi_tests|" ]]' 'words survive as separate arguments'

# Where the SDK source and the build trees go: the Linux filesystem of the shared build runner when there is one.
printf 'SDK_VERSION=1.2.3\nSDK_COMMIT=0123456789abcdef0123\n' >"$work/baseline.env"
mkdir -p "$work/repo" "$work/cache"
name=rexglue-sdk-1.2.3-0123456789ab
check '[[ $(unset UB_PROJECT_CACHE; rexglue_sdk_workspace "$work/repo" "$work/baseline.env") == "$work/repo/out/$name-linux" ]]' 'without the runner the SDK source is under the repository, apart from the folder the Windows tools patch'
check '[[ $(UB_PROJECT_CACHE="$work/cache" rexglue_sdk_workspace "$work/repo" "$work/baseline.env") == "$work/cache/$name" ]]' 'with the runner the SDK source is in its project cache'
check '[[ $(UB_PROJECT_CACHE="$work/cache" CRACKDOWN_SDK_SOURCE="$work/own" rexglue_sdk_workspace "$work/repo" "$work/baseline.env") == "$work/own" ]]' 'an explicit SDK source still wins'
check '[[ $(UB_PROJECT_CACHE="$work/repo" rexglue_sdk_workspace "$work/repo" "$work/baseline.env" "$work/repo" 2>&1) == *"not allowed"* || $(rexglue_sdk_workspace "$work/repo" "$work/baseline.env" "$work/repo/.git" 2>&1) == *"not allowed"* ]]' 'a workspace inside .git is refused'
check '[[ $(unset UB_WORK; rexglue_build_tree "$work/repo" build/p) == "$work/repo/out/build/p" ]]' 'without the runner build trees are under the repository'
check '[[ $(UB_WORK="$work/w" rexglue_build_tree "$work/repo" build/p) == "$work/w/build/p" ]]' 'with the runner build trees are in its work folder'

# The heartbeat: a marker while a silent command runs in a compact run, nothing outside one, the exit code either way.
slow() { sleep 2.5; echo done; return "${1:-0}"; }
beat_out=$(CRACKDOWN_VALIDATION_CHILD=1 CRACKDOWN_HEARTBEAT_SECONDS=1 rexglue_with_heartbeat "linking" slow 0)
check '[[ $(grep -c "^@@crackdown-heartbeat|linking$" <<<"$beat_out") -ge 2 && $beat_out == *done* ]]' 'a silent command gets heartbeat markers in a compact run'
check '[[ $(unset CRACKDOWN_VALIDATION_CHILD; CRACKDOWN_HEARTBEAT_SECONDS=1 rexglue_with_heartbeat "linking" slow 0) == done ]]' 'no marker outside a compact run'
CRACKDOWN_VALIDATION_CHILD=1 CRACKDOWN_HEARTBEAT_SECONDS=1 rexglue_with_heartbeat "linking" slow 7 >/dev/null
beat_code=$?
check '[[ $beat_code -eq 7 ]]' 'the exit code of the command is kept'
sleep 1.2
check '[[ -z $(pgrep -f "while sleep 1; do echo" || true) ]]' 'no heartbeat loop is left behind'

# The glslang configure fix: one policy for glslang's directory, and the one deprecation notice of its CMake 2.8 minimum filtered.
notice=$'CMake Deprecation Warning at thirdparty/glslang/CMakeLists.txt:39 (cmake_minimum_required):\n  Compatibility with CMake < 3.10 will be removed from a future version of\n  CMake.\n\n  Update the VERSION argument <min> value.  Or, use the <min>...<max> syntax\n  to tell CMake that the project requires at least <min> but has been updated\n  to work with policies introduced by <max> or earlier.\n\n'
other=$'CMake Warning at src/CMakeLists.txt:12 (message):\n  something real\n\n'
other_deprecation=$'CMake Deprecation Warning at thirdparty/spdlog/CMakeLists.txt:3 (cmake_minimum_required):\n  Compatibility with CMake < 3.10 will be removed from a future version of\n  CMake.\n\n  Update the VERSION argument <min> value.\n\n'
filtered=$(printf '%s%s%s%s' "$other" "$notice" "$other_deprecation" "$other" | rexglue_filter_glslang_notice)
check '! grep -q glslang <<<"$filtered" && ! grep -q "Update the VERSION argument <min> value.  Or" <<<"$filtered"' 'the glslang deprecation notice is dropped, both paragraphs'
check '[[ $(grep -c "something real" <<<"$filtered") == 2 ]]' 'other warnings pass through'
check 'grep -q "thirdparty/spdlog" <<<"$filtered" && grep -q "Update the VERSION argument <min> value\.$" <<<"$filtered"' 'a deprecation notice of another project is kept'
check '[[ -z $(printf "" | rexglue_filter_glslang_notice) ]]' 'no output stays no output'
rexglue_glslang_hook_file "$work/hook.cmake"
check 'grep -q "^macro(find_host_package)" "$work/hook.cmake" && grep -q "cmake_policy(SET CMP0148 OLD)" "$work/hook.cmake"' 'the hook replaces glslang'"'"'s find_host_package and sets only CMP0148'
if command -v cmake >/dev/null 2>&1; then
    # glslang's own order: project(), then cmake_minimum_required (which resets the policies), then the find_host_package guard.
    mkdir -p "$work/cm/glsl" "$work/cm/other"
    printf 'cmake_minimum_required(VERSION 3.25)\nproject(top NONE)\nadd_subdirectory(glsl)\nadd_subdirectory(other)\n' >"$work/cm/CMakeLists.txt"
    printf 'project(glslang NONE)\ncmake_minimum_required(VERSION 2.8.12)\nif(NOT COMMAND find_host_package)\n  macro(find_host_package)\n    find_package(${ARGN})\n  endmacro()\nendif()\nfind_host_package(PythonInterp 3 REQUIRED)\nmessage(STATUS "glsl python=${PYTHON_EXECUTABLE}")\n' >"$work/cm/glsl/CMakeLists.txt"
    printf 'cmake_minimum_required(VERSION 3.25)\nproject(other NONE)\ncmake_policy(GET CMP0148 v)\nmessage(STATUS "other CMP0148=[${v}]")\n' >"$work/cm/other/CMakeLists.txt"
    printf 'cmake_policy(SET CMP0148 OLD)\n' >"$work/project-policy.cmake"
    cmake -S "$work/cm" -B "$work/cm/plain" >"$work/cm/plain.out" 2>&1
    cmake -S "$work/cm" -B "$work/cm/policy" "-DCMAKE_PROJECT_glslang_INCLUDE=$work/project-policy.cmake" >"$work/cm/policy.out" 2>&1
    cmake -S "$work/cm" -B "$work/cm/hooked" "-DCMAKE_PROJECT_glslang_INCLUDE=$work/hook.cmake" >"$work/cm/hooked.out" 2>&1
    cmake -S "$work/cm" -B "$work/cm/hooked" >"$work/cm/rerun.out" 2>&1
    check 'grep -q "Policy CMP0148 is not set" "$work/cm/plain.out"' 'without the hook glslang draws the CMP0148 warning'
    check 'grep -q "Policy CMP0148 is not set" "$work/cm/policy.out"' 'a policy set when project() returns is lost to glslang'"'"'s cmake_minimum_required'
    check '! grep -q "CMP0148" <(grep -v "other CMP0148" "$work/cm/hooked.out") && grep -q "glsl python=" "$work/cm/hooked.out"' 'with the hook glslang finds Python and CMP0148 is no longer reported'
    check '! grep -q "Policy CMP0148" "$work/cm/rerun.out"' 'a reconfigure of the same folder stays quiet'
    check 'grep -q "other CMP0148=\[\]" "$work/cm/hooked.out"' 'the old behaviour does not leak to the rest of the project'
    check '[[ -z $(rexglue_filter_glslang_notice <"$work/cm/hooked.out" | grep "^CMake Warning") ]]' 'the configure leaves no warning of the fix'
fi

echo "$checks checks, $failures failed"
[[ $failures -eq 0 ]]

#!/usr/bin/env bash
# Builds the ReXGlue Linux runtime from the pinned source with this project's patches and installs it into an extracted
# linux-amd64 SDK folder: the libraries baseline.env lists, of the one configuration asked for (Release by default, or
# RelWithDebInfo); the other configuration stays as it was and is built when something asks for it. The patches and
# baseline.env are in patches/rexglue-sdk (tools/rexglue-stack.sh).
# tools/build.sh and tools/package-linux.sh run this themselves, and the CMake build checks the SDK with --check; see
# docs/build-workflow.md.
#
#   tools/build-patched-rexruntime.sh SDK_DIR [WORK_DIR] [--config CONFIG]   build and install one configuration (network needed the first time)
#   tools/build-patched-rexruntime.sh --check SDK_DIR [--config CONFIG] [--staged DIR]   verify only
#   tools/build-patched-rexruntime.sh --reconcile-staged SDK_DIR CONFIG DIR [--root ROOT]   remove other configurations' libraries, restage
#   tools/build-patched-rexruntime.sh --list                print the patches applied here, in order, and the fingerprint
#   tools/build-patched-rexruntime.sh --layout              print the libraries of each configuration and the patched headers
#   tools/build-patched-rexruntime.sh --record SDK_DIR CONFIG   record the CONFIG libraries now in SDK_DIR (the installer's last step, for tests)
#   tools/build-patched-rexruntime.sh --stress SDK_DIR BUILD_DIR   run the allocator stress test (see below)
#   tools/build-patched-rexruntime.sh --loader-test SDK_DIR BUILD_DIR   run the RenderDoc detection test (see below)
#
# --check verifies the patched libraries in SDK_DIR and, with --staged, that DIR holds the SDK's runtime libraries of
# CONFIG (Debug, RelWithDebInfo or Release; default Release). The Debug libraries stay stock, so for Debug only the
# staged copies are checked. A stack whose runtime has not been built yet is reported as such, never as current.
# WORK_DIR holds the fetched source and its build (default: out/rexglue-sdk-<version>-<commit> in this repository; CRACKDOWN_SDK_SOURCE is an optional override). Needs git, clang-20,
# clang++-20, cmake 3.25+, ninja, binutils and the packages installed by tools/setup-linux-build-env.sh. --stress and
# --loader-test run crackdown_physical_heap_stress and crackdown_renderdoc_detect_tests from an already configured
# Release project build in BUILD_DIR, beside the installed runtime; --loader-test also runs its test against the stock
# runtime (from the SDK download kept beside SDK_DIR), which must fail.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
# shellcheck source=rexglue-stack.sh
. "$ROOT/tools/rexglue-stack.sh"
PATCH_DIR="$(rexglue_patch_dir "$ROOT")" || exit 1
BASELINE_FILE="$PATCH_DIR/baseline.env"
PATCH_PLATFORM=linux
STAMP_NAME=rexruntime-patch.txt
# How the patched files are built; part of the fingerprint, so changing them invalidates the installed files.
CC=clang-20
CXX=clang++-20
BUILD_FLAGS=-march=x86-64-v2
LINK_RPATH='$ORIGIN:$ORIGIN/../lib'
# The libstdc++ release the stock package records (lib/cmake/rexglue/rexglueConfig.cmake). Its find_package pins the
# project to it, so the rebuilt libraries must use the same headers: clang would otherwise take the newest GCC install
# and the executable and the libraries would carry different std::format vtables (issue #39).
LIBSTDCXX_RELEASE=13
GCC_INSTALL_DIR="/usr/lib/gcc/x86_64-linux-gnu/$LIBSTDCXX_RELEASE"
BUILD_CONFIGS=(RelWithDebInfo Release)
# Libraries a ReXGlue library may need besides the ones this script manages.
SYSTEM_NEEDED=(libc.so.6 libm.so.6 libstdc++.so.6 libgcc_s.so.1 ld-linux-x86-64.so.2 libdl.so.2 libpthread.so.0 librt.so.1
  libX11.so.6 libX11-xcb.so.1 libxcb.so.1 libwayland-client.so.0)

fail() { echo "ERROR: $*" >&2; exit 1; }
baseline() { rexglue_baseline "$BASELINE_FILE" "$1"; }
SDK_VERSION="$(baseline SDK_VERSION)"
SDK_TAG="$(baseline SDK_TAG)"
SDK_COMMIT="$(baseline SDK_COMMIT)"
SDK_REPO="$(baseline SDK_REPO)"
[ -n "$SDK_VERSION" ] && [ -n "$SDK_TAG" ] && [ -n "$SDK_COMMIT" ] && [ -n "$SDK_REPO" ] ||
  fail "patches/rexglue-sdk/baseline.env lacks the SDK pin"
sha() { sha256sum "$1" | cut -d' ' -f1; }
text_sha() { sha256sum | cut -d' ' -f1; }
join_by() { local IFS="$1"; shift; echo "$*"; }

# The managed libraries. LIBS are the paths in the SDK folder for Release and RelWithDebInfo; PATCHED_LIBS are those a
# patched install must not share with the stock release; BUILD_TARGETS are the CMake targets that produce them.
LIBS=()
PATCHED_LIBS=()
BUILD_TARGETS=()
omits=",$(baseline SDK_RELEASE_OMITS),"
patched=",$(baseline SDK_LINUX_PATCHED_MODULES),"
for module in $(baseline SDK_LINUX_MODULES | tr ',' ' '); do
  target="$module"
  [ "$module" != SDL3 ] || target=SDL3-shared
  BUILD_TARGETS+=("$target")
  for suffix in "" rd; do
    case "$omits" in *",$module,"*) [ -n "$suffix" ] || continue ;; esac
    if [ "$module" = SDL3 ]; then file="libSDL3$suffix.so.0"; else file="lib$module$suffix.so"; fi
    LIBS+=("lib/$file")
    case "$patched" in *",$module,"*) PATCHED_LIBS+=("lib/$file") ;; esac
  done
done
for static in $(baseline SDK_LINUX_STATIC_LIBS | tr ',' ' '); do
  BUILD_TARGETS+=("$static")
  LIBS+=("lib/lib$static.a" "lib/lib${static}rd.a")
done
[ "${#LIBS[@]}" -gt 0 ] || fail "patches/rexglue-sdk/baseline.env lists no Linux libraries"

# The patches in the order they are applied: NNNN-name.patch applies everywhere, NNNN-name.windows.patch only on
# Windows and NNNN-name.linux.patch only here. Sorted by name; the numbers are unique, so the order is unambiguous.
PATCHES=()
collect_patches() {
  local file name number
  local -A numbers=()
  local -a names=()
  shopt -s nullglob
  for file in "$PATCH_DIR"/*.patch; do
    name="$(basename "$file")"
    [[ "$name" =~ ^([0-9]{4})-[a-z0-9]+(-[a-z0-9]+)*(\.(windows|linux))?\.patch$ ]] ||
      fail "patches/rexglue-sdk/$name is not named NNNN-name[.windows|.linux].patch"
    number="${BASH_REMATCH[1]}"
    [ -z "${numbers[$number]:-}" ] ||
      fail "patches/rexglue-sdk/$name and ${numbers[$number]} share the number $number"
    numbers[$number]="$name"
    case "$name" in
      *.windows.patch) ;;
      *) names+=("$name") ;;
    esac
  done
  shopt -u nullglob
  [ "${#names[@]}" -gt 0 ] || fail "no patches in patches/rexglue-sdk"
  mapfile -t PATCHES < <(printf '%s\n' "${names[@]}" | LC_ALL=C sort)
}
collect_patches

compiler() { "$CXX" --version | sed -n 1p; }
patch_names() { join_by , "${PATCHES[@]}"; }
patch_set_sha() {  # every patch's name and hash, in order
  local name
  for name in "${PATCHES[@]}"; do echo "$name $(sha "$PATCH_DIR/$name")"; done | text_sha
}
header_leaves() {  # the SDK headers the patches add or change
  local name
  for name in "${PATCHES[@]}"; do sed -n 's|^diff --git a/\(include/rex/[^ ]*\) b/.*|\1|p' "$PATCH_DIR/$name"; done | LC_ALL=C sort -u
}
inputs_sha() {  # everything the installed files are built from
  {
    echo "sdk_version=$SDK_VERSION"
    echo "sdk_tag=$SDK_TAG"
    echo "sdk_commit=$SDK_COMMIT"
    echo "platform=$PATCH_PLATFORM"
    echo "compiler=$(compiler)"
    echo "build_flags=$BUILD_FLAGS"
    echo "link_rpath=$LINK_RPATH"
    echo "libstdcxx=$LIBSTDCXX_RELEASE"
    echo "stock_files=$(grep -E '^SHA256_lib/lib' "$BASELINE_FILE" | tr -d '\r' | LC_ALL=C sort | text_sha)"
    echo "build_targets=$(join_by , "${BUILD_TARGETS[@]}")"
    echo "build_configs=$(join_by , "${BUILD_CONFIGS[@]}")"
    echo "layout=modular"
    echo "layout_files=$(join_by , "${LIBS[@]}")"
    echo "layout_patched=$(join_by , "${PATCHED_LIBS[@]}")"
    echo "layout_headers=$(header_leaves | tr '\n' ',')"
    local name
    for name in "${PATCHES[@]}"; do echo "patch $name $(sha "$PATCH_DIR/$name")"; done
  } | text_sha
}
official_sha() {  # lib: the SHA-256 of the stock release file, lower case
  local hash
  hash="$(baseline "SHA256_$1" | tr 'A-F' 'a-f')"
  [ -n "$hash" ] || fail "patches/rexglue-sdk/baseline.env has no stock hash for $1"
  echo "$hash"
}
is_patched_lib() {  # lib
  local candidate
  for candidate in "${PATCHED_LIBS[@]}"; do [ "$candidate" != "$1" ] || return 0; done
  return 1
}
lib_config() {  # lib
  case "$1" in
    *rd.so | *rd.so.0 | *rd.a) echo RelWithDebInfo ;;
    *) echo Release ;;
  esac
}
built_lib() { echo "$SRC/out/linux-amd64/$(lib_config "$1")/$(basename "$1")"; }
config_libs() {  # CONFIG: the managed libraries of one configuration
  local lib
  for lib in "${LIBS[@]}"; do
    [ "$(lib_config "$lib")" != "$1" ] || echo "$lib"
  done
}

inputs_change() {  # stamp: which inputs differ from the ones the stamp was written for
  local old current added removed name
  old="$(sed -n 's/^patches=//p' "$1")"
  current="$(patch_names)"
  added=""; removed=""
  for name in ${current//,/ }; do case ",$old," in *",$name,"*) ;; *) added="$added $name" ;; esac; done
  for name in ${old//,/ }; do case ",$current," in *",$name,"*) ;; *) removed="$removed $name" ;; esac; done
  if [ -n "$added" ]; then echo "patches added:$added"
  elif [ -n "$removed" ]; then echo "patches removed or renamed:$removed"
  elif [ "$(sed -n 's/^patch_sha256=//p' "$1")" != "$(patch_set_sha)" ]; then echo "a patch changed"
  elif [ "$(sed -n 's/^compiler=//p' "$1")" != "$(compiler)" ]; then echo "compiler changed: $(compiler)"
  else echo "ReXGlue baseline or build settings changed"; fi
}

# What is wrong with the SDK folder itself: another SDK version than the baseline's, or versions that disagree.
sdk_identity_problems() {  # SDK_DIR
  local sdk="$1" package config header versions
  package="$(sed -n 's/^set(PACKAGE_VERSION "\(.*\)")$/\1/p' "$sdk/lib/cmake/rexglue/rexglueConfigVersion.cmake" 2>/dev/null | head -n 1)"
  config="$(sed -n 's/^set(REXGLUE_VERSION_STRING "\(.*\)")$/\1/p' "$sdk/lib/cmake/rexglue/rexglueConfig.cmake" 2>/dev/null | head -n 1)"
  header="$(sed -n 's/^#define REXGLUE_VERSION_STRING "\(.*\)"$/\1/p' "$sdk/include/rex/version.h" 2>/dev/null | head -n 1)"
  [ -n "$package" ] || echo "  lib/cmake/rexglue/rexglueConfigVersion.cmake does not state a ReXGlue version"
  [ -n "$config" ] || echo "  lib/cmake/rexglue/rexglueConfig.cmake does not state a ReXGlue version"
  [ -n "$header" ] || echo "  include/rex/version.h does not state a ReXGlue version"
  versions="$(printf '%s\n' "$package" "$config" "$header" | sed '/^$/d' | sort -u)"
  if [ "$(printf '%s\n' "$versions" | sed '/^$/d' | wc -l)" -gt 1 ]; then
    echo "  mixed ReXGlue versions in $sdk: package $package, config $config, headers $header"
  elif [ -n "$versions" ] && [ "$versions" != "$SDK_VERSION" ]; then
    echo "  wrong ReXGlue baseline: $sdk holds ReXGlue $versions; patches/rexglue-sdk pins $SDK_VERSION"
  fi
  local recorded
  recorded="$(libstdcxx_release_of "$sdk/lib/cmake/rexglue/rexglueConfig.cmake")"
  [ "$recorded" = "$LIBSTDCXX_RELEASE" ] ||
    echo "  $sdk records libstdc++ '${recorded}', but the runtime is built against libstdc++ $LIBSTDCXX_RELEASE (LIBSTDCXX_RELEASE in tools/build-patched-rexruntime.sh)"
}
libstdcxx_release_of() {  # CONFIG_FILE: the libstdc++ release a rexglueConfig.cmake records, empty when none
  [ -f "$1" ] || return 0
  tr -d '\r' < "$1" | sed -n 's/^set(REXGLUE_LIBSTDCXX_RELEASE "\([0-9]*\)")$/\1/p' | head -n 1 || true
}

# The imported SDL3::SDL3-shared target links the versioned file, and the stock archive holds that name and libSDL3.so as
# copies of libSDL3.so.0, not links. They stay stock unless they follow the rebuilt libSDL3.so.0, and a stock one needs a
# newer glibc than the one the runtime is built on.
sdl3_aliases() {  # SDK_DIR [CONFIG]: "ALIAS_PATH MAIN_LEAF" for every other name the SDK's SDL3 files carry
  local sdk="$1" suffix path
  for suffix in "" rd; do
    case "${2:-}:$suffix" in Release:rd | RelWithDebInfo:) continue ;; esac
    [ -f "$sdk/lib/libSDL3$suffix.so.0" ] || continue
    for path in "$sdk/lib/libSDL3$suffix.so" "$sdk"/lib/libSDL3$suffix.so.[0-9]*.[0-9]*.[0-9]*; do
      { [ -e "$path" ] || [ -L "$path" ]; } && echo "$path libSDL3$suffix.so.0"
    done
  done
  return 0
}

check_stamp() {  # SDK_DIR [CONFIG]: the libraries of CONFIG (Release by default) are the patched build; the other configuration is not looked at
  local sdk="$1" config="${2:-Release}" stamp="$1/$STAMP_NAME" problems=0 lib actual line identity listed leaf parts
  command -v "$CXX" >/dev/null || { echo "  $CXX not found" >&2; return 1; }
  identity="$(sdk_identity_problems "$sdk")"
  if [ -n "$identity" ]; then echo "$identity" >&2; return 1; fi
  if [ ! -f "$stamp" ]; then
    echo "  ReXGlue $SDK_VERSION patched runtime is not built yet: $STAMP_NAME is missing in $sdk (run tools/build-patched-rexruntime.sh $sdk --config $config)" >&2
    return 1
  fi
  while IFS= read -r line; do
    [ -n "$line" ] || continue
    [[ "$line" =~ ^(sdk_version|sdk_commit|inputs_sha256|compiler|patch_sha256|patches|layout)= ]] ||
      [[ "$line" =~ ^[0-9a-f]{64}\ \ [^[:space:]]+$ ]] ||
      { echo "  $STAMP_NAME is invalid: unrecognized line '$line'" >&2; return 1; }
  done < <(tr -d '\r' < "$stamp")
  [ "$(sed -n 's/^sdk_commit=//p' "$stamp")" = "$SDK_COMMIT" ] ||
    { echo "  libraries were not built from ReXGlue $SDK_TAG ($SDK_COMMIT)" >&2; problems=1; }
  [ "$(sed -n 's/^inputs_sha256=//p' "$stamp")" = "$(inputs_sha)" ] ||
    { echo "  libraries were built from other inputs than the current ones ($(inputs_change "$stamp"))" >&2; problems=1; }
  for lib in $(config_libs "$config"); do
    grep -q "^[0-9a-f]\{64\}  $lib\$" "$stamp" || { echo "  $lib is not in $STAMP_NAME: the $config runtime is not built yet" >&2; problems=1; continue; }
    [ -f "$sdk/$lib" ] || { echo "  missing: $lib" >&2; problems=1; continue; }
    actual="$(sha "$sdk/$lib")"
    grep -qx "$actual  $lib" "$stamp" || { echo "  $lib does not match the patched build" >&2; problems=1; }
    if is_patched_lib "$lib" && [ "$actual" = "$(official_sha "$lib")" ]; then
      echo "  $lib is the stock ReXGlue release file" >&2; problems=1
    fi
  done
  while read -r alias main; do
    [ -n "$alias" ] || continue
    [ "$(sha "$alias")" = "$(sha "$sdk/lib/$main")" ] ||
      { echo "  ${alias#"$sdk"/} is not the rebuilt $main (run tools/build-patched-rexruntime.sh $sdk --config $config)" >&2; problems=1; }
  done < <(sdl3_aliases "$sdk" "$config")
  for leaf in $(header_leaves); do
    grep -q "^[0-9a-f]\{64\}  $leaf\$" "$stamp" || { echo "  header $leaf is not in $STAMP_NAME" >&2; problems=1; continue; }
    [ -f "$sdk/$leaf" ] || { echo "  missing header: $leaf" >&2; problems=1; continue; }
    grep -qx "$(sha "$sdk/$leaf")  $leaf" "$stamp" || { echo "  header $leaf does not match the patched build" >&2; problems=1; }
  done
  listed="$(sed -n 's/^[0-9a-f]\{64\}  //p' "$stamp" | LC_ALL=C sort)"
  parts=" ${LIBS[*]} $(header_leaves | tr '\n' ' ')"
  for leaf in $listed; do
    case "$parts" in
      *" $leaf "*) ;;
      *) echo "  $STAMP_NAME lists $leaf, which is not part of this runtime" >&2; problems=1 ;;
    esac
  done
  return "$problems"
}

# The recorded lines of the other configuration's libraries, while their files are still the ones built from these inputs.
kept_stamp_lines() {  # SDK_DIR CONFIG
  local sdk="$1" lib recorded
  [ -f "$sdk/$STAMP_NAME" ] && [ "$(sed -n 's/^inputs_sha256=//p' "$sdk/$STAMP_NAME")" = "$(inputs_sha)" ] || return 0
  for lib in "${LIBS[@]}"; do
    [ "$(lib_config "$lib")" != "$2" ] || continue
    recorded="$(awk -v lib="$lib" '$2 == lib { print $1 }' "$sdk/$STAMP_NAME")"
    if [ -n "$recorded" ] && [ -f "$sdk/$lib" ] && [ "$(sha "$sdk/$lib")" = "$recorded" ]; then echo "$recorded  $lib"; fi
  done
}
write_stamp() {  # SDK_DIR CONFIG KEPT_LINES: the libraries of CONFIG as they are in SDK_DIR, then the kept lines
  local sdk="$1" lib leaf
  {
    echo "sdk_version=$SDK_VERSION"
    echo "sdk_commit=$SDK_COMMIT"
    echo "inputs_sha256=$(inputs_sha)"
    echo "compiler=$(compiler)"
    echo "patch_sha256=$(patch_set_sha)"
    echo "patches=$(patch_names)"
    echo "layout=modular"
    for lib in $(config_libs "$2"); do echo "$(sha "$sdk/$lib")  $lib"; done
    [ -z "$3" ] || echo "$3"
    for leaf in $(header_leaves); do echo "$(sha "$sdk/$leaf")  $leaf"; done
  } > "$sdk/$STAMP_NAME"
}

check_staged() {  # SDK_DIR CONFIG DIR: DIR holds the SDK's runtime libraries of CONFIG, and none of another configuration
  local name other problems=0 expected
  expected="$(rexglue_staged_names "$BASELINE_FILE" "$2")" || fail "unknown configuration '$2'"
  for name in $expected; do
    if [ ! -f "$3/$name" ]; then
      echo "  $name is not next to the program in $3" >&2
      problems=1
    elif ! cmp -s "$1/lib/$name" "$3/$name"; then
      echo "  $name next to the program is not the one in $1" >&2
      problems=1
    fi
  done
  for other in Debug RelWithDebInfo Release; do
    [ "$other" != "$2" ] || continue
    for name in $(rexglue_staged_names "$BASELINE_FILE" "$other"); do
      case " $expected " in *" $name "*) continue ;; esac
      if [ -e "$3/$name" ]; then echo "  mixed configuration artifact in $2 output: $name ($other)" >&2; problems=1; fi
    done
  done
  return "$problems"
}

# Prints the canonical <UB_WORK root>/crackdown/<UB_CONFIG> folder of the ub-run that started this process; refuses any other
# (symlinks, another owner, the repository or its ancestors).
authorized_build_workspace() {
  local realroot="$1" work real owner
  [ -n "${UB_RUN_ID:-}" ] && [ -n "${UB_WORK:-}" ] || { echo "no build workspace is authorized: this is not a build runner run" >&2; return 1; }
  [ "${UB_PROJECT:-}" = crackdown ] && [ -n "${UB_CONFIG:-}" ] || { echo "the build workspace does not belong to crackdown" >&2; return 1; }
  work="$UB_WORK"
  case "$work" in /*) ;; *) echo "the build workspace path is not absolute: $work" >&2; return 1 ;; esac
  real="$(realpath -e -- "$work" 2>/dev/null)" || { echo "the build workspace is missing: $work" >&2; return 1; }
  [ "$real" = "$(realpath -sm -- "$work")" ] || { echo "the build workspace is behind a link: $work" >&2; return 1; }
  case "$real" in */.git | */.git/* | */.claude | */.claude/*) echo "the build workspace is a protected folder: $real" >&2; return 1 ;; esac
  [ "$(basename "$real")" = "$UB_CONFIG" ] && [ "$(basename "$(dirname "$real")")" = crackdown ] ||
    { echo "the build workspace is not <work root>/crackdown/$UB_CONFIG: $real" >&2; return 1; }
  [ "$(dirname "$(dirname "$real")")" != / ] || { echo "the build workspace has no work root: $real" >&2; return 1; }
  owner="$(stat -c %u -- "$real" 2>/dev/null)" || return 1
  [ "$owner" = "$(id -u)" ] || { echo "the build workspace belongs to another user: $real" >&2; return 1; }
  case "$real/" in "$realroot"/*) echo "the build workspace is inside the repository: $real" >&2; return 1 ;; esac
  case "$realroot/" in "$real"/*) echo "the build workspace is an ancestor of the repository: $real" >&2; return 1 ;; esac
  echo "$real"
}

reconcile_staged() {  # SDK_DIR CONFIG DIR ROOT: DIR keeps the program and its settings; only the runtime libraries change
  local sdk="$1" config="$2" dir="$3" root="$4" real realroot realsdk base workspace home rel expected other name
  [ -n "$dir" ] || fail "refusing to reconcile the staging folder: the path is empty"
  case "$dir" in /*) ;; *) fail "refusing to reconcile the staging folder: the path is not absolute: $dir" ;; esac
  real="$(realpath -e -- "$dir" 2>/dev/null)" || fail "refusing to reconcile a missing folder: $dir"
  [ "$real" = "$(realpath -sm -- "$dir")" ] || fail "refusing to reconcile a folder behind a link: $dir"
  realroot="$(realpath -e -- "$root" 2>/dev/null)" || fail "refusing to reconcile: the repository root is missing: $root"
  [ "$realroot" != / ] || fail "refusing to reconcile: the repository root is /"
  base="$realroot"
  case "$real/" in
    "$realroot"/?*) ;;
    *)
      workspace="$(authorized_build_workspace "$realroot" 2>&1)" ||
        fail "refusing to reconcile the staging folder outside the repository ($workspace): $real"
      case "$real/" in
        "$workspace"/?*) ;;
        *) fail "refusing to reconcile the staging folder outside the repository and its build workspace $workspace: $real" ;;
      esac
      home="$(sed -n 's/^CMAKE_HOME_DIRECTORY:INTERNAL=//p' "$real/CMakeCache.txt" 2>/dev/null | head -n 1)"
      { [ -n "$home" ] && [ "$(realpath -e -- "$home" 2>/dev/null)" = "$realroot" ]; } ||
        fail "refusing to reconcile the staging folder outside the repository: its CMake cache does not belong to $realroot: $real"
      base="$workspace" ;;
  esac
  rel="${real#"$base"/}"
  case "/$rel/" in */.git/* | */.claude/*) fail "refusing to reconcile a protected folder: $real" ;; esac
  realsdk="$(realpath -sm -- "$sdk")"
  case "$real/" in "$realsdk"/*) fail "refusing to reconcile the SDK folder: $real" ;; esac
  case "$realsdk/" in "$real"/*) fail "refusing to reconcile an ancestor of the SDK folder: $real" ;; esac
  [ -f "$real/CMakeCache.txt" ] || fail "refusing to reconcile a folder that is not a CMake build folder: $real"
  expected="$(rexglue_staged_names "$BASELINE_FILE" "$config")" || fail "unknown configuration '$config'"
  for other in Debug RelWithDebInfo Release; do
    [ "$other" != "$config" ] || continue
    for name in $(rexglue_staged_names "$BASELINE_FILE" "$other"); do
      case " $(echo $expected) " in *" $name "*) continue ;; esac
      if [ -L "$real/$name" ] || [ -f "$real/$name" ]; then
        rm -f -- "$real/$name" || fail "could not remove $real/$name"
        echo "Removed $name ($other runtime) from the $config output"
      elif [ -e "$real/$name" ]; then
        fail "refusing to remove $real/$name, which is not a regular file"
      fi
    done
  done
  for name in $expected; do
    [ -f "$sdk/lib/$name" ] || continue
    cmp -s "$sdk/lib/$name" "$real/$name" || { cp -L -- "$sdk/lib/$name" "$real/$name"; echo "Restaged $name from the SDK"; }
  done
}

# The stamp holds the series and the content of every changed file: a workspace another series touched is patched again, a
# right one is left alone so its file times, and the build objects, stay valid.
SERIES_STAMP_NAME=crackdown-patch-series.linux.stamp
series_sha() {
  { echo "$SDK_COMMIT"; local name; for name in "${PATCHES[@]}"; do echo "$name $(sha "$PATCH_DIR/$name")"; done; } | text_sha
}
workspace_changed_files() {  # the files of SRC and its submodules that differ from the pinned commit, outside out/, with their hash
  local folder file
  {
    while IFS= read -r folder; do
      while IFS= read -r -d '' file; do
        case "$file" in out/*) continue ;; esac
        if [ -f "$folder/$file" ]; then echo "$folder/$file $(sha "$folder/$file")"; else echo "$folder/$file deleted"; fi
      done < <(git -C "$folder" ls-files -m -d -o --exclude-standard -z 2>/dev/null)
    done < <({ echo "$SRC"; git -C "$SRC" submodule foreach --quiet --recursive 'echo "$toplevel/$sm_path"' 2>/dev/null; })
  } | LC_ALL=C sort
}
workspace_changes_sha() { workspace_changed_files | text_sha; }
# The submodules that are not at the commit the SDK pins; workspace_changes_sha does not see a clean checkout of another one.
submodule_drift() {
  local status
  status="$(git -C "$SRC" submodule status --recursive 2>/dev/null)" || { echo "the submodules cannot be read"; return 0; }
  sed -nE 's/^[-+U][^ ]+ ([^ ]+).*/\1/p' <<<"$status"
}
# The reset discards local work, so it runs only on a workspace this script prepared (it leaves a stamp before it patches),
# and it says what it discards.
assert_resettable() {
  local changed drift
  changed="$(workspace_changed_files | wc -l)"
  drift="$(submodule_drift | wc -l)"
  [ $((changed + drift)) -gt 0 ] || return 0
  [ -f "$SRC/out/$SERIES_STAMP_NAME" ] ||
    fail "$SRC has $changed changed files and $drift submodules at another commit, and was not prepared by this build. Nothing was changed. Move or remove it, or remove the WORK_DIR or CRACKDOWN_SDK_SOURCE override"
  echo "Resetting the SDK workspace: $changed files differ from the pinned commit and $drift submodules are at another commit."
}
series_current() {
  [ -z "$(submodule_drift)" ] && [ -f "$SRC/out/$SERIES_STAMP_NAME" ] && [ "$(cat "$SRC/out/$SERIES_STAMP_NAME")" = "$(series_sha) $(workspace_changes_sha)" ]
}
prepare_source() {  # SRC: fetch the pinned source when it is missing, then apply the patch series unless it is applied
  if [ -e "$SRC" ] && [ ! -d "$SRC/.git" ] && [ -n "$(ls -A "$SRC" 2>/dev/null)" ]; then
    fail "$SRC is not empty and is not a git checkout; nothing was changed. Remove the WORK_DIR or CRACKDOWN_SDK_SOURCE override"
  fi
  if [ ! -d "$SRC/.git" ]; then
    echo "==> Fetching ReXGlue $SDK_TAG (network)"
    mkdir -p "$(dirname "$SRC")"
    rexglue_with_heartbeat "cloning ReXGlue and its submodules" git clone --branch "$SDK_TAG" --depth 1 --recurse-submodules --shallow-submodules --jobs 8 "$SDK_REPO" "$SRC"
  fi
  local commit
  commit="$(git -C "$SRC" rev-parse HEAD)"
  [ "$commit" = "$SDK_COMMIT" ] ||
    fail "$SRC is at $commit; expected $SDK_TAG $SDK_COMMIT. Nothing was changed. Remove the WORK_DIR or CRACKDOWN_SDK_SOURCE override so the build uses its own workspace under out/"
  if series_current; then
    echo "ReXGlue source $SRC already has the ${#PATCHES[@]} patches applied"
    return 0
  fi
  echo "==> Applying ${#PATCHES[@]} ReXGlue patches"
  assert_resettable
  mkdir -p "$SRC/out"
  echo incomplete >"$SRC/out/$SERIES_STAMP_NAME"
  # Another branch may have left other patches in the tree, in any tracked file.
  git -C "$SRC" checkout -- .
  # Patches reach into submodule files (SDL3, glslang), which the checkout above does not reset.
  git -C "$SRC" submodule --quiet update --init --recursive --force --depth 1
  git -C "$SRC" submodule foreach --quiet --recursive 'git clean -fdq'
  git -C "$SRC" clean -fdq -e out
  local name drift
  drift="$(submodule_drift)"
  [ -z "$drift" ] || fail "$SRC does not hold the submodules ReXGlue $SDK_TAG pins: $(echo $drift)"
  for name in "${PATCHES[@]}"; do
    git -C "$SRC" apply --check "$PATCH_DIR/$name" || fail "$name no longer applies to ReXGlue $SDK_TAG"
    git -C "$SRC" apply "$PATCH_DIR/$name"
  done
  mkdir -p "$SRC/out"
  echo "$(series_sha) $(workspace_changes_sha)" >"$SRC/out/$SERIES_STAMP_NAME"
}

if [ "${1:-}" = --prepare-source ]; then
  [ $# -le 2 ] || fail "usage: $0 --prepare-source [WORK_DIR]"
  for tool in git sha256sum; do command -v "$tool" >/dev/null || fail "$tool not found"; done
  SRC="$(rexglue_sdk_workspace "$ROOT" "$BASELINE_FILE" "${2:-}")" || exit 1
  prepare_source
  exit 0
fi

stock_zip() { echo "$(dirname "$1")/rexglue-sdk-$SDK_VERSION-linux-amd64.zip"; }
stock_file() {  # SDK_DIR LEAF OUT_FILE: one stock release file, from the SDK download kept beside SDK_DIR
  local zip
  zip="$(stock_zip "$1")"
  [ -f "$zip" ] || return 1
  if command -v unzip >/dev/null; then
    unzip -p "$zip" "linux-amd64/$2" > "$3"
  else
    python3 -I -c 'import sys, zipfile; sys.stdout.buffer.write(zipfile.ZipFile(sys.argv[1]).read(sys.argv[2]))' \
      "$zip" "linux-amd64/$2" > "$3"
  fi
  [ "$(sha "$3")" = "$(official_sha "$2")" ]
}

# Release libraries the test programs of BUILD_DIR must load.
require_release_build() {  # BUILD_DIR TEST: the test must load the Release runtime the stamp records
  readelf -d "$1/$2" | grep -qF '[librexbase.so]' || fail "$1 is not a Release project build"
}
stage_runtime() {  # SDK_DIR STAGE_DIR: the Release runtime libraries, as the SDK stages them
  local name
  for name in $(rexglue_staged_names "$BASELINE_FILE" Release); do cp -L "$1/lib/$name" "$2/"; done
}

if [ "${1:-}" = --reconcile-staged ]; then
  [ $# -eq 4 ] || [ $# -eq 6 ] || fail "usage: $0 --reconcile-staged SDK_DIR CONFIG DIR [--root ROOT]"
  [ $# -eq 4 ] || [ "$5" = --root ] || fail "usage: $0 --reconcile-staged SDK_DIR CONFIG DIR [--root ROOT]"
  reconcile_staged "$2" "$3" "$4" "${6:-$ROOT}"
  exit 0
fi

if [ "${1:-}" = --layout ]; then
  for lib in "${LIBS[@]}"; do echo "lib $(lib_config "$lib") $lib"; done
  for leaf in $(header_leaves); do echo "header $leaf"; done
  exit 0
fi

if [ "${1:-}" = --record ]; then
  [ $# -eq 3 ] || fail "usage: $0 --record SDK_DIR CONFIG"
  case "$3" in Release | RelWithDebInfo) ;; *) fail "unknown configuration '$3'" ;; esac
  kept="$(kept_stamp_lines "$2" "$3")"
  write_stamp "$2" "$3" "$kept"
  check_stamp "$2" "$3"
  exit 0
fi

if [ "${1:-}" = --list ]; then
  printf '%s\n' "${PATCHES[@]}"
  echo "fingerprint $(inputs_sha)"
  exit 0
fi

if [ "${1:-}" = --check ]; then
  SDK="${2:-}"
  [ -n "$SDK" ] || fail "usage: $0 --check SDK_DIR [--config CONFIG] [--staged DIR]"
  shift 2
  CONFIG=Release
  STAGED=""
  while [ $# -gt 0 ]; do
    case "$1" in
      --config) CONFIG="${2:?--config needs a configuration}"; shift ;;
      --staged) STAGED="${2:?--staged needs a folder}"; shift ;;
      *) fail "unexpected argument $1" ;;
    esac
    shift
  done
  case "$CONFIG" in Debug | RelWithDebInfo | Release) ;; *) fail "unknown configuration '$CONFIG'" ;; esac
  problems=0
  if [ "$CONFIG" != Debug ]; then check_stamp "$SDK" "$CONFIG" || problems=1; fi
  if [ -n "$STAGED" ]; then check_staged "$SDK" "$CONFIG" "$STAGED" || problems=1; fi
  [ "$problems" = 0 ] ||
    fail "$SDK or the build folder does not hold this branch's ReXGlue runtime ($CONFIG); run tools/build.sh, or tools/build-patched-rexruntime.sh $SDK --config $CONFIG"
  [ "$CONFIG" = Debug ] || echo "ReXGlue patches: current (${#PATCHES[@]} patches, fingerprint $(inputs_sha | cut -c1-12))"
  exit 0
fi

if [ "${1:-}" = --loader-test ]; then
  [ -n "${2:-}" ] && [ -n "${3:-}" ] || fail "usage: $0 --loader-test SDK_DIR BUILD_DIR"
  SDK="$2"
  BUILD="$3"
  check_stamp "$SDK" || fail "$SDK does not hold the patched ReXGlue runtime"
  cmake --build "$BUILD" --target crackdown_renderdoc_detect_tests
  require_release_build "$BUILD" crackdown_renderdoc_detect_tests
  stage_loader_test() {  # STAGE_DIR: the test and its fake RenderDoc, without a runtime
    rm -rf "$1"
    mkdir -p "$1/renderdoc"
    cp "$BUILD/crackdown_renderdoc_detect_tests" "$1/"
    cp "$BUILD/renderdoc/librenderdoc.so" "$1/renderdoc/"
  }
  stage="$BUILD/renderdoc_detect"
  stage_loader_test "$stage"
  stage_runtime "$SDK" "$stage"
  echo "== Patched runtime (must pass)"
  (cd "$stage" && ./crackdown_renderdoc_detect_tests)
  # The stock runtime must fail by loading the discoverable fake itself, which shows the test detects the bug.
  stock="$BUILD/renderdoc_detect_stock"
  stage_loader_test "$stock"
  stage_runtime "$SDK" "$stock"
  for lib in "${PATCHED_LIBS[@]}"; do
    case "$lib" in *rd.so | *rd.so.0) continue ;; esac
    stock_file "$SDK" "$lib" "$stock/$(basename "$lib")" ||
      fail "no stock $(basename "$lib") for the control run: keep $(basename "$(stock_zip "$SDK")") beside $SDK"
  done
  echo "== Stock runtime (must fail)"
  if output="$(cd "$stock" && ./crackdown_renderdoc_detect_tests 2>&1)"; then
    echo "$output"
    fail "the test passed against the stock runtime, so it does not detect the bug"
  fi
  echo "$output"
  grep -qxE 'FAIL: (absent|not loaded): CreateIfConnected returns nullptr' <<< "$output" ||
    fail "the stock runtime failed the test, but not by loading RenderDoc itself"
  exit 0
fi

if [ "${1:-}" = --stress ]; then
  [ -n "${2:-}" ] && [ -n "${3:-}" ] || fail "usage: $0 --stress SDK_DIR BUILD_DIR"
  check_stamp "$2" || fail "$2 does not hold the patched ReXGlue runtime"
  cmake --build "$3" --target crackdown_physical_heap_stress
  require_release_build "$3" crackdown_physical_heap_stress
  # Run beside the installed runtime, not the copy the build left in BUILD_DIR, which may be stale.
  stage="$3/physical_heap_stress"
  mkdir -p "$stage"
  cp "$3/crackdown_physical_heap_stress" "$stage/"
  stage_runtime "$2" "$stage"
  (cd "$stage" && ./crackdown_physical_heap_stress | grep -E '^(view|PASS|FAIL)')
  exit 0
fi

INSTALL_CONFIG=Release
positional=()
while [ $# -gt 0 ]; do
  case "$1" in
    --config) INSTALL_CONFIG="${2:?--config needs a configuration}"; shift ;;
    *) positional+=("$1") ;;
  esac
  shift
done
case "$INSTALL_CONFIG" in
  Release | RelWithDebInfo) ;;
  Debug) fail "the Debug libraries stay stock; nothing is built for Debug" ;;
  *) fail "unknown configuration '$INSTALL_CONFIG'" ;;
esac
SDK="${positional[0]:-}"
[ -n "$SDK" ] && [ -d "$SDK/lib/cmake/rexglue" ] ||
  fail "usage: $0 SDK_DIR [WORK_DIR] [--config Release|RelWithDebInfo] (SDK_DIR is the extracted linux-amd64 SDK)"
SRC="$(rexglue_sdk_workspace "$ROOT" "$BASELINE_FILE" "${positional[1]:-}")" || exit 1
mapfile -t INSTALL_LIBS < <(config_libs "$INSTALL_CONFIG")

for tool in git "$CC" "$CXX" cmake ninja sha256sum readelf; do
  command -v "$tool" >/dev/null || fail "$tool not found"
done
identity="$(sdk_identity_problems "$SDK")"
[ -z "$identity" ] || { echo "$identity" >&2; fail "$SDK is not the ReXGlue $SDK_VERSION SDK these patches build against"; }
[ -f "$GCC_INSTALL_DIR/crtbeginS.o" ] && [ -d "/usr/include/c++/$LIBSTDCXX_RELEASE" ] ||
  fail "$GCC_INSTALL_DIR is not a complete GCC $LIBSTDCXX_RELEASE install: install g++-$LIBSTDCXX_RELEASE and libstdc++-$LIBSTDCXX_RELEASE-dev (tools/setup-linux-build-env.sh)"

prepare_source

echo "==> Configuring the ReXGlue runtime"
# -ffile-prefix-map keeps the build folder out of the libraries' log strings; the RUNPATH is the stock libraries'
# instead of the build folder and the empty entries CMake would add.
FLAGS="$BUILD_FLAGS -ffile-prefix-map=$SRC=."
# glslang is pinned third-party code that calls FindPythonInterp, which CMP0148 removes (the Windows build avoids it with patch
# 0165); the hook gives that one call the old behaviour. Its CMake 2.8 minimum also draws one deprecation notice, the only
# message filtered out of the configure output.
# SDL3's newer Wayland protocol files use attributes an older wayland-scanner does not declare; the wrapper (used only when the
# host has the scanner, so SDL still drops Wayland on a host without it) hides that one report and nothing else.
GLSLANG_HOOK="$SRC/out/glslang-hook.cmake"
mkdir -p "$SRC/out"
rexglue_glslang_hook_file "$GLSLANG_HOOK"
EXTRA=(-DREXGLUE_BUILD_TESTS=OFF "-DREXGLUE_GCC_INSTALL_DIR=$GCC_INSTALL_DIR" "-DCMAKE_PROJECT_glslang_INCLUDE=$GLSLANG_HOOK")
if command -v wayland-scanner >/dev/null 2>&1; then
  WAYLAND_COMPAT="$SRC/out/wayland-scanner-compat"
  install -m 755 "$ROOT/tools/wayland-scanner-compat.sh" "$WAYLAND_COMPAT"
  EXTRA+=("-DWAYLAND_SCANNER=$WAYLAND_COMPAT")
fi
(
  cd "$SRC"
  rexglue_with_heartbeat "configuring the ReXGlue runtime" cmake --preset linux-amd64 "-DCMAKE_C_COMPILER=$CC" "-DCMAKE_CXX_COMPILER=$CXX" \
    "-DCMAKE_C_FLAGS=$FLAGS" "-DCMAKE_CXX_FLAGS=$FLAGS" -DCMAKE_SKIP_RPATH=ON \
    "-DCMAKE_SHARED_LINKER_FLAGS=-pthread -Wl,-rpath,'$LINK_RPATH'" -DCMAKE_EXE_LINKER_FLAGS=-pthread "${EXTRA[@]}" \
    2> >(rexglue_filter_glslang_notice >&2) >/dev/null
  echo "==> Building the ReXGlue runtime ($INSTALL_CONFIG)"
  rexglue_with_heartbeat "building the ReXGlue runtime ($INSTALL_CONFIG)" cmake --build out/build/linux-amd64 --config "$INSTALL_CONFIG" --target "${BUILD_TARGETS[@]}" --parallel
)
built_release="$(libstdcxx_release_of "$SRC/out/build/linux-amd64/rexglueConfig.cmake")"
[ "$built_release" = "$LIBSTDCXX_RELEASE" ] ||
  fail "the ReXGlue build used libstdc++ '${built_release}', not $LIBSTDCXX_RELEASE ($SRC/out/build/linux-amd64/rexglueConfig.cmake)"
for lib in "${INSTALL_LIBS[@]}"; do
  BUILT="$(built_lib "$lib")"
  [ -f "$BUILT" ] || fail "ReXGlue build output is missing $BUILT"
  if is_patched_lib "$lib"; then
    [ "$(sha "$BUILT")" != "$(official_sha "$lib")" ] || fail "$(basename "$lib") came out identical to the stock release; the patches were not built in"
  fi
  case "$lib" in *.a) continue ;; esac
  # The RelWithDebInfo debug info names the source folder; only the Release files are packaged.
  if [ "$(lib_config "$lib")" = Release ]; then
    for path in "$SRC" "$SDK" "$ROOT"; do
      ! grep -qaF "$path" "$BUILT" || fail "$(basename "$lib") embeds a local folder ($path)"
    done
  fi
  DYNAMIC="$(readelf -d "$BUILT" 2>/dev/null)"
  grep -qF "[$LINK_RPATH]" <<< "$DYNAMIC" || fail "$(basename "$lib") does not have the RUNPATH $LINK_RPATH"
  # Every library a ReXGlue library needs is one this script installs, or a system library.
  allowed=" $(rexglue_staged_names "$BASELINE_FILE" "$(lib_config "$lib")" | tr '\n' ' ') ${SYSTEM_NEEDED[*]} "
  while IFS= read -r needed; do
    case "$allowed" in
      *" $needed "*) ;;
      *) fail "$(basename "$lib") needs $needed, which is neither a ReXGlue runtime library nor an expected system library" ;;
    esac
  done < <(sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p' <<< "$DYNAMIC")
done

KEPT="$(kept_stamp_lines "$SDK" "$INSTALL_CONFIG")"
rm -f "$SDK/$STAMP_NAME"
# --remove-destination replaces the symbolic links the SDK archive holds instead of writing through them.
for lib in "${INSTALL_LIBS[@]}"; do cp --remove-destination "$(built_lib "$lib")" "$SDK/$lib"; done
while read -r alias main; do
  [ -z "$alias" ] || ln -sf "$main" "$alias"
done < <(sdl3_aliases "$SDK" "$INSTALL_CONFIG")
# The headers the patches change, so the project compiles against what the runtime was built with.
for leaf in $(header_leaves); do
  [ -f "$SRC/$leaf" ] || fail "the patched header is missing in the source tree: $leaf"
  mkdir -p "$(dirname "$SDK/$leaf")"
  cp "$SRC/$leaf" "$SDK/$leaf"
done
write_stamp "$SDK" "$INSTALL_CONFIG" "$KEPT"
check_stamp "$SDK" "$INSTALL_CONFIG" || fail "the installed libraries failed their own check"
echo "Patched ReXGlue runtime installed:"
cat "$SDK/$STAMP_NAME"

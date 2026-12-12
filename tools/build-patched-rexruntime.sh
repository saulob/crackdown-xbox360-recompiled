#!/usr/bin/env bash
# Builds the ReXGlue Linux runtime from the pinned source with this project's patches and installs it into an extracted
# linux-amd64 SDK folder: the modular libraries of v0.12.0 (Release and RelWithDebInfo), or librexruntime.so and
# librexgpu-xenos.so of the v0.10.0 rollback stack. Which stack and baseline apply is selected in one place,
# patches/rexglue-sdk-stack.env (tools/rexglue-stack.sh).
# tools/build.sh and tools/package-linux.sh run this themselves, and the CMake build checks the SDK with --check; see
# docs/build-workflow.md.
#
#   tools/build-patched-rexruntime.sh SDK_DIR [WORK_DIR]    build and install (network needed the first time)
#   tools/build-patched-rexruntime.sh --check SDK_DIR [--config CONFIG] [--staged DIR]   verify only
#   tools/build-patched-rexruntime.sh --reconcile-staged SDK_DIR CONFIG DIR [--root ROOT]   remove other configurations' libraries, restage
#   tools/build-patched-rexruntime.sh --list                print the patches applied here, in order, and the fingerprint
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
STACK="$(rexglue_stack_name "$ROOT")" || exit 1
PATCH_DIR="$ROOT/patches/$STACK"
BASELINE_FILE="$PATCH_DIR/baseline.env"
PATCH_PLATFORM=linux
STAMP_NAME=rexruntime-patch.txt
# How the patched files are built; part of the fingerprint, so changing them invalidates the installed files.
CC=clang-20
CXX=clang++-20
BUILD_FLAGS=-march=x86-64-v2
LINK_RPATH='$ORIGIN:$ORIGIN/../lib'
BUILD_CONFIGS=(RelWithDebInfo Release)
# The v0.10.0 runtime loads the GPU plugin through these.
PLUGIN_ENTRY_POINTS=(rex_gpu_abi_version rex_gpu_create)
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
  fail "patches/$STACK/baseline.env lacks the SDK pin"
sha() { sha256sum "$1" | cut -d' ' -f1; }
text_sha() { sha256sum | cut -d' ' -f1; }
join_by() { local IFS="$1"; shift; echo "$*"; }

# The managed libraries. LIBS are the paths in the SDK folder for Release and RelWithDebInfo; PATCHED_LIBS are those a
# patched install must not share with the stock release; BUILD_TARGETS are the CMake targets that produce them.
MODULAR=0
rexglue_runtime_modular "$BASELINE_FILE" && MODULAR=1
LIBS=()
PATCHED_LIBS=()
BUILD_TARGETS=()
if [ "$MODULAR" = 1 ]; then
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
else
  LIBS=(lib/librexruntime.so lib/librexruntimerd.so lib/librexgpu-xenos.so lib/librexgpu-xenosrd.so)
  PATCHED_LIBS=("${LIBS[@]}")
  BUILD_TARGETS=(rexruntime rexgpu-xenos)
fi
[ "${#LIBS[@]}" -gt 0 ] || fail "patches/$STACK/baseline.env lists no Linux libraries"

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
      fail "patches/$STACK/$name is not named NNNN-name[.windows|.linux].patch"
    number="${BASH_REMATCH[1]}"
    [ -z "${numbers[$number]:-}" ] ||
      fail "patches/$STACK/$name and ${numbers[$number]} share the number $number"
    numbers[$number]="$name"
    case "$name" in
      *.windows.patch) ;;
      *) names+=("$name") ;;
    esac
  done
  shopt -u nullglob
  [ "${#names[@]}" -gt 0 ] || fail "no patches in patches/$STACK"
  mapfile -t PATCHES < <(printf '%s\n' "${names[@]}" | LC_ALL=C sort)
}
collect_patches

compiler() { "$CXX" --version | sed -n 1p; }
patch_names() { join_by , "${PATCHES[@]}"; }
patch_set_sha() {  # every patch's name and hash, in order
  local name
  for name in "${PATCHES[@]}"; do echo "$name $(sha "$PATCH_DIR/$name")"; done | text_sha
}
header_leaves() {  # the SDK headers the patches add or change (modular stacks only)
  local name
  [ "$MODULAR" = 1 ] || return 0
  for name in "${PATCHES[@]}"; do sed -n 's|^diff --git a/\(include/rex/[^ ]*\) b/.*|\1|p' "$PATCH_DIR/$name"; done | LC_ALL=C sort -u
}
stock_pattern() { if [ "$MODULAR" = 1 ]; then echo '^SHA256_lib/lib'; else echo '^SHA256_lib/librex'; fi; }
inputs_sha() {  # everything the installed files are built from
  {
    echo "sdk_version=$SDK_VERSION"
    echo "sdk_tag=$SDK_TAG"
    echo "sdk_commit=$SDK_COMMIT"
    echo "platform=$PATCH_PLATFORM"
    echo "compiler=$(compiler)"
    echo "build_flags=$BUILD_FLAGS"
    echo "link_rpath=$LINK_RPATH"
    echo "stock_files=$(grep -E "$(stock_pattern)" "$BASELINE_FILE" | tr -d '\r' | LC_ALL=C sort | text_sha)"
    echo "build_targets=$(join_by , "${BUILD_TARGETS[@]}")"
    echo "build_configs=$(join_by , "${BUILD_CONFIGS[@]}")"
    if [ "$MODULAR" = 1 ]; then
      echo "layout=modular"
      echo "layout_files=$(join_by , "${LIBS[@]}")"
      echo "layout_patched=$(join_by , "${PATCHED_LIBS[@]}")"
      echo "layout_headers=$(header_leaves | tr '\n' ',')"
    fi
    local name
    for name in "${PATCHES[@]}"; do echo "patch $name $(sha "$PATCH_DIR/$name")"; done
  } | text_sha
}
official_sha() {  # lib: the SHA-256 of the stock release file, lower case
  local hash
  hash="$(baseline "SHA256_$1" | tr 'A-F' 'a-f')"
  [ -n "$hash" ] || fail "patches/$STACK/baseline.env has no stock hash for $1"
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
    echo "  wrong ReXGlue baseline: $sdk holds ReXGlue $versions; patches/$STACK selects $SDK_VERSION"
  fi
}

# The imported SDL3::SDL3-shared target links the versioned file, and the stock archive holds that name and libSDL3.so as
# copies of libSDL3.so.0, not links. They stay stock unless they follow the rebuilt libSDL3.so.0, and a stock one needs a
# newer glibc than the one the runtime is built on.
sdl3_aliases() {  # SDK_DIR: "ALIAS_PATH MAIN_LEAF" for every other name the SDK's SDL3 files carry
  local sdk="$1" suffix path
  [ "$MODULAR" = 1 ] || return 0
  for suffix in "" rd; do
    [ -f "$sdk/lib/libSDL3$suffix.so.0" ] || continue
    for path in "$sdk/lib/libSDL3$suffix.so" "$sdk"/lib/libSDL3$suffix.so.[0-9]*.[0-9]*.[0-9]*; do
      { [ -e "$path" ] || [ -L "$path" ]; } && echo "$path libSDL3$suffix.so.0"
    done
  done
  return 0
}

check_stamp() {  # SDK_DIR
  local sdk="$1" stamp="$1/$STAMP_NAME" problems=0 lib actual line identity listed leaf
  command -v "$CXX" >/dev/null || { echo "  $CXX not found" >&2; return 1; }
  if [ "$MODULAR" = 1 ]; then
    identity="$(sdk_identity_problems "$sdk")"
    if [ -n "$identity" ]; then echo "$identity" >&2; return 1; fi
  fi
  if [ ! -f "$stamp" ]; then
    if [ "$MODULAR" = 1 ]; then
      echo "  ReXGlue $SDK_VERSION patched runtime is not built yet: $STAMP_NAME is missing in $sdk (run tools/build-patched-rexruntime.sh $sdk)" >&2
    else
      echo "  $STAMP_NAME is missing" >&2
    fi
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
  for lib in "${LIBS[@]}"; do
    grep -q "^[0-9a-f]\{64\}  $lib\$" "$stamp" || { echo "  $lib is not in $STAMP_NAME" >&2; problems=1; continue; }
    [ -f "$sdk/$lib" ] || { echo "  missing: $lib" >&2; problems=1; continue; }
    actual="$(sha "$sdk/$lib")"
    grep -qx "$actual  $lib" "$stamp" || { echo "  $lib does not match the patched build" >&2; problems=1; }
    if is_patched_lib "$lib" && [ "$actual" = "$(official_sha "$lib")" ]; then
      echo "  $lib is the stock ReXGlue release file" >&2; problems=1
    fi
  done
  if [ "$MODULAR" = 1 ]; then
    while read -r alias main; do
      [ -n "$alias" ] || continue
      [ "$(sha "$alias")" = "$(sha "$sdk/lib/$main")" ] ||
        { echo "  ${alias#"$sdk"/} is not the rebuilt $main (run tools/build-patched-rexruntime.sh $sdk)" >&2; problems=1; }
    done < <(sdl3_aliases "$sdk")
    for leaf in $(header_leaves); do
      grep -q "^[0-9a-f]\{64\}  $leaf\$" "$stamp" || { echo "  header $leaf is not in $STAMP_NAME" >&2; problems=1; continue; }
      [ -f "$sdk/$leaf" ] || { echo "  missing header: $leaf" >&2; problems=1; continue; }
      grep -qx "$(sha "$sdk/$leaf")  $leaf" "$stamp" || { echo "  header $leaf does not match the patched build" >&2; problems=1; }
    done
    listed="$(sed -n 's/^[0-9a-f]\{64\}  //p' "$stamp" | LC_ALL=C sort)"
    for leaf in $listed; do
      case " ${LIBS[*]} $(header_leaves | tr '\n' ' ')" in
        *" $leaf "*) ;;
        *) echo "  $STAMP_NAME lists $leaf, which is not part of this runtime" >&2; problems=1 ;;
      esac
    done
  fi
  return "$problems"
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

reconcile_staged() {  # SDK_DIR CONFIG DIR ROOT: DIR keeps the program and its settings; only the runtime libraries change
  local sdk="$1" config="$2" dir="$3" root="$4" real realroot realsdk rel expected other name
  [ -n "$dir" ] || fail "refusing to reconcile the staging folder: the path is empty"
  case "$dir" in /*) ;; *) fail "refusing to reconcile the staging folder: the path is not absolute: $dir" ;; esac
  real="$(realpath -e -- "$dir" 2>/dev/null)" || fail "refusing to reconcile a missing folder: $dir"
  [ "$real" = "$(realpath -sm -- "$dir")" ] || fail "refusing to reconcile a folder behind a link: $dir"
  realroot="$(realpath -e -- "$root" 2>/dev/null)" || fail "refusing to reconcile: the repository root is missing: $root"
  [ "$realroot" != / ] || fail "refusing to reconcile: the repository root is /"
  case "$real/" in "$realroot"/?*) ;; *) fail "refusing to reconcile the staging folder outside the repository: $real" ;; esac
  rel="${real#"$realroot"/}"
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
runtime_marker() { if [ "$MODULAR" = 1 ]; then echo '[librexbase.so]'; else echo '[librexruntime.so]'; fi; }
require_release_build() {  # BUILD_DIR TEST: the test must load the Release runtime the stamp records
  readelf -d "$1/$2" | grep -qF "$(runtime_marker)" || fail "$1 is not a Release project build"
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
  if [ "$CONFIG" != Debug ]; then check_stamp "$SDK" || problems=1; fi
  if [ -n "$STAGED" ]; then check_staged "$SDK" "$CONFIG" "$STAGED" || problems=1; fi
  [ "$problems" = 0 ] ||
    fail "$SDK or the build folder does not hold this branch's ReXGlue runtime ($CONFIG); run tools/build.sh, or tools/build-patched-rexruntime.sh $SDK"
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

SDK="${1:-}"
[ -n "$SDK" ] && [ -d "$SDK/lib/cmake/rexglue" ] ||
  fail "usage: $0 SDK_DIR [WORK_DIR] (SDK_DIR is the extracted linux-amd64 SDK)"
SRC="$(rexglue_sdk_workspace "$ROOT" "$BASELINE_FILE" "${2:-}")" || exit 1

for tool in git "$CC" "$CXX" cmake ninja sha256sum readelf nm; do
  command -v "$tool" >/dev/null || fail "$tool not found"
done
if [ "$MODULAR" = 1 ]; then
  identity="$(sdk_identity_problems "$SDK")"
  [ -z "$identity" ] || { echo "$identity" >&2; fail "$SDK is not the ReXGlue $SDK_VERSION SDK this stack builds against"; }
fi

if [ -e "$SRC" ] && [ ! -d "$SRC/.git" ] && [ -n "$(ls -A "$SRC" 2>/dev/null)" ]; then
  fail "$SRC is not empty and is not a git checkout; nothing was changed. Remove the WORK_DIR or CRACKDOWN_SDK_SOURCE override"
fi
if [ ! -d "$SRC/.git" ]; then
  echo "== Fetching ReXGlue $SDK_TAG from $SDK_REPO (network) into $SRC"
  mkdir -p "$(dirname "$SRC")"
  git clone --branch "$SDK_TAG" --depth 1 --recurse-submodules --shallow-submodules --jobs 8 "$SDK_REPO" "$SRC"
fi
COMMIT="$(git -C "$SRC" rev-parse HEAD)"
[ "$COMMIT" = "$SDK_COMMIT" ] ||
  fail "$SRC is at $COMMIT; expected $SDK_TAG $SDK_COMMIT. Nothing was changed. Remove the WORK_DIR or CRACKDOWN_SDK_SOURCE override so the build uses its own workspace under out/"

echo "== Patch ($(patch_names))"
# Another branch may have left other patches in the tree, in any tracked file.
git -C "$SRC" checkout -- .
# Patches reach into submodule files (SDL3, glslang), which the checkout above does not reset.
git -C "$SRC" submodule foreach --quiet --recursive 'git checkout -- .'
git -C "$SRC" clean -fdq -- src include tests cmake
for name in "${PATCHES[@]}"; do
  git -C "$SRC" apply --check "$PATCH_DIR/$name" || fail "$name no longer applies to ReXGlue $SDK_TAG"
  git -C "$SRC" apply "$PATCH_DIR/$name"
done

echo "== Build ${BUILD_TARGETS[*]} (${BUILD_CONFIGS[*]})"
# -ffile-prefix-map keeps the build folder out of the libraries' log strings; the RUNPATH is the stock libraries'
# instead of the build folder and the empty entries CMake would add.
FLAGS="$BUILD_FLAGS -ffile-prefix-map=$SRC=."
EXTRA=()
[ "$MODULAR" != 1 ] || EXTRA+=(-DREXGLUE_BUILD_TESTS=OFF)
(
  cd "$SRC"
  cmake --preset linux-amd64 "-DCMAKE_C_COMPILER=$CC" "-DCMAKE_CXX_COMPILER=$CXX" \
    "-DCMAKE_C_FLAGS=$FLAGS" "-DCMAKE_CXX_FLAGS=$FLAGS" -DCMAKE_SKIP_RPATH=ON \
    "-DCMAKE_SHARED_LINKER_FLAGS=-pthread -Wl,-rpath,'$LINK_RPATH'" -DCMAKE_EXE_LINKER_FLAGS=-pthread "${EXTRA[@]}" >/dev/null
  for config in "${BUILD_CONFIGS[@]}"; do
    cmake --build out/build/linux-amd64 --config "$config" --target "${BUILD_TARGETS[@]}" --parallel
  done
)
for lib in "${LIBS[@]}"; do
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
  if [ "$MODULAR" = 1 ]; then
    # Every library a ReXGlue library needs is one this script installs, or a system library.
    allowed=" $(rexglue_staged_names "$BASELINE_FILE" "$(lib_config "$lib")" | tr '\n' ' ') ${SYSTEM_NEEDED[*]} "
    while IFS= read -r needed; do
      case "$allowed" in
        *" $needed "*) ;;
        *) fail "$(basename "$lib") needs $needed, which is neither a ReXGlue runtime library nor an expected system library" ;;
      esac
    done < <(sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p' <<< "$DYNAMIC")
    continue
  fi
  case "$lib" in
    lib/librexgpu-xenos*)
      grep -qE '\(NEEDED\).*\[librexruntime(rd)?\.so\]' <<< "$DYNAMIC" || fail "$(basename "$lib") does not link the ReXGlue runtime"
      EXPORTS="$(nm -D --defined-only "$BUILT" | awk '{print $3}')"
      for symbol in "${PLUGIN_ENTRY_POINTS[@]}"; do
        grep -qx "$symbol" <<< "$EXPORTS" || fail "$(basename "$lib") does not export $symbol"
      done
      ;;
  esac
done

rm -f "$SDK/$STAMP_NAME"
# --remove-destination replaces the symbolic links the SDK archive holds instead of writing through them.
for lib in "${LIBS[@]}"; do cp --remove-destination "$(built_lib "$lib")" "$SDK/$lib"; done
while read -r alias main; do
  [ -z "$alias" ] || ln -sf "$main" "$alias"
done < <(sdl3_aliases "$SDK")
# The headers the patches change, so the project compiles against what the runtime was built with.
for leaf in $(header_leaves); do
  [ -f "$SRC/$leaf" ] || fail "the patched header is missing in the source tree: $leaf"
  mkdir -p "$(dirname "$SDK/$leaf")"
  cp "$SRC/$leaf" "$SDK/$leaf"
done
{
  echo "sdk_version=$SDK_VERSION"
  echo "sdk_commit=$SDK_COMMIT"
  echo "inputs_sha256=$(inputs_sha)"
  echo "compiler=$(compiler)"
  echo "patch_sha256=$(patch_set_sha)"
  echo "patches=$(patch_names)"
  [ "$MODULAR" != 1 ] || echo "layout=modular"
  for lib in "${LIBS[@]}"; do echo "$(sha "$SDK/$lib")  $lib"; done
  for leaf in $(header_leaves); do echo "$(sha "$SDK/$leaf")  $leaf"; done
} > "$SDK/$STAMP_NAME"
check_stamp "$SDK" || fail "the installed libraries failed their own check"
echo "Patched ReXGlue runtime installed:"
cat "$SDK/$STAMP_NAME"

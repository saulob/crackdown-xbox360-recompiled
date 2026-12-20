#!/usr/bin/env bash
# Sourced by the Linux tools. patches/rexglue-sdk holds the ReXGlue patch series and its baseline.env, the one source of
# the SDK version, commit and library layout; the Windows tools read the same folder (tools/rexruntime-patch.ps1).

# rexglue_patch_dir ROOT: the patch folder; fails when its baseline.env is missing.
rexglue_patch_dir() {
  if [ ! -f "$1/patches/rexglue-sdk/baseline.env" ]; then
    echo "ERROR: patches/rexglue-sdk/baseline.env does not exist" >&2
    return 1
  fi
  echo "$1/patches/rexglue-sdk"
}

# rexglue_baseline BASELINE_FILE KEY: baseline.env holds KEY=VALUE lines whose keys may contain slashes, so it is read,
# not sourced.
rexglue_baseline() { sed -n "s|^$2=||p" "$1" | tr -d '\r'; }

# rexglue_staged_names BASELINE_FILE CONFIG: the shared libraries that sit next to the program for a configuration
# (Debug, RelWithDebInfo or Release), as the SDK stages them: SDL3 under its soname, TracyClient left out of Release.
rexglue_staged_names() {
  local baseline="$1" config="$2" suffix module omits
  case "$config" in
    Debug) suffix=d ;;
    RelWithDebInfo) suffix=rd ;;
    Release) suffix= ;;
    *) echo "ERROR: unknown configuration '$config'" >&2; return 1 ;;
  esac
  omits=",$(rexglue_baseline "$baseline" SDK_RELEASE_OMITS),"
  [ "$config" = Release ] || omits=,
  for module in $(rexglue_baseline "$baseline" SDK_LINUX_MODULES | tr ',' ' '); do
    case "$omits" in *",$module,"*) continue ;; esac
    if [ "$module" = SDL3 ]; then echo "libSDL3$suffix.so.0"; else echo "lib$module$suffix.so"; fi
  done
}

# rexglue_sdk_workspace_name BASELINE_FILE: the folder name of the source of the baseline, the same name the Windows tools
# derive in tools/sdk-workspace.ps1. Windows and Linux patch the same source with different series, so they never share a
# folder: the Windows tools use out/<name>, Linux uses <name> in the project cache of the build runner or out/<name>-linux.
rexglue_sdk_workspace_name() {
  local version commit
  version="$(rexglue_baseline "$1" SDK_VERSION)"
  commit="$(rexglue_baseline "$1" SDK_COMMIT)"
  [ -n "$version" ] && [ "${#commit}" -ge 12 ] || { echo "ERROR: $1 lacks SDK_VERSION or SDK_COMMIT" >&2; return 1; }
  echo "rexglue-sdk-$version-${commit:0:12}"
}

# rexglue_sdk_workspace ROOT BASELINE_FILE [EXPLICIT]: where the source of the baseline lives. An explicit folder wins,
# then CRACKDOWN_SDK_SOURCE, then rexglue-sdk-<version>-<commit> in the project cache of the shared build runner
# (UB_PROJECT_CACHE, on the Linux filesystem: a checkout on a Windows drive mounted in WSL is two to three orders of
# magnitude slower per small file), else ROOT/out/<name>-linux (a numbered sibling when that holds something else), never the
# folder the Windows tools patch with their own series. Nothing is modified or deleted here.
rexglue_sdk_workspace() {
  local root="$1" baseline="$2" explicit="${3:-}" path commit
  commit="$(rexglue_baseline "$baseline" SDK_COMMIT)"
  if [ -n "$explicit" ]; then path="$explicit"
  elif [ -n "${CRACKDOWN_SDK_SOURCE:-}" ]; then path="$CRACKDOWN_SDK_SOURCE"
  else
    path="$(rexglue_sdk_workspace_name "$baseline")" || return 1
    if [ -n "${UB_PROJECT_CACHE:-}" ]; then path="$UB_PROJECT_CACHE/$path"; else path="$root/out/$path-linux"; fi
    local base="$path" n=1
    while [ "$n" -le 99 ]; do
      [ "$n" -eq 1 ] && path="$base" || path="$base-$n"
      if [ ! -e "$path" ]; then break; fi
      if [ -d "$path/.git" ] && [ "$(git -C "$path" rev-parse HEAD 2>/dev/null)" = "$commit" ]; then break; fi
      if [ -d "$path" ] && [ ! -d "$path/.git" ] && [ -z "$(ls -A "$path" 2>/dev/null)" ]; then break; fi
      n=$((n + 1))
    done
    [ "$n" -le 99 ] || { echo "ERROR: no usable SDK workspace next to $base" >&2; return 1; }
  fi
  case "$path" in
    ''|.|..|/|*/.git|*/.git/*|*/.claude|*/.claude/*|*/../*|*/..)
      echo "ERROR: SDK workspace '$path' is not allowed" >&2; return 1 ;;
  esac
  local absolute_root; absolute_root="$(cd "$root" && pwd -P)"
  local parent; parent="$(cd "$(dirname "$path")" 2>/dev/null && pwd -P || true)"
  if [ -n "$parent" ]; then
    local full="$parent/$(basename "$path")"
    if [ "$full" = "$absolute_root" ] || [ "${absolute_root#"$full"/}" != "$absolute_root" ]; then
      echo "ERROR: SDK workspace '$path' is the repository or one of its ancestors" >&2; return 1
    fi
  fi
  echo "$path"
}

# rexglue_build_tree ROOT NAME: the folder of a build tree. The work folder of the shared build runner (UB_WORK) when there is
# one, so objects are written to the Linux filesystem; otherwise ROOT/out/NAME.
rexglue_build_tree() {
  if [ -n "${UB_WORK:-}" ]; then echo "$UB_WORK/$2"; else echo "$1/out/$2"; fi
}

# rexglue_sdk_state SDK_DIR: prints the ReXGlue version an extracted SDK folder states and succeeds only when the folder is
# complete and its package, config and header versions agree. An unreadable or mixed folder prints what it can and fails.
rexglue_sdk_state() {
  local sdk="$1" package config header
  package="$(sed -n 's/^set(PACKAGE_VERSION "\(.*\)")\r\{0,1\}$/\1/p' "$sdk/lib/cmake/rexglue/rexglueConfigVersion.cmake" 2>/dev/null | head -n 1)"
  config="$(sed -n 's/^set(REXGLUE_VERSION_STRING "\(.*\)")\r\{0,1\}$/\1/p' "$sdk/lib/cmake/rexglue/rexglueConfig.cmake" 2>/dev/null | head -n 1)"
  header="$(sed -n 's/^#define REXGLUE_VERSION_STRING "\(.*\)"\r\{0,1\}$/\1/p' "$sdk/include/rex/version.h" 2>/dev/null | head -n 1)"
  printf '%s' "${package:-$config}"
  [ -n "$package" ] && [ "$package" = "$config" ] && [ "$package" = "$header" ]
}

# rexglue_with_heartbeat LABEL COMMAND...: in a compact run a line every few seconds shows that a command which prints
# nothing (a link, a download, an extraction) is still working.
rexglue_with_heartbeat() {
  local label="$1" beat rc=0
  shift
  if [ -z "${CRACKDOWN_VALIDATION_CHILD:-}" ]; then "$@"; return; fi
  ( while sleep "${CRACKDOWN_HEARTBEAT_SECONDS:-15}"; do echo "@@crackdown-heartbeat|$label"; done ) &
  beat=$!
  "$@" || rc=$?
  kill "$beat" 2>/dev/null || true
  wait "$beat" 2>/dev/null || true
  return "$rc"
}

# rexglue_node_version_ok VERSION: succeeds for a Node.js 22.13 or newer, the engine of server/crackdown.
rexglue_node_version_ok() {
  [[ $1 =~ ^v([0-9]+)\.([0-9]+) ]] || return 1
  ((BASH_REMATCH[1] > 22 || (BASH_REMATCH[1] == 22 && BASH_REMATCH[2] >= 13)))
}

# rexglue_tool_dir_trusted DIR: an absolute folder with no link in its path, owned by root, the current user or no account, that
# no one else can write to, holding an executable node that no one else can write to either.
rexglue_tool_dir_trusted() {
  local dir="$1" owner mode path
  case "$dir" in /*) ;; *) return 1 ;; esac
  [ "$(realpath -e -- "$dir" 2>/dev/null)" = "$(realpath -sm -- "$dir")" ] || return 1
  [ -x "$dir/node" ] && [ ! -L "$dir/node" ] || return 1
  for path in "$dir" "$dir/node"; do
    read -r owner mode < <(stat -c '%u %a' -- "$path" 2>/dev/null) || return 1
    # The files of a Node.js release keep the numeric owner of the tarball; an owner no account has cannot change them.
    [ "$owner" = 0 ] || [ "$owner" = "$(id -u)" ] || ! getent passwd "$owner" >/dev/null 2>&1 || return 1
    (((8#$mode & 8#022) == 0)) || return 1
  done
}

# rexglue_node_dir: where a Node.js the Worker integration test may use is. Prints - when the one on PATH is new enough, else
# the folder of the first trusted one: CRACKDOWN_NODE_DIR, then /opt/stonekeep-test/node/bin, the one UbuntuBuild keeps for
# another project (read only; nothing is installed or changed). Fails, printing nothing, when there is none.
rexglue_node_dir() {
  local candidate version
  if command -v node >/dev/null 2>&1 && rexglue_node_version_ok "$(node --version 2>/dev/null)"; then echo -; return 0; fi
  for candidate in "${CRACKDOWN_NODE_DIR:-}" ${REXGLUE_NODE_SHARED_DIRS-/opt/stonekeep-test/node/bin}; do
    [ -n "$candidate" ] && rexglue_tool_dir_trusted "$candidate" || continue
    version="$("$candidate/node" --version 2>/dev/null)" || continue
    rexglue_node_version_ok "$version" && { echo "$candidate"; return 0; }
  done
  return 1
}

# glslang calls find_host_package(PythonInterp ...), which CMP0148 removes, and its cmake_minimum_required right after project()
# resets every policy, so a policy set when project() returns is lost. glslang defines the macro only when none exists: this
# one (loaded by CMAKE_PROJECT_glslang_INCLUDE) runs that one call with the old behaviour and changes nothing else.
rexglue_glslang_hook_file() {
  printf '%s\n' 'macro(find_host_package)' '  cmake_policy(PUSH)' '  cmake_policy(SET CMP0148 OLD)' \
    '  find_package(${ARGN})' '  cmake_policy(POP)' 'endmacro()' >"$1"
}

# glslang's CMake 2.8 minimum draws one deprecation notice of two paragraphs; it is the only message this drops from the configure
# output of the SDK. Every other warning passes through unchanged.
rexglue_filter_glslang_notice() {
  awk 'BEGIN { RS = ""; ORS = "\n\n" }
       skip && /^ +Update the VERSION argument <min> value/ { skip = 0; next }
       { skip = 0 }
       /^CMake Deprecation Warning at thirdparty\/glslang\/CMakeLists\.txt:[0-9]+ \(cmake_minimum_required\)/ { skip = 1; next }
       { print }'
}

# rexglue_download URL FILE SHA256: downloads FILE unless a copy with that hash is already there (UB_DL_CACHE is a shared
# cache of verified files).
rexglue_download() {
  local url="$1" file="$2" sha="$3"
  if [ ! -f "$file" ] || ! echo "$sha  $file" | sha256sum -c --status -; then
    rm -f -- "$file"
    mkdir -p "$(dirname "$file")"
    if [[ -n ${UB_DL_CACHE:-} && -f ${UB_DL_CACHE:-}/$sha ]] && echo "$sha  $UB_DL_CACHE/$sha" | sha256sum -c --status -; then cp -p "$UB_DL_CACHE/$sha" "$file"
    elif command -v wget >/dev/null; then wget -q -O "$file" "$url"
    else curl -fsSL -o "$file" "$url"; fi
  fi
  echo "$sha  $file" | sha256sum -c --status - || { echo "ERROR: $file does not match its pinned SHA-256" >&2; return 1; }
  if [[ -n ${UB_DL_CACHE:-} && ! -f ${UB_DL_CACHE:-}/$sha ]]; then
    { mkdir -p "$UB_DL_CACHE" && cp -p "$file" "$UB_DL_CACHE/$sha.part.$$" && mv -f "$UB_DL_CACHE/$sha.part.$$" "$UB_DL_CACHE/$sha"; } || true
  fi
}

# rexglue_prepare_linux_sdk BASE BASELINE_FILE: makes BASE/tools/rexglue/linux-amd64 the pinned release. The official archive
# is fetched (or taken from the cache) and extracted into a scratch folder first, and moved into place only after its own
# files agree on the version; another or an incomplete SDK already there is then renamed to linux-amd64-<version>, never
# deleted, so a rollback can use it and an interrupted run leaves nothing half-installed.
rexglue_prepare_linux_sdk() {
  local base="$1" baseline="$2" want sha dir sdk found label aside n zip scratch complete
  want="$(rexglue_baseline "$baseline" SDK_VERSION)"
  sha="$(rexglue_baseline "$baseline" SDK_LINUX_ZIP_SHA256 | tr 'A-F' 'a-f')"
  [ -n "$want" ] && [ -n "$sha" ] || { echo "ERROR: baseline.env lacks the Linux SDK pin" >&2; return 1; }
  case "$base" in ''|/|.|..) echo "ERROR: '$base' is not a usable build folder" >&2; return 1 ;; esac
  dir="$base/tools/rexglue"
  sdk="$dir/linux-amd64"
  mkdir -p "$dir"
  complete=0
  found=""
  if [ -e "$sdk" ] || [ -L "$sdk" ]; then
    if found="$(rexglue_sdk_state "$sdk")"; then complete=1; fi
    if [ "$complete" = 1 ] && [ "$found" = "$want" ]; then return 0; fi
  fi
  zip="$dir/rexglue-sdk-$want-linux-amd64.zip"
  echo "==> Installing ReXGlue SDK $want (linux-amd64)"
  rexglue_with_heartbeat "downloading the SDK archive" rexglue_download "https://github.com/rexglue/rexglue-sdk/releases/download/v$want/rexglue-sdk-$want-linux-amd64.zip" "$zip" "$sha" || return 1
  for scratch in "$dir"/.extract-*; do [ ! -d "$scratch" ] || rm -rf -- "$scratch"; done
  scratch="$dir/.extract-$$"
  mkdir "$scratch" || return 1
  if command -v unzip >/dev/null; then rexglue_with_heartbeat "extracting the SDK archive" unzip -q -o "$zip" -d "$scratch"
  else rexglue_with_heartbeat "extracting the SDK archive" python3 -I -c 'import sys, zipfile; zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])' "$zip" "$scratch"; fi
  local fresh
  if [ ! -d "$scratch/linux-amd64" ] || ! fresh="$(rexglue_sdk_state "$scratch/linux-amd64")" || [ "$fresh" != "$want" ]; then
    rm -rf -- "$scratch"
    echo "ERROR: $zip is not a complete ReXGlue $want linux-amd64 SDK" >&2
    return 1
  fi
  if [ -e "$sdk" ] || [ -L "$sdk" ]; then
    label="${found:-unknown}"
    [ "$complete" = 1 ] || label="$label-incomplete"
    label="${label//[^A-Za-z0-9._-]/_}"
    aside="$dir/linux-amd64-$label"
    n=2
    while [ -e "$aside" ] || [ -L "$aside" ]; do aside="$dir/linux-amd64-$label-$n"; n=$((n + 1)); done
    echo "tools/rexglue holds ReXGlue ${found:-unknown}$([ "$complete" = 1 ] || echo ' (incomplete)'); keeping it as $(basename "$aside")" >&2
    mv -- "$sdk" "$aside" || { rm -rf -- "$scratch"; echo "ERROR: could not move $sdk aside" >&2; return 1; }
  fi
  mv -- "$scratch/linux-amd64" "$sdk" && rmdir -- "$scratch"
}

# rexglue_filter ARGS...: the regular expression a test filter stands for. Several arguments or comma lists are
# alternatives, so a shell, PowerShell or wsl.exe never sees a pipe: "a b", "a,b" and "a|b" mean the same.
rexglue_filter() {
  local joined="$*"
  local -a words
  case "$joined" in *'{'*) printf '%s' "$joined"; return 0 ;; esac
  read -ra words <<<"${joined//,/ }"
  local IFS='|'
  printf '%s' "${words[*]-}"
}

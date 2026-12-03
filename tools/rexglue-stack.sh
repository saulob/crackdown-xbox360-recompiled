#!/usr/bin/env bash
# Sourced by the Linux tools. patches/rexglue-sdk-stack.env names the active ReXGlue patch stack; the stack's folder and
# its baseline.env are always selected together, here. The Windows tools read the same file (tools/build-common.ps1).

# rexglue_stack_name ROOT: the active stack's folder name under patches/.
rexglue_stack_name() {
  local selector="$1/patches/rexglue-sdk-stack.env" name
  if [ ! -f "$selector" ]; then echo rexglue-sdk; return 0; fi
  name="$(sed -n 's/^ACTIVE_SDK_STACK=//p' "$selector" | tr -d '\r')"
  if ! [[ "$name" =~ ^rexglue-sdk(-v[0-9]+(\.[0-9]+)*)?$ ]]; then
    echo "ERROR: patches/rexglue-sdk-stack.env must set ACTIVE_SDK_STACK to rexglue-sdk or rexglue-sdk-vX.Y" >&2
    return 1
  fi
  if [ ! -f "$1/patches/$name/baseline.env" ]; then
    echo "ERROR: patches/$name/baseline.env (selected by patches/rexglue-sdk-stack.env) does not exist" >&2
    return 1
  fi
  echo "$name"
}

# rexglue_baseline BASELINE_FILE KEY: baseline.env holds KEY=VALUE lines whose keys may contain slashes, so it is read,
# not sourced.
rexglue_baseline() { sed -n "s|^$2=||p" "$1" | tr -d '\r'; }

# rexglue_runtime_modular BASELINE_FILE: succeeds when the stack declares the modular runtime (v0.12.0 and later).
rexglue_runtime_modular() { [ "$(rexglue_baseline "$1" SDK_RUNTIME_LAYOUT)" = modular ]; }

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
  if ! rexglue_runtime_modular "$baseline"; then
    echo "librexruntime$suffix.so"
    echo "librexgpu-xenos$suffix.so"
    return 0
  fi
  omits=",$(rexglue_baseline "$baseline" SDK_RELEASE_OMITS),"
  [ "$config" = Release ] || omits=,
  for module in $(rexglue_baseline "$baseline" SDK_LINUX_MODULES | tr ',' ' '); do
    case "$omits" in *",$module,"*) continue ;; esac
    if [ "$module" = SDL3 ]; then echo "libSDL3$suffix.so.0"; else echo "lib$module$suffix.so"; fi
  done
}

# rexglue_sdk_workspace_name BASELINE_FILE: the folder name of the source of the baseline, the same name the Windows tools
# derive in tools/sdk-workspace.ps1.
rexglue_sdk_workspace_name() {
  local version commit
  version="$(rexglue_baseline "$1" SDK_VERSION)"
  commit="$(rexglue_baseline "$1" SDK_COMMIT)"
  [ -n "$version" ] && [ "${#commit}" -ge 12 ] || { echo "ERROR: $1 lacks SDK_VERSION or SDK_COMMIT" >&2; return 1; }
  echo "rexglue-sdk-$version-${commit:0:12}"
}

# rexglue_sdk_workspace ROOT BASELINE_FILE [EXPLICIT]: where the source of the baseline lives. An explicit folder wins,
# then CRACKDOWN_SDK_SOURCE, then ROOT/out/rexglue-sdk-<version>-<commit> (a numbered sibling when that holds something else); the legacy ROOT/out/rexglue-sdk-src is used
# only when it is already at the pinned commit. Nothing is modified or deleted here.
rexglue_sdk_workspace() {
  local root="$1" baseline="$2" explicit="${3:-}" path commit legacy
  commit="$(rexglue_baseline "$baseline" SDK_COMMIT)"
  if [ -n "$explicit" ]; then path="$explicit"
  elif [ -n "${CRACKDOWN_SDK_SOURCE:-}" ]; then path="$CRACKDOWN_SDK_SOURCE"
  else
    path="$root/out/$(rexglue_sdk_workspace_name "$baseline")" || return 1
    legacy="$root/out/rexglue-sdk-src"
    if [ ! -e "$path" ] && [ -d "$legacy/.git" ] && [ "$(git -C "$legacy" rev-parse HEAD 2>/dev/null)" = "$commit" ]; then
      path="$legacy"
    else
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

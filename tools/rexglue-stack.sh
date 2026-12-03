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

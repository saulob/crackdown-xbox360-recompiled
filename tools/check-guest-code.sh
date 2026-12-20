#!/usr/bin/env bash
# Checks that generated/default was written by tools/codegen.ps1 from the files in this tree: the codegen record
# generated/codegen-inputs.stamp must match the manifest, the XEX, the manifest's includes and the codegen patches.
# With `tu6` it checks generated/tu6 from tools/codegen-tu6.ps1 instead: its record also names the update's patch.
# Codegen itself only runs on Windows. Exit status: 0 current, 2 stale or unverifiable.
#
#   tools/check-guest-code.sh [ROOT [tu6]]
set -euo pipefail

ROOT="$(cd "${1:-$(dirname "$0")/..}" && pwd)"
BUILD="${2:-default}"
case "$BUILD" in
  default) MANIFEST=crackdown_manifest.toml; STAMP="$ROOT/generated/codegen-inputs.stamp"; OUTPUT=generated/default
    SCRIPT='tools\codegen.ps1' ;;
  tu6) MANIFEST=crackdown_tu6_manifest.toml; STAMP="$ROOT/generated/codegen-inputs-tu6.stamp"; OUTPUT=generated/tu6
    SCRIPT='tools\codegen-tu6.ps1' ;;
  *) echo "Unknown build: $BUILD" >&2; exit 2 ;;
esac
. "$ROOT/tools/rexglue-stack.sh"
PATCH_DIR="$(rexglue_patch_dir "$ROOT")" || exit 2

stale() {
  echo "Guest code: stale ($*)" >&2
  echo "Run $SCRIPT on Windows (it reads game/assets/Default.xex${BUILD:+ }$([ "$BUILD" = tu6 ] && echo 'and out/tu6/game/Default.xexp')), then copy $OUTPUT and ${STAMP#"$ROOT"/} here." >&2
  exit 2
}
sha_upper() { sha256sum "$1" | cut -d' ' -f1 | tr 'a-f' 'A-F'; }

[ -f "$ROOT/$OUTPUT/sources.cmake" ] || stale "$OUTPUT is missing"
[ -f "$STAMP" ] || stale "no successful codegen record"

# The codegen tool: stock, or built from the patches that touch src/codegen or resources/templates/codegen (Windows patch set).
codegen_patches=()
for patch in $(ls "$PATCH_DIR"/*.patch | LC_ALL=C sort); do
  case "$patch" in *.linux.patch) continue ;; esac
  grep -qE '^diff --git a/(src/codegen/|resources/templates/codegen/)' "$patch" && codegen_patches+=("$patch")
done
sdk_commit="$(sed -n 's/^SDK_COMMIT=//p' "$PATCH_DIR/baseline.env" | tr -d '\r')"
tool=stock
if [ "${#codegen_patches[@]}" -gt 0 ]; then
  # The same name as Get-CodegenToolIdentity: the pinned commit, then each codegen patch.
  lines="${sdk_commit:+sdk=$sdk_commit}"
  for patch in "${codegen_patches[@]}"; do
    lines+="${lines:+$'\n'}$(basename "$patch")=$(sha_upper "$patch")"
  done
  tool="patched-$(printf '%s' "$lines" | sha256sum | cut -c1-12)"
fi

sdk_version="$(sed -n 's/^SDK_VERSION=//p' "$PATCH_DIR/baseline.env" | tr -d '\r')"
expected_first="rexglue  $sdk_version"
[ -z "$sdk_commit" ] || expected_first+=" ${sdk_commit:0:12}"
[ "$tool" = stock ] || expected_first+=" $tool"
[ "$(head -n 1 "$STAMP" | tr -d '\r')" = "$expected_first" ] || stale "the codegen tool or the SDK version changed"

# The recorded inputs: the manifest, the XEX, then the manifest's includes, each at the recorded hash.
includes="$(sed -n 's/^[[:space:]]*includes[[:space:]]*=[[:space:]]*\[\(.*\)\].*/\1/p' "$ROOT/$MANIFEST" |
  grep -o '"[^"]*"' | tr -d '"' || true)"
expected_keys="$MANIFEST"
xex_key="$(sed -n '3p' "$STAMP" | sed 's/^[0-9A-F]*  //' | tr -d '\r')"
expected_keys+=$'\n'"$xex_key"
if [ "$BUILD" = tu6 ]; then
  expected_keys+=$'\n'"$(sed -n '4p' "$STAMP" | sed 's/^[0-9A-F]*  //' | tr -d '\r')"
fi
[ -n "$includes" ] && expected_keys+=$'\n'"$includes"
recorded_keys="$(tail -n +2 "$STAMP" | sed 's/^[0-9A-Fa-f]*  //' | tr -d '\r')"
[ "$recorded_keys" = "$expected_keys" ] || stale "the manifest's inputs changed"

EXPECTED_XEX_SHA256=7AAA7A8920D1C3C737E58CF583DEBAFE6013BE0A96BEC3EC136E5DE7E3377E5A
EXPECTED_XEXP_SHA256=A0D4FE06D6A4A2FD96D18F5DE426F761FE1B8CCE5D5BC7F981D738C3519C819E

while IFS= read -r line || [ -n "$line" ]; do
  line="${line%$'\r'}"
  hash="${line%%  *}"
  key="${line#*  }"
  if [ -f "$ROOT/$key" ]; then
    [ "$(sha_upper "$ROOT/$key")" = "$hash" ] || stale "$key changed"
  elif [ "$key" = "game/assets/Default.xex" ] || [ "$key" = "out/tu6/game/default.xex" ]; then
    [ "$hash" = "$EXPECTED_XEX_SHA256" ] || stale "$key is missing and stamp hash is invalid"
  elif [ "$key" = "out/tu6/game/Default.xexp" ]; then
    [ "$hash" = "$EXPECTED_XEXP_SHA256" ] || stale "$key is missing and stamp hash is invalid"
  else
    stale "$key is missing"
  fi
done < <(tail -n +2 "$STAMP")
echo "Guest code: current"

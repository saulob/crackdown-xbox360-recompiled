#!/usr/bin/env bash
# The release scan of an AppDir (tools/package-linux.sh): names and file types that must never be packaged, Xbox 360 files,
# RenderDoc and Vulkan layer files, links, Windows binaries, the temporary DEBUG_SAULO diagnostics, and the local folders
# of the machine that built it (each PATH given). Prints one line per problem to stderr; exits 1 when there is any.
#
#   tools/check-appdir-files.sh APPDIR [LOCAL_PATH...]
set -u
APPDIR="${1:?usage: $0 APPDIR [LOCAL_PATH...]}"
shift
[ -d "$APPDIR" ] || { echo "ERROR: $APPDIR is not a folder" >&2; exit 2; }

problems=0
problem() { echo "  $*" >&2; problems=$((problems + 1)); }

while IFS= read -r -d '' item; do
  rel="${item#"$APPDIR"/}"
  base="$(basename "$item")"
  case "${base,,}" in
    default.xex | default.xexp | gamestrings_dlc.str | crackdown_tu6 | crackdown_tu6.exe | save-versions | .switch-* | title_update | dlc-install-temp | game | game-install-temp | game-install-backup | user_data | cache | logs | settings.toml | 4d5307dc | \
      '$systemupdate' | test-history | timings.json | .env) problem "forbidden name: $rel" ;;
    *.xex | *.xexp | *.str | *.header | *.iso | *.dvd | *.dff | *.xwb | *.xzp | *.bik | *.tpk | *.spk | *.log | *.dmp | *.pdb | *.xsh | *.xpso | *.vkcache | *.dxilcache | *.foz | \
      *.bak | *.tmp | *.sav | *.invalid | settings.toml.* | bug_reports* | *.receipt* | *private_receipt* | *debug_saulo* | *pipeline_cache* | *shader_cache* | .env.* | *.profraw | *.profdata) problem "forbidden file type: $rel" ;;
  esac
  case "${base,,}" in
    *renderdoc* | *vklayer* | *.json | implicit_layer.d | explicit_layer.d) problem "RenderDoc or Vulkan layer file: $rel" ;;
  esac
  [ -L "$item" ] && problem "symbolic link: $rel"
  if [ -f "$item" ]; then
    case "$(head -c 4 "$item" | tr -d '\0')" in LIVE | PIRS | "CON " | XEX2) problem "Xbox 360 package or executable: $rel" ;; esac
    for path in "$@"; do
      [ -n "$path" ] || continue
      wide="$(printf '%s' "$path" | sed 's/[][\\.^$*+?(){}|]/\\&/g; s/\(\\\{0,1\}.\)/\1\\x00/g')"
      if grep -qaF -- "$path" "$item" || LC_ALL=C grep -qaP -- "$wide" "$item"; then problem "local path in file: $rel"; fi
    done
    if grep -qaF "DEBUG_SAULO" "$item" || LC_ALL=C grep -qaP 'D\x00E\x00B\x00U\x00G\x00_\x00S\x00A\x00U\x00L\x00O' "$item"; then
      problem "DEBUG_SAULO marker in file: $rel"
    fi
    [ "$(head -c 2 "$item" | tr -d '\0')" = MZ ] && problem "Windows binary: $rel"
  fi
done < <(find "$APPDIR" -mindepth 1 -print0)

[ "$problems" = 0 ]

#!/usr/bin/env bash
# wayland-scanner of the build host, for the protocol files SDL3 ships.
# A scanner older than 1.23 does not declare deprecated-since (entry, event, request), frozen (interface) and type (event)
# in its DTD and reports each use as a validity error. It reads only the attributes it knows, so the code it generates does
# not depend on them (tests/release_hardening_sh_tests.sh generates both ways and compares); the report is the only effect.
# The report is dropped only when every error in it is one of these. Anything else is printed unchanged, and the exit code
# is always the scanner's.
set -u
scanner="${CRACKDOWN_WAYLAND_SCANNER:-$(command -v wayland-scanner || true)}"
[ -x "$scanner" ] || { echo "wayland-scanner not found" >&2; exit 127; }

errors="$(mktemp)"
trap 'rm -f -- "$errors"' EXIT
"$scanner" "$@" 2>"$errors"
code=$?

declared_late() {  # ATTRIBUTE ELEMENT
  case "$1:$2" in
    deprecated-since:entry | deprecated-since:event | deprecated-since:request | frozen:interface | type:event) return 0 ;;
  esac
  return 1
}
pattern='^.+:[0-9]+: element ([a-z]+): validity error : No declaration for attribute ([a-z-]+) of element ([a-z]+)$'
banner='^\*+$|^\*[[:space:]]+\*$|^\* WARNING: XML failed validation against built-in DTD \*$'

known=0
foreign=0
while IFS= read -r line || [ -n "$line" ]; do
  line="${line%$'\r'}"
  if [[ $line =~ $pattern ]] && [ "${BASH_REMATCH[1]}" = "${BASH_REMATCH[3]}" ] && declared_late "${BASH_REMATCH[2]}" "${BASH_REMATCH[1]}"; then
    known=$((known + 1))
  elif [[ $line =~ $banner ]] || [ -z "$line" ]; then
    :
  else
    foreign=$((foreign + 1))
  fi
done <"$errors"

if [ "$known" -eq 0 ] || [ "$foreign" -gt 0 ]; then cat -- "$errors" >&2; fi
exit "$code"

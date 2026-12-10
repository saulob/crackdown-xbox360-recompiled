#!/usr/bin/env bash
# Runs online_websocket_tls_tests against online_websocket_tls_front.js on loopback with a throw-away certificate for
# "localhost" (no IP name, so the test's 127.0.0.1 connection must be refused). Everything lives in one mktemp folder
# that is removed afterwards. Exits 77 (skipped) without node or openssl.
# Usage: tests/online_websocket_tls_run.sh <path to online_websocket_tls_tests>
set -u
program="${1:-}"
here="$(cd "$(dirname "$0")" && pwd)"
[ -x "$program" ] || { echo "online: not built: $program" >&2; exit 1; }
for tool in node openssl; do
  command -v "$tool" >/dev/null || { echo "NOT RUN: $tool not found"; exit 77; }
done

work="$(mktemp -d "${TMPDIR:-/tmp}/crackdown-tls.XXXXXXXX")" || exit 1
front_pid=""
cleanup() {
  [ -n "$front_pid" ] && kill "$front_pid" 2>/dev/null && wait "$front_pid" 2>/dev/null
  case "$work" in
    "${TMPDIR:-/tmp}"/crackdown-tls.*) rm -rf -- "$work" ;;
  esac
}
trap cleanup EXIT

if ! openssl req -x509 -newkey rsa:2048 -nodes -days 1 -subj "/CN=localhost" \
    -addext "subjectAltName=DNS:localhost" -keyout "$work/key.pem" -out "$work/cert.pem" >"$work/openssl.log" 2>&1; then
  cat "$work/openssl.log" >&2
  exit 1
fi

mkfifo "$work/stdin"
node "$here/online_websocket_tls_front.js" "$work/cert.pem" "$work/key.pem" <"$work/stdin" >"$work/front.log" 2>&1 &
front_pid=$!
exec 3>"$work/stdin"

port=""
for _ in $(seq 1 100); do
  port="$(sed -n 's/^port=\([0-9]*\)$/\1/p' "$work/front.log")"
  [ -n "$port" ] && break
  kill -0 "$front_pid" 2>/dev/null || break
  sleep 0.1
done
if [ -z "$port" ]; then
  echo "online: the TLS front did not start" >&2
  cat "$work/front.log" >&2
  exit 1
fi

CRACKDOWN_TLS_TEST_URL="wss://localhost:$port/" CRACKDOWN_TLS_TEST_CA="$work/cert.pem" "$program"
code=$?
# Here the front is up, so a "not run" answer is a failure.
[ "$code" -eq 77 ] && code=1
exec 3>&-
exit "$code"

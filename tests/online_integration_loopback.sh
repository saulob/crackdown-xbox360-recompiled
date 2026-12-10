#!/usr/bin/env bash
# Linux twin of online_integration_loopback.ps1: runs online_integration_tests against the development lobby on
# loopback with an in-memory database, then stops it. Exits 77 (skipped) without Node.js 22.13 or later.
# Usage: tests/online_integration_loopback.sh <path to online_integration_tests>
set -u
program="${1:-}"
root="$(cd "$(dirname "$0")/.." && pwd)"
[ -x "$program" ] || { echo "online: not built: $program" >&2; exit 1; }
command -v node >/dev/null || { echo "NOT RUN: node not found; install Node.js 22.13 or later"; exit 77; }
if ! node -e 'const [a,b]=process.versions.node.split(".").map(Number);process.exit(a>22||(a===22&&b>=13)?0:1)'; then
  echo "NOT RUN: node $(node --version) is older than 22.13 (the lobby needs node:sqlite)"
  exit 77
fi

work="$(mktemp -d "${TMPDIR:-/tmp}/crackdown-loopback.XXXXXXXX")" || exit 1
lobby_pid=""
cleanup() {
  [ -n "$lobby_pid" ] && kill "$lobby_pid" 2>/dev/null && wait "$lobby_pid" 2>/dev/null
  case "$work" in
    "${TMPDIR:-/tmp}"/crackdown-loopback.*) rm -rf -- "$work" ;;
  esac
}
trap cleanup EXIT

port=$((18000 + RANDOM % 2000))
node --no-warnings "$root/server/crackdown/local/server.js" --host 127.0.0.1 --port "$port" --db :memory: \
  >"$work/lobby.log" 2>&1 &
lobby_pid=$!
up=""
for _ in $(seq 1 100); do
  if (exec 3<>"/dev/tcp/127.0.0.1/$port") 2>/dev/null; then up=1; break; fi
  kill -0 "$lobby_pid" 2>/dev/null || break
  sleep 0.1
done
if [ -z "$up" ]; then
  echo "online: the local lobby did not start" >&2
  tail -n 20 "$work/lobby.log" >&2
  exit 1
fi

CRACKDOWN_LOBBY_TEST_URL="ws://127.0.0.1:$port/" "$program"
code=$?
[ "$code" -eq 77 ] && code=1
[ "$code" -eq 0 ] || sed 's/^/lobby: /' "$work/lobby.log" | tail -n 20
exit "$code"

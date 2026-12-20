#!/usr/bin/env bash
# Result cache and parallel groups of tools/test.sh. Sourced by it, after $root, $BUILD and the marker helpers exist.
#
# A native test of one process whose source reaches nothing outside the tracked tree is recorded when it passes, with a key made
# of its program, the digest of the working tree that the Windows front computes (tools/test.ps1 -Linux passes it as
# --tree-digest=; a Linux checkout cannot hash the tree quickly over the Windows file system), the CRACKDOWN_ settings and the
# host and compiler. -Incremental then reports CACHED PASS for an unchanged group; whatever cannot be proven equal runs again.

cache_epoch=1
cache_mode=fresh
cache_ready=0
cache_why=''
cache_common=''
declare -gA cache_keys=()
cache_dir=${CRACKDOWN_TEST_CACHE:-${UB_PROJECT_CACHE:-$root/out}/test-cache/linux}
# What a program may do that a key of files cannot see: network, other processes, threads, the clock, the environment or files git does not track.
cache_deny='\b(socket|fork|execv|execvp|execl|execlp|posix_spawn|system|popen|pthread_create|std::thread|std::async|std::jthread|sleep_for|usleep|nanosleep|sleep|steady_clock|high_resolution_clock|system_clock|getenv|secure_getenv)\b|SDL_|user_data|/(out|build)/|"(out|build|generated|game)"[[:space:]]*/|generated/|\.iso\b|Default\.xex|rexglue/'

# cache_prepare <tree digest>: decides once whether this run may read or write the cache.
cache_prepare() {
  local tree=$1 settings
  cache_ready=0
  if [[ ${CRACKDOWN_TEST_CACHE_MODE:-} == off ]]; then cache_why='CRACKDOWN_TEST_CACHE_MODE=off'; return; fi
  if [[ ! $tree =~ ^[0-9a-f]{64}$ ]]; then cache_why='the tree digest of the Windows front was not given (run tools\test.ps1 -Linux)'; return; fi
  # sed and not grep: no matching variable is normal, and grep's status 1 would end a caller that uses set -e and pipefail.
  settings=$(env | sed -nE '/^CRACKDOWN_(TEST_|PROGRESS|VALIDATION_|RUN_|WSL_)/d; /^CRACKDOWN_/p' | sort | sha256sum | cut -d' ' -f1)
  cache_common=$(printf '%s\0' "$cache_epoch" "$tree" "$settings" "$(uname -srm)" "$(ldd --version 2>&1 | sed -n 1p)""$(clang++-20 --version 2>&1 | tr '\n' ' ')" | sha256sum | cut -d' ' -f1)
  cache_ready=1
}

# cache_eligible <name>: 0 when the group may be reused; else cache_why says why not.
cache_eligible() {
  local name=$1 source="$root/tests/$1.cpp" files hit
  if ((!cache_ready)); then return 1; fi
  if [[ $name =~ ^(online_|netplay_|worker_tests|connection_persistence|sync_checksum) ]]; then cache_why='it holds fixed ports'; return 1; fi
  if [[ ! -f $source ]]; then cache_why='its source could not be found'; return 1; fi
  if [[ ! -x $BUILD/$name ]]; then cache_why='its test program is missing'; return 1; fi
  files=$(grep -lE "crackdown_add_test\([[:space:]]*$name[[:space:])]" "$root"/tests/cmake/*.cmake 2>/dev/null || true)
  if [[ -z $files ]]; then cache_why='its CMake definition could not be found'; return 1; fi
  # shellcheck disable=SC2086
  hit=$(cat "$source" $files | grep -oEi "$cache_deny" | head -n 1 || true)
  if [[ -n $hit ]]; then cache_why="its source uses '$hit'"; return 1; fi
  return 0
}

cache_key() { printf '%s\0' "$cache_common" "$1" "$(sha256sum <"$BUILD/$1" | cut -d' ' -f1)" | sha256sum | cut -d' ' -f1; }

cache_record_path() { printf '%s/%s.rec' "$cache_dir" "$(printf '%s' "$1" | tr -c 'A-Za-z0-9._-' '_')"; }

# cache_lookup <name> <key>: prints "seconds created" of the stored passing result with this key; 1 when there is none or it is damaged.
cache_lookup() {
  local path key created seconds sum body
  path=$(cache_record_path "$1")
  [[ -f $path ]] || return 1
  { read -r key && read -r created && read -r seconds && read -r sum; } <"$path" 2>/dev/null || { rm -f -- "$path"; return 1; }
  key=${key#key=} created=${created#created=} seconds=${seconds#seconds=} sum=${sum#sum=}
  body=$(printf 'key=%s\ncreated=%s\nseconds=%s\n' "$key" "$created" "$seconds" | sha256sum | cut -d' ' -f1)
  if [[ $body != "$sum" ]]; then rm -f -- "$path"; return 1; fi
  [[ $key == "$2" ]] || return 1
  printf '%s %s' "$seconds" "$created"
}

# cache_save <name> <key> <seconds>: the whole record is written beside the target and moved over it, under a lock per group.
cache_save() {
  local path tmp body sum
  path=$(cache_record_path "$1")
  mkdir -p -- "$cache_dir" 2>/dev/null || return 1
  tmp="$path.$$.tmp"
  body=$(printf 'key=%s\ncreated=%s\nseconds=%s\n' "$2" "$(date +%s)" "$3")
  sum=$(printf '%s\n' "$body" | sha256sum | cut -d' ' -f1)
  (
    flock -w 30 9 || exit 1
    printf '%s\nsum=%s\n' "$body" "$sum" >"$tmp" && mv -f -- "$tmp" "$path"
  ) 9>"$cache_dir/.lock" || { rm -f -- "$tmp"; return 1; }
}

# Leftovers of an interrupted write, older than an hour.
cache_clean_temps() { [[ -d $cache_dir ]] && find "$cache_dir" -maxdepth 1 -name '*.tmp' -mmin +60 -delete 2>/dev/null || true; }

# Groups that run at once: a quarter of the free memory, at most half the CPUs and four. CRACKDOWN_TEST_WORKERS sets it (1 is sequential).
test_workers() {
  local cpus free workers
  if [[ ${CRACKDOWN_TEST_WORKERS:-} =~ ^[1-9][0-9]*$ ]]; then echo $((CRACKDOWN_TEST_WORKERS > 4 ? 4 : CRACKDOWN_TEST_WORKERS)); return; fi
  cpus=$(nproc 2>/dev/null || echo 2)
  free=$(awk '/MemAvailable/ { print int($2 / 1024) }' /proc/meminfo 2>/dev/null || echo 0)
  workers=$((cpus / 2))
  ((workers <= 4)) || workers=4
  if ((free > 0)); then
    local by_memory=$(((free - 2048) / 1536))
    ((by_memory >= 1)) || by_memory=1
    ((workers <= by_memory)) || workers=$by_memory
  fi
  ((workers >= 1)) || workers=1
  echo "$workers"
}

# The groups of a run. Needs $suites, $limit, $BUILD, marker and now_ms, and the counters failed, passed and cached_count.
async_pids=()
stop_groups() {
  local pid
  for pid in ${async_pids[@]+"${async_pids[@]}"}; do kill -TERM -- "-$pid" 2>/dev/null || kill -TERM "$pid" 2>/dev/null || true; done
  # An if, not &&: a false test as the last command of an EXIT trap under set -e makes a passing run exit 1.
  if [[ $resdir == "${TMPDIR:-/tmp}"/crackdown-groups-?* ]]; then rm -rf -- "$resdir"; fi
}
group_log() {
  if [ -z "$suites" ]; then echo /dev/null; else echo "$suites/$(printf '%s' "$1" | tr -c 'A-Za-z0-9._-' '_').log"; fi
}
# These binaries have no server alone and skip (77); their group runs the registered test that starts one.
group_ctest_name() {
  case $1 in
    online_integration_tests) echo online_integration_loopback ;;
    online_websocket_tls_tests) echo online_websocket_tls_front ;;
    *) echo "$1" ;;
  esac
}
# group_exec <name> <command...>: its output goes to its own log; prints "<exit code> <milliseconds>".
group_exec() {
  local name=$1 log code=0 start
  shift
  log=$(group_log "$name")
  start=$(now_ms)
  if command -v timeout >/dev/null 2>&1; then timeout --kill-after=10 "$limit" "$@" >"$log" 2>&1 || code=$?
  else "$@" >"$log" 2>&1 || code=$?
  fi
  echo "$code $(($(now_ms) - start))"
}
# group_report <name> <exit code> <milliseconds>: the result of a finished group, to the terminal and the markers; a failure at once.
group_report() {
  local name=$1 code=$2 seconds=$3 log status=passed detail=''
  log=$(group_log "$name")
  if [ "$code" -eq 124 ]; then status=timeout detail="no result within $limit s; the process was stopped"
  elif [ "$code" -eq 0 ] && grep -aq '^Test project' "$log" 2>/dev/null && grep -aqE '\*\*\*Skipped|\(Skipped\)' "$log" 2>/dev/null; then
    # A skipped test (exit 77 or 78) could not run here; it is BLOCKED, never a pass, and its own message says why.
    status=blocked
    detail=$(ctest --test-dir "$BUILD" -V -R "^$(group_ctest_name "$name")\$" 2>&1 | sed -n 's/^\(BLOCKED\|NOT RUN\): *//p' | head -n 1)
    detail=${detail:-the test skipped itself without saying why (exit 77 or 78)}
    { echo "BLOCKED: $detail"; } >>"$log" 2>/dev/null || true
  elif [ "$code" -ne 0 ]; then
    status=failed detail="exit code $code"
    [ "$code" -lt 128 ] || status=crashed
    grep -aqE '\*\*\*Exception|SEGFAULT|Segmentation fault' "$log" 2>/dev/null && status=crashed
  fi
  if [ -z "$suites" ]; then
    [ ! -s "$log" ] || cat "$log"
  fi
  if [ "$status" = blocked ]; then
    blocked_groups+=("$name|$detail"); echo "BLOCKED $name ($detail)"
  elif [ "$status" = passed ]; then
    passed=$((passed + 1)); echo "PASS $name ($((seconds / 1000)).$((seconds % 1000 / 100))s)"
    [[ -z ${cache_keys[$name]:-} ]] || cache_save "$name" "${cache_keys[$name]}" "$((seconds / 1000)).$((seconds % 1000 / 100))" || true
  else failed+=("$name"); echo "$(printf '%s' "$status" | tr a-z A-Z) $name ($detail)"; [ -z "$suites" ] || tail -n 12 "$log" 2>/dev/null || true; fi
  marker "$(printf '@@crackdown-result|linux|%s|%d.%d|%s|%s|%s' "$status" $((seconds / 1000)) $((seconds % 1000 / 100)) "$name" "${log/\/dev\/null/}" "$detail")"
}
# run_group <name> <command...>: one group at a time.
run_group() {
  local result
  marker "@@crackdown-running|$1"
  result=$(group_exec "$@")
  # shellcheck disable=SC2086
  group_report "$1" $result
}
# group_cached <name> <seconds> <created>: a passing result of the same fingerprint stands for the group; it is not run now.
group_cached() {
  local name=$1 when note
  when=$(date -u -d "@$3" '+%Y-%m-%d %H:%M UTC' 2>/dev/null || echo 'an earlier run')
  note="passed $when in ${2}s with the same program, tree and settings"
  cached_count=$((cached_count + 1))
  marker "@@crackdown-running|$name"
  echo "CACHED PASS $name ($note)"
  [ "$suites" = "" ] || printf 'CACHED PASS: %s (not run in this run)\n' "$note" >"$(group_log "$name")"
  marker "$(printf '@@crackdown-result|linux|cached|0.0|%s|%s|%s' "$name" "$(group_log "$name" | sed 's|^/dev/null$||')" "$note")"
}
# run_pure <workers> <name...>: native tests through ctest. A group with a reusable result is reported CACHED PASS; the others run,
# up to <workers> at once, and a passing one is recorded.
run_pure() {
  local workers=$1 name key stored stored_seconds stored_created reason queue=() running=() still=() pid code ms safe
  shift
  for name in "$@"; do
    reason=''
    if cache_eligible "$name"; then
      key=$(cache_key "$name")
      cache_keys[$name]=$key
      if [[ $cache_mode == incremental ]]; then
        if stored=$(cache_lookup "$name" "$key"); then
          read -r stored_seconds stored_created <<<"$stored"
          group_cached "$name" "$stored_seconds" "$stored_created"
          continue
        fi
        reason='no earlier passing result with these inputs'
      fi
    else reason=$cache_why
    fi
    [[ $cache_mode != incremental || -z $reason ]] || echo "RUNS $name: not reused ($reason)"
    queue+=("$name")
  done
  if ((workers <= 1)); then
    for name in ${queue[@]+"${queue[@]}"}; do run_group "$name" ctest --test-dir "$BUILD" --output-on-failure -R "^$(group_ctest_name "$name")\$"; done
    return
  fi
  set -m
  while ((${#queue[@]} + ${#running[@]})); do
    while ((${#running[@]} < workers && ${#queue[@]})); do
      name=${queue[0]}
      queue=(${queue[@]:1})
      safe=$(printf '%s' "$name" | tr -c 'A-Za-z0-9._-' '_')
      marker "@@crackdown-running|$name"
      (
        result=$(group_exec "$name" ctest --test-dir "$BUILD" --output-on-failure -R "^$(group_ctest_name "$name")\$")
        printf '%s\n' "$result" >"$resdir/$safe.tmp" && mv -f -- "$resdir/$safe.tmp" "$resdir/$safe.res"
      ) &
      async_pids+=("$!")
      running+=("$name")
    done
    sleep 0.2
    still=()
    for name in ${running[@]+"${running[@]}"}; do
      safe=$(printf '%s' "$name" | tr -c 'A-Za-z0-9._-' '_')
      if [[ -f $resdir/$safe.res ]]; then
        read -r code ms <"$resdir/$safe.res"
        group_report "$name" "$code" "$ms"
      else still+=("$name"); fi
    done
    running=(${still[@]+"${still[@]}"})
  done
  set +m
  async_pids=()
}

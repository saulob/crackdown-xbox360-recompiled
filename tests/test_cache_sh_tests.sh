#!/usr/bin/env bash
# tools/_test_cache.sh: the result cache and the parallel groups of tools/test.sh, on fake test programs and a fake ctest in a
# temporary folder. Nothing of the checkout or of the real cache is read or written.
set -uo pipefail
root=$(cd -- "${1:-$(dirname -- "$0")/..}" && pwd)

checks=0 failures=0
check() {
    checks=$((checks + 1))
    if ! eval "$1"; then failures=$((failures + 1)); echo "FAIL $2"; fi
}

work=$(mktemp -d "${TMPDIR:-/tmp}/crackdown-cache-sh-tests-XXXXXX")
trap 'case $work in "${TMPDIR:-/tmp}"/crackdown-cache-sh-tests-?*) rm -rf -- "$work" ;; esac' EXIT

fake=$work/repo
BUILD=$work/build
mkdir -p "$fake/tests/cmake" "$BUILD" "$work/bin"
# ctest as the groups call it: ctest --test-dir DIR --output-on-failure -R ^name$
cat >"$work/bin/ctest" <<'EOF'
#!/usr/bin/env bash
dir=$2 name=${5#^}
name=${name%\$}
exec "$dir/$name"
EOF
chmod +x "$work/bin/ctest"
export PATH="$work/bin:$PATH"

add_test() {  # name exit-code seconds [source text]
    printf '#!/usr/bin/env bash\nstart=$(date +%%s%%N)\nsleep %s\necho "%s done"\nprintf "%%s %%s\\n" "$start" "$(date +%%s%%N)" >"%s/%s.span"\nexit %s\n' "$3" "$1" "$work" "$1" "$2" >"$BUILD/$1"
    chmod +x "$BUILD/$1"
    if (($# >= 4)); then printf '%s\n' "$4" >"$fake/tests/$1.cpp"; else printf 'int main() { return %s; }\n' "$2" >"$fake/tests/$1.cpp"; fi
    printf 'crackdown_add_test(%s SOURCES %s.cpp)\n' "$1" "$1" >>"$fake/tests/cmake/synthetic.cmake"
}
span() { cut -d' ' -f"$2" "$work/$1.span"; }
overlap() { [[ $(span "$1" 1) -lt $(span "$2" 2) && $(span "$2" 1) -lt $(span "$1" 2) ]]; }

add_test syn_a 0 1
add_test syn_b 0 1
add_test syn_c 0 1
add_test syn_bad 3 0.2
add_test syn_threads 0 0.2 '#include <thread>
int main() { std::thread t([] {}); t.join(); }'
add_test netplay_syn 0 0.2
digest=$(printf 'tree-1' | sha256sum | cut -d' ' -f1)
digest2=$(printf 'tree-2' | sha256sum | cut -d' ' -f1)

here=$(cd -- "$(dirname -- "$0")" && pwd)
load() {
    unset CRACKDOWN_TEST_CACHE_MODE CRACKDOWN_TEST_WORKERS
    export CRACKDOWN_TEST_CACHE=$work/cache
    root=$fake suites='' limit=60
    failed=() passed=0 cached_count=0
    now_ms() { date +%s%3N; }
    marker() { printf '%s\n' "$1" >>"$work/markers"; }
    # shellcheck source=../tools/_test_cache.sh
    . "$here/../tools/_test_cache.sh"
    cache_dir=$work/cache
    resdir=$work/res
    rm -rf "$resdir"
    mkdir -p "$resdir"
    : >"$work/markers"
}

# 1. Whether a run may use the cache at all
load
cache_prepare ''
check '((cache_ready == 0)) && [[ $cache_why == *"tree digest"* ]]' 'without the digest of the Windows front the cache is off and says why'
cache_prepare 'not-a-digest'
check '((cache_ready == 0))' 'a digest that is not a SHA-256 is refused'
CRACKDOWN_TEST_CACHE_MODE=off cache_prepare "$digest"
check '((cache_ready == 0)) && [[ $cache_why == *off* ]]' 'CRACKDOWN_TEST_CACHE_MODE=off turns the cache off'
cache_prepare "$digest"
check '((cache_ready == 1))' 'a good digest enables the cache'
# tools/test.sh sources the file under these options; without a CRACKDOWN_ variable the digest must still be computed.
check 'env -i PATH="$PATH" bash -c "set -euo pipefail; root=/nonexistent; . \"$here/../tools/_test_cache.sh\"; cache_prepare $digest; ((cache_ready))"' 'the cache is prepared under set -e and pipefail with no CRACKDOWN_ variable set'

# 2. Eligibility
check 'cache_eligible syn_a' 'a native test with a clean source is eligible'
check '! cache_eligible netplay_syn && [[ $cache_why == *ports* ]]' 'a group that holds ports is not eligible'
check '! cache_eligible syn_threads && [[ $cache_why == *thread* ]]' 'a source that starts threads is not eligible and says why'
check '! cache_eligible syn_missing && [[ $cache_why == *source* ]]' 'a group without a source is not eligible'
rm -f "$BUILD/syn_b"; check '! cache_eligible syn_b' 'a group without a program is not eligible'
add_test syn_b 0 1

# 3. Keys
key=$(cache_key syn_a)
check '[[ $key =~ ^[0-9a-f]{64}$ ]] && [[ $(cache_key syn_a) == "$key" ]]' 'the same inputs give the same key'
cache_prepare "$digest2"
check '[[ $(cache_key syn_a) != "$key" ]]' 'another tree digest gives another key'
cache_prepare "$digest"
printf '# changed\n' >>"$BUILD/syn_a"
check '[[ $(cache_key syn_a) != "$key" ]]' 'a rebuilt program gives another key'
add_test syn_a 0 1
check '[[ $(cache_key syn_a) == "$key" ]]' 'the same program gives the old key again'
CRACKDOWN_SWITCH=on cache_prepare "$digest"
check '[[ $(cache_key syn_a) != "$key" ]]' 'a CRACKDOWN_ switch gives another key'
cache_prepare "$digest"
CRACKDOWN_TEST_WORKERS=2 cache_prepare "$digest"
check '[[ $(cache_key syn_a) == "$key" ]]' 'a switch that only steers the runner does not change the key'
cache_prepare "$digest"

# 4. Records
check 'cache_save syn_a "$key" 1.2 && [[ $(cache_lookup syn_a "$key") == "1.2 "* ]]' 'a record can be written and read back'
check '! cache_lookup syn_a "$(printf x | sha256sum | cut -d" " -f1)"' 'a record of another key is not used'
path=$(cache_record_path syn_a)
head -c 40 "$path" >"$path.cut" && mv "$path.cut" "$path"
check '! cache_lookup syn_a "$key" && [[ ! -e $path ]]' 'a truncated record is not used and is removed'
cache_save syn_a "$key" 1.2
sed -i 's/seconds=1.2/seconds=9.9/' "$path"
check '! cache_lookup syn_a "$key" && [[ ! -e $path ]]' 'an edited record fails its sum'
printf 'garbage\n' >"$path"
check '! cache_lookup syn_a "$key"' 'a garbage record is not used'
: >"$path"
check '! cache_lookup syn_a "$key"' 'an empty record is not used'
check 'cache_save syn_a "$key" 1.2 && cache_lookup syn_a "$key" >/dev/null' 'a damaged record is replaced by the next write'
printf 'half' >"$path.123.tmp"
touch -d '3 hours ago' "$path.123.tmp"
printf 'live' >"$path.456.tmp"
check 'cache_lookup syn_a "$key" >/dev/null' 'an interrupted write beside a record does not disturb it'
cache_clean_temps
check '[[ ! -e $path.123.tmp && -e $path.456.tmp ]]' 'an old leftover is removed and a recent one is kept'
rm -f "$path.456.tmp"

# 5. Parallel workers
check '[[ $(CRACKDOWN_TEST_WORKERS=3 test_workers) == 3 ]]' 'CRACKDOWN_TEST_WORKERS sets the workers'
check '[[ $(CRACKDOWN_TEST_WORKERS=9 test_workers) == 4 ]]' 'the workers never exceed four'
check '[[ $(CRACKDOWN_TEST_WORKERS=x test_workers) =~ ^[1-4]$ ]]' 'an invalid CRACKDOWN_TEST_WORKERS is ignored'

# 6. A run: records for what passed, nothing for what failed; then -Incremental reuses and -Fresh does not
load
cache_mode=fresh cache_prepare "$digest"
cache_mode=fresh
start=$(date +%s%N)
run_pure 3 syn_a syn_b syn_c syn_bad >"$work/run1.out" 2>&1
elapsed=$((($(date +%s%N) - start) / 1000000))
check '((passed == 3)) && [[ ${failed[*]} == syn_bad ]]' 'three groups pass and one fails in a parallel run'
check '((elapsed < 2800))' "three one-second groups overlap with three workers (${elapsed} ms)"
check 'overlap syn_a syn_b && overlap syn_b syn_c' 'the groups ran at the same time'
check '[[ -e $(cache_record_path syn_a) && -e $(cache_record_path syn_b) && ! -e $(cache_record_path syn_bad) ]]' 'passing groups are recorded and the failing one is not'
check 'grep -q "FAILED syn_bad\|FAILED syn_bad" "$work/run1.out" || grep -q "^FAILED syn_bad" "$work/run1.out"' 'the failure is reported'
check 'grep -c "^@@crackdown-running|" "$work/markers" | grep -qx 4' 'every group announces that it runs'
check 'grep -q "^@@crackdown-result|linux|failed|.*|syn_bad|" "$work/markers"' 'the failing group has a failed result marker'

load
cache_prepare "$digest"
cache_mode=incremental
run_pure 3 syn_a syn_b syn_c syn_bad >"$work/run2.out" 2>&1
check '((cached_count == 3)) && ((passed == 0)) && [[ ${failed[*]} == syn_bad ]]' 'an incremental run reuses the three passing groups and runs the failing one again'
check 'grep -q "^CACHED PASS syn_a" "$work/run2.out"' 'the output says CACHED PASS'
check '[[ $(grep -c "^@@crackdown-result|linux|cached|" "$work/markers") == 3 ]] && ! grep -q "^@@crackdown-result|linux|passed|" "$work/markers"' 'reused groups have cached result markers and no passed marker'
check 'grep -q "^RUNS syn_bad: not reused" "$work/run2.out"' 'a group that runs says why it was not reused'

load
cache_prepare "$digest2"
cache_mode=incremental
run_pure 2 syn_a >"$work/run3.out" 2>&1
check '((cached_count == 0)) && ((passed == 1))' 'another tree digest makes the group run again'

load
cache_prepare "$digest"
cache_mode=fresh
run_pure 2 syn_a >"$work/run4.out" 2>&1
check '((cached_count == 0)) && ((passed == 1))' '--fresh runs a group that could be reused'

load
cache_prepare "$digest"
cache_mode=incremental
run_pure 1 syn_a netplay_syn >"$work/run5.out" 2>&1
check '((cached_count == 1)) && ((passed == 1))' 'a group that holds ports always runs, and a single worker runs groups one by one'
check '! overlap syn_a netplay_syn' 'one worker never overlaps groups'

# 7. A group that cannot be fingerprinted runs without a cache
load
cache_prepare ''
cache_mode=incremental
run_pure 1 syn_a >"$work/run6.out" 2>&1
check '((cached_count == 0)) && ((passed == 1)) && [[ ! -e $(cache_record_path syn_a) || $(cache_lookup syn_a "$(cache_key syn_a 2>/dev/null)" 2>/dev/null) == "" ]]' 'without a tree digest the group runs and nothing is reused'

# 8. Concurrent writers leave readable records
load
cache_prepare "$digest"
for i in 1 2 3 4 5 6; do
    ( for round in 1 2 3; do cache_save race "$(printf '%s-%s' "$i" "$round" | sha256sum | cut -d' ' -f1)" "$i.$round"; done ) &
done
wait
read -r k1 k2 k3 k4 <<<"$(sed -n '1,4p' "$(cache_record_path race)" | tr '\n' ' ')"
check '[[ $k1 == key=* && $k3 == seconds=* ]]' 'concurrent writers leave one whole record'
check '[[ -z $(find "$work/cache" -name "*.tmp") ]]' 'concurrent writers leave no temporary file'
last_key=$(sed -n 's/^key=//p' "$(cache_record_path race)")
check 'cache_lookup race "$last_key" >/dev/null' 'the record that was left passes its own check'

# 9. The exit trap of tools/test.sh: the result folder goes away and the status of the run stays
for status in 0 3; do
    mkdir -p "$work/other-tmp/crackdown-groups-x" "$work/kept"
    TMPDIR=$work/other-tmp bash -c 'set -euo pipefail; root=/nonexistent; . "$1"; resdir=$TMPDIR/crackdown-groups-x; trap stop_groups EXIT; exit "$2"' _ "$here/../tools/_test_cache.sh" "$status"; code=$?
    check '((code == status)) && [[ ! -e $work/other-tmp/crackdown-groups-x ]]' "the exit trap keeps status $status and removes the result folder"
    bash -c 'set -euo pipefail; root=/nonexistent; . "$1"; resdir=$3; trap stop_groups EXIT; exit "$2"' _ "$here/../tools/_test_cache.sh" "$status" "$work/kept"; code=$?
    check '((code == status)) && [[ -d $work/kept ]]' "the exit trap keeps status $status and leaves a folder it does not own"
done

# 10. Linux group logs live in their own platform folder, apart from the Windows ones of the same run
check 'grep -q "suites=\${suites%/}/linux" "$here/../tools/test.sh"' 'tools/test.sh puts its group logs in suites/linux'
check '[[ $(grep -c "suites=\${CRACKDOWN_VALIDATION_SUITES:-}" "$here/../tools/test.sh") == 1 ]]' 'the suite folder is read once, then made platform specific'
mkdir -p "$work/run/suites"
(
    suites=$work/run/suites/linux
    root=$work/none
    mkdir -p "$suites"
    . "$here/../tools/_test_cache.sh"
    printf 'linux log\n' >"$(group_log twin_tests)"
)
printf 'windows log\n' >"$work/run/suites/twin_tests.log"
check '[[ $(cat "$work/run/suites/linux/twin_tests.log") == "linux log" && $(cat "$work/run/suites/twin_tests.log") == "windows log" ]]' 'a Linux group log never overwrites a file of the same name from another platform'
if ((failures)); then echo "cache_sh_tests: $checks checks, $failures failed"; exit 1; fi
echo "cache_sh_tests: $checks checks, 0 failed"

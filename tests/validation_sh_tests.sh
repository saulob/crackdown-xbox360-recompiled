#!/usr/bin/env bash
# tools/_validation.sh with synthetic steps, in a temporary folder: no build, no game, no network, no window.
set -uo pipefail
root=$(cd -- "${1:-$(dirname -- "$0")/..}" && pwd)
# shellcheck source=../tools/_validation.sh
. "$root/tools/_validation.sh"

checks=0 failures=0
check() {
    checks=$((checks + 1))
    if ! eval "$1"; then failures=$((failures + 1)); echo "FAIL $2"; fi
}

work=$(mktemp -d "${TMPDIR:-/tmp}/crackdown-validation-tests-XXXXXX")
trap 'case $work in "${TMPDIR:-/tmp}"/crackdown-validation-tests-?*) rm -rf -- "$work" ;; esac' EXIT
export CRACKDOWN_PROGRESS=0
export CRACKDOWN_VALIDATION_SUITES=''
unset CI NO_COLOR

mixed_output() {
    printf '==> Building 2 test target(s) in X (-j 1)\n'
    printf '[1/3] Building CXX object a.o\n'
    printf 'a.cpp:3:1: warning: unused variable\n'
    printf '@@crackdown-meta|Selection: all groups\n'
    printf '@@crackdown-plan|5\n'
    printf '@@crackdown-running|alpha_tests\n'
    printf '@@crackdown-result|linux|passed|1.5|alpha_tests||\n'
    printf '@@crackdown-result|linux|failed|0.4|beta_tests|%s|exit code 1\n' "$work/beta.log"
    printf '@@crackdown-result|linux|crashed|0.2|gamma_tests||exit code 139\n'
    printf '@@crackdown-result|linux|timeout|9|delta_tests||no result within 5 s\n'
    printf '@@crackdown-result|linux|skipped|0|manual_tests||manual/graphical test\n'
    printf '@@crackdown-fact|build_seconds|4\n@@crackdown-fact|exec_seconds|3\n'
    printf 'to stderr\n' >&2
    printf 'value %s\nkeyPassword=hunter2hunter\nUTF-8 ação\n' "$CRACKDOWN_FAKE_TOKEN"
    return 1
}
printf 'tests/beta_tests.cpp:313: CHECK failed: Has(p, "x")\n    expected: yes\n' >"$work/beta.log"
blocking_output() {
    printf '@@crackdown-plan|2\n@@crackdown-result|linux|passed|1|a||\n@@crackdown-result|linux|blocked|0|b||no device\n'
    return 2
}
flood_output() {
    local i
    for i in $(seq 1 3000); do printf '[%d/3000] Building CXX object flood%d.o\n' "$i" "$i"; done
    printf 'src/a.cpp:1:1: error: use of undeclared identifier\n'
    return 1
}
clean_output() { printf '@@crackdown-plan|1\n@@crackdown-result|linux|passed|0.1|only_tests||\n@@crackdown-note|Artifact: /out/app.AppImage (sha 1|2)\n'; }

(
    export CRACKDOWN_FAKE_TOKEN=s3cr3t-value-123
    validation_start 'Crackdown tests' 'tools/test.sh --synthetic' "$work/logs" >"$work/terminal"
    validation_step LINUX Tests 60 tests.log mixed_output >>"$work/terminal"
    code=0
    validation_finish >>"$work/terminal" || code=$?
    echo "$code" >"$work/code"
)
summary=$work/logs/latest/summary.txt
full=$work/logs/latest/validation.log

check '[[ $(cat "$work/code") == 1 ]]' 'a failed run exits 1'
check 'grep -q "^CRACKDOWN TESTS FAILED" "$summary"' 'the summary states the result'
check 'grep -q "Groups: 5 | PASS 1 | FAIL 3 | SKIPPED 1 | BLOCKED 0 | Compiler warnings: 1" "$summary"' 'groups are counted once each, with the compiler warnings'
check 'grep -q "beta_tests: FAILED - exit code 1" "$summary" && grep -q "CHECK failed" "$summary" && grep -q "expected: yes" "$summary"' 'a failing group shows its check and context'
check 'grep -q "gamma_tests: CRASHED" "$summary" && grep -q "delta_tests: TIMEOUT" "$summary"' 'a crash and a timeout are told apart'
check 'grep -q "manual_tests: manual/graphical test" "$summary"' 'a skipped group says why'
check 'grep -q "configure+build 4s | execution 3s" "$summary" && grep -q "Setup:    Selection: all groups" "$summary"' 'times and setup come from the child'
check 'grep -q "to stderr" "$work/logs/run_001/tests.log"' 'standard error is captured'
check '! grep -rq -e s3cr3t-value-123 -e hunter2hunter "$work/logs"' 'no secret reaches any log or report'
check 'grep -q "ação" "$full"' 'UTF-8 is kept'
check '! sed "/^CRACKDOWN TESTS/q" "$work/terminal" | grep -q -e "Building CXX" -e "to stderr"' 'step output is not echoed to the terminal'
check 'grep -q "FAIL     beta_tests" "$work/terminal" && grep -q "CRASH    gamma_tests" "$work/terminal"' 'a failure is printed as it happens'
check '[[ $(wc -l <"$work/terminal") -lt 40 ]]' 'the terminal stays compact'

(
    validation_start 'Crackdown tests' 'tools/test.sh' "$work/logs" >"$work/terminal2"
    validation_step LINUX Tests 60 tests.log blocking_output >>"$work/terminal2"
    code=0
    validation_finish >>"$work/terminal2" || code=$?
    echo "$code" >"$work/code2"
)
check '[[ $(cat "$work/code2") == 2 ]] && grep -q "^CRACKDOWN TESTS BLOCKED" "$summary"' 'blocked groups exit 2 and are never passed'
check 'grep -q "b: no device" "$summary"' 'a blocked group says why'

(
    validation_start 'Crackdown tests' 'tools/test.sh' "$work/logs" >"$work/terminal3"
    validation_step LINUX Tests 60 tests.log flood_output >>"$work/terminal3"
    code=0
    validation_finish >>"$work/terminal3" || code=$?
    echo "$code" >"$work/code3"
)
check '[[ $(cat "$work/code3") == 1 ]] && grep -q "error: use of undeclared identifier" "$summary"' 'a compile failure fails the run with its error'
check '! grep -q "flood2999" "$work/terminal3" && grep -q "flood3000" "$work/logs/run_003/tests.log"' 'a flood stays off the terminal and in the log'

(
    validation_start 'Crackdown tests' 'tools/test.sh' "$work/logs" >"$work/terminal4"
    validation_step LINUX Tests 60 tests.log clean_output >>"$work/terminal4"
    code=0
    validation_finish >>"$work/terminal4" || code=$?
    echo "$code" >"$work/code4"
)
check '[[ $(cat "$work/code4") == 0 ]] && grep -q "^CRACKDOWN TESTS PASSED" "$summary"' 'a clean run passes'
check 'grep -q "^Artifact: /out/app.AppImage (sha 1|2)" "$summary"' 'a note of the child (the artifact) reaches the report'
check '[[ -f $work/logs/run_001/summary.txt && -f $work/logs/run_002/summary.txt && -f $work/logs/run_003/summary.txt ]]' 'earlier runs are kept'

(
    validation_start 'Crackdown tests' 'tools/test.sh' "$work/logs" >"$work/terminal5"
    trap validation_abort EXIT
    partial() { echo 'started work'; kill -USR1 "$1"; sleep 30; }
    trap 'exit 130' USR1
    validation_step LINUX Tests 60 tests.log partial "$BASHPID" >>"$work/terminal5"
)
check 'grep -q "^CRACKDOWN TESTS INTERRUPTED" "$summary" && grep -q "Tests: INTERRUPTED" "$summary"' 'an interrupted run keeps a partial report'
check 'grep -q "started work" "$work/logs/run_005/tests.log"' 'the output before the interruption is kept'

(
    validation_start 'Crackdown tests' 'tools/test.sh' "$work/logs" >"$work/terminal6"
    validation_step LINUX Tests 2 tests.log sleep 30 >>"$work/terminal6"
    code=0
    validation_finish >>"$work/terminal6" || code=$?
    echo "$code" >"$work/code6"
)
check '[[ $(cat "$work/code6") == 1 ]] && grep -q "Tests: TIMEOUT" "$summary"' 'a step past its limit is stopped and reported as a timeout'

(
    export CRACKDOWN_PROGRESS=1
    validation_start 'Crackdown tests' 'tools/test.sh' "$work/logs" >"$work/terminal7"
    validation_step LINUX Tests 60 tests.log mixed_output >>"$work/terminal7" 2>&1
    validation_finish >>"$work/terminal7" || true
)
check 'grep -q $'"'"'\033\[4A'"'"' "$work/terminal7" && ! grep -q $'"'"'\033\[2J'"'"' "$work/terminal7"' 'the area is redrawn in place without clearing the screen'

# The share file: one per run, whatever the result, with the logs, the facts of the environment and no secret.
zip_names() { python3 -c 'import sys, zipfile; print("\n".join(zipfile.ZipFile(sys.argv[1]).namelist()))' "$1"; }
zip_text() { python3 -c 'import sys, zipfile; z = zipfile.ZipFile(sys.argv[1]); print("\n".join(z.read(n).decode("utf-8", "replace") for n in z.namelist()))' "$1"; }
for run in 001 002 003 004 005 006; do
    check "[[ -f \$work/logs/run_$run/crackdown-validation.zip ]]" "run_$run has its share file (failed, blocked, passed, interrupted and timed out runs alike)"
done
names=$(zip_names "$work/logs/run_001/crackdown-validation.zip")
for entry in validation.log summary.txt summary.json tests.log environment.txt commands.txt manifest.txt; do
    check "grep -qx $entry <<<\"\$names\"" "the share file holds $entry"
done
text=$(zip_text "$work/logs/run_001/crackdown-validation.zip")
check '! grep -q -e s3cr3t-value-123 -e hunter2hunter <<<"$text"' 'the share file holds no secret'
check 'grep -q "ação" <<<"$text"' 'the share file keeps UTF-8'
check 'grep -q "^Share this file:$" "$work/terminal" && grep -qx "$work/logs/run_001/crackdown-validation.zip" "$work/terminal"' 'the report ends with the absolute path of the share file'
check '[[ $(grep -c "^Share this file:" "$work/terminal") == 1 && $(tail -n 1 "$work/terminal") == "$work/logs/run_001/crackdown-validation.zip" ]]' 'the path is the last line, once'
check 'grep -q "^Command:" <<<"$text"' 'the environment file records the command'

mkdir -p "$work/repo/user_data" "$work/repo/game"
echo save >"$work/repo/user_data/save.txt"
echo data >"$work/repo/game/readme.txt"
printf 'a,b\n1,2\n' >"$work/bench.csv"
printf 'MZ' >"$work/binary.exe"
(
    validation_repo=$work/repo
    validation_start 'Crackdown tests' 'tools/test.sh' "$work/logs" >"$work/terminal8"
    validation_step LINUX Tests 60 tests.log clean_output >>"$work/terminal8"
    validation_artifact "$work/bench.csv" benchmark.csv
    validation_artifact "$work/repo/user_data/save.txt"
    validation_artifact "$work/repo/game/readme.txt"
    validation_artifact "$work/binary.exe"
    validation_artifact "$work/missing.csv"
    validation_finish >>"$work/terminal8" || true
)
last=$(ls -d "$work"/logs/run_* | tail -n 1)
names=$(zip_names "$last/crackdown-validation.zip")
check 'grep -qx artifacts/benchmark.csv <<<"$names"' 'an artifact of the run is in the share file'
check '! grep -q -e save.txt -e readme.txt -e binary.exe <<<"$names"' 'user data, game files and binaries are never shared'
text=$(zip_text "$last/crackdown-validation.zip")
check 'grep -q "user_data is never shared" <<<"$text" && grep -q "does not exist" <<<"$text"' 'the manifest says what was left out and why'

parallel_output() {
    printf '@@crackdown-plan|3\n@@crackdown-running|g_one\n@@crackdown-running|g_two\n@@crackdown-running|g_three\n'
    printf '@@crackdown-result|linux|passed|0.5|g_one||\n@@crackdown-result|linux|cached|0.0|g_two||passed earlier\n@@crackdown-result|linux|passed|0.7|g_three||\n'
}
(
    validation_start 'Crackdown tests' 'tools/test.sh --incremental' "$work/logs" >"$work/terminal9"
    validation_step LINUX Tests 60 tests.log parallel_output >>"$work/terminal9"
    code=0
    validation_finish >>"$work/terminal9" || code=$?
    echo "$code" >"$work/code9"
)
check '[[ $(cat "$work/code9") == 0 ]] && grep -q "^CRACKDOWN TESTS PASSED" "$summary"' 'a run with a reused group passes'
check 'grep -q "Groups: 3 | PASS 2 | CACHED PASS 1 | FAIL 0" "$summary"' 'the groups line counts executed passes and CACHED PASS apart'
check 'grep -q "g_two *CACHED PASS" "$summary"' 'the group list marks a reused group CACHED PASS'
check '[[ $(cat "$work/code9") == 0 ]] && ! grep -q "g_two: " "$summary"' 'a reused group is not listed as a problem'
(
    validation_running_set=()
    validation_running_set+=(a b c)
    validation_running_text
    echo "$validation_running" >"$work/running1"
    validation_running_forget a
    echo "$validation_running" >"$work/running2"
    validation_running_forget b
    validation_running_forget c
    echo "[$validation_running]" >"$work/running3"
)
check '[[ $(cat "$work/running1") == "a +2 (3 running)" ]]' 'groups running at once are counted'
check '[[ $(cat "$work/running2") == "b +1 (2 running)" ]]' 'a finished group leaves the running list'
check '[[ $(cat "$work/running3") == "[]" ]]' 'an empty running list shows nothing'

echo "validation_sh tests: $checks checks, $failures failed"
((failures == 0))

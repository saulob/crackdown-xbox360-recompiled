#!/usr/bin/env bash
# tools/_sdk_internal.sh and the compact run around it with a stand-in cmake and test executable in a temporary folder: no SDK
# workspace, no build, no window. The stand-ins print hundreds of lines, as the real tools do.
set -uo pipefail
root=$(cd -- "${1:-$(dirname -- "$0")/..}" && pwd)
# shellcheck source=../tools/_sdk_internal.sh
. "$root/tools/_sdk_internal.sh"
# shellcheck source=../tools/_validation.sh
. "$root/tools/_validation.sh"

checks=0 failures=0
check() {
    checks=$((checks + 1))
    if ! eval "$1"; then failures=$((failures + 1)); echo "FAIL $2"; fi
}

work=$(mktemp -d "${TMPDIR:-/tmp}/crackdown-sdk-internal-tests-XXXXXX")
trap 'case $work in "${TMPDIR:-/tmp}"/crackdown-sdk-internal-tests-?*) rm -rf -- "$work" ;; esac' EXIT
export CRACKDOWN_PROGRESS=0 CRACKDOWN_FAKE_PASSWORD=env-secret-7q FAKE_CALLS=$work/calls.txt
export CRACKDOWN_VALIDATION_SUITES=''
unset CI NO_COLOR

cat >"$work/fake_cmake.sh" <<'EOF'
#!/usr/bin/env bash
printf '%s\n' "$*" >>"$FAKE_CALLS"
case " $* " in
  *" --build "*)
    for i in $(seq 1 300); do printf '[%d/300] Building CXX object noise%d.o\n' "$i" "$i"; done
    [[ $FAKE_MODE != warning ]] || echo 'src/a.cpp:3:5: warning: unused parameter'
    [[ $FAKE_MODE != builderror ]] || { echo 'src/a.cpp:9:1: error: use of undeclared identifier'; exit 1; }
    ;;
  *-UCMAKE_PROJECT_INCLUDE*) ;;
  *" -S "*) for i in $(seq 1 40); do echo "-- configure noise $i"; done ;;
esac
exit 0
EOF
cat >"$work/fake_exe.sh" <<'EOF'
#!/usr/bin/env bash
for i in $(seq 1 500); do echo "PASS: assertion $i"; done
echo 'negative test: expected error from stderr' >&2
echo "password=$CRACKDOWN_FAKE_PASSWORD"
if [[ $FAKE_MODE == testfail ]]; then echo 'FAIL: tests/x.cpp:10: CHECK failed'; echo '12 checks, 1 failures'; exit 3; fi
echo '12574 checks, 0 failures'
EOF
chmod +x "$work/fake_cmake.sh" "$work/fake_exe.sh"
cat >"$work/harness.sh" <<EOF
#!/usr/bin/env bash
. '$root/tools/_sdk_internal.sh'
SDK_INTERNAL_CMAKE=(bash '$work/fake_cmake.sh')
if [[ \$FAKE_MODE == blocked ]]; then echo 'BLOCKED: no patched workspace'; exit 78; fi
reported=0
[[ -z \${CRACKDOWN_VALIDATION_SUITES:-} ]] || reported=1
sdk_internal_run x_tests Release '$work' '$work' '$work/include.cmake' 2 "\$reported" '$work' bash '$work/fake_exe.sh'
exit "\$sdk_internal_exit"
EOF

run_harness() {
    local mode=$1 suites=$2
    rm -f "$work/calls.txt"
    FAKE_MODE=$mode CRACKDOWN_VALIDATION_SUITES=$suites bash "$work/harness.sh" >"$work/out.txt" 2>&1
    code=$?
}

run_harness pass ''
check '[[ $code == 0 ]]' 'a passing run exits 0'
check '! grep -q -e "\[[0-9]*/300\]" -e "configure noise" "$work/out.txt"' 'a plain run prints none of the configure and build lines'
check 'grep -q "Built x_tests (Release) against the patched SDK objects, without warnings" "$work/out.txt"' 'the build line states the build was clean'
check 'grep -q "negative test: expected error from stderr" "$work/out.txt"' 'stderr of the test is captured with its output'
check '[[ $(wc -l <"$work/calls.txt") == 3 ]] && tail -n 1 "$work/calls.txt" | grep -q -e -UCMAKE_PROJECT_INCLUDE' 'the option is removed again after the build'

run_harness warning ''
check '[[ $code == 1 ]] && grep -q "FAIL: 1 compiler or linker warning" "$work/out.txt" && grep -q "unused parameter" "$work/out.txt"' 'a warning fails the run and is shown'
check '! grep -q "PASS: assertion" "$work/out.txt" && tail -n 1 "$work/calls.txt" | grep -q -e -UCMAKE_PROJECT_INCLUDE' 'the test does not run after a warning, and the option is removed'

run_harness builderror ''
check '[[ $code == 1 ]] && grep -q "error: use of undeclared identifier" "$work/out.txt" && grep -q "FAIL: Build of x_tests failed (1)" "$work/out.txt"' 'a build error is shown at once and fails the run'
check '! grep -q "noise[0-9]*\.o" "$work/out.txt" && tail -n 1 "$work/calls.txt" | grep -q -e -UCMAKE_PROJECT_INCLUDE' 'a failed build prints no progress lines and still restores the configure'

run_harness testfail ''
check '[[ $code == 3 ]] && grep -q "CHECK failed" "$work/out.txt"' 'the exit code of the test is the exit code of the run'

run_harness pass "$work/suites"
check 'grep -qx "@@crackdown-plan|1" "$work/out.txt" && grep -qx "@@crackdown-running|x_tests" "$work/out.txt"' 'a reported run announces its plan and the test it runs'
check 'grep -qx "\[150/300\] Building CXX object noise150.o" "$work/out.txt"' 'a reported run keeps the build lines for the log'
check 'grep -qx "@@crackdown-meta|x_tests: 12574 checks, 0 failures" "$work/out.txt"' 'the check counts of the test become setup information'
check '[[ $(grep -c "^@@crackdown-result|linux|passed|[0-9]*|x_tests||$" "$work/out.txt") == 1 ]]' 'exactly one result marker, passed'
run_harness testfail "$work/suites"
check 'grep -qx "@@crackdown-result|linux|failed|0|x_tests||exit code 3" "$work/out.txt"' 'a failing test reports failed with its exit code'

compact() {
    local mode=$1 logs=$2
    (
        export FAKE_MODE=$mode
        validation_start 'SDK internal test' 'tools/run-sdk-internal-test.sh x_tests' "$logs" >"$work/terminal"
        validation_step LINUX x_tests 60 sdk-internal.log bash "$work/harness.sh" >>"$work/terminal"
        code=0
        validation_finish >>"$work/terminal" || code=$?
        echo "$code" >"$work/compact_code"
    )
    last=$(ls -d "$logs"/run_* | tail -n 1)
}
zip_text() { python3 -c 'import sys, zipfile; z = zipfile.ZipFile(sys.argv[1]); print("\n".join(z.read(n).decode("utf-8", "replace") for n in z.namelist()))' "$1"; }
zip_names() { python3 -c 'import sys, zipfile; print("\n".join(zipfile.ZipFile(sys.argv[1]).namelist()))' "$1"; }

logs=$work/logs
compact pass "$logs"
first=$last
check '[[ $(cat "$work/compact_code") == 0 ]]' 'the compact run exits 0 for a passing test'
check '[[ $(wc -l <"$work/terminal") -le 25 ]]' 'the terminal stays short'
check '! grep -q -e "Building CXX" -e "PASS: assertion" -e "configure noise" "$work/terminal"' 'no build or assertion line reaches the terminal'
check '[[ $(grep -c "^Share this file:" "$work/terminal") == 1 && $(tail -n 1 "$work/terminal") == "$first/crackdown-validation.zip" ]]' 'the share file is announced once, with its absolute path last'
check 'grep -q "\[150/300\] Building CXX object noise150.o" "$first/validation.log" && grep -q "PASS: assertion 250" "$first/validation.log"' 'validation.log keeps the build and test output'
check 'grep -q "negative test: expected error from stderr" "$first/validation.log"' 'validation.log keeps the intentional stderr output'
names=$(zip_names "$first/crackdown-validation.zip")
for entry in validation.log summary.txt summary.json environment.txt commands.txt manifest.txt; do
    check "grep -qx $entry <<<\"\$names\"" "the share file holds $entry"
done
text=$(zip_text "$first/crackdown-validation.zip")
check '! grep -q "env-secret-7q" <<<"$text"' 'the share file does not hold the secret the test printed'

compact testfail "$logs"
check '[[ $(cat "$work/compact_code") == 1 && -f $last/crackdown-validation.zip ]]' 'a failing run writes its share file and exits 1'
check 'grep -q "x_tests" "$last/summary.txt" && grep -q "FAIL" "$work/terminal"' 'the failure is named in the report'
check '[[ $last != "$first" && -f $first/crackdown-validation.zip ]]' 'a second run does not overwrite the first share file'

compact blocked "$logs"
check '[[ $(cat "$work/compact_code") == 2 && -f $last/crackdown-validation.zip ]] && grep -q "^SDK INTERNAL TEST BLOCKED" "$last/summary.txt"' 'a blocked run exits 2 and writes its share file'

compact builderror "$logs"
check '[[ $(cat "$work/compact_code") == 1 ]] && grep -q "error: use of undeclared identifier" "$work/terminal"' 'a build error is shown in the compact report'

echo "sdk_internal_runner tests: $checks checks, $failures failed"
((failures == 0))

#!/usr/bin/env bash
# tools/_diagnostics.sh: the kind of diagnostic a line of output is, the counterpart of tests/diagnostics_tests.ps1, and the
# four counts of a compact run on a synthetic step.
set -uo pipefail
root=$(cd -- "${1:-$(dirname -- "$0")/..}" && pwd)
# shellcheck source=../tools/_diagnostics.sh
. "$root/tools/_diagnostics.sh"
# shellcheck source=../tools/_validation.sh
. "$root/tools/_validation.sh"

checks=0 failures=0
check() {
    checks=$((checks + 1))
    if ! eval "$1"; then failures=$((failures + 1)); echo "FAIL $2"; fi
}
kind() { diagnostic_kind "$1" "${2:-Compile}"; printf '%s' "$diagnostic_result"; }

check '[[ $(kind "src/a.cpp:12:5: warning: unused variable [-Wunused-variable]") == compiler ]]' 'a clang warning is a compiler warning'
check '[[ $(kind "clang: warning: argument unused during compilation: -fprofile-use") == compiler ]]' 'a driver warning is a compiler warning'
check '[[ $(kind "lld-link: warning: locally defined symbol imported: x [LNK4217]") == linker ]]' 'an lld-link warning is a linker warning'
check '[[ $(kind "ld.lld: warning: duplicate symbol") == linker ]]' 'an ld.lld warning is a linker warning'
check '[[ $(kind "/usr/bin/ld: warning: x.o: missing .note.GNU-stack section") == linker ]]' 'a GNU ld warning is a linker warning'
check '[[ $(kind "warning: LNK4099: PDB not found") == linker ]]' 'a bare LNK number marks a linker warning'
catch2='tests/unit/gpu/spirv_translation_benchmark_test.cpp:63: warning:'
check '[[ $(kind "$catch2" Benchmark) == benchmark ]]' 'a Catch2 message during the benchmarks is a benchmark diagnostic'
check '[[ $(kind "tests\\unit\\gpu\\x_test.cpp(63): warning:" Benchmark) == benchmark ]]' 'the Windows form of it too'
check '[[ $(kind "$catch2" Tests) == runtime ]]' 'a Catch2 message of a running test is a runtime diagnostic'
check '[[ $(kind "$catch2" Compile) == runtime ]]' 'a Catch2 message is never a compiler warning'
check '[[ $(kind "a.cpp:3:1: warning: x" Benchmark) == benchmark ]]' 'text of another program during the benchmarks is not a compiler warning'
check '[[ $(kind "sdk: warning: texture cache is cold" Tests) == runtime ]]' 'a warning printed by a running test is a runtime diagnostic'
check '[[ $(kind "lld-link: warning: x [LNK4217]" Tests) == linker ]]' 'a linker warning stays one in any phase'
banner='* WARNING: XML failed validation against built-in DTD *'
check '[[ -z $(kind "$banner") && -z $(kind "$banner" Tests) ]]' 'the boxed banner of wayland-scanner is no compiler warning'
check '[[ $(kind "src/WARNING: x.cpp:1:1: warning: unused") == compiler ]]' 'a real warning that mentions WARNING stays a compiler warning'
check '[[ -z $(kind "  old: PS FSI generic: 32714 words, 163 calls" Benchmark) ]]' 'the text under a Catch2 message is no diagnostic'
check '[[ -z $(kind "Building CXX object warning_helper.cpp.obj") ]]' 'a file named after warnings is no diagnostic'
check '[[ -z $(kind "[1/9] Linking CXX executable x.exe") ]]' 'an ordinary build line is no diagnostic'

work=$(mktemp -d "${TMPDIR:-/tmp}/crackdown-diagnostics-tests-XXXXXX")
trap 'case $work in "${TMPDIR:-/tmp}"/crackdown-diagnostics-tests-?*) rm -rf -- "$work" ;; esac' EXIT
export CRACKDOWN_PROGRESS=0
unset CI NO_COLOR
mixed() {
    printf '[1/3] Building CXX object a.o\nsrc/a.cpp:12:5: warning: unused variable [-Wunused-variable]\n'
    printf 'lld-link: warning: locally defined symbol imported: foo [LNK4217]\n'
    printf 'benchmark name                       samples       iterations    est run time\n'
    printf 'tests/unit/gpu/x_test.cpp:63: warning:\n  old: 32714 words\ntests/unit/gpu/x_test.cpp:64: warning:\n  new: 29806 words\n'
    printf '@@crackdown-plan|1\nx_tests.cpp:9: warning:\n  a check printed a warning\n@@crackdown-result|linux|passed|1|x_tests||\n'
}
(
    validation_start 'SDK benchmarks' 'run-sdk-benchmarks.sh' "$work/logs" >"$work/terminal"
    validation_step LINUX Benchmarks 60 benchmark.log mixed >>"$work/terminal"
    validation_finish >>"$work/terminal" || true
)
summary=$work/logs/latest/summary.txt
check 'grep -q "Compiler warnings: 1" "$summary"' 'a compile warning is a compiler warning'
check 'grep -q "Diagnostics: linker warnings 1 | benchmark diagnostics 2 | runtime diagnostics 1" "$summary"' 'linker warnings, Catch2 benchmark messages and test warnings are counted apart'
check 'grep -q "\"diagnostics\":{\"compiler\":1,\"linker\":1,\"benchmark\":2,\"runtime\":1}" "$work/logs/latest/summary.json"' 'summary.json has the four counts'
check 'grep -q "x_test.cpp:63: warning:" "$work/logs/latest/validation.log"' 'every diagnostic stays in the log'

if ((failures)); then echo "diagnostics tests: $checks checks, $failures failed"; exit 1; fi
echo "diagnostics tests: $checks checks, 0 failed"

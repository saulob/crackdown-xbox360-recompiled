#!/usr/bin/env bash
# tools/_benchmark.sh, tools/run-sdk-benchmarks.sh and the monolithic object copies on a small CMake fixture, in a
# temporary folder: no SDK workspace is configured or built, no benchmark runs, no window.
set -uo pipefail
root=$(cd -- "${1:-$(dirname -- "$0")/..}" && pwd)
# shellcheck source=../tools/_benchmark.sh
. "$root/tools/_benchmark.sh"

checks=0 failures=0
check() {
    checks=$((checks + 1))
    if ! eval "$1"; then failures=$((failures + 1)); echo "FAIL $2"; fi
}

work=$(mktemp -d "${TMPDIR:-/tmp}/crackdown-benchmark-tests-XXXXXX")
trap 'case $work in "${TMPDIR:-/tmp}"/crackdown-benchmark-tests-?*) rm -rf -- "$work" ;; esac' EXIT
commit=0a5135fadf3befbf7782a7417cef68c730c5b443
since=$(date -u -d '5 minutes ago' +%Y%m%d%H%M%S)
now=$(date -u +%Y-%m-%dT%H:%M:%SZ)
header='schema,test_case,benchmark,samples,iterations,mean_ns,mean_low_ns,mean_high_ns,config,commit,sdk_version,compiler,os,os_version,arch,cpu,logical_cores,memory_mb,run_utc'
row() { printf '%s,"%s","%s",100,10,%s,%s,%s,%s,%s,%s,clang 22,Linux,6.0,x86_64,"Test CPU",16,32768,%s\n' "$1" "$2, with comma" "$3" "$4" "$5" "$6" "${7:-Release}" "${8:-0a5135f}" "${9:-0.15.0}" "${10:-$now}"; }
csv() { { echo "$header"; cat; } >"$work/$1"; }

row 2 'Shared memory' 'valid range' 80 75 85 | csv good.csv
check '[ -z "$(benchmark_csv_problems "$work/good.csv" 0.15.0 $commit $since)" ]' 'a complete Release CSV of the right SDK is accepted'
row 1 'Shared memory' 'valid range' 80 75 85 Release 0a5135f 0.15.0 | csv schema1.csv
check '[ -z "$(benchmark_csv_problems "$work/schema1.csv" 0.15.0 $commit $since)" ]' 'schema 1 (the kept v0.14 CSV) is still read'
check 'benchmark_csv_problems "$work/missing.csv" 0.15.0 $commit $since | grep -q "does not exist"' 'a CSV that does not exist is refused'
: >"$work/empty.csv"
check 'benchmark_csv_problems "$work/empty.csv" 0.15.0 $commit $since | grep -q "is empty"' 'an empty CSV is refused'
echo "$header" >"$work/header.csv"
check 'benchmark_csv_problems "$work/header.csv" 0.15.0 $commit $since | grep -q "no benchmark rows"' 'a header with no rows is refused'
row 3 'Case' 'x' 80 75 85 | csv schema3.csv
check 'benchmark_csv_problems "$work/schema3.csv" 0.15.0 $commit $since | grep -q "schema 3"' 'an unknown schema is refused'
row 2 'Case' 'x' abc 1 2 | csv nan.csv
check 'benchmark_csv_problems "$work/nan.csv" 0.15.0 $commit $since | grep -q "no positive result"' 'a result that is not a number is refused'
row 2 'Case' 'x' 50 60 70 | csv inverted.csv
check 'benchmark_csv_problems "$work/inverted.csv" 0.15.0 $commit $since | grep -q "outside its interval"' 'a mean outside its interval is refused'
row 2 'Case' 'x' 80 75 85 Debug | csv debug.csv
check 'benchmark_csv_problems "$work/debug.csv" 0.15.0 $commit $since | grep -q "not Release"' 'a Debug CSV is refused'
check 'benchmark_csv_problems "$work/good.csv" 0.14.0 $commit $since | grep -q "expected 0.14.0"' 'a CSV of another SDK version is refused'
check 'benchmark_csv_problems "$work/good.csv" 0.15.0 54dc932a01b044847f022810a6abbb9d4f8ca4d4 $since | grep -q "from commit"' 'a CSV of another commit is refused'
row 2 'Case' 'x' 80 75 85 Release 0a5135f 0.15.0 2020-01-01T00:00:00Z | csv old.csv
check 'benchmark_csv_problems "$work/old.csv" 0.15.0 $commit $since | grep -q "before this run started"' 'a CSV older than the run is refused'

check '! grep -qi "allow-multiple-definition\|force:multiple\|ignore:4217" "$root/tools/run-sdk-benchmarks.sh" "$root/tools/_benchmark.sh" "$root/tools/run-sdk-internal-test.sh" "$root"/tests/sdk_internal/*.cmake' 'no linker option forces multiple definitions or hides a warning'
check 'grep -q "unit_tests_objects.cmake" "$root/tools/run-sdk-benchmarks.sh" && ! grep -q "STACK\|_stack_name" "$root/tools/run-sdk-benchmarks.sh"' 'the Linux runner measures the pinned SDK with the object copies'

if command -v cmake >/dev/null && compiler=$(command -v clang++ || command -v c++); then
    fixture=$work/mono
    mkdir -p "$fixture/src/ui/overlay" "$fixture/src/xam" "$fixture/src/app"
    printf 'cmake_minimum_required(VERSION 3.25)\nproject(monofixture CXX)\nadd_subdirectory(src/app)\nadd_subdirectory(src/ui)\nadd_subdirectory(src/xam)\nadd_executable(unit_tests main.cpp $<TARGET_OBJECTS:rexapp-objects> $<TARGET_OBJECTS:rexui-objects> $<TARGET_OBJECTS:rexxam-objects>)\n' >"$fixture/CMakeLists.txt"
    printf 'add_library(rexapp-objects OBJECT app.cpp)\nset_source_files_properties(app.cpp PROPERTIES COMPILE_DEFINITIONS APP_SOURCE_FLAG=2)\n' >"$fixture/src/app/CMakeLists.txt"
    printf '#ifndef APP_SOURCE_FLAG\n#error the copy lost a source definition\n#endif\nint AppValue() { return 40 + APP_SOURCE_FLAG; }\n' >"$fixture/src/app/app.cpp"
    echo 'add_library(rexui-objects OBJECT overlay/image_decode.cpp)' >"$fixture/src/ui/CMakeLists.txt"
    echo 'add_library(rexxam-objects OBJECT xam_user.cpp)' >"$fixture/src/xam/CMakeLists.txt"
    printf '#ifdef STB_IMAGE_STATIC\nstatic\n#endif\nint stbi_failure_reason() { return 1; }\nint ui_use() { return stbi_failure_reason(); }\n' >"$fixture/src/ui/overlay/image_decode.cpp"
    printf 'int stbi_failure_reason() { return 2; }\nint xam_use() { return stbi_failure_reason(); }\n' >"$fixture/src/xam/xam_user.cpp"
    printf 'int AppValue();\nint ui_use();\nint xam_use();\nint main() { return AppValue() == 42 && ui_use() + xam_use() == 3 ? 0 : 1; }\n' >"$fixture/main.cpp"
    build_fixture() { cmake -S "$fixture" -B "$fixture/$1" "-DCMAKE_CXX_COMPILER=$compiler" -DCMAKE_EXPORT_COMPILE_COMMANDS=ON "${@:2}" >/dev/null 2>&1 && cmake --build "$fixture/$1" 2>&1; }
    check '! build_fixture without >"$work/without.log" && grep -qi "multiple definition\|duplicate symbol" "$work/without.log"' 'two object libraries that both define stbi_* do not link without the copies'
    check 'build_fixture with "-DCMAKE_PROJECT_INCLUDE=$root/tests/sdk_internal/unit_tests_objects.cmake" >"$work/with.log"; [ -x "$fixture/with/unit_tests" ] && ! grep -qi warning "$work/with.log"' 'with the copies unit_tests links with one stb_image and no warning'
    check '"$fixture/with/unit_tests"' 'the program built from the copies calls the app and both stb users correctly'
    check '[ "$(grep -c "STB_IMAGE_STATIC" "$fixture/with/compile_commands.json")" = 1 ] && grep "STB_IMAGE_STATIC" "$fixture/with/compile_commands.json" | grep -q "rexui-objects-monolithic"' 'only the test copy of image_decode.cpp is file-local; the shipped object keeps its stb_image'
else
    echo 'SKIP: no cmake or C++ compiler, the monolithic object fixture was not built'
fi

# grep -q ends a pipeline early, which pipefail would count as a failure of the program that was reading.
set +o pipefail

# The arguments of the runner are checked before any workspace is read.
check '[ "$(bash "$root/tools/run-sdk-benchmarks.sh" --repeat 0 2>&1 | head -n 1)" = "ERROR: --repeat takes 1 to 20" ]' '--repeat 0 is refused'
check 'bash "$root/tools/run-sdk-benchmarks.sh" --repeat 21 2>&1 | grep -q "takes 1 to 20"' '--repeat above 20 is refused'
check 'bash "$root/tools/run-sdk-benchmarks.sh" --affinity bogus 2>&1 | grep -q "auto, pcores or none"' 'an unknown --affinity is refused'

# The build identity and the record of a run (tools/benchmark_env.py), on a synthetic ninja file.
if command -v python3 >/dev/null 2>&1; then
    env_py="$root/tools/benchmark_env.py"
    base='-march=x86-64-v2 -ffile-prefix-map=/one=. -O3 -DNDEBUG -std=c++23 -ffp-model=strict -Werror'
    pch='-Xclang -include-pch -Xclang /one/out/pch/cmake_pch.hxx.pch'
    block() { printf 'build %s: CXX_COMPILER__%s_unscanned_%s /sdk/src/%s | dep\n  DEFINES = %s\n  FLAGS = %s\n\n' "${6:-$1.dir/${2##*/}.obj}" "$1" "${5:-Release}" "$2" "$3" "$4"; }
    { block rexapp-objects app/a.cpp '-DNOMINMAX' "$base $pch"
      block rexapp-objects-monolithic app/a.cpp '-DNOMINMAX -DREX_BUILDING_KERNEL' "$base $pch"
      block rexbase base/b.cpp '' "$base"
      block rexbase base/b.cpp '' '-O0 -g -emit-pch' Release rexbase/cmake_pch.hxx.pch
      block rexbase base/b.cpp '-DDEBUGONLY' '-O0 -g' Debug
      block TracyClient tracy/t.cpp '-DTRACY_ENABLE' "$base"; } >"$work/good.ninja"
    jsonfield() { python3 -c 'import json, sys; v = json.load(sys.stdin)[sys.argv[1]]; print(v if not isinstance(v, list) else ";".join(v))' "$1"; }
    ident=$(python3 "$env_py" identity "$work/good.ninja")
    check '[ "$(jsonfield equivalent <<<"$ident")" = True ] && [ "$(jsonfield commands <<<"$ident")" = 4 ] && [ "$(jsonfield copies <<<"$ident")" = 1 ]' 'a copy that differs only by the owner macros is equivalent, and the pch and the Debug objects are not counted'
    check '[ "$(jsonfield optimization <<<"$ident")" = "-DNDEBUG -O3 -ffp-model=strict -march=x86-64-v2" ] && [ -z "$(jsonfield instrumentation <<<"$ident")" ]' 'the optimisation tokens are the release ones and the Tracy library is not instrumentation of the SDK'
    sed 's|/one|/another/place|g' "$work/good.ninja" >"$work/moved.ninja"
    check '[ "$(python3 "$env_py" identity "$work/moved.ninja" | jsonfield flags_hash)" = "$(jsonfield flags_hash <<<"$ident")" ]' 'the hash does not depend on the build folder'
    sed 's|-O3|-O1|g' "$work/good.ninja" >"$work/slower.ninja"
    check '[ "$(python3 "$env_py" identity "$work/slower.ninja" | jsonfield flags_hash)" != "$(jsonfield flags_hash <<<"$ident")" ]' 'another optimisation level changes the hash'
    { block rexapp-objects app/a.cpp '-DNOMINMAX' "$base"; block rexapp-objects-monolithic app/a.cpp '-DNOMINMAX' "${base/-O3/-O1}"; } >"$work/flags.ninja"
    { block rexapp-objects app/a.cpp '-DNOMINMAX' "$base"; block rexapp-objects-monolithic app/a.cpp '-DNOMINMAX' "$base -x c++"; } >"$work/language.ninja"
    check 'python3 "$env_py" identity "$work/language.ninja" | jsonfield problems | grep -q "(+-x +c++)"' 'an explicit language flag on the copy is named in the problem'
    { block rexapp-objects app/a.cpp '' '-O3 -DNDEBUG'; block rexapp-objects-monolithic app/a.cpp '' '-DNDEBUG -O3'; } >"$work/order.ninja"
    check 'python3 "$env_py" identity "$work/order.ninja" | jsonfield problems | grep -q "same flags in another order"' 'the same flags in another order are reported as such'
    check '[ "$(python3 "$env_py" identity "$work/flags.ninja" | jsonfield equivalent)" = False ] && python3 "$env_py" identity "$work/flags.ninja" | jsonfield problems | grep -q "other flags"' 'a copy compiled with other flags is not equivalent'
    { block rexapp-objects app/a.cpp '-DNOMINMAX' "$base"; block rexapp-objects-monolithic app/a.cpp '-DNOMINMAX -DSOMETHING_ELSE' "$base"; } >"$work/define.ninja"
    check 'python3 "$env_py" identity "$work/define.ninja" | jsonfield problems | grep -q "SOMETHING_ELSE"' 'a copy with another definition is not equivalent'
    { block rexapp-objects app/a.cpp '' "$base"; block rexapp-objects app/b.cpp '' "$base"; block rexapp-objects-monolithic app/a.cpp '' "$base"; } >"$work/missing.ninja"
    check 'python3 "$env_py" identity "$work/missing.ninja" | jsonfield problems | grep -q "does not compile b.cpp"' 'a copy that does not compile a source of its original is not equivalent'
    block rexbase base/b.cpp '-DTRACY_ENABLE' "$base -fsanitize=address" >"$work/traced.ninja"
    check 'python3 "$env_py" identity "$work/traced.ninja" | jsonfield instrumentation | grep -q "TRACY_ENABLE" && python3 "$env_py" identity "$work/traced.ninja" | jsonfield instrumentation | grep -q "fsanitize=address"' 'Tracy and sanitizers in the SDK code are reported'
    : >"$work/none.ninja"
    check 'python3 "$env_py" identity "$work/none.ninja" | jsonfield problems | grep -q "no compile commands"' 'no compile commands is a problem, not a pass'

    row 2 'Shared memory' 'valid range' 80 75 85 | csv rec.csv
    printf '<?xml version="1.0"?>\n<Catch2TestRun name="unit_tests" rng-seed="987654" xml-format-version="3">\n' >"$work/rec.xml"
    python3 "$env_py" record --out "$work/rec.environment.json" --csv "$work/rec.csv" --xml "$work/rec.xml" --sdk-version 0.15.0 --sdk-commit "$commit" \
        --series "$(printf 'b%.0s' $(seq 64))" --affinity none --affinity-reason 'not requested' --ninja "$work/good.ninja" --repeat 3 --started "$now"
    rec() { jsonfield "$1" <"$work/rec.environment.json"; }
    check '[ "$(rec seed)" = 987654 ] && [ "$(rec samples)" = 100 ] && [ "$(rec compiler)" = "clang 22" ] && [ "$(rec repeat)" = 3 ]' 'the seed, the samples, the compiler and the repeat count are recorded'
    check '[ "$(rec sdk_commit)" = "$commit" ] && [ "$(rec affinity)" = none ] && [ "$(rec flags_hash)" = "$(jsonfield flags_hash <<<"$ident")" ] && [ "$(rec harness_equivalent)" = True ]' 'the SDK, the affinity and the build identity are recorded'
    check '[ -n "$(rec cpu)" ] && [ -n "$(rec power_plan)" ] && [ -n "$(rec topology)" ] && [ "$(rec load_percent_start)" -ge -1 ]' 'the machine is recorded'
else
    echo 'SKIP: no python3, the build identity and the record were not tested'
fi

echo "sdk_benchmark_runner_tests: $((checks - failures)) of $checks checks passed"
((failures == 0))

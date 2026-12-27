#!/usr/bin/env bash
# tools/check-elf-abi.sh and the failure it guards against (issue #39): an executable and a shared library compiled
# against different libstdc++ releases share one std::format vtable, and a "{}" message the library formats crashes
# even though only a C string crosses the boundary. The library filters by level first, as rex::log does, so the
# levels at or above the threshold crash and log_level=error hides it only while nothing logs an error. Then the Linux
# builds present in this checkout.
set -uo pipefail
root=$(cd -- "${1:-$(dirname -- "$0")/..}" && pwd)
checker="$root/tools/check-elf-abi.sh"

checks=0 failures=0
check() {
    checks=$((checks + 1))
    if ! eval "$1"; then failures=$((failures + 1)); echo "FAIL $2"; fi
}

cxx=$(command -v clang++-20 || command -v clang++ || true)
cc=$(command -v clang-20 || command -v clang || true)
[[ -n $cxx && -n $cc ]] || { echo "FAIL clang/clang++ not found"; exit 1; }

work=$(mktemp -d "${TMPDIR:-/tmp}/crackdown-elf-abi-tests-XXXXXX")
trap 'case $work in "${TMPDIR:-/tmp}"/crackdown-elf-abi-tests-?*) rm -rf -- "$work" ;; esac' EXIT
cd "$work" || exit 1

# The checker on two libraries that export one weak data symbol at different sizes, then at the same size.
printf '__attribute__((weak)) const char fixture_table[24] = {1};\n' > small.c
printf '__attribute__((weak)) const char fixture_table[40] = {1};\n' > large.c
for name in small large; do "$cc" -shared -fPIC -o "lib$name.so" "$name.c"; done
cp libsmall.so libsmall2.so
bash "$checker" libsmall.so liblarge.so >checker.out 2>&1; code=$?
check '[[ $code -eq 1 ]]' 'two sizes of one weak data symbol fail the check'
check 'grep -q "fixture_table: libsmall.so 24, liblarge.so 40" checker.out' 'the report names the symbol, the modules and the sizes'
bash "$checker" libsmall.so libsmall2.so >checker.out 2>&1; code=$?
check '[[ $code -eq 0 ]] && grep -q "1 data symbol(s) defined in more than one" checker.out' 'equal sizes pass'
bash "$checker" libsmall.so missing.so >/dev/null 2>&1; code=$?
check '[[ $code -eq 2 ]]' 'a missing file is an input error, not a pass'

# The kernel's export table must point to its own VdSwap, even when the executable hooks it.
cat > kernel.c <<'EOF'
int __imp__VdSwap(void) { return 1; }
int (*kernel_swap)(void) = __imp__VdSwap;
EOF
cat > hook.c <<'EOF'
extern int (*kernel_swap)(void);
__attribute__((visibility(VIS))) int __imp__VdSwap(void) { return 0; }
int main(void) { return kernel_swap() == 1 ? 0 : 1; }
EOF
"$cc" -shared -fPIC -o librexkernel.so kernel.c || exit 1
for vis in default hidden; do
    "$cc" -DVIS="\"$vis\"" -o crackdown hook.c -L. -lrexkernel '-Wl,-rpath,$ORIGIN' || exit 1
    ./crackdown; actual=$?
    bash "$checker" crackdown librexkernel.so >swap.txt 2>&1; predicted=$?
    if [[ $vis == default ]]; then
        check '[[ $actual -eq 1 && $predicted -eq 1 ]] && grep -q __imp__VdSwap swap.txt' 'reject an interposing VdSwap hook'
    else
        check '[[ $actual -eq 0 && $predicted -eq 0 ]]' 'allow a hidden hook and the kernel export'
    fi
done

# The real mechanism with two installed GCC releases that ship <format>: oldest for the executable, newest for the
# library. Built with the same release, the pair must run at every level.
releases=()
for dir in /usr/lib/gcc/x86_64-linux-gnu/*; do
    release=${dir##*/}
    [[ $release =~ ^[0-9]+$ && $release -ge 13 && -f $dir/crtbeginS.o && -f /usr/include/c++/$release/format ]] &&
        releases+=("$release")
done
mapfile -t releases < <(printf '%s\n' ${releases[@]+"${releases[@]}"} | sort -n)
cat > producer.cpp <<'EOF'
#include <cstdio>
#include <format>
#include <string>
static int g_threshold = 0;
extern "C" __attribute__((visibility("default"))) void ProducerSetThreshold(int level) { g_threshold = level; }
extern "C" __attribute__((visibility("default"))) void ProducerLog(int level, const char* text) {
  if (level < g_threshold) return;
  const std::string line = std::format("{}", std::string(text));
  std::fwrite(line.data(), 1, line.size(), stdout);
  std::fputc('\n', stdout);
}
// As the GPU plugin's shader disassembly, which formats whatever the log level is.
extern "C" __attribute__((visibility("default"))) size_t ProducerDirectFormat(const char* text) {
  return std::format("{}", std::string(text)).size();
}
EOF
cat > consumer.cpp <<'EOF'
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <string>
#include <string_view>
#include <dlfcn.h>
#include <sys/prctl.h>
#include <unistd.h>
extern "C" void ProducerSetThreshold(int level);
extern "C" size_t ProducerDirectFormat(const char* text);
extern "C" void ProducerLog(int level, const char* text);
// A crash must end the process here: a core dump would leave the temporary folder (WSL keeps it on Windows).
static void ExitOnFault(int signal) { _exit(128 + signal); }
int main(int argc, char** argv) {
  prctl(PR_SET_DUMPABLE, 0);
  for (int signal : {SIGSEGV, SIGBUS, SIGILL}) std::signal(signal, ExitOnFault);
  const int threshold = std::atoi(argv[1]);
  const int most_severe = std::atoi(argv[2]);
  ProducerSetThreshold(threshold);
  const std::string own = std::format("{}", std::string(8, 'e'));
  const std::string driver = "Vulkan Info (General, ID 0): " + std::string(3000, 'm') + " {} {{";
  for (int level = 0; level <= most_severe; ++level) ProducerLog(level, driver.c_str());
  const std::string_view direct = argc > 3 ? argv[3] : "";
  if (direct == "direct") ProducerDirectFormat(driver.c_str());
  if (direct == "late") {
    void* late = dlopen("./liblate.so", RTLD_NOW | RTLD_LOCAL);
    auto* format = late ? reinterpret_cast<size_t (*)(const char*)>(dlsym(late, "ProducerDirectFormat")) : nullptr;
    if (format == nullptr) return 2;
    format(driver.c_str());
  }
  std::printf("done %zu\n", own.size());
  return 0;
}
EOF
late() {  # LIB_RELEASE NAME: adds NAME/liblate.so, loaded only after the consumer started
    "$cxx" -std=c++23 -O2 -fPIC -shared "--gcc-install-dir=/usr/lib/gcc/x86_64-linux-gnu/$1" -o "$2/liblate.so" producer.cpp
}
pair() {  # EXE_RELEASE LIB_RELEASE NAME: builds NAME/consumer on NAME/libproducer.so
    mkdir -p "$3"
    "$cxx" -std=c++23 -O2 -fPIC -shared "--gcc-install-dir=/usr/lib/gcc/x86_64-linux-gnu/$2" -o "$3/libproducer.so" producer.cpp &&
        "$cxx" -std=c++23 -O2 "--gcc-install-dir=/usr/lib/gcc/x86_64-linux-gnu/$1" -o "$3/consumer" consumer.cpp \
            -L"$3" -lproducer "-Wl,-rpath,\$ORIGIN" -ldl
}
run_pair() { (cd "$1" && ./consumer "$2" "$3" ${4:-} >out.txt 2>&1); }  # NAME THRESHOLD MOST_SEVERE (0 trace .. 4 error) [direct|late]
level_names=(trace debug info warn error)
if [[ ${#releases[@]} -ge 2 ]]; then
    old=${releases[0]} new=${releases[-1]}
    if pair "$old" "$old" same && pair "$old" "$new" mixed && pair "$old" "$old" lazy && late "$old" same && late "$new" lazy; then
        run_pair same 0 4; code=$?
        check '[[ $code -eq 0 ]] && grep -q "^done 8$" same/out.txt' "libstdc++ $old on both sides runs at every level"
        check '[[ $(grep -c "^Vulkan Info (General, ID 0): m*m {} {{$" same/out.txt) -eq 5 ]]' \
            'trace, debug, info, warn and error messages arrive verbatim, braces included'
        bash "$checker" same/consumer same/libproducer.so >/dev/null 2>&1; code=$?
        check '[[ $code -eq 0 ]]' "the checker passes libstdc++ $old on both sides"
        for mode in direct late; do
            run_pair same 4 3 "$mode"; code=$?
            check '[[ $code -eq 0 ]] && grep -q "^done 8$" same/out.txt' "libstdc++ $old everywhere: a $mode std::format runs"
        done
        bash "$checker" mixed/consumer mixed/libproducer.so >mixed/check.txt 2>&1; predicted=$?
        if [[ $old -eq 13 && $new -ge 14 ]]; then
            check '[[ $predicted -eq 1 ]] && grep -q "_Seq_sink" mixed/check.txt' "the checker reports the std::format sink vtable of $old against $new"
            for threshold in 0 1 2 3; do
                run_pair mixed "$threshold" 3; code=$?
                check '[[ $code -eq 139 ]]' "threshold ${level_names[threshold]}: the first enabled message dies on SIGSEGV, as issue #39 did"
            done
            run_pair mixed 4 3; code=$?
            check '[[ $code -eq 0 ]] && grep -q "^done 8$" mixed/out.txt' 'threshold error with trace..warn messages runs: the log_level=error workaround'
            run_pair mixed 4 4; code=$?
            check '[[ $code -eq 139 ]]' 'threshold error still dies on an error message'
            run_pair mixed 4 3 direct; code=$?
            check '[[ $code -eq 139 ]]' 'threshold error does not cover a std::format outside the logger: the guest launch crash'
            run_pair lazy 0 4; code=$?
            check '[[ $code -eq 0 ]]' 'a mismatched module that is not loaded yet leaves the launcher phase running'
            run_pair lazy 4 3 late; code=$?
            check '[[ $code -eq 139 ]]' 'the mismatched module dies once it is loaded after startup'
            bash "$checker" lazy/consumer lazy/libproducer.so lazy/liblate.so >lazy/check.txt 2>&1; code=$?
            check '[[ $code -eq 1 ]] && grep -q "liblate.so 40" lazy/check.txt' 'the checker names the late module'
        else
            run_pair mixed 0 4; code=$?
            check '[[ ( $predicted -eq 1 && $code -ne 0 ) || ( $predicted -eq 0 && $code -eq 0 ) ]]' \
                "the checker predicts the run of $old against $new"
        fi
    else
        failures=$((failures + 1)); echo "FAIL the fixture pair did not build with libstdc++ $old and $new"
    fi
else
    echo "toolchain reproduction skipped: needs two GCC installs of release 13 or later with <format> (found: ${releases[*]:-none})"
fi

# The Linux builds of this checkout, when present: the executable and the ReXGlue libraries staged beside it.
for build in "$root"/out/build/linux-amd64-* ${UB_WORK:+"$UB_WORK"/build/linux-amd64-*}; do
    [[ -f $build/crackdown ]] || continue
    libs=("$build"/lib*.so*)
    bash "$checker" "$build/crackdown" "${libs[@]}" >"$work/build.txt" 2>&1; code=$?
    check '[[ $code -eq 0 ]]' "${build##*/}: crackdown and its ReXGlue libraries agree ($(tail -n 1 "$work/build.txt"))"
done

if ((failures)); then echo "ELF ABI tests: $checks checks, $failures failed"; exit 1; fi
echo "ELF ABI tests: $checks checks, 0 failed"

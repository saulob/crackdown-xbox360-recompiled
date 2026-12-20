#!/usr/bin/env bash
# The Linux release path: the AppDir scan (tools/check-appdir-files.sh), the wayland-scanner wrapper, the one-configuration
# runtime stamp (tools/build-patched-rexruntime.sh) and the way package-linux.sh reuses the build. Everything happens in a
# temporary folder; nothing is built, downloaded or started.
set -uo pipefail
root=$(cd -- "${1:-$(dirname -- "$0")/..}" && pwd)

checks=0 failures=0
check() {
    checks=$((checks + 1))
    if ! eval "$1"; then failures=$((failures + 1)); echo "FAIL $2"; fi
}

work=$(mktemp -d "${TMPDIR:-/tmp}/crackdown-release-hardening-XXXXXX")
trap 'case $work in "${TMPDIR:-/tmp}"/crackdown-release-hardening-?*) rm -rf -- "$work" ;; esac' EXIT
[[ -d $work && $work != / && $work != "$root"* ]] || exit 1

scan="$root/tools/check-appdir-files.sh"
tool="$root/tools/build-patched-rexruntime.sh"
wrapper="$root/tools/wayland-scanner-compat.sh"

new_appdir() {  # NAME: an AppDir that holds only what a release holds
    local dir="$work/$1"
    mkdir -p "$dir/usr/bin/fonts" "$dir/usr/lib"
    printf '\177ELF crackdown [GUEST_FAULT] crash report bug report\n' >"$dir/usr/bin/crackdown"
    printf '\177ELF librexbase\n' >"$dir/usr/bin/librexbase.so"
    printf 'font\n' >"$dir/usr/bin/fonts/font.ttf"
    echo "$dir"
}
scan_fails() {  # APPDIR PATTERN [PATH...]
    local dir=$1 pattern=$2 out
    shift 2
    out=$(bash "$scan" "$dir" "$@" 2>&1) && return 1
    [[ $out == *"$pattern"* ]]
}

# --- the AppDir scan
clean=$(new_appdir clean)
check 'bash "$scan" "$clean" /nowhere/else >/dev/null 2>&1' 'a clean AppDir passes, and the permanent crash and bug report text is not a marker'

marked=$(new_appdir marked)
printf 'x DEBUG_SAULO y' >>"$marked/usr/bin/crackdown"
check 'scan_fails "$marked" "DEBUG_SAULO marker in file: usr/bin/crackdown"' 'DEBUG_SAULO in the executable is refused'

library=$(new_appdir library)
printf 'a [DEBUG_SAULO] trace' >>"$library/usr/bin/librexbase.so"
check 'scan_fails "$library" "DEBUG_SAULO marker in file: usr/bin/librexbase.so"' 'DEBUG_SAULO in a distributed library is refused'

wide=$(new_appdir wide)
printf 'D\0E\0B\0U\0G\0_\0S\0A\0U\0L\0O\0' >>"$wide/usr/bin/crackdown"
check 'scan_fails "$wide" "DEBUG_SAULO marker in file: usr/bin/crackdown"' 'DEBUG_SAULO as UTF-16 is refused'

check '! scan_fails "$clean" x /nowhere/else' 'the scan does not invent problems'

local_path=$(new_appdir local_path)
printf 'built in /home/builder/project/src' >>"$local_path/usr/bin/crackdown"
check 'scan_fails "$local_path" "local path in file: usr/bin/crackdown" /home/builder/project' 'a local build folder in a file is refused'

wide_path=$(new_appdir wide_path)
printf 'S\0:\0\\\0r\0e\0p\0o\0.\0x\0' >>"$wide_path/usr/bin/crackdown"
check 'scan_fails "$wide_path" "local path in file: usr/bin/crackdown" "S:\\repo.x"' 'a local path as UTF-16 is refused'
check '! scan_fails "$wide_path" "local path" "S:\\repoAx"' 'a path is matched literally'

game=$(new_appdir game)
printf 'XEX2....' >"$game/usr/bin/data.bin"
check 'scan_fails "$game" "Xbox 360 package or executable: usr/bin/data.bin"' 'an Xbox 360 executable is refused by content'
touch "$game/usr/bin/Default.xex"
check 'scan_fails "$game" "forbidden name: usr/bin/Default.xex"' 'game data is refused by name'

windows=$(new_appdir windows)
printf 'MZ\220\0' >"$windows/usr/bin/crackdown.dll"
check 'scan_fails "$windows" "Windows binary: usr/bin/crackdown.dll"' 'a Windows binary is refused'

layers=$(new_appdir layers)
mkdir -p "$layers/usr/share/vulkan/implicit_layer.d"
printf '{}' >"$layers/usr/share/vulkan/implicit_layer.d/VkLayer_x.json"
check 'scan_fails "$layers" "RenderDoc or Vulkan layer file"' 'a Vulkan layer manifest is refused'

logs=$(new_appdir logs)
touch "$logs/usr/bin/session.log" "$logs/usr/bin/crash.dmp"
check 'scan_fails "$logs" "forbidden file type: usr/bin/session.log"' 'a log is refused'
check 'scan_fails "$logs" "forbidden file type: usr/bin/crash.dmp"' 'a crash dump is refused'

for name in crackdown_tu6 crackdown_tu6.exe save-versions .switch-0 title_update dlc-install-temp user_data cache logs settings.toml 4d5307dc \
  Default.xexp GameStrings_DLC.str; do
  forbidden=$(new_appdir "forbidden-$name")
  touch "$forbidden/usr/bin/$name"
  check 'scan_fails "$forbidden" "forbidden name: usr/bin/$name"' "a file named $name is refused"
done
for type in a.xex a.xexp a.str a.header a.iso a.dvd a.dff a.xwb a.xzp a.pdb a.tmp a.sav bug_reports_1 pipeline_cache.bin shader_cache.bin \
  settings.toml.bak a.foz a.vkcache; do
  typed=$(new_appdir "type-$type")
  touch "$typed/usr/bin/$type"
  check 'scan_fails "$typed" "forbidden file type: usr/bin/$type"' "a file of the kind $type is refused"
done
for tag in LIVE PIRS 'CON ' XEX2; do
  signed=$(new_appdir "signed-${tag// /_}")
  printf '%s....' "$tag" >"$signed/usr/bin/blob.bin"
  check 'scan_fails "$signed" "Xbox 360 package or executable: usr/bin/blob.bin"' "a file that starts with $tag is refused"
done
renderdoc=$(new_appdir renderdoc)
touch "$renderdoc/usr/lib/librenderdoc.so"
check 'scan_fails "$renderdoc" "RenderDoc or Vulkan layer file: usr/lib/librenderdoc.so"' 'a RenderDoc library is refused'
check '[[ $(bash "$scan" "$clean" 2>&1; echo $?) == 0 ]]' 'a clean AppDir prints nothing and exits 0 without local paths'

linked=$(new_appdir linked)
ln -s crackdown "$linked/usr/bin/alias"
check 'scan_fails "$linked" "symbolic link: usr/bin/alias"' 'a symbolic link is refused'
check '[[ $(bash "$scan" "$work/missing" 2>&1; echo $?) == *"is not a folder"* ]]' 'a missing AppDir is an error, not a pass'

# --- the wayland-scanner wrapper
fake="$work/fake-scanner"
cat >"$fake" <<'EOF'
#!/usr/bin/env bash
case "$1" in
  --version) echo "wayland-scanner 1.18.0" >&2; exit 0 ;;
  known) echo "generated code"
    echo "/sdl/wayland.xml:180: element interface: validity error : No declaration for attribute frozen of element interface" >&2
    echo "/sdl/wayland.xml:189: element event: validity error : No declaration for attribute type of element event" >&2
    echo "/sdl/wayland.xml:312: element entry: validity error : No declaration for attribute deprecated-since of element entry" >&2
    printf '%s\n' '*******************************************************' '*                                                     *' \
      '* WARNING: XML failed validation against built-in DTD *' '*                                                     *' \
      '*******************************************************' >&2
    exit 0 ;;
  unknown) echo "/sdl/x.xml:3: element request: validity error : No declaration for attribute bogus of element request" >&2
    echo '* WARNING: XML failed validation against built-in DTD *' >&2; exit 0 ;;
  misplaced) echo "/sdl/x.xml:3: element request: validity error : No declaration for attribute frozen of element request" >&2; exit 0 ;;
  mixed) echo "/sdl/x.xml:3: element event: validity error : No declaration for attribute type of element event" >&2
    echo "/sdl/x.xml:4: element arg: validity error : Element arg content does not follow the DTD" >&2; exit 0 ;;
  fail) echo "error: cannot open file" >&2; exit 1 ;;
esac
EOF
chmod +x "$fake"
run_wrapper() { CRACKDOWN_WAYLAND_SCANNER="$fake" bash "$wrapper" "$@"; }
check '[[ -z $(run_wrapper known 2>&1 >/dev/null) && $(run_wrapper known 2>/dev/null) == "generated code" ]]' 'the report of the three late attributes is dropped and the output is untouched'
check '[[ $(run_wrapper --version 2>&1) == "wayland-scanner 1.18.0" ]]' 'the version query passes through, which SDL3 parses'
check '[[ $(run_wrapper unknown 2>&1 | wc -l) == 2 ]]' 'an attribute the scanner never declared is reported in full'
check 'run_wrapper misplaced 2>&1 | grep -q "attribute frozen of element request"' 'a known attribute on the wrong element is reported'
check '[[ $(run_wrapper mixed 2>&1 | wc -l) == 2 ]]' 'one other error keeps the whole report, the known line included'
run_wrapper fail >/dev/null 2>&1; code=$?
check '[[ $code == 1 ]]' 'the scanner exit code is kept'
check '! CRACKDOWN_WAYLAND_SCANNER=/nonexistent bash "$wrapper" known >/dev/null 2>&1' 'a missing scanner fails'

if command -v wayland-scanner >/dev/null 2>&1; then
    xml="$work/protocol.xml"
    cat >"$xml" <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<protocol name="fixture_v1">
  <interface name="fx_thing" version="2" frozen="true">
    <request name="destroy" type="destructor"/>
    <request name="poke" deprecated-since="2"><arg name="n" type="uint"/></request>
    <event name="done" type="destructor"/>
    <event name="old_event" deprecated-since="2"/>
    <enum name="mode"><entry name="a" value="0"/><entry name="b" value="1" deprecated-since="2"/></enum>
  </interface>
</protocol>
EOF
    stripped="$work/protocol-stripped.xml"
    sed -E 's/ (frozen|deprecated-since)="[^"]*"//g; s/(<event name="[a-z_]+") type="destructor"/\1/' "$xml" >"$stripped"
    check '! grep -qE "frozen|deprecated-since|<event[^>]*type=" "$stripped"' 'the control file has none of the late attributes'
    same=0
    for mode in client-header server-header private-code; do
        wayland-scanner "$mode" "$xml" "$work/with.out" 2>/dev/null
        wayland-scanner "$mode" "$stripped" "$work/without.out" 2>/dev/null
        cmp -s "$work/with.out" "$work/without.out" || same=1
    done
    check '[[ $same == 0 ]]' 'the generated code is the same with and without the late attributes'
    wayland-scanner client-header "$xml" "$work/with.out" 2>/dev/null
    check '[[ -z $(bash "$wrapper" client-header "$xml" "$work/wrapped.out" 2>&1) ]] && cmp -s "$work/wrapped.out" "$work/with.out"' 'through the wrapper the same code comes out and nothing is printed'
else
    echo "wayland-scanner is not installed here: the equivalence check was left out"
fi

# --- the runtime stamp of one configuration
if command -v clang++-20 >/dev/null 2>&1; then
    sdk="$work/sdk"
    version=$(sed -n 's/^SDK_VERSION=//p' "$root/patches/rexglue-sdk/baseline.env" | tr -d '\r')
    commit=$(sed -n 's/^SDK_COMMIT=//p' "$root/patches/rexglue-sdk/baseline.env" | tr -d '\r')
    mkdir -p "$sdk/lib/cmake/rexglue" "$sdk/include/rex"
    printf 'set(PACKAGE_VERSION "%s")\n' "$version" >"$sdk/lib/cmake/rexglue/rexglueConfigVersion.cmake"
    printf 'set(REXGLUE_VERSION_STRING "%s")\nset(REXGLUE_LIBSTDCXX_RELEASE "13")\n' "$version" >"$sdk/lib/cmake/rexglue/rexglueConfig.cmake"
    printf '#define REXGLUE_VERSION_STRING "%s"\n' "$version" >"$sdk/include/rex/version.h"
    while read -r kind a b; do
        case $kind in
            lib) mkdir -p "$sdk/$(dirname "$b")"; echo "patched $b" >"$sdk/$b" ;;
            header) mkdir -p "$sdk/$(dirname "$a")"; echo "header $a" >"$sdk/$a" ;;
        esac
    done < <(bash "$tool" --layout)
    layout=$(bash "$tool" --layout)
    check 'grep -q "^lib Release " <<<"$layout" && grep -q "^lib RelWithDebInfo " <<<"$layout"' 'the layout names the libraries of both configurations'

    bash "$tool" --check "$sdk" --config Release >/dev/null 2>&1; code=$?
    check '[[ $code != 0 ]]' 'a folder without a stamp is not current'
    bash "$tool" --record "$sdk" Release >/dev/null 2>&1
    check 'bash "$tool" --check "$sdk" --config Release >/dev/null 2>&1' 'after the Release libraries are recorded Release is current'
    check '! bash "$tool" --check "$sdk" --config RelWithDebInfo >/dev/null 2>&1' 'RelWithDebInfo is not current: it was never built'
    message=$(bash "$tool" --check "$sdk" --config RelWithDebInfo 2>&1)
    check 'grep -q "RelWithDebInfo runtime is not built yet" <<<"$message"' 'and it is reported as not built, not as broken'
    check '! grep -q "rd\.\(so\|a\)" "$sdk/rexruntime-patch.txt"' 'the stamp lists no RelWithDebInfo library'

    bash "$tool" --record "$sdk" RelWithDebInfo >/dev/null 2>&1
    check 'bash "$tool" --check "$sdk" --config Release >/dev/null 2>&1 && bash "$tool" --check "$sdk" --config RelWithDebInfo >/dev/null 2>&1' 'recording the second configuration keeps the first'

    rd_lib=$(awk '$1 == "lib" && $2 == "RelWithDebInfo" { print $3; exit }' <<<"$layout")
    echo changed >"$sdk/$rd_lib"
    check '! bash "$tool" --check "$sdk" --config RelWithDebInfo >/dev/null 2>&1' 'a changed RelWithDebInfo library is refused'
    check 'bash "$tool" --check "$sdk" --config Release >/dev/null 2>&1' 'and does not disturb Release'
    bash "$tool" --record "$sdk" Release >/dev/null 2>&1
    check '! grep -qF "  $rd_lib" "$sdk/rexruntime-patch.txt"' 'recording Release drops a RelWithDebInfo line whose file changed'
    check '! bash "$tool" --check "$sdk" --config RelWithDebInfo >/dev/null 2>&1' 'which makes it build again'

    rel_lib=$(awk '$1 == "lib" && $2 == "Release" { print $3; exit }' <<<"$layout")
    cp "$sdk/rexruntime-patch.txt" "$work/stamp.good"
    sed -i 's/^inputs_sha256=.*/inputs_sha256=0000000000000000000000000000000000000000000000000000000000000000/' "$sdk/rexruntime-patch.txt"
    check '! bash "$tool" --check "$sdk" --config Release >/dev/null 2>&1' 'other inputs than the current ones invalidate Release'
    message=$(bash "$tool" --check "$sdk" --config Release 2>&1)
    check 'grep -q "other inputs" <<<"$message"' 'and the reason says so'
    message=$(bash "$tool" --check "$sdk" --config Debug 2>&1)
    check '! grep -q "not built" <<<"$message"' 'the Debug libraries are stock and never checked'
    cp "$work/stamp.good" "$sdk/rexruntime-patch.txt"
    echo changed >"$sdk/$rel_lib"
    check '! bash "$tool" --check "$sdk" --config Release >/dev/null 2>&1' 'a changed Release library is refused'
    check '! bash "$tool" "$sdk" --config Debug >/dev/null 2>&1 && ! bash "$tool" "$sdk" --config Bogus >/dev/null 2>&1' 'only Release and RelWithDebInfo can be built'
else
    echo "clang++-20 is not installed here: the runtime stamp checks were left out"
fi

# --- what the scripts are wired to
package="$root/tools/package-linux.sh"
check '! grep -q "RelWithDebInfo" "$package"' 'the AppImage script mentions no other configuration'
check 'grep -q "tools/build.sh\" release" "$package"' 'the AppImage is packaged from the build tools/build.sh makes'
check 'grep -q "SDK=\"\$ROOT/tools/rexglue/linux-amd64\"" "$package"' 'it uses the repository SDK build.sh uses'
check '! grep -q "rexglue_prepare_linux_sdk\|build-patched-rexruntime.sh\" \"\$SDK\"\|rsync\|git clone" "$package"' 'it prepares, clones and copies nothing of its own'
check 'grep -q "check-appdir-files.sh" "$package"' 'the AppDir goes through the scan script'
check '! grep -q "forbidden name\|forbidden file type" "$package"' 'and the package script holds no copy of the scan'
check '! grep -qE "chmod -R|rsync" "$package" "$root/tools/build.sh"' 'no script changes modes recursively or mirrors the checkout'
check 'grep -q -- "--config \"\$CONFIG\"" "$root/tools/build.sh"' 'build.sh builds the runtime of the configuration it was asked for'
check '[[ $(grep -c -- "--config Release" "$package") -ge 3 ]]' 'every runtime check of the AppImage is for Release'
check 'grep -q "glslang-hook.cmake" "$tool" && grep -q "wayland-scanner-compat" "$tool"' 'the runtime build uses the glslang hook and the scanner wrapper'
check 'grep -q "command -v wayland-scanner" "$tool"' 'the wrapper is used only where the host has the scanner, so Wayland is never switched off'
check '! grep -rqE "Wno-dev|Wno-deprecated" "$tool" "$root/tools/rexglue-stack.sh"' 'no warning is switched off globally'

echo "$checks checks, $failures failed"
[[ $failures -eq 0 ]]

#!/usr/bin/env bash
# Builds the Linux x86_64 Release and packages dist/CrackdownRecompiled-v<version>-x86_64.AppImage.
# Local only: nothing is published, tagged or uploaded. Run on Linux or WSL.
#
#   tools/package-linux.sh            incremental Release build, then package
#   tools/package-linux.sh --clean    clean Release build first
#   tools/package-linux.sh --out-dir DIR    write the AppImage and its .sha256 to DIR instead of dist (test builds)
#
# Needs clang-20, clang++-20, lld-20, cmake 3.25+, ninja, rsync, git, wget or curl, unzip or python3, binutils and the
# GCC 13+ C++ runtime. Release builds are made on Ubuntu 20.04 (tools/setup-linux-build-env.sh prepares one): the AppImage
# needs the build machine's glibc.
# The ReXGlue runtime libraries (the libraries patches/rexglue-sdk/baseline.env lists) are built
# from source with the project's patches
# (tools/build-patched-rexruntime.sh) the first time and whenever the patches change, which also needs network
# access and the packages tools/setup-linux-build-env.sh installs.
# The AppImage runtime (the part that mounts the AppImage before AppRun runs) is built from the pinned AppImage/type2-runtime
# source with the project's patch (tools/build-appimage-runtime.sh): that needs root or sudo, network access the first time,
# and is skipped while the pins and patches are unchanged.
# Needs generated/default from tools/codegen.ps1 and generated/tu6 from tools/codegen-tu6.ps1 (both Windows) and the
# game's Default.xex at game/assets, which only the guest-code freshness check reads (tools/check-guest-code.sh); none
# of them is packaged. The AppImage holds one executable, crackdown, which carries both recompiled guests.
set -euo pipefail
[[ -z ${UB_RUN_ID:-} && -x /opt/ubuntu-build/bin/ub-run ]] && exec /opt/ubuntu-build/bin/ub-run --project crackdown --config release -- bash "$0" "$@"

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
# On the Linux filesystem: much faster than a Windows drive under /mnt, and case-sensitive.
WORK="${CRACKDOWN_WORK:-${UB_WORK:-$HOME/crackdown-linux-build}}"
PRESET=linux-amd64-release
MAX_GLIBC=2.31

# shellcheck source=rexglue-stack.sh
. "$ROOT/tools/rexglue-stack.sh"
BASELINE="$(rexglue_patch_dir "$ROOT")/baseline.env" || exit 1
baseline() { rexglue_baseline "$BASELINE" "$1"; }
# The Release runtime libraries that sit next to crackdown, and the ones in the AppImage.
mapfile -t RUNTIME_LIBS < <(rexglue_staged_names "$BASELINE" Release)
SDK_VERSION="$(baseline SDK_VERSION)"
SDK_SHA256="$(baseline SDK_LINUX_ZIP_SHA256 | tr 'A-F' 'a-f')"
APPIMAGETOOL_VERSION=1.9.1
APPIMAGETOOL_SHA256=ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0

CLEAN=0
OUT_DIR="$ROOT/dist"
while [ $# -gt 0 ]; do
  case "$1" in
    --clean) CLEAN=1 ;;
    --out-dir) [ $# -ge 2 ] || { echo "--out-dir needs a folder" >&2; exit 2; }; OUT_DIR="$(realpath -m "$2")"; shift ;;
    *) echo "Unknown option: $1" >&2; exit 2 ;;
  esac
  shift
done

fail() { echo "ERROR: $*" >&2; exit 1; }

download() {  # url file sha256
  if [ ! -f "$2" ] || ! echo "$3  $2" | sha256sum -c --status -; then
    rm -f "$2"
    if [[ -n ${UB_DL_CACHE:-} && -f ${UB_DL_CACHE:-}/$3 ]] && echo "$3  $UB_DL_CACHE/$3" | sha256sum -c --status -; then cp -p "$UB_DL_CACHE/$3" "$2"
    elif command -v wget >/dev/null; then wget -q -O "$2" "$1"; else curl -fsSL -o "$2" "$1"; fi
  fi
  echo "$3  $2" | sha256sum -c --status - || fail "$2 does not match its pinned SHA-256"
  if [[ -n ${UB_DL_CACHE:-} && ! -f ${UB_DL_CACHE:-}/$3 ]]; then
    { mkdir -p "$UB_DL_CACHE" && cp -p "$2" "$UB_DL_CACHE/$3.part.$$" && mv -f "$UB_DL_CACHE/$3.part.$$" "$UB_DL_CACHE/$3"; } || true
  fi
}

VERSION="$(sed -nE 's/^[[:space:]]*project\([[:space:]]*crackdown[[:space:]]+VERSION[[:space:]]+([0-9]+\.[0-9]+\.[0-9]+).*/\1/p' "$ROOT/CMakeLists.txt")"
[ -n "$VERSION" ] || fail "project VERSION not found in CMakeLists.txt"
APP_ID="$(sed -nE 's/^[[:space:]]*constexpr char kApplicationId\[\] = "([^"]+)";.*/\1/p' "$ROOT/src/platform.cpp")"
[[ "$APP_ID" =~ ^[A-Za-z0-9_-]+(\.[A-Za-z0-9_-]+)+$ ]] ||
  fail "src/platform.cpp must declare kApplicationId exactly once, as a dotted name on one line (found: '$APP_ID')"
[ -f "$ROOT/packaging/linux/$APP_ID.desktop" ] || fail "packaging/linux/$APP_ID.desktop is missing: the desktop file is named after kApplicationId"
NAME="CrackdownRecompiled-v$VERSION-x86_64"
echo "Crackdown Recompiled $VERSION - Linux AppImage (local only)"
SOURCE="$(git -C "$ROOT" rev-parse --short HEAD 2>/dev/null || echo unknown)"
if CHANGES="$(git -C "$ROOT" status --porcelain 2>/dev/null)"; then
  [ -z "$CHANGES" ] || SOURCE="$SOURCE plus uncommitted changes"
else
  SOURCE="$SOURCE, working tree state unknown"
fi
echo "Source: $SOURCE"

echo "== Tools"
for tool in clang-20 clang++-20 ld.lld-20 cmake ninja rsync sha256sum strip readelf objdump ldd; do
  command -v "$tool" >/dev/null || fail "$tool not found"
done
command -v wget >/dev/null || command -v curl >/dev/null || fail "wget or curl not found"
command -v unzip >/dev/null || command -v python3 >/dev/null || fail "unzip or python3 not found"
clang++-20 --version | sed -n 1p
cmake --version | sed -n 1p
HOST_GLIBC="$(getconf GNU_LIBC_VERSION | cut -d' ' -f2)"
echo "glibc $HOST_GLIBC"
[ "$(printf '%s\n' "$MAX_GLIBC" "$HOST_GLIBC" | sort -V | tail -1)" = "$MAX_GLIBC" ] ||
  echo "WARNING: this AppImage will need glibc $HOST_GLIBC; release builds use Ubuntu 20.04 (glibc $MAX_GLIBC)" >&2

echo "== Inputs"
[ -f "$ROOT/third_party/trg-launcher/CMakeLists.txt" ] || fail "run: git submodule update --init third_party/trg-launcher"
bash "$ROOT/tools/check-guest-code.sh" "$ROOT" || fail "generated/default is not current (run tools/codegen.ps1 on Windows first)"
bash "$ROOT/tools/check-guest-code.sh" "$ROOT" tu6 ||
  fail "generated/tu6 is not current (run tools/codegen-tu6.ps1 on Windows first)"

echo "== Source -> $WORK"
mkdir -p "$WORK/third_party" "$WORK/tools"
for f in CMakeLists.txt CMakePresets.json crackdown_manifest.toml LICENSE tools/build-patched-rexruntime.sh tools/rexglue-stack.sh; do
  rsync -a "$ROOT/$f" "$WORK/$f"
done
for d in assets cmake config localization src tests generated packaging patches third_party/tomlplusplus third_party/trg-launcher tools/dump_image; do
  mkdir -p "$WORK/$d"
  rsync -a --delete --exclude .git "$ROOT/$d/" "$WORK/$d/"
done
chmod -R a-x,a+X "$WORK/third_party/trg-launcher"

echo "== ReXGlue SDK $SDK_VERSION (linux-amd64)"
SDK="$WORK/tools/rexglue/linux-amd64"
if [ ! -f "$SDK/lib/cmake/rexglue/rexglueConfigVersion.cmake" ]; then
  mkdir -p "$WORK/tools/rexglue"
  ZIP="$WORK/tools/rexglue/rexglue-sdk-$SDK_VERSION-linux-amd64.zip"
  download "https://github.com/rexglue/rexglue-sdk/releases/download/v$SDK_VERSION/rexglue-sdk-$SDK_VERSION-linux-amd64.zip" \
    "$ZIP" "$SDK_SHA256"
  rm -rf "$SDK"
  if command -v unzip >/dev/null; then
    unzip -q -o "$ZIP" -d "$WORK/tools/rexglue"
  else
    python3 -I -c 'import sys, zipfile; zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])' "$ZIP" "$WORK/tools/rexglue"
  fi
fi
grep -qF "set(PACKAGE_VERSION \"$SDK_VERSION\")" "$SDK/lib/cmake/rexglue/rexglueConfigVersion.cmake" ||
  fail "tools/rexglue/linux-amd64 is not ReXGlue $SDK_VERSION"

echo "== Patched ReXGlue runtime"
PATCHED="$ROOT/tools/build-patched-rexruntime.sh"
if ! bash "$PATCHED" --check "$SDK" >/dev/null 2>&1; then
  bash "$PATCHED" "$SDK" "${CRACKDOWN_SDK_SOURCE:-$WORK/$(rexglue_sdk_workspace_name "$BASELINE")}"
fi
bash "$PATCHED" --check "$SDK"

echo "== Build ($PRESET)"
BIN="$WORK/out/build/$PRESET"
[ "$CLEAN" = 1 ] && rm -rf "$BIN"
(cd "$WORK" && cmake --preset "$PRESET" >/dev/null && cmake --build --preset "$PRESET")
for f in crackdown "${RUNTIME_LIBS[@]}" crackdown.toml assets/launcher/header-art.png assets/launcher/sponsor-heart.png; do
  [ -f "$BIN/$f" ] || fail "build output is missing $f"
done
bash "$PATCHED" --check "$SDK" --staged "$BIN" || fail "the build folder does not hold the patched ReXGlue libraries"

echo "== AppDir"
APPDIR="$WORK/AppDir"
DOC="$APPDIR/usr/share/doc/crackdown"
rm -rf "$APPDIR"
mkdir -p "$APPDIR/usr/bin" "$APPDIR/usr/lib" "$DOC"
for f in "${RUNTIME_LIBS[@]}"; do cp -L "$BIN/$f" "$APPDIR/usr/bin/$f"; done
cp "$BIN/crackdown" "$BIN/crackdown.toml" "$APPDIR/usr/bin/"
mkdir -p "$APPDIR/usr/bin/glyphs"
cp "$BIN/glyphs/button_glyphs.dds" "$BIN/glyphs/button_glyphs.toml" "$APPDIR/usr/bin/glyphs/"
FONT_FILES=(LiberationSans-Regular.ttf LICENSE-LiberationSans.txt NotoSansCJKjp-Regular-Subset.otf LICENSE-NotoSansCJK.txt)
mkdir -p "$APPDIR/usr/bin/fonts"
for f in "${FONT_FILES[@]}"; do cp "$BIN/fonts/$f" "$APPDIR/usr/bin/fonts/"; done
mkdir -p "$APPDIR/usr/bin/assets/launcher"
cp "$BIN/assets/launcher/header-art.png" "$BIN/assets/launcher/sponsor-heart.png" "$APPDIR/usr/bin/assets/launcher/"
# Debug sections carry the build machine's folders.
strip --strip-unneeded "$APPDIR/usr/bin/crackdown"
# ReXGlue needs GLIBCXX_3.4.32 (GCC 13); AppRun uses this copy only on systems without it.
for lib in libstdc++.so.6 libgcc_s.so.1; do
  src="$(g++ -print-file-name=$lib 2>/dev/null || true)"
  [ -f "$src" ] || src="/usr/lib/x86_64-linux-gnu/$lib"
  cp -L "$src" "$APPDIR/usr/lib/$lib"
done
grep -q GLIBCXX_3.4.32 "$APPDIR/usr/lib/libstdc++.so.6" || fail "the build machine's libstdc++ is older than GCC 13"
cp "$WORK/LICENSE" "$WORK/packaging/licenses/ReXGlue-LICENSE.txt" "$WORK/packaging/licenses/THIRD-PARTY-LICENSES.txt" \
  "$WORK/packaging/licenses/THIRD-PARTY-LICENSES-LINUX.txt" "$DOC/"
for component in type2-runtime libfuse squashfuse Zstandard zlib mimalloc musl libgcc; do
  grep -qF "AppImage runtime: $component" "$DOC/THIRD-PARTY-LICENSES-LINUX.txt" ||
    fail "THIRD-PARTY-LICENSES-LINUX.txt has no notice for the AppImage runtime component $component"
done
CXX_COPYRIGHT=/usr/share/doc/libstdc++6/copyright
[ -f "$CXX_COPYRIGHT" ] || fail "missing $CXX_COPYRIGHT (the license of the bundled C++ runtime)"
cp "$CXX_COPYRIGHT" "$DOC/libstdc++-copyright.txt"
cp "$WORK/packaging/linux/AppRun" "$WORK/packaging/linux/$APP_ID.desktop" "$APPDIR/"
# The icon is the root file the .desktop names, the .DirIcon file managers show, and the theme the desktop integrates.
ICONS="$WORK/packaging/icons"
THEME="$APPDIR/usr/share/icons/hicolor"
for size in 16 24 32 48 64 128 256 512; do
  mkdir -p "$THEME/${size}x${size}/apps"
  cp "$ICONS/app-icon-$size.png" "$THEME/${size}x${size}/apps/crackdown.png"
done
mkdir -p "$THEME/scalable/apps"
cp "$ICONS/app-icon.svg" "$THEME/scalable/apps/crackdown.svg"
cp "$ICONS/app-icon-256.png" "$APPDIR/crackdown.png"
cp "$ICONS/app-icon-256.png" "$APPDIR/.DirIcon"
chmod 755 "$APPDIR/AppRun" "$APPDIR/usr/bin/crackdown"
chmod 644 "$APPDIR/"*.desktop "$APPDIR/"*.png "$APPDIR/.DirIcon" "$APPDIR/usr/bin/"*.so* \
  "$APPDIR/usr/bin/crackdown.toml" "$APPDIR/usr/bin/glyphs/"* "$APPDIR/usr/bin/fonts/"* "$APPDIR/usr/bin/assets/launcher/"* \
  "$APPDIR/usr/lib/"* "$DOC/"*
find "$THEME" -type f -exec chmod 644 {} +
bash "$PATCHED" --check "$SDK" --staged "$APPDIR/usr/bin" || fail "the AppDir does not hold the patched ReXGlue libraries"

echo "== Release check"
problems=0
problem() { echo "  $*" >&2; problems=$((problems + 1)); }
while IFS= read -r -d '' item; do
  rel="${item#"$APPDIR"/}"
  base="$(basename "$item")"
  case "${base,,}" in
    default.xex | default.xexp | gamestrings_dlc.str | crackdown_tu6 | crackdown_tu6.exe | save-versions | .switch-* | title_update | dlc-install-temp | game | game-install-temp | game-install-backup | user_data | cache | logs | settings.toml | 4d5307dc | \
      '$systemupdate' | test-history | timings.json | .env) problem "forbidden name: $rel" ;;
    *.xex | *.xexp | *.str | *.header | *.iso | *.dvd | *.dff | *.xwb | *.xzp | *.bik | *.tpk | *.spk | *.log | *.dmp | *.pdb | *.xsh | *.xpso | *.vkcache | *.dxilcache | *.foz | \
      *.bak | *.tmp | *.sav | *.invalid | settings.toml.* | bug_reports* | *.receipt* | *private_receipt* | *debug_saulo* | *pipeline_cache* | *shader_cache* | .env.* | *.profraw | *.profdata) problem "forbidden file type: $rel" ;;
  esac
  case "${base,,}" in
    *renderdoc* | *vklayer* | *.json | implicit_layer.d | explicit_layer.d) problem "RenderDoc or Vulkan layer file: $rel" ;;
  esac
  [ -L "$item" ] && problem "symbolic link: $rel"
  if [ -f "$item" ]; then
    case "$(head -c 4 "$item" | tr -d '\0')" in LIVE | PIRS | "CON " | XEX2) problem "Xbox 360 package or executable: $rel" ;; esac
    for path in "$ROOT" "$WORK" "$HOME" 'S:\VisualStudio\repos\' 'E:\ClaudeTemp\' '/mnt/s/VisualStudio/repos/' '/root/crackdown-linux-build/'; do
      grep -qaF "$path" "$item" && problem "local path in file: $rel"
    done
    grep -qaF "DEBUG_SAULO" "$item" && problem "DEBUG_SAULO marker in file: $rel"
    [ "$(head -c 2 "$item" | tr -d '\0')" = MZ ] && problem "Windows binary: $rel"
  fi
done < <(find "$APPDIR" -mindepth 1 -print0)
EXPECTED=".DirIcon
AppRun
crackdown.png
$APP_ID.desktop
usr/bin/assets/launcher/header-art.png
usr/bin/assets/launcher/sponsor-heart.png
usr/bin/crackdown
usr/bin/crackdown.toml
usr/bin/glyphs/button_glyphs.dds
usr/bin/glyphs/button_glyphs.toml
$(printf 'usr/bin/fonts/%s\n' "${FONT_FILES[@]}")
$(printf 'usr/bin/%s\n' "${RUNTIME_LIBS[@]}")
usr/lib/libgcc_s.so.1
usr/lib/libstdc++.so.6
usr/share/doc/crackdown/LICENSE
usr/share/doc/crackdown/ReXGlue-LICENSE.txt
usr/share/doc/crackdown/THIRD-PARTY-LICENSES-LINUX.txt
usr/share/doc/crackdown/THIRD-PARTY-LICENSES.txt
usr/share/doc/crackdown/libstdc++-copyright.txt
usr/share/icons/hicolor/128x128/apps/crackdown.png
usr/share/icons/hicolor/16x16/apps/crackdown.png
usr/share/icons/hicolor/24x24/apps/crackdown.png
usr/share/icons/hicolor/256x256/apps/crackdown.png
usr/share/icons/hicolor/32x32/apps/crackdown.png
usr/share/icons/hicolor/48x48/apps/crackdown.png
usr/share/icons/hicolor/512x512/apps/crackdown.png
usr/share/icons/hicolor/64x64/apps/crackdown.png
usr/share/icons/hicolor/scalable/apps/crackdown.svg"
ACTUAL="$(cd "$APPDIR" && find . ! -type d | sed 's|^\./||' | LC_ALL=C sort)"
EXPECTED="$(printf '%s\n' "$EXPECTED" | LC_ALL=C sort)"
[ "$ACTUAL" = "$EXPECTED" ] || { problem "unexpected AppDir contents:"; diff <(echo "$EXPECTED") <(echo "$ACTUAL") >&2 || true; }
grep -qxF "StartupWMClass=$APP_ID" "$APPDIR/$APP_ID.desktop" || problem "StartupWMClass in $APP_ID.desktop is not $APP_ID"
grep -qaF "$APP_ID" "$APPDIR/usr/bin/crackdown" || problem "crackdown does not contain the application id $APP_ID"
for f in crackdown "${RUNTIME_LIBS[@]}"; do
  if readelf -d "$APPDIR/usr/bin/$f" | grep -i renderdoc >/dev/null; then problem "$f links RenderDoc"; fi
done
readelf -d "$APPDIR/usr/bin/crackdown" | grep -q 'R.*PATH.*\[\$ORIGIN\]' || problem "crackdown's RPATH is not \$ORIGIN"
for f in "${RUNTIME_LIBS[@]}"; do
  readelf -d "$APPDIR/usr/bin/$f" | grep -q 'R.*PATH.*\[\$ORIGIN' || problem "$f lacks a relative \$ORIGIN RPATH/RUNPATH"
  if readelf -d "$APPDIR/usr/bin/$f" | grep -qE 'R.*PATH.*\[/'; then problem "$f carries an absolute RPATH/RUNPATH"; fi
done
readelf -S -W "$APPDIR/usr/bin/crackdown" | grep -q '\.debug_info' && problem "crackdown still contains DWARF .debug_info section"
readelf -S -W "$APPDIR/usr/bin/crackdown" | grep -q '\.eh_frame' || problem "crackdown is missing .eh_frame unwind metadata"
missing="$(ldd "$APPDIR/usr/bin/crackdown" | grep 'not found' || true)"
[ -z "$missing" ] || problem "unresolved libraries in crackdown: $missing"
[ "$problems" = 0 ] || fail "the AppDir holds files that must not be released"
echo "  clean"
  for f in usr/bin/crackdown "${RUNTIME_LIBS[@]/#/usr/bin/}" usr/lib/libstdc++.so.6 usr/lib/libgcc_s.so.1; do
    glibc="$(readelf --dyn-syms -W "$APPDIR/$f" | grep -oE 'GLIBC_[0-9.]+' | sort -Vu | tail -1)"
    glibcxx="$(readelf --dyn-syms -W "$APPDIR/$f" | grep -oE 'GLIBCXX_[0-9.]+' | sort -Vu | tail -1 || true)"
    cxxabi="$(readelf --dyn-syms -W "$APPDIR/$f" | grep -oE 'CXXABI_[0-9.]+' | sort -Vu | tail -1 || true)"
    echo "  $f needs ${glibc:-none} ${glibcxx:+$glibcxx }${cxxabi:+$cxxabi}"
    [ -z "$glibc" ] || [ "$(printf '%s\n' "${glibc#GLIBC_}" "$MAX_GLIBC" | sort -V | tail -1)" = "$MAX_GLIBC" ] ||
      fail "$f needs $glibc, above the glibc $MAX_GLIBC baseline"
  done
  provided_cxx="$(readelf --version-info -W "$APPDIR/usr/lib/libstdc++.so.6" "$APPDIR/usr/lib/libgcc_s.so.1" | grep -oE '(GLIBCXX|CXXABI)_[0-9.]+' | sort -u)"
  for f in usr/bin/crackdown "${RUNTIME_LIBS[@]/#/usr/bin/}"; do
    while IFS= read -r ver; do
      [ -z "$ver" ] && continue
      echo "$provided_cxx" | grep -qxF "$ver" ||
        fail "$f requires $ver, which is not provided by bundled usr/lib/libstdc++.so.6 or libgcc_s.so.1"
    done < <(readelf --dyn-syms -W "$APPDIR/$f" | awk '$7 == "UND"' | grep -oE '(GLIBCXX|CXXABI)_[0-9.]+' | sort -u)
  done

echo "== AppImage"
TOOLS="$WORK/tools/appimage"
mkdir -p "$TOOLS"
TOOL="$TOOLS/appimagetool-$APPIMAGETOOL_VERSION-x86_64.AppImage"
RUNTIME="$TOOLS/runtime-crackdown-x86_64"
download "https://github.com/AppImage/appimagetool/releases/download/$APPIMAGETOOL_VERSION/appimagetool-x86_64.AppImage" \
  "$TOOL" "$APPIMAGETOOL_SHA256"
bash "$ROOT/tools/build-appimage-runtime.sh" "$RUNTIME" "$WORK/appimage-runtime"
chmod +x "$TOOL"
mkdir -p "$OUT_DIR"
OUT="$OUT_DIR/$NAME.AppImage"
OUT_TMP="$OUT.tmp.$$"
OUT_BAK="$OUT.bak.$$"
SHA_TMP="$OUT_DIR/$NAME.sha256.tmp.$$"
VERIFY="$(mktemp -d)"
trap 'rm -rf "$VERIFY" "$OUT_TMP" "$OUT_BAK" "$SHA_TMP"' EXIT
ARCH=x86_64 "$TOOL" --appimage-extract-and-run --no-appstream --runtime-file "$RUNTIME" "$APPDIR" "$OUT_TMP" >/dev/null
chmod 755 "$OUT_TMP"
bash "$ROOT/tools/build-appimage-runtime.sh" --check "$OUT_TMP"
bash "$ROOT/tools/build-appimage-runtime.sh" --check-image "$OUT_TMP"
cp "$OUT_TMP" "$VERIFY/verify.AppImage"
(cd "$VERIFY" && ./verify.AppImage --appimage-extract >/dev/null)
bash "$PATCHED" --check "$SDK" --staged "$VERIFY/squashfs-root/usr/bin" ||
  fail "the extracted AppImage does not hold the patched ReXGlue libraries"
# Prepare checksum from the verified temporary image, then swap both files with rollback on failure.
printf '%s  %s\n' "$(sha256sum "$OUT_TMP" | cut -d' ' -f1)" "$NAME.AppImage" > "$SHA_TMP"
HAD_OUT=0
if [ -f "$OUT" ]; then
  HAD_OUT=1
  cp -p "$OUT" "$OUT_BAK"
fi
mv -f "$OUT_TMP" "$OUT"
if ! mv -f "$SHA_TMP" "$OUT_DIR/$NAME.sha256"; then
  if [ "$HAD_OUT" = 1 ] && [ -f "$OUT_BAK" ]; then
    mv -f "$OUT_BAK" "$OUT" || true
  else
    rm -f "$OUT" || true
  fi
  fail "failed to commit $NAME.sha256; rolled back $NAME.AppImage"
fi
rm -f "$OUT_BAK"

echo
echo "===================================================="
echo " APPIMAGE READY (nothing was published)"
echo "===================================================="
echo "  AppImage: $OUT ($(du -h "$OUT" | cut -f1))"
echo "  SHA-256:  $(cut -d' ' -f1 "$OUT_DIR/$NAME.sha256")"
echo "  Source:   $SOURCE"
echo "  Contents:"
echo "$EXPECTED" | sed 's/^/    /'

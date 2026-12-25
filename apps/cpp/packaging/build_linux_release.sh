#!/usr/bin/env bash
# Build and package Not Powerful Translator (C++ / Qt 6.12) for Linux x86_64.
# Outputs dist/not-powerful-translator-v<VERSION>-linux-x86_64.tar.gz,
# optional .AppImage (when appimagetool is available), and dist/SHA256SUMS.txt.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../../.." && pwd)"
CPP_DIR="$REPO_ROOT/apps/cpp"
QT_PREFIX="${QT_PREFIX:-$HOME/Qt/6.12.0/gcc_64}"
VERSION="${VERSION:-3.2.0}"
BUILD_DIR="$REPO_ROOT/build/cpp-linux-release"
STAGE_ROOT="$REPO_ROOT/build/linux-release-stage"
APPDIR="$STAGE_ROOT/NotPowerfulTranslator.AppDir"
DIST_DIR="$REPO_ROOT/dist"

if [ ! -f "$QT_PREFIX/lib/cmake/Qt6/Qt6Config.cmake" ]; then
    echo "ERROR: Qt 6.12 SDK not found at $QT_PREFIX (override via QT_PREFIX)." >&2
    exit 1
fi

echo "== 1. Configure & Build Linux Release =="
cmake -S "$CPP_DIR" -B "$BUILD_DIR" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_PREFIX_PATH="$QT_PREFIX"
cmake --build "$BUILD_DIR" --parallel "$(nproc)"

echo "== 2. Run C++ offline contract tests =="
QT_QPA_PLATFORM=offscreen "$BUILD_DIR/npt_cpp_tests"

echo "== 3. Stage self-contained AppDir / portable layout =="
rm -rf "$STAGE_ROOT"
mkdir -p "$APPDIR/usr/bin" "$APPDIR/usr/lib" "$APPDIR/usr/plugins" "$DIST_DIR"
cp "$BUILD_DIR/not-powerful-translator" "$APPDIR/usr/bin/not-powerful-translator"
chmod 0755 "$APPDIR/usr/bin/not-powerful-translator"

# Copy essential Qt 6.12 plugins (X11 + Wayland + IME + themes + SVG + imageformats + TLS)
PLUGIN_GROUPS=(
    platforms
    platforminputcontexts
    platformthemes
    iconengines
    imageformats
    tls
    networkinformation
    xcbglintegrations
    wayland-decoration-client
    wayland-graphics-integration-client
    wayland-shell-integration
)
for grp in "${PLUGIN_GROUPS[@]}"; do
    if [ -d "$QT_PREFIX/plugins/$grp" ]; then
        cp -a "$QT_PREFIX/plugins/$grp" "$APPDIR/usr/plugins/"
    fi
done
# Prune debug/unused platform plugins to keep package lean
find "$APPDIR/usr/plugins/platforms" -maxdepth 1 -type f \
    ! -name 'libqxcb.so' ! -name 'libqwayland*.so' ! -name 'libqoffscreen.so' -delete 2>/dev/null || true

# Copy transitive shared libraries strictly from $QT_PREFIX/lib (never bundle system glibc/X11/GL)
QT_LIB_REAL="$(readlink -f "$QT_PREFIX/lib")"
copy_qt_deps() {
    local target="$1"
    LD_LIBRARY_PATH="$QT_LIB_REAL${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" ldd "$target" 2>/dev/null \
        | awk '/=>/ { print $3 }' \
        | while IFS= read -r lib; do
            [ -n "$lib" ] || continue
            local real_lib
            real_lib="$(readlink -f "$lib" 2>/dev/null || true)"
            case "$real_lib" in
                "$QT_LIB_REAL"/*)
                    local soname base
                    soname="$(basename "$lib")"
                    base="$(basename "$real_lib")"
                    if [ ! -e "$APPDIR/usr/lib/$base" ]; then
                        cp -a "$real_lib" "$APPDIR/usr/lib/$base"
                    fi
                    if [ "$soname" != "$base" ] && [ ! -e "$APPDIR/usr/lib/$soname" ]; then
                        ln -sf "$base" "$APPDIR/usr/lib/$soname"
                    fi
                    ;;
            esac
        done
}

# Fixed-point closure over binary + plugins + newly copied Qt libs
copy_qt_deps "$APPDIR/usr/bin/not-powerful-translator"
while IFS= read -r plugin; do
    copy_qt_deps "$plugin"
done < <(find "$APPDIR/usr/plugins" -type f -name '*.so')

for _pass in 1 2 3; do
    prev_count="$(find "$APPDIR/usr/lib" -maxdepth 1 -type f | wc -l)"
    while IFS= read -r qtlib; do
        copy_qt_deps "$qtlib"
    done < <(find "$APPDIR/usr/lib" -maxdepth 1 -type f)
    curr_count="$(find "$APPDIR/usr/lib" -maxdepth 1 -type f | wc -l)"
    [ "$curr_count" = "$prev_count" ] && break
done

cat > "$APPDIR/usr/bin/qt.conf" <<'EOF'
[Paths]
Prefix=..
Plugins=plugins
Libraries=lib
EOF

cat > "$APPDIR/not-powerful-translator.sh" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail
HERE="$(cd "$(dirname "$(readlink -f "$0")")" && pwd)"
case ":${LD_LIBRARY_PATH:-}:" in
    *":$HERE/usr/lib:"*) ;;
    *) export LD_LIBRARY_PATH="$HERE/usr/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" ;;
esac
export QT_PLUGIN_PATH="$HERE/usr/plugins"
exec "$HERE/usr/bin/not-powerful-translator" "$@"
EOF
chmod 0755 "$APPDIR/not-powerful-translator.sh"
ln -sf "not-powerful-translator.sh" "$APPDIR/AppRun"

cat > "$APPDIR/not-powerful-translator.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Not Powerful Translator
Name[zh_CN]=Not Powerful Translator
GenericName=Desktop Translator & Dictionary
GenericName[zh_CN]=桌面划词翻译与查词
Comment=Lightweight Desktop Translator & Dictionary
Comment[zh_CN]=轻量桌面划词翻译与查词工具
Exec=not-powerful-translator.sh
Icon=not-powerful-translator
StartupWMClass=not-powerful-translator
StartupNotify=false
Categories=Utility;
Keywords=translate;dictionary;翻译;查词;词典;
Terminal=false
Actions=TranslateSelection;DictSelection;

[Desktop Action TranslateSelection]
Name=Translate Selection
Name[zh_CN]=划词翻译
Exec=not-powerful-translator.sh --translate-selection
X-KDE-Shortcuts=Alt+Q

[Desktop Action DictSelection]
Name=Dictionary Lookup
Name[zh_CN]=划词查词 / 查词面板
Exec=not-powerful-translator.sh --dict-selection
X-KDE-Shortcuts=Alt+D
EOF

if command -v convert >/dev/null 2>&1; then
    convert "$CPP_DIR/assets/candy.ico" -thumbnail 256x256 -alpha on -background none -flatten \
        "$APPDIR/not-powerful-translator.png"
elif command -v magick >/dev/null 2>&1; then
    magick "$CPP_DIR/assets/candy.ico" -thumbnail 256x256 -alpha on -background none -flatten \
        "$APPDIR/not-powerful-translator.png"
else
    python3 - "$CPP_DIR/assets/candy.ico" "$APPDIR/not-powerful-translator.png" <<'PY'
import struct, sys
data = open(sys.argv[1], "rb").read()
count = struct.unpack_from("<H", data, 4)[0]
best = None
for i in range(count):
    w, h, _, _, _, _, size, offset = struct.unpack_from("<BBBBHHII", data, 6 + i * 16)
    chunk = data[offset:offset + size]
    if chunk.startswith(b"\x89PNG\r\n\x1a\n"):
        dim = (w or 256) * (h or 256)
        if best is None or dim > best[0]:
            best = (dim, chunk)
if best is None:
    raise SystemExit("ERROR: candy.ico contains no PNG frame and ImageMagick convert/magick is unavailable")
open(sys.argv[2], "wb").write(best[1])
PY
fi

echo "== 4. Package portable .tar.gz and optional AppImage =="
PORTABLE_NAME="not-powerful-translator-v${VERSION}-linux-x86_64"
TAR_STAGE="$STAGE_ROOT/$PORTABLE_NAME"
cp -a "$APPDIR" "$TAR_STAGE"
rm -f "$TAR_STAGE/AppRun"
PORTABLE_TAR="$DIST_DIR/${PORTABLE_NAME}.tar.gz"
tar -C "$STAGE_ROOT" -czf "$PORTABLE_TAR" "$PORTABLE_NAME"

ARTIFACTS=("$PORTABLE_TAR")

APPIMAGETOOL="${APPIMAGETOOL:-$(command -v appimagetool || true)}"
if [ -n "$APPIMAGETOOL" ] && [ -x "$APPIMAGETOOL" ]; then
    APPIMAGE_OUT="$DIST_DIR/${PORTABLE_NAME}.AppImage"
    rm -f "$APPIMAGE_OUT"
    ARCH=x86_64 APPIMAGE_EXTRACT_AND_RUN=1 "$APPIMAGETOOL" "$APPDIR" "$APPIMAGE_OUT"
    chmod 0755 "$APPIMAGE_OUT"
    ARTIFACTS+=("$APPIMAGE_OUT")
else
    echo "NOTE: appimagetool not found; skipped .AppImage (portable .tar.gz created)."
fi

echo "== 5. Generate SHA256SUMS.txt =="
(
    cd "$DIST_DIR"
    : > SHA256SUMS.txt
    for f in "${ARTIFACTS[@]}"; do
        sha256sum "$(basename "$f")" >> SHA256SUMS.txt
    done
)

echo "=== Linux release artifacts ready in $DIST_DIR ==="
ls -lh "${ARTIFACTS[@]}" "$DIST_DIR/SHA256SUMS.txt"

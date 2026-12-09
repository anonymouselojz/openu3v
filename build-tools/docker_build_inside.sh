#!/usr/bin/env bash
# Runs INSIDE the Linux x64 Docker container.
# Source tree is mounted at /src. Outputs:
#   build:   /src/build-linux-x64/
#   package: /src/u3v-sdk-<VER>-linux-x64/
#   archive: /src/u3v-sdk-<VER>-linux-x64.tar.gz
#
# Naming convention: docs/NAMING_CONVENTION.md (locked at 2.2.0).
set -euo pipefail

cd /src

BUILD_DIR=build-linux-x64
CMAKE_SRC=build-tools/linux-cmake

# Read version from top-level CMakeLists.txt to keep in sync with the SDK.
VERSION=$(grep -oP 'project\([^)]*VERSION\s+\K[0-9]+\.[0-9]+\.[0-9]+' CMakeLists.txt | head -1)
if [ -z "$VERSION" ]; then
    echo "ERROR: could not parse version from CMakeLists.txt" >&2
    exit 1
fi
PKG_NAME="u3v-sdk-${VERSION}-linux-x64"
PKG_DIR="$PKG_NAME"
mkdir -p release/Binary
ARCHIVE="release/Binary/${PKG_NAME}.tar.gz"

# Qt/GUI is opt-in via WITH_QT (set by the Dockerfile). SDK-only by default so
# the .so never blocks on a Qt apt 404; pass --build-arg WITH_QT=1 for the viewer.
WITH_QT="${WITH_QT:-0}"
if [ "$WITH_QT" = "1" ]; then GUI_FLAG=ON; else GUI_FLAG=OFF; fi

echo "==> [x64] Version: $VERSION"
echo "==> [x64] Configuring (Release, shared lib, GUI=$GUI_FLAG)"
cmake -S "$CMAKE_SRC" -B "$BUILD_DIR" \
    -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DU3V_BUILD_GUI=$GUI_FLAG

# Wipe stale .so files from previous builds so a VERSION bump doesn't
# leave the old libu3v_cam.so.<old> hanging around alongside the new one
# (ninja does not delete the old real file when only SONAME/symlinks shift).
rm -f "$BUILD_DIR"/libu3v_cam.so*

echo "==> [x64] Building"
cmake --build "$BUILD_DIR" --parallel "$(nproc)"

echo "==> [x64] Packaging into $PKG_DIR/"
rm -rf "$PKG_DIR" "$ARCHIVE"
mkdir -p "$PKG_DIR"/{lib,bin/plugins,include/u3v,examples,docs}

# Library (libu3v_cam.so + symlinks)
cp -P "$BUILD_DIR"/libu3v_cam.so* "$PKG_DIR/lib/"

# GUI executable (only when built with Qt)
[ -f "$BUILD_DIR/u3v_viewer" ] && cp "$BUILD_DIR/u3v_viewer" "$PKG_DIR/bin/" || true

# CLI examples. The diagnostic tools are not part of the binary package.
[ -f "$BUILD_DIR/basic_capture" ] && cp "$BUILD_DIR/basic_capture" "$PKG_DIR/bin/" || true
[ -f "$BUILD_DIR/multi_frame_capture" ] && cp "$BUILD_DIR/multi_frame_capture" "$PKG_DIR/bin/" || true

# --- Public headers only. NEVER glob sdk/include/u3v/*.h — that would ship
# u3v_usb.h / u3v_protocol.h / u3v_imx296.h etc. which expose the USB /
# GenCP / sensor register layer.  ---
PUBLIC_HEADERS=(u3v_sdk.h u3v_types.h u3v_camera.h u3v_stream.h
                u3v_pipeline.h u3v_plugin.h u3v_export.h)
for h in "${PUBLIC_HEADERS[@]}"; do
    cp "sdk/include/u3v/$h" "$PKG_DIR/include/u3v/"
done

# Example source
[ -f sdk/examples/basic_capture.c ] && cp sdk/examples/basic_capture.c "$PKG_DIR/examples/"
[ -f sdk/examples/multi_frame_capture.c ] && cp sdk/examples/multi_frame_capture.c "$PKG_DIR/examples/"

# User guides
cp docs/DLL_USAGE.md docs/TRIGGER_USAGE.md "$PKG_DIR/docs/" 2>/dev/null || true
cp sdk/examples/LICENSE "$PKG_DIR/examples/" 2>/dev/null || true
cp LICENSE COPYING.LGPL-2.1 NOTICE "$PKG_DIR/"   # required with every distribution

# Convenience launcher
cat > "$PKG_DIR/run_viewer.sh" <<'EOF'
#!/usr/bin/env bash
DIR="$(cd "$(dirname "$0")" && pwd)"
LD_LIBRARY_PATH="$DIR/lib:${LD_LIBRARY_PATH:-}" "$DIR/bin/u3v_viewer" "$@"
EOF
chmod +x "$PKG_DIR/run_viewer.sh"

# Strip internal symbols + debug info. Must come AFTER copy.
# Operates on the real .so file; symlinks stay valid.
echo "==> [x64] Stripping for release"
strip --strip-unneeded "$PKG_DIR"/lib/libu3v_cam.so.*.*.*
[ -f "$PKG_DIR/bin/u3v_viewer" ] && strip "$PKG_DIR/bin/u3v_viewer" || true
[ -f "$PKG_DIR/bin/basic_capture" ] && strip "$PKG_DIR/bin/basic_capture" || true
[ -f "$PKG_DIR/bin/multi_frame_capture" ] && strip "$PKG_DIR/bin/multi_frame_capture" || true

# --- IP leakage sanity grep. Zero hits expected. ---
echo "==> [x64] Header leakage check"
LEAK=$(grep -irE "GENCP|ABRM|SBRM|SIRM|IMX296_REG|BASLER_REG|libusb|WinUSB|regmap|u3v_usb_handle_t|u3v_protocol_t|u3v_image_leader_t|u3v_image_trailer_t|LEADER_MAGIC|TRAILER_MAGIC" "$PKG_DIR/include/" || true)
if [ -n "$LEAK" ]; then
    echo "ERROR: internal symbols leaked into public headers:" >&2
    echo "$LEAK" >&2
    exit 1
fi

# --- Archive ---
echo "==> [x64] Creating $ARCHIVE"
tar czf "$ARCHIVE" "$PKG_DIR"

echo
echo "==> [x64] Build summary"
# Summary section is best-effort — don't let diagnostic pipe failures
# (head SIGPIPE, grep no-match) trigger set -o pipefail.
set +e +o pipefail
echo "Library:"
file "$PKG_DIR"/lib/libu3v_cam.so* | head -3
echo
echo "Exported symbols (first 10):"
nm -D --defined-only "$PKG_DIR"/lib/libu3v_cam.so | grep -v ' _' | head -10
echo
echo "Total exported symbols: $(nm -D --defined-only "$PKG_DIR"/lib/libu3v_cam.so | wc -l)"
echo
if [ -f "$PKG_DIR/bin/u3v_viewer" ]; then
    echo "GUI executable:"
    file "$PKG_DIR/bin/u3v_viewer"
else
    echo "GUI: skipped (SDK-only build, WITH_QT=0)"
fi
echo
echo "==> Done. Archive: $ARCHIVE"
ls -lh "$ARCHIVE"

# Staging copy is throwaway once the archive exists — remove it so the mounted
# source tree (repo root) is not left cluttered with u3v-sdk-<ver>-linux-x64/.
rm -rf "$PKG_DIR"

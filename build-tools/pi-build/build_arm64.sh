#!/usr/bin/env bash
# Native ARM64 build on Raspberry Pi 5 / Ubuntu 22.04.
# Run from inside the unzipped u3v-pi-build/ directory (no sudo needed).
# Output: ./dist/ubuntu22.04-arm64/  (copy this back to Windows)
set -euo pipefail

# Resolve repo root: build-tools/pi-build/build_arm64.sh -> repo
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
cd "$REPO_ROOT"
echo "==> [arm64] Working in: $REPO_ROOT"

BUILD_DIR=build-linux-arm64
CMAKE_SRC=build-tools/linux-cmake

# Naming: docs/NAMING_CONVENTION.md
VERSION=$(grep -oE 'project\([^)]*VERSION[[:space:]]+[0-9]+\.[0-9]+\.[0-9]+' CMakeLists.txt | grep -oE '[0-9]+\.[0-9]+\.[0-9]+' | head -1)
if [ -z "$VERSION" ]; then
    echo "[ERROR] could not parse VERSION from CMakeLists.txt" >&2
    exit 1
fi
PKG_NAME="u3v-sdk-${VERSION}-linux-arm64"
PKG_DIR="$PKG_NAME"
mkdir -p release/Binary
ARCHIVE="release/Binary/${PKG_NAME}.tar.gz"

# --- Self-heal directory permissions ---
# Windows Compress-Archive (used by make_pi_package.bat) does not preserve
# Unix mode bits. Without the executable bit on directories, GCC fails with
# "stdc-predef.h: Permission denied" when scanning -I paths. Capital X adds
# execute only to dirs (and files that already have it), not to regular files.
echo "==> [arm64] Normalizing source tree permissions"
chmod -R u+rwX,go+rX "$REPO_ROOT" 2>/dev/null || true

# --- Sanity checks ---
if [ "$(uname -m)" != "aarch64" ]; then
    echo "[WARN] This script is intended for ARM64 (aarch64). You are on $(uname -m)."
    read -r -p "Continue anyway? [y/N] " ans
    [ "$ans" = "y" ] || [ "$ans" = "Y" ] || exit 1
fi

for tool in cmake ninja gcc pkg-config qmake6; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "[ERROR] '$tool' missing. Run: sudo bash install_deps.sh"
        exit 1
    fi
done

if ! pkg-config --exists libusb-1.0; then
    echo "[ERROR] libusb-1.0 dev package missing. Run: sudo bash install_deps.sh"
    exit 1
fi

if [ ! -d "$CMAKE_SRC" ]; then
    echo "[ERROR] $CMAKE_SRC not found inside $REPO_ROOT"
    echo "        Expected layout: <root>/build-tools/linux-cmake/, <root>/sdk/, <root>/gui/"
    exit 1
fi

# --- Build ---
NPROC=$(nproc)
echo "==> [arm64] Configuring (Release, $NPROC cores)"
cmake -S "$CMAKE_SRC" -B "$BUILD_DIR" \
    -G Ninja \
    -DCMAKE_BUILD_TYPE=Release

# Wipe stale .so files so a VERSION bump doesn't leave old
# libu3v_cam.so.<old> hanging around alongside the new one.
rm -f "$BUILD_DIR"/libu3v_cam.so*

echo "==> [arm64] Building"
cmake --build "$BUILD_DIR" --parallel "$NPROC"

# --- Package ---
echo "==> [arm64] Version: $VERSION"
echo "==> [arm64] Packaging into $PKG_DIR/"
rm -rf "$PKG_DIR" "$ARCHIVE"
mkdir -p "$PKG_DIR"/{lib,bin/plugins,include/u3v,examples,docs}

cp -P "$BUILD_DIR"/libu3v_cam.so* "$PKG_DIR/lib/"
cp "$BUILD_DIR/u3v_viewer" "$PKG_DIR/bin/"
[ -f "$BUILD_DIR/basic_capture" ] && cp "$BUILD_DIR/basic_capture" "$PKG_DIR/bin/" || true
[ -f "$BUILD_DIR/multi_frame_capture" ] && cp "$BUILD_DIR/multi_frame_capture" "$PKG_DIR/bin/" || true

# --- Public headers only ---
PUBLIC_HEADERS=(u3v_sdk.h u3v_types.h u3v_camera.h u3v_stream.h
                u3v_pipeline.h u3v_plugin.h u3v_export.h)
for h in "${PUBLIC_HEADERS[@]}"; do
    cp "sdk/include/u3v/$h" "$PKG_DIR/include/u3v/"
done

cp sdk/examples/basic_capture.c "$PKG_DIR/examples/" 2>/dev/null || true
cp sdk/examples/multi_frame_capture.c "$PKG_DIR/examples/" 2>/dev/null || true
# User guides
cp docs/DLL_USAGE.md docs/TRIGGER_USAGE.md "$PKG_DIR/docs/" 2>/dev/null || true
cp sdk/examples/LICENSE "$PKG_DIR/examples/" 2>/dev/null || true
cp LICENSE COPYING.LGPL-2.1 NOTICE "$PKG_DIR/"   # required with every distribution

cat > "$PKG_DIR/run_viewer.sh" <<'EOF'
#!/usr/bin/env bash
DIR="$(cd "$(dirname "$0")" && pwd)"
LD_LIBRARY_PATH="$DIR/lib:${LD_LIBRARY_PATH:-}" "$DIR/bin/u3v_viewer" "$@"
EOF
chmod +x "$PKG_DIR/run_viewer.sh"

# Strip internal symbols + debug info (IP protection).
echo "==> [arm64] Stripping for release"
strip --strip-unneeded "$PKG_DIR"/lib/libu3v_cam.so.*.*.*
strip "$PKG_DIR/bin/u3v_viewer"
[ -f "$PKG_DIR/bin/basic_capture" ] && strip "$PKG_DIR/bin/basic_capture" || true
[ -f "$PKG_DIR/bin/multi_frame_capture" ] && strip "$PKG_DIR/bin/multi_frame_capture" || true

# --- IP leakage sanity grep. Zero hits expected. ---
echo "==> [arm64] Header leakage check"
LEAK=$(grep -irE "GENCP|ABRM|SBRM|SIRM|IMX296_REG|BASLER_REG|libusb|WinUSB|regmap|u3v_usb_handle_t|u3v_protocol_t|u3v_image_leader_t|u3v_image_trailer_t|LEADER_MAGIC|TRAILER_MAGIC" "$PKG_DIR/include/" || true)
if [ -n "$LEAK" ]; then
    echo "ERROR: internal symbols leaked into public headers:" >&2
    echo "$LEAK" >&2
    exit 1
fi

# --- Summary ---
echo
echo "==> [arm64] Build summary"
echo "Library:"
file "$PKG_DIR"/lib/libu3v_cam.so* | head -3
echo
echo "Total exported symbols: $(nm -D --defined-only "$PKG_DIR"/lib/libu3v_cam.so | wc -l)"
echo
echo "GUI executable:"
file "$PKG_DIR/bin/u3v_viewer"
echo
echo "==> [arm64] Creating $ARCHIVE"
tar czf "$ARCHIVE" "$PKG_DIR"

echo
echo "==> Done. Archive: $REPO_ROOT/$ARCHIVE"
ls -lh "$ARCHIVE"

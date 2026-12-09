#!/usr/bin/env bash
# Native macOS build (Apple Silicon or Intel host, universal binary output).
# Run from inside the unzipped u3v-mac-build/ directory (no sudo needed).
# Output: ./dist/macos-universal/  (copy back to Windows)
#
# Override architecture: ARCHS="arm64" bash build_mac.sh   (skip x86_64 slice)
# Override deployment:   MACOS_DEPLOYMENT_TARGET="12.0" bash build_mac.sh
set -euo pipefail

# Resolve repo root: build-tools/mac-build/build_mac.sh -> repo
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
cd "$REPO_ROOT"
echo "==> [mac] Working in: $REPO_ROOT"

BUILD_DIR=build-mac
CMAKE_SRC=build-tools/mac-cmake

# Naming: docs/NAMING_CONVENTION.md. arch token derives from $ARCHS.
#   ARCHS="arm64"           → u3v-sdk-<ver>-macos-arm64.zip
#   ARCHS="x86_64"          → u3v-sdk-<ver>-macos-x64.zip
#   ARCHS="arm64;x86_64"    → u3v-sdk-<ver>-macos-universal.zip (legacy)
ARCHS_INPUT="${ARCHS:-arm64}"
DEPLOYMENT_TARGET="${MACOS_DEPLOYMENT_TARGET:-11.0}"

case "$ARCHS_INPUT" in
    arm64)          ARCH_TOKEN=arm64 ;;
    x86_64)         ARCH_TOKEN=x64 ;;
    arm64\;x86_64|x86_64\;arm64) ARCH_TOKEN=universal ;;
    *)              ARCH_TOKEN=$(echo "$ARCHS_INPUT" | tr ';' '-') ;;
esac

VERSION=$(grep -oE 'project\([^)]*VERSION[[:space:]]+[0-9]+\.[0-9]+\.[0-9]+' CMakeLists.txt | grep -oE '[0-9]+\.[0-9]+\.[0-9]+' | head -1)
if [ -z "$VERSION" ]; then
    echo "[ERROR] could not parse VERSION from CMakeLists.txt" >&2
    exit 1
fi
PKG_NAME="u3v-sdk-${VERSION}-macos-${ARCH_TOKEN}"
PKG_DIR="$PKG_NAME"
mkdir -p release/Binary
ARCHIVE="release/Binary/${PKG_NAME}.zip"

# --- Self-heal directory permissions (same reason as build_arm64.sh) ---
echo "==> [mac] Normalizing source tree permissions"
chmod -R u+rwX,go+rX "$REPO_ROOT" 2>/dev/null || true

# --- Sanity checks ---
if [ "$(uname -s)" != "Darwin" ]; then
    echo "[ERROR] This script is macOS-only. You are on $(uname -s)."
    exit 1
fi

for tool in cmake ninja clang pkg-config brew; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "[ERROR] '$tool' missing. Run: bash build-tools/mac-build/install_deps.sh"
        exit 1
    fi
done

BREW_PREFIX="$(brew --prefix)"
QT6_PREFIX="$BREW_PREFIX/opt/qt@6"
if [ ! -d "$QT6_PREFIX" ]; then
    echo "[ERROR] Qt6 not found at $QT6_PREFIX. Run install_deps.sh."
    exit 1
fi

# Export so pkg_check_modules inside CMake finds libusb.
export PKG_CONFIG_PATH="$BREW_PREFIX/opt/libusb/lib/pkgconfig:${PKG_CONFIG_PATH:-}"

if [ ! -d "$CMAKE_SRC" ]; then
    echo "[ERROR] $CMAKE_SRC not found inside $REPO_ROOT"
    echo "        Expected layout: <root>/build-tools/mac-cmake/, <root>/sdk/, <root>/gui/"
    exit 1
fi

# --- Build ---
NPROC=$(sysctl -n hw.ncpu)
echo "==> [mac] Configuring (Release, $NPROC cores, archs=$ARCHS_INPUT, target=macOS $DEPLOYMENT_TARGET)"
cmake -S "$CMAKE_SRC" -B "$BUILD_DIR" \
    -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_OSX_ARCHITECTURES="$ARCHS_INPUT" \
    -DCMAKE_OSX_DEPLOYMENT_TARGET="$DEPLOYMENT_TARGET" \
    -DCMAKE_PREFIX_PATH="$QT6_PREFIX"

# Wipe stale .dylib files so a VERSION bump doesn't leave old
# libu3v_cam.<old>.dylib hanging around alongside the new one.
rm -f "$BUILD_DIR"/libu3v_cam*.dylib

echo "==> [mac] Building"
cmake --build "$BUILD_DIR" --parallel "$NPROC"

# --- Package ---
echo "==> [mac] Version: $VERSION"
echo "==> [mac] Packaging into $PKG_DIR/"
rm -rf "$PKG_DIR" "$ARCHIVE"
mkdir -p "$PKG_DIR"/{lib,bin/plugins,include/u3v,examples,docs}

# CMake VERSIONed library on Darwin produces:
#   libu3v_cam.2.1.1.dylib  (real file with embedded version)
#   libu3v_cam.2.dylib      → libu3v_cam.2.1.1.dylib
#   libu3v_cam.dylib        → libu3v_cam.2.dylib
cp -P "$BUILD_DIR"/libu3v_cam*.dylib "$PKG_DIR/lib/"

# Qt6 .app bundle goes under bin/. Inside it macdeployqt will fix-up the
# Frameworks/. We also need to copy our own libu3v_cam.dylib into the
# bundle's Frameworks/ so the @executable_path/../Frameworks rpath finds it.
APP_BUNDLE_SRC="$BUILD_DIR/u3v_viewer.app"
APP_BUNDLE_DST="$PKG_DIR/bin/u3v_viewer.app"
if [ -d "$APP_BUNDLE_SRC" ]; then
    cp -R "$APP_BUNDLE_SRC" "$APP_BUNDLE_DST"
    mkdir -p "$APP_BUNDLE_DST/Contents/Frameworks"
    cp -P "$BUILD_DIR"/libu3v_cam*.dylib "$APP_BUNDLE_DST/Contents/Frameworks/"
fi

[ -f "$BUILD_DIR/basic_capture" ] && cp "$BUILD_DIR/basic_capture" "$PKG_DIR/bin/" || true
[ -f "$BUILD_DIR/multi_frame_capture" ] && cp "$BUILD_DIR/multi_frame_capture" "$PKG_DIR/bin/" || true

# --- Public headers only. NEVER glob sdk/include/u3v/*.h. ---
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

# --- macdeployqt: bundle Qt frameworks + plugins into the .app ---
# Without this the .app won't launch outside the build machine because
# libQt6Widgets.dylib etc live under /opt/homebrew/opt/qt@6/lib/.
if [ -d "$APP_BUNDLE_DST" ] && [ -x "$QT6_PREFIX/bin/macdeployqt" ]; then
    echo "==> [mac] Running macdeployqt"
    "$QT6_PREFIX/bin/macdeployqt" "$APP_BUNDLE_DST" -verbose=1
fi

# Standalone launcher (also handy when running just bin/basic_capture).
cat > "$PKG_DIR/run_viewer.sh" <<'EOF'
#!/usr/bin/env bash
DIR="$(cd "$(dirname "$0")" && pwd)"
open "$DIR/bin/u3v_viewer.app"
EOF
chmod +x "$PKG_DIR/run_viewer.sh"


# --- Strip internal symbols + debug info (IP protection) ---
# macOS strip is more conservative than GNU strip; -x removes local symbols
# but preserves the dynamic symbol table needed for dlsym + ObjC class
# lookups. Same intent as `strip --strip-unneeded` on Linux.
echo "==> [mac] Stripping for release"
strip -x "$PKG_DIR"/lib/libu3v_cam.*.dylib 2>/dev/null || true
if [ -d "$APP_BUNDLE_DST" ]; then
    strip -x "$APP_BUNDLE_DST/Contents/MacOS/u3v_viewer" 2>/dev/null || true
    strip -x "$APP_BUNDLE_DST/Contents/Frameworks/"libu3v_cam.*.dylib 2>/dev/null || true
fi
[ -f "$PKG_DIR/bin/basic_capture" ] && strip -x "$PKG_DIR/bin/basic_capture" || true
[ -f "$PKG_DIR/bin/multi_frame_capture" ] && strip -x "$PKG_DIR/bin/multi_frame_capture" || true

# --- IP leakage sanity grep. Zero hits expected. ---
echo "==> [mac] Header leakage check"
LEAK=$(grep -irE "GENCP|ABRM|SBRM|SIRM|IMX296_REG|BASLER_REG|libusb|WinUSB|regmap|u3v_usb_handle_t|u3v_protocol_t|u3v_image_leader_t|u3v_image_trailer_t|LEADER_MAGIC|TRAILER_MAGIC" "$PKG_DIR/include/" || true)
if [ -n "$LEAK" ]; then
    echo "ERROR: internal symbols leaked into public headers:" >&2
    echo "$LEAK" >&2
    exit 1
fi

# --- (Optional) codesign — disabled by default. Set CODESIGN_IDENTITY to enable. ---
# Example: CODESIGN_IDENTITY="Developer ID Application: Acme Corp (TEAMID)" bash build_mac.sh
if [ -n "${CODESIGN_IDENTITY:-}" ]; then
    echo "==> [mac] Code-signing with identity: $CODESIGN_IDENTITY"
    codesign --force --deep --options runtime --sign "$CODESIGN_IDENTITY" \
        "$PKG_DIR"/lib/libu3v_cam.*.dylib || true
    if [ -d "$APP_BUNDLE_DST" ]; then
        codesign --force --deep --options runtime --sign "$CODESIGN_IDENTITY" \
            "$APP_BUNDLE_DST"
    fi
    echo "    Verify with: codesign --verify --verbose $APP_BUNDLE_DST"
    echo "    Notarize separately with: xcrun notarytool submit ..."
fi

# --- Summary ---
echo
echo "==> [mac] Build summary"
echo "Library:"
file "$PKG_DIR"/lib/libu3v_cam*.dylib | head -3
echo
echo "Architectures present in the real dylib:"
lipo -info "$PKG_DIR"/lib/libu3v_cam.*.*.*.dylib 2>/dev/null \
    || lipo -info "$PKG_DIR"/lib/libu3v_cam.*.dylib 2>/dev/null \
    || true
echo
echo "Total exported symbols:"
nm -gU "$PKG_DIR"/lib/libu3v_cam.dylib 2>/dev/null | wc -l || true
echo
if [ -d "$APP_BUNDLE_DST" ]; then
    echo "GUI bundle:"
    file "$APP_BUNDLE_DST/Contents/MacOS/u3v_viewer"
    lipo -info "$APP_BUNDLE_DST/Contents/MacOS/u3v_viewer" || true
fi
echo
echo "==> [mac] Creating $ARCHIVE"
# ditto preserves resource forks + Unicode filenames + Unix permissions
# (better than plain zip on macOS). Falls back to zip if ditto absent.
if command -v ditto >/dev/null 2>&1; then
    ditto -c -k --sequesterRsrc --keepParent "$PKG_DIR" "$ARCHIVE"
else
    zip -r "$ARCHIVE" "$PKG_DIR"
fi

echo
echo "==> Done. Archive: $REPO_ROOT/$ARCHIVE"
ls -lh "$ARCHIVE"

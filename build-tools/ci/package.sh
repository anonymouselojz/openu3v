#!/usr/bin/env bash
# SPDX-License-Identifier: LGPL-2.1-or-later
# Copyright (C) 2026 Joe Zou
#
# Build the library, the C examples and the Qt viewer for one platform and
# stage two outputs:
#   dist/openu3v-<ver>-<plat>.{zip,tar.gz}   native package
#   dist/pylibs/<plat>/                      native files for the Python package
#
# Usage: build-tools/ci/package.sh <plat>
#   <plat> = windows-x64 | linux-x64 | linux-arm64 | macos-arm64 | macos-x64
# Windows needs libusb in third_party/libusb/lib/x64/ (see the workflow).
# Windows and macOS need QT_ROOT_DIR pointing at a Qt 6 install; Linux uses
# the distribution's Qt 6 packages.
set -euo pipefail

PLAT="${1:?platform name required}"
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT"

VER="$(sed -n 's/^project(u3v_cam_sdk VERSION \([0-9.]*\).*/\1/p' sdk/CMakeLists.txt)"
[ -n "$VER" ] || { echo "version not found in sdk/CMakeLists.txt" >&2; exit 1; }
NAME="openu3v-$VER-$PLAT"
BUILD="$ROOT/build-ci-$PLAT"
DIST="$ROOT/dist"
STAGE="$DIST/$NAME"
PYLIB="$DIST/pylibs/$PLAT"
rm -rf "$BUILD" "$STAGE" "$PYLIB"
mkdir -p "$STAGE"/{include/u3v,examples,lib,bin,docs} "$PYLIB"

echo "==> openu3v $VER for $PLAT"

case "$PLAT" in
  windows-*)
    : "${QT_ROOT_DIR:?set QT_ROOT_DIR to the Qt 6 install (msvc2022_64)}"
    cmake -S . -B "$BUILD" -DCMAKE_PREFIX_PATH="$QT_ROOT_DIR" \
          -DU3V_BUILD_EXAMPLES=ON -DU3V_BUILD_TOOLS=OFF
    ;;
  linux-*)
    cmake -S build-tools/linux-cmake -B "$BUILD" -DCMAKE_BUILD_TYPE=Release \
          -DU3V_BUILD_GUI=ON -DU3V_BUILD_EXAMPLES=ON -DU3V_BUILD_TOOLS=OFF
    ;;
  macos-*)
    : "${QT_ROOT_DIR:?set QT_ROOT_DIR to the Qt 6 install (macos)}"
    cmake -S build-tools/mac-cmake -B "$BUILD" -DCMAKE_BUILD_TYPE=Release \
          -DCMAKE_OSX_ARCHITECTURES="$(uname -m)" -DCMAKE_OSX_DEPLOYMENT_TARGET=12.0 \
          -DCMAKE_PREFIX_PATH="$QT_ROOT_DIR" \
          -DU3V_BUILD_GUI=ON -DU3V_BUILD_EXAMPLES=ON -DU3V_BUILD_TOOLS=OFF
    ;;
  *) echo "unknown platform $PLAT" >&2; exit 1 ;;
esac
cmake --build "$BUILD" --config Release --parallel

# Public headers only (the stable API surface).
for h in u3v_sdk.h u3v_types.h u3v_camera.h u3v_stream.h u3v_pipeline.h u3v_plugin.h u3v_export.h; do
  cp "sdk/include/u3v/$h" "$STAGE/include/u3v/"
done
cp sdk/examples/*.c sdk/examples/LICENSE "$STAGE/examples/"
cp docs/DLL_USAGE.md docs/TRIGGER_USAGE.md "$STAGE/docs/"
cp LICENSE COPYING.LGPL-2.1 NOTICE README.md "$STAGE/"

case "$PLAT" in
  windows-*)
    SDK_OUT="$BUILD/sdk/Release"
    GUI_OUT="$BUILD/gui/Release"
    # The viewer folder already holds u3v_cam.dll, libusb and the Qt runtime
    # (windeployqt runs as a post-build step).
    cp -R "$GUI_OUT/." "$STAGE/bin/"
    cp docs/WINUSB_DRIVER_INSTALL.md "$STAGE/docs/"
    for f in u3v_viewer.exe u3v_cam.dll libusb-1.0.dll Qt6Core.dll Qt6Widgets.dll Qt6OpenGLWidgets.dll platforms/qwindows.dll; do
      [ -f "$STAGE/bin/$f" ] || { echo "missing bin/$f" >&2; exit 1; }
    done
    cp "$SDK_OUT/basic_capture.exe" "$SDK_OUT/multi_frame_capture.exe" "$STAGE/bin/"
    cp "$SDK_OUT/u3v_cam.lib" "$STAGE/lib/"
    cmp "$SDK_OUT/u3v_cam.dll" "$STAGE/bin/u3v_cam.dll"
    cp "$SDK_OUT/u3v_cam.dll" third_party/libusb/lib/x64/libusb-1.0.dll "$PYLIB/"
    ;;
  linux-*)
    cp -P "$BUILD"/libu3v_cam.so* "$STAGE/lib/"
    cp "$BUILD/basic_capture" "$BUILD/multi_frame_capture" "$BUILD/u3v_viewer" "$STAGE/bin/"
    cp build-tools/linux-x64-build/99-u3v.rules "$STAGE/"
    strip --strip-unneeded "$STAGE/lib/libu3v_cam.so.$VER" "$STAGE/bin/"*
    if ldd "$STAGE/bin/"* | grep 'not found'; then
      echo "unresolved library in bin/" >&2; exit 1
    fi
    cp "$STAGE/lib/libu3v_cam.so.$VER" "$PYLIB/libu3v_cam.so.2"
    ;;
  macos-*)
    cp -P "$BUILD"/libu3v_cam*.dylib "$STAGE/lib/"
    cp "$BUILD/basic_capture" "$BUILD/multi_frame_capture" "$STAGE/bin/"
    # Ship libusb next to the library so no Homebrew install is needed.
    REAL="$STAGE/lib/libu3v_cam.$VER.dylib"
    DEP="$(otool -L "$REAL" | awk '/libusb-1\.0/ {print $1; exit}')"
    [ -n "$DEP" ] || { echo "libusb dependency not found" >&2; exit 1; }
    cp "$DEP" "$STAGE/lib/libusb-1.0.0.dylib"
    chmod u+w "$STAGE/lib/libusb-1.0.0.dylib"
    install_name_tool -id @rpath/libusb-1.0.0.dylib "$STAGE/lib/libusb-1.0.0.dylib"
    install_name_tool -change "$DEP" @loader_path/libusb-1.0.0.dylib "$REAL"
    for b in "$STAGE/bin/"*; do
      install_name_tool -change "$DEP" @rpath/libusb-1.0.0.dylib "$b"
      install_name_tool -add_rpath @loader_path/../lib "$b" 2>/dev/null || true
    done
    strip -x "$REAL" "$STAGE/bin/"* || true

    # Viewer: a self-contained .app with the library, libusb and Qt inside.
    APP="$STAGE/bin/u3v_viewer.app"
    cp -R "$BUILD/u3v_viewer.app" "$APP"
    mkdir -p "$APP/Contents/Frameworks"
    cp "$REAL" "$APP/Contents/Frameworks/libu3v_cam.2.dylib"
    cp "$STAGE/lib/libusb-1.0.0.dylib" "$APP/Contents/Frameworks/"
    "$QT_ROOT_DIR/bin/macdeployqt" "$APP" -verbose=1
    strip -x "$APP/Contents/MacOS/u3v_viewer" || true

    if otool -L "$REAL" "$STAGE/bin/basic_capture" "$STAGE/bin/multi_frame_capture" \
         "$APP/Contents/MacOS/u3v_viewer" "$APP/Contents/Frameworks/"*.dylib \
         | grep -v ':$' | grep -E '/(opt/homebrew|usr/local|Users)/|'"$QT_ROOT_DIR" ; then
      echo "build-machine path still referenced" >&2; exit 1
    fi
    for f in "$STAGE/lib/libusb-1.0.0.dylib" "$REAL" "$STAGE/bin/basic_capture" "$STAGE/bin/multi_frame_capture"; do
      codesign --force --sign - "$f"
    done
    codesign --force --deep --sign - "$APP"
    cp "$REAL" "$PYLIB/libu3v_cam.2.dylib"
    cp "$STAGE/lib/libusb-1.0.0.dylib" "$PYLIB/"
    ;;
esac

# Smoke test: the Python binding loads this build and reports its version.
PYSTAGE="$DIST/pysmoke-$PLAT"
rm -rf "$PYSTAGE"; mkdir -p "$PYSTAGE/u3v_cam/_libs"
cp python/u3v_cam/*.py "$PYSTAGE/u3v_cam/"
cp -R "$PYLIB" "$PYSTAGE/u3v_cam/_libs/$PLAT"
PY="$(command -v python || command -v python3)"
(cd "$PYSTAGE" && "$PY" -c "import u3v_cam; v = u3v_cam.sdk_version(); print('loaded:', v); assert '$VER' in v")
rm -rf "$PYSTAGE"

cd "$DIST"
case "$PLAT" in
  linux-*) tar -czf "$NAME.tar.gz" "$NAME" ;;
  macos-*) ditto -c -k --keepParent "$NAME" "$NAME.zip" ;;
  *)       if command -v zip >/dev/null; then zip -qr "$NAME.zip" "$NAME"
           elif command -v 7z >/dev/null; then 7z a -tzip -bd "$NAME.zip" "$NAME" >/dev/null
           else powershell -NoProfile -Command "Compress-Archive -Path '$NAME' -DestinationPath '$NAME.zip'"; fi ;;
esac
rm -rf "$NAME"
ls -l "$DIST"

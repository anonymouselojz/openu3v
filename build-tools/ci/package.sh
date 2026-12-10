#!/usr/bin/env bash
# SPDX-License-Identifier: LGPL-2.1-or-later
# Copyright (C) 2026 Joe Zou
#
# Build the library and examples for one platform and stage two outputs:
#   dist/openu3v-<ver>-<plat>.{zip,tar.gz}   native package
#   dist/pylibs/<plat>/                      native files for the Python package
#
# Usage: build-tools/ci/package.sh <plat>
#   <plat> = windows-x64 | linux-x64 | linux-arm64 | macos-arm64 | macos-x64
# Windows needs libusb in third_party/libusb/lib/x64/ (see the workflow).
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
mkdir -p "$STAGE"/{include/u3v,examples} "$PYLIB"

echo "==> openu3v $VER for $PLAT"

case "$PLAT" in
  linux-*) RPATH='$ORIGIN/../lib;$ORIGIN' ;;
  macos-*) RPATH='@loader_path/../lib;@loader_path' ;;
  *)       RPATH='' ;;
esac

cmake -S sdk -B "$BUILD" -DCMAKE_BUILD_TYPE=Release \
      -DU3V_BUILD_EXAMPLES=ON -DU3V_BUILD_TOOLS=OFF \
      ${RPATH:+"-DCMAKE_BUILD_RPATH=$RPATH"}
cmake --build "$BUILD" --config Release --parallel

# Public headers only (the stable API surface).
for h in u3v_sdk.h u3v_types.h u3v_camera.h u3v_stream.h u3v_pipeline.h u3v_plugin.h u3v_export.h; do
  cp "sdk/include/u3v/$h" "$STAGE/include/u3v/"
done
cp sdk/examples/*.c sdk/examples/LICENSE "$STAGE/examples/"
cp LICENSE COPYING.LGPL-2.1 NOTICE README.md "$STAGE/"

case "$PLAT" in
  windows-*)
    OUT="$BUILD/Release"
    mkdir -p "$STAGE/bin" "$STAGE/lib"
    cp "$OUT/u3v_cam.dll" third_party/libusb/lib/x64/libusb-1.0.dll "$STAGE/bin/"
    cp "$OUT/basic_capture.exe" "$OUT/multi_frame_capture.exe" "$STAGE/bin/"
    cp "$OUT/u3v_cam.lib" "$STAGE/lib/"
    cp "$OUT/u3v_cam.dll" third_party/libusb/lib/x64/libusb-1.0.dll "$PYLIB/"
    ;;
  linux-*)
    mkdir -p "$STAGE/lib" "$STAGE/bin"
    cp -P "$BUILD"/libu3v_cam.so* "$STAGE/lib/"
    cp "$BUILD/basic_capture" "$BUILD/multi_frame_capture" "$STAGE/bin/"
    strip --strip-unneeded "$STAGE/lib/libu3v_cam.so.$VER" "$STAGE/bin/"*
    cp "$STAGE/lib/libu3v_cam.so.$VER" "$PYLIB/libu3v_cam.so.2"
    ;;
  macos-*)
    mkdir -p "$STAGE/lib" "$STAGE/bin"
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
    done
    if otool -L "$REAL" "$STAGE/bin/"* | grep -E '/(opt/homebrew|usr/local)/' ; then
      echo "Homebrew path still referenced" >&2; exit 1
    fi
    strip -x "$REAL" "$STAGE/bin/"* || true
    for f in "$STAGE/lib/libusb-1.0.0.dylib" "$REAL" "$STAGE/bin/"*; do
      codesign --force --sign - "$f"
    done
    cp "$REAL" "$PYLIB/libu3v_cam.2.dylib"
    cp "$STAGE/lib/libusb-1.0.0.dylib" "$PYLIB/"
    ;;
  *) echo "unknown platform $PLAT" >&2; exit 1 ;;
esac

# Smoke test: the Python binding loads this build and reports its version.
PYSTAGE="$DIST/pysmoke-$PLAT"
rm -rf "$PYSTAGE"; mkdir -p "$PYSTAGE/u3v_cam/_libs"
cp python/u3v_cam/*.py "$PYSTAGE/u3v_cam/"
cp -R "$PYLIB" "$PYSTAGE/u3v_cam/_libs/$PLAT"
PY="$(command -v python3 || command -v python)"
(cd "$PYSTAGE" && "$PY" -c "import u3v_cam; v = u3v_cam.sdk_version(); print('loaded:', v); assert '$VER' in v")
rm -rf "$PYSTAGE"

cd "$DIST"
case "$PLAT" in
  linux-*) tar -czf "$NAME.tar.gz" "$NAME" ;;
  *)       if command -v zip >/dev/null; then zip -qr "$NAME.zip" "$NAME"
           elif command -v 7z >/dev/null; then 7z a -tzip -bd "$NAME.zip" "$NAME" >/dev/null
           else powershell -NoProfile -Command "Compress-Archive -Path '$NAME' -DestinationPath '$NAME.zip'"; fi ;;
esac
rm -rf "$NAME"
ls -l "$DIST"

#!/usr/bin/env bash
# SPDX-License-Identifier: LGPL-2.1-or-later
# Copyright (C) 2026 Joe Zou
#
# Assemble the cross-platform Python package from dist/pylibs/<plat>/ folders
# produced by package.sh on each platform.
#   dist/openu3v-<ver>-python.zip
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT"
VER="$(sed -n 's/^project(u3v_cam_sdk VERSION \([0-9.]*\).*/\1/p' sdk/CMakeLists.txt)"
PYVER="$(sed -n 's/^version = "\(.*\)"/\1/p' python/pyproject.toml)"
[ "$VER" = "$PYVER" ] || { echo "version mismatch: sdk $VER, python $PYVER" >&2; exit 1; }

NAME="openu3v-$VER-python"
STAGE="dist/$NAME"
rm -rf "$STAGE"; mkdir -p "$STAGE"

git ls-files python | grep -v '^python/u3v_cam/_libs/' | while read -r f; do
  dst="$STAGE/${f#python/}"
  mkdir -p "$(dirname "$dst")"
  cp "$f" "$dst"
done
cp LICENSE COPYING.LGPL-2.1 NOTICE "$STAGE/"

found=0
for d in dist/pylibs/*/; do
  plat="$(basename "$d")"
  mkdir -p "$STAGE/u3v_cam/_libs/$plat"
  cp -R "$d". "$STAGE/u3v_cam/_libs/$plat/"
  found=$((found + 1))
done
[ "$found" -gt 0 ] || { echo "no dist/pylibs/<plat> folders" >&2; exit 1; }
echo "platforms bundled: $found"

cd dist
rm -f "$NAME.zip"
zip -qr "$NAME.zip" "$NAME"
rm -rf "$NAME"
ls -l "$NAME.zip"

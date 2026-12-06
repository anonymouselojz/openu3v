#!/usr/bin/env bash
# One-time dependency installation for macOS (Apple Silicon + Intel).
# Idempotent — safe to re-run. Requires internet access.
set -euo pipefail

if [ "$(uname -s)" != "Darwin" ]; then
    echo "[ERROR] This script is macOS-only. You are on $(uname -s)."
    exit 1
fi

echo "==> Detecting platform"
sw_vers
echo "Arch: $(uname -m)"
echo

# --- Homebrew ---
if ! command -v brew >/dev/null 2>&1; then
    echo "[ERROR] Homebrew not installed."
    echo "        Install it first: https://brew.sh/"
    echo "        Then re-run this script."
    exit 1
fi

BREW_PREFIX="$(brew --prefix)"
echo "Homebrew prefix: $BREW_PREFIX"
case "$BREW_PREFIX" in
    /opt/homebrew)   echo "  (Apple Silicon native)" ;;
    /usr/local)      echo "  (Intel Mac native, or Rosetta on Apple Silicon)" ;;
    *)               echo "  (custom prefix — both archs of build_mac.sh expect /opt/homebrew or /usr/local)" ;;
esac
echo

# --- Xcode Command Line Tools ---
# Provides clang + ld64. Required for any native compilation.
if ! xcode-select -p >/dev/null 2>&1; then
    echo "==> Triggering Xcode Command Line Tools install (GUI prompt)"
    xcode-select --install || true
    echo "    Re-run this script after the install dialog completes."
    exit 1
fi
echo "Xcode CLT: $(xcode-select -p)"
echo

# --- Brew packages ---
echo "==> Installing build toolchain + libusb + Qt6"
brew update
brew install \
    cmake \
    ninja \
    pkg-config \
    libusb \
    qt@6

# qt@6 is keg-only — its bin (qmake6) and pkgconfig directories are not on
# PATH / PKG_CONFIG_PATH by default. The build script handles this via
# CMAKE_PREFIX_PATH, but warn here in case the user wants `qmake6` interactive.
QT6_PREFIX="$BREW_PREFIX/opt/qt@6"
if [ -d "$QT6_PREFIX" ]; then
    echo
    echo "==> Qt6 installed at: $QT6_PREFIX"
    echo "    To use qmake6 interactively, add to your shell profile:"
    echo "        export PATH=\"$QT6_PREFIX/bin:\$PATH\""
    echo "        export PKG_CONFIG_PATH=\"$QT6_PREFIX/lib/pkgconfig:\$PKG_CONFIG_PATH\""
fi

echo
echo "==> Versions"
clang --version | head -1
cmake --version | head -1
ninja --version
pkg-config --modversion libusb-1.0
"$QT6_PREFIX/bin/qmake6" --version 2>/dev/null | head -2 || echo "(qmake6 missing — should not happen)"
echo
echo "==> Done. You can now run: bash build-tools/mac-build/build_mac.sh"

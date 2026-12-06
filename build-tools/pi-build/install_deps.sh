#!/usr/bin/env bash
# One-time dependency installation for Raspberry Pi 5 / Ubuntu 22.04 ARM64.
# Run with sudo, requires internet access. Idempotent — safe to re-run.
set -euo pipefail

if [ "$(id -u)" -ne 0 ]; then
    echo "[ERROR] Run with sudo: sudo bash $0"
    exit 1
fi

echo "==> Detecting platform"
uname -a
. /etc/os-release
echo "OS: $PRETTY_NAME"
echo "Arch: $(uname -m)"
echo

if [ "$(uname -m)" != "aarch64" ]; then
    echo "[WARN] This script targets ARM64 (aarch64). You are on $(uname -m)."
    read -r -p "Continue anyway? [y/N] " ans
    [ "$ans" = "y" ] || [ "$ans" = "Y" ] || exit 1
fi

echo "==> Updating apt index"
apt-get update

echo "==> Installing build toolchain + libusb + Qt6"
apt-get install -y --no-install-recommends \
    build-essential \
    cmake \
    ninja-build \
    pkg-config \
    libusb-1.0-0-dev \
    qt6-base-dev \
    qt6-tools-dev \
    qt6-tools-dev-tools \
    libqt6opengl6-dev \
    libgl1-mesa-dev \
    libglvnd-dev \
    libegl1-mesa-dev \
    libglu1-mesa-dev \
    file

echo "==> Installing udev rule (non-root USB3 Vision access)"
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
if [ -f "$SCRIPT_DIR/99-u3v.rules" ]; then
    install -m 0644 "$SCRIPT_DIR/99-u3v.rules" /etc/udev/rules.d/99-u3v.rules
    udevadm control --reload-rules
    udevadm trigger
    echo "    Installed /etc/udev/rules.d/99-u3v.rules — replug camera to apply."
else
    echo "[WARN] 99-u3v.rules not found next to this script; skipping."
fi

echo
echo "==> Versions"
gcc --version | head -1
cmake --version | head -1
qmake6 --version 2>/dev/null | head -2 || echo "(qmake6 missing — should not happen)"
pkg-config --modversion libusb-1.0
echo
echo "==> Done. You can now run: bash build_arm64.sh"

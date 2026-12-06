# U3V SDK — ARM64 (Ubuntu 22.04) Native Build

This package contains the U3V camera SDK source plus a self-contained
build script. Run it on any ARM64 Linux box with Ubuntu 22.04 to
produce a native ARM64 release.

## Recommended hosts

| Host | OS | Notes |
|---|---|---|
| **NVIDIA Jetson Orin Nano** | JetPack 6 = Ubuntu 22.04 | ⭐ Recommended — targets glibc 2.35 |
| **Raspberry Pi 5** | Ubuntu 22.04 (server) | Works but desktop currently ships 24.04 by default |
| Pi 5 with Ubuntu 24.04 | glibc 2.39 | ⚠️ Output won't run on Ubuntu 22.04 — use only if all your users are on 24.04+, OR install Docker and build inside a 22.04 container |

## Quick start (3 commands)

```bash
# Extract the source package (the name carries the version + build commit,
# e.g. u3v-sdk-2.3.2-linux-arm64-build-011ad98.tar.gz). tar.gz preserves the
# Unix mode bits, so no chmod dance is needed.
tar -xzf u3v-sdk-*-linux-arm64-build-*.tar.gz
cd u3v-sdk-*-linux-arm64-build

# 1. One-time dependency install (needs internet)
sudo bash build-tools/pi-build/install_deps.sh

# 2. Compile + package
bash build-tools/pi-build/build_arm64.sh

# 3. Install udev rule so non-root users can access the camera
sudo cp build-tools/pi-build/99-u3v.rules /etc/udev/rules.d/
sudo udevadm control --reload-rules
sudo udevadm trigger
sudo usermod -aG plugdev "$USER"   # log out / back in to take effect
```

The build script outputs to:
```
dist/ubuntu22.04-arm64/
├── lib/libu3v_cam.so       (+ symlinks)
├── bin/u3v_viewer          (Qt6 GUI)
├── bin/basic_capture       (CLI sample, if examples/ present)
├── bin/u3v_diag            (CLI sample, if examples/ present)
├── include/u3v/*.h         (public API headers)
├── examples/*.c            (sample source)
└── run_viewer.sh           (launcher with LD_LIBRARY_PATH set)
```

Copy the `dist/ubuntu22.04-arm64/` directory back to the
Windows host (alongside `ubuntu22.04-x64/`).

## Run the GUI

```bash
cd dist/ubuntu22.04-arm64
./run_viewer.sh
```

If you see "permission denied" opening the camera, the udev rule above
is missing, or you haven't logged out/back in after `usermod -aG plugdev`.

## Verify the build

```bash
cd dist/ubuntu22.04-arm64

file lib/libu3v_cam.so
# Expect: ELF 64-bit LSB shared object, ARM aarch64, ...

nm -D --defined-only lib/libu3v_cam.so | wc -l
# Expect: a few hundred exported symbols

ldd bin/u3v_viewer
# Expect: libu3v_cam.so, libQt6Widgets.so, libusb-1.0.so, libc.so etc.
```

## System info expected

- **Hardware**: Raspberry Pi 5 (8GB recommended for Qt build)
- **OS**: Ubuntu 22.04 LTS ARM64 (or Raspberry Pi OS Bookworm with Qt6)
- **Disk**: ~3 GB free (Qt6 dev packages + build tree)
- **Build time**: ~5 min on Pi 5 (8GB)

## Troubleshooting

**`qmake6: command not found`** — re-run `sudo bash install_deps.sh`,
make sure `qt6-base-dev` installed without errors.

**`Could not find package PkgConfig`** — `sudo apt install pkg-config`.

**OOM during compile** — Pi 5 4GB version: add swap before compile:
```bash
sudo dphys-swapfile swapoff
sudo sed -i 's/CONF_SWAPSIZE=.*/CONF_SWAPSIZE=2048/' /etc/dphys-swapfile
sudo dphys-swapfile setup && sudo dphys-swapfile swapon
```

**`/dev/bus/usb/.../...: Permission denied`** — udev rule missing
(see Quick start step 3) or you didn't log out after `usermod`.

**Camera not detected** — check `lsusb -v | grep -A2 "USB Vision"` to
confirm it's enumerating with class `EF/02/01`.

## What's in this zip

```
u3v-pi-build/
├── sdk/                        # SDK source (C, libusb-based)
│   ├── src/*.c
│   ├── include/u3v/*.h
│   └── examples/*.c
├── gui/                        # Qt6 GUI source (C++)
│   ├── *.cpp / *.h
└── build-tools/
    ├── linux-cmake/CMakeLists.txt
    └── pi-build/
        ├── install_deps.sh
        ├── build_arm64.sh
        ├── 99-u3v.rules
        └── README_PI.md        # ← you are here
```

The original Windows `CMakeLists.txt` files (under `sdk/` and `gui/`)
are NOT used on Linux — `build-tools/linux-cmake/CMakeLists.txt` is a
parallel configuration that references the same source files.

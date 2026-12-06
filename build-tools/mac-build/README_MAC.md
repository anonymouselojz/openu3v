# U3V SDK — macOS (Apple Silicon + Intel) Native Build

This package contains the U3V camera SDK source plus self-contained Mac
build scripts. Run it on any macOS 11+ machine (Apple Silicon or Intel)
to produce a universal-binary native release.

## Recommended hosts

| Host | OS | Notes |
|---|---|---|
| **Apple Silicon (M1/M2/M3/M4)** | macOS 12+ | ⭐ Recommended — builds arm64 natively, x86_64 slice via Clang cross-arch |
| Intel Mac | macOS 11+ | Works, but the arm64 slice is also cross-compiled by the same Clang |

The output is a **universal binary** by default (both `arm64` and `x86_64`
slices in a single `.dylib` / `.app`), so any modern Mac can run it.

## Quick start (3 commands)

```bash
# Extract the source package (the name carries the version + build commit,
# e.g. u3v-sdk-2.3.2-macos-build-011ad98.tar.gz). tar.gz preserves the Unix
# mode bits, so no chmod dance is needed.
tar -xzf u3v-sdk-*-macos-build-*.tar.gz
cd u3v-sdk-*-macos-build

# 1. One-time dependency install (needs Homebrew + internet)
bash build-tools/mac-build/install_deps.sh

# 2. Compile + package (universal binary)
bash build-tools/mac-build/build_mac.sh
```

The build script outputs to:
```
dist/macos-universal/
├── lib/libu3v_cam.dylib        (+ versioned symlinks)
├── bin/u3v_viewer.app          (Qt6 GUI bundle, .app)
├── bin/basic_capture           (CLI sample, if examples/ present)
├── include/u3v/*.h             (public API headers)
├── examples/*.c                (sample source)
└── run_viewer.sh               (launcher that calls `open u3v_viewer.app`)
```

Copy the `dist/macos-universal/` directory back to the
Windows host (alongside `ubuntu22.04-x64/`, `ubuntu22.04-arm64/`).

## Build arm64 only (skip x86_64)

For faster iteration on Apple Silicon when you don't need the Intel slice:
```bash
ARCHS="arm64" bash build-tools/mac-build/build_mac.sh
```

## Run the GUI

```bash
cd dist/macos-universal
./run_viewer.sh
# or just: open bin/u3v_viewer.app
```

If macOS Gatekeeper blocks the app (unsigned build), right-click → Open
→ Open Anyway. Once allowed, double-click works thereafter. For signed
builds the dialog does not appear.

## Verify the build

```bash
cd dist/macos-universal

file lib/libu3v_cam.dylib
# Expect: Mach-O universal binary with 2 architectures: arm64 + x86_64

lipo -info lib/libu3v_cam.*.*.*.dylib
# Expect: Architectures in the fat file: ... are: x86_64 arm64

nm -gU lib/libu3v_cam.dylib | wc -l
# Expect: a few hundred exported (T) symbols
```

## System requirements

- **macOS 11 (Big Sur)** or newer — deployment target locked at 11.0 so
  binaries run on any supported Mac
- **Homebrew** must be installed (https://brew.sh/)
- **Xcode Command Line Tools** — `install_deps.sh` triggers the GUI prompt
  if missing
- ~3 GB free disk (Qt6 + universal build tree)
- Build time: ~3–4 min on M2/M3 (8GB)

## Troubleshooting

**`brew: command not found`** — install Homebrew from https://brew.sh/

**`qmake6: command not found`** — re-run `install_deps.sh`, ensure `qt@6`
installed without errors. Qt6 is keg-only; `build_mac.sh` finds it via
`CMAKE_PREFIX_PATH` so it doesn't need to be on `$PATH`.

**`Could NOT find PkgConfig`** — `brew install pkg-config`.

**`libusb-1.0 not found` from pkg-config** — `brew install libusb`, then
re-run `build_mac.sh`. The script sets `PKG_CONFIG_PATH` to find it.

**`ld: symbol(s) not found for architecture x86_64`** — Intel-side missing
deps. Make sure `brew install libusb qt@6` succeeded; on Apple Silicon
Homebrew, both arm64 and x86_64 slices come bundled with the universal
Homebrew packages.

**App won't open: "cannot be opened because the developer cannot be
verified"** — unsigned build + Gatekeeper. Right-click → Open → Open
Anyway. Or sign before distributing (see `INTERNAL_MAC_BUILD_MANUAL.md`).

**Camera not detected** — check `system_profiler SPUSBDataType | grep -A5
"USB3 Vision"`. libusb on macOS can access most USB devices in user space
without entitlements, but the device must not be claimed by another driver.

## What's in this zip

```
u3v-mac-build/
├── sdk/                           # SDK source (C, libusb-based)
│   ├── src/*.c
│   ├── include/u3v/*.h
│   └── examples/*.c
├── gui/                           # Qt6 GUI source (C++)
└── build-tools/
    ├── mac-cmake/CMakeLists.txt   # macOS-only CMake configuration
    └── mac-build/
        ├── install_deps.sh
        ├── build_mac.sh
        └── README_MAC.md          # ← you are here
```

The Windows `CMakeLists.txt` files (under `sdk/` and `gui/`) are NOT
used on macOS — `build-tools/mac-cmake/CMakeLists.txt` is a parallel
configuration that references the same source files.

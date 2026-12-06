# U3V SDK — Windows x64 Native Build

This package contains the U3V camera SDK source. Build it on Windows to
produce the `u3v_cam.dll` + `u3v_viewer.exe` release. This is an archival
source snapshot; the name carries the version + build commit, e.g.
`u3v-sdk-2.3.2-windows-x64-build-011ad98.tar.gz`.

## Prerequisites

| Tool | Version | Notes |
|---|---|---|
| **Qt** | **6.8.3, MSVC 2022 64-bit** | The pinned toolchain — do not use an older Qt. Needed for the viewer (`u3v_viewer.exe`). |
| **Visual Studio 2022** | MSVC v143 | Or the Build Tools 2022 with the C++ workload. |
| **CMake** | 3.16+ | |
| bundled libusb | (in `third_party/libusb/`) | No separate install; used for the DLL. |

## Quick start

```bat
REM Extract the source package (tar is built into Windows 10/11).
tar -xzf u3v-sdk-2.3.2-windows-x64-build-<hash>.tar.gz
cd u3v-sdk-2.3.2-windows-x64-build

REM 1. Configure + build a Release under build-win-full\ (point CMAKE_PREFIX_PATH
REM    at your Qt 6.8.3 MSVC 2022 kit).
cmake -S . -B build-win-full -DCMAKE_BUILD_TYPE=Release ^
      -DCMAKE_PREFIX_PATH="C:/Qt/6.8.3/msvc2022_64"
cmake --build build-win-full --config Release

REM 2. Assemble the package zip (bundles DLL + viewer + Qt runtime + plugins).
powershell -ExecutionPolicy Bypass -File build-tools\make_windows_package.ps1
```

The packaging step consumes the `build-win-full\` Release output and writes
`release\Binary\u3v-sdk-<version>-windows-x64.zip`.

## Release gate (every shipped binary)

Before shipping, confirm each binary (`u3v_cam.dll`, `u3v_viewer.exe`, examples,
plugins) carries the correct VERSIONINFO (version + developer `Joe Zou`, no copyright
or trademark fields) and passes a strings/identity scan — no build paths,
`.pdb` paths, internal module names, or identity beyond the developer line. On Windows use a byte-level
scan (ASCII **and** UTF-16 for the VERSIONINFO fields), not `strings`.

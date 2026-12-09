# ==============================================================================
#  U3V SDK - Windows x64 packaging
#
#  Naming convention (2.2.0+): u3v-sdk-<version>-windows-x64.zip
#  Consumes an existing MSVC Release build under build-win-full/ and produces a
#  ready-to-ship zip in the repo root.
#
#  Usage:
#    powershell -ExecutionPolicy Bypass -File build-tools\make_windows_package.ps1
# ==============================================================================
$ErrorActionPreference = 'Stop'
$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$repoRoot  = (Resolve-Path (Join-Path $scriptDir '..')).Path
Set-Location $repoRoot

# --- Discover version from root CMakeLists.txt ---
$cmakeText = Get-Content -Raw (Join-Path $repoRoot 'CMakeLists.txt')
if ($cmakeText -notmatch 'project\([^)]*VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)') {
    Write-Error 'Could not find project VERSION in CMakeLists.txt'
}
$version = $matches[1]
$pkgName = "u3v-sdk-$version-windows-x64"
$stage   = Join-Path $repoRoot "build-win-full\$pkgName"
$binaryDir = Join-Path $repoRoot 'release\Binary'
if (-not (Test-Path $binaryDir)) { New-Item -ItemType Directory -Path $binaryDir | Out-Null }
$zipPath = Join-Path $binaryDir "$pkgName.zip"

Write-Host ""
Write-Host "=== U3V SDK Windows package ==="
Write-Host "Version : $version"
Write-Host "Stage   : $stage"
Write-Host "Output  : $zipPath"
Write-Host ""

# --- Prereq: build-win-full/gui/Release must exist and be current ---
$viewerExe = Join-Path $repoRoot 'build-win-full\gui\Release\u3v_viewer.exe'
$camDll    = Join-Path $repoRoot 'build-win-full\sdk\Release\u3v_cam.dll'
if (-not (Test-Path $viewerExe)) {
    Write-Error "Missing $viewerExe — run cmake --build build-win-full --config Release first."
}
if (-not (Test-Path $camDll)) {
    Write-Error "Missing $camDll — build the SDK library first."
}

# --- Clean staging area ---
if (Test-Path $stage)   { Remove-Item -Recurse -Force $stage }
if (Test-Path $zipPath) { Remove-Item -Force $zipPath }
New-Item -ItemType Directory -Path $stage | Out-Null

# --- Layout inside the zip ---
#   bin/     u3v_viewer.exe + Qt runtime + libusb + u3v_cam.dll + plugins/
#   lib/     u3v_cam.lib (import lib for applications)
#   include/ SDK headers
#   examples/ basic_capture.exe
#   tools/   zadig-2.9.exe + LICENSE + README-driver (WinUSB installer)
#   docs/    DLL_USAGE.md, TRIGGER_USAGE.md
foreach ($sub in 'bin','bin\plugins','lib','include\u3v','examples','tools','docs') {
    New-Item -ItemType Directory -Path (Join-Path $stage $sub) -Force | Out-Null
}

# bin/ = viewer's complete deploy tree (already has Qt+libusb+plugins from
# gui/CMakeLists.txt post-build), copied wholesale.
Copy-Item -Recurse -Force `
    (Join-Path $repoRoot 'build-win-full\gui\Release\*') `
    (Join-Path $stage 'bin') `
    -Exclude '*.pdb','*.ilk','*.exp','*.lib'

# lib/ = import library for applications
Copy-Item -Force `
    (Join-Path $repoRoot 'build-win-full\sdk\Release\u3v_cam.lib') `
    (Join-Path $stage 'lib')

# include/u3v/ = public SDK headers ONLY.
# The full sdk/include/u3v/ tree still holds internal-but-not-src headers
# (u3v_usb.h / u3v_protocol.h / u3v_imx296.h / u3v_basler.h / u3v_xml.h)
# that must NEVER be shipped — they expose low-level USB/GenCP protocol
# details and sensor register maps. Explicit allow-list below.
$publicHeaders = @(
    'u3v_sdk.h',      # umbrella
    'u3v_types.h',    # status codes, buffer, PFNC (USB3 Vision spec only)
    'u3v_camera.h',   # control API + u3v_cam_info_t (opaque camera handle)
    'u3v_stream.h',   # streaming API
    'u3v_pipeline.h', # ISP pipeline host API
    'u3v_plugin.h',   # ISP plugin author ABI (for third-party plugin devs)
    'u3v_export.h'    # DLL export macros
)
foreach ($h in $publicHeaders) {
    Copy-Item -Force (Join-Path $repoRoot "sdk\include\u3v\$h") `
                     (Join-Path $stage 'include\u3v')
}

# examples/ = basic_capture + multi_frame_capture (CLI references)
$basicCap = Join-Path $repoRoot 'build-win-full\sdk\Release\basic_capture.exe'
if (Test-Path $basicCap) {
    Copy-Item -Force $basicCap (Join-Path $stage 'examples')
}
Copy-Item -Force `
    (Join-Path $repoRoot 'sdk\examples\basic_capture.c') `
    (Join-Path $stage 'examples')

$multiFrame = Join-Path $repoRoot 'build-win-full\sdk\Release\multi_frame_capture.exe'
if (Test-Path $multiFrame) {
    Copy-Item -Force $multiFrame (Join-Path $stage 'examples')
}
Copy-Item -Force `
    (Join-Path $repoRoot 'sdk\examples\multi_frame_capture.c') `
    (Join-Path $stage 'examples')

Copy-Item -Force (Join-Path $repoRoot 'sdk\examples\LICENSE') (Join-Path $stage 'examples')

# docs/ — user guides
foreach ($d in 'DLL_USAGE.md','TRIGGER_USAGE.md') {
    Copy-Item -Force (Join-Path $repoRoot "docs\$d") (Join-Path $stage 'docs')
}

# License files (required with every distribution)
foreach ($f in 'LICENSE','COPYING.LGPL-2.1','NOTICE') {
    Copy-Item -Force (Join-Path $repoRoot $f) $stage
}

# tools/ — WinUSB driver installer (Zadig) required for first-time Windows
# setup: users must install WinUSB on the U3V device before the SDK can
# enumerate it. zadig-2.9.exe is a third-party GPLv3 binary and is NOT in the
# repository: download it from https://zadig.akeo.ie/ into
# build-tools\windows-driver\ before packaging. LICENSE + README are tracked.
$zadigExe        = Join-Path $repoRoot 'build-tools\windows-driver\zadig-2.9.exe'
$zadigLicense    = Join-Path $repoRoot 'build-tools\windows-driver\LICENSE-zadig.txt'
$zadigReadme     = Join-Path $repoRoot 'build-tools\windows-driver\README-driver.txt'
$winusbGuide     = Join-Path $repoRoot 'docs\WINUSB_DRIVER_INSTALL.md'
foreach ($f in @($zadigExe, $zadigLicense, $zadigReadme, $winusbGuide)) {
    if (-not (Test-Path $f)) {
        Write-Error "Missing driver-installer asset: $f"
    }
}
Copy-Item -Force $zadigExe     (Join-Path $stage 'tools')
Copy-Item -Force $zadigLicense (Join-Path $stage 'tools')
Copy-Item -Force $zadigReadme  (Join-Path $stage 'tools')
Copy-Item -Force $winusbGuide  $stage

# Write a small README pointing users at the right things
$readme = @"
U3V Camera SDK $version — Windows x64
=====================================

Layout
------
  bin/                        u3v_viewer.exe and everything it needs at runtime
  bin/plugins/                Optional processing plugins (empty by default)
  lib/                        u3v_cam.lib — import library for MSVC link
  include/u3v/                Public SDK headers (#include <u3v/u3v_sdk.h>)
  examples/                   basic_capture — minimal CLI capture example
                              multi_frame_capture — MultiFrame N-frame acquisition example
  tools/                      WinUSB driver installer (Zadig 2.9)
  WINUSB_DRIVER_INSTALL.md    Driver installation guide (READ FIRST on new machines)
  docs/                       DLL_USAGE.md, TRIGGER_USAGE.md

First-time driver install
-------------------------
  Read WINUSB_DRIVER_INSTALL.md, then run tools\zadig-2.9.exe as
  Administrator to install the WinUSB driver on your U3V camera.
  Required once per Windows machine before the SDK can enumerate the
  device.

Quick start (viewer)
--------------------
  bin\u3v_viewer.exe
  Connect -> select camera -> Preview.
  Color IMX296 users: unfold the "Color / ISP" section for demosaic /
  white-balance / gamma / CCM controls.

Quick start (SDK link)
----------------------
  MSVC command line:
    cl your_app.c /I "path\to\include" "path\to\lib\u3v_cam.lib"
  Deploy u3v_cam.dll + libusb-1.0.dll next to your .exe.

See docs\DLL_USAGE.md to integrate the library into your application.
"@
Set-Content -Path (Join-Path $stage 'README.txt') -Value $readme -Encoding UTF8

# --- Public-header sanity grep. Zero hits expected. ---
Write-Host "Header leakage check..."
$leakPattern = 'GENCP|ABRM|SBRM|SIRM|IMX296_REG|BASLER_REG|libusb|WinUSB|regmap|u3v_usb_handle_t|u3v_protocol_t|u3v_image_leader_t|u3v_image_trailer_t|LEADER_MAGIC|TRAILER_MAGIC'
$includeDir = Join-Path $stage 'include'
$leaks = Select-String -Path (Join-Path $includeDir '*.h'), (Join-Path $includeDir '**/*.h') -Pattern $leakPattern -ErrorAction SilentlyContinue
if ($leaks) {
    Write-Host "ERROR: internal symbols leaked into public headers:" -ForegroundColor Red
    $leaks | ForEach-Object { Write-Host "  $($_.Path):$($_.LineNumber): $($_.Line)" }
    exit 1
}

# --- Zip ---
Write-Host "Compressing..."
Compress-Archive -Path (Join-Path $stage '*') -DestinationPath $zipPath -CompressionLevel Optimal -Force

$zipInfo = Get-Item $zipPath
Write-Host ""
Write-Host "=== SUCCESS ==="
Write-Host ("Package : {0}" -f $zipPath)
Write-Host ("Size    : {0:N1} MB" -f ($zipInfo.Length / 1MB))
Write-Host ""

# Optional: leave the stage dir alone so user can inspect. Comment out to nuke:
# Remove-Item -Recurse -Force $stage

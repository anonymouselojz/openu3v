## Downloads

| Package | Platform |
|---|---|
| `openu3v-<version>-windows-x64.zip` | Windows 10 / 11, x64 |
| `openu3v-<version>-linux-x64.tar.gz` | Linux x64 (glibc 2.35 or later, e.g. Ubuntu 22.04+, Debian 12+) |
| `openu3v-<version>-linux-arm64.tar.gz` | Linux arm64: Raspberry Pi 5 (64-bit OS), NVIDIA Jetson (JetPack 6) |
| `openu3v-<version>-macos-arm64.zip` | macOS on Apple silicon |
| `openu3v-<version>-macos-x64.zip` | macOS on Intel |
| `openu3v-<version>-python.zip` | Python 3.8+ package with the native library for all five platforms |

`SHA256SUMS.txt` lists the checksum of every package.

Each native package contains `include/` (the public headers), `bin/` and
`lib/` (the library and the example programs), the example sources in
`examples/`, and the license files.

## Getting started

- **Windows:** install the WinUSB driver for the camera once with Zadig, then
  run `bin\basic_capture.exe`.
- **Linux:** install libusb (`sudo apt install libusb-1.0-0`) and the udev
  rule from the repository (`build-tools/linux-x64-build/99-u3v.rules`), then
  run `bin/basic_capture`.
- **macOS:** nothing to install; run `bin/basic_capture`.
- **Python:** unzip the Python package, `pip install numpy`, add the folder to
  `PYTHONPATH` and run `python examples/basic_capture.py`.

See the [README](https://github.com/anonymouselojz/openu3v#readme) and the
[library guide](https://github.com/anonymouselojz/openu3v/blob/main/docs/DLL_USAGE.md)
for details.

## License

LGPL-2.1-or-later with the openu3v plugin exception; examples under MIT.

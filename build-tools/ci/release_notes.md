## Downloads

| Package | Platform |
|---|---|
| `openu3v-@VERSION@-windows-x64.zip` | Windows 10 / 11, x64 |
| `openu3v-@VERSION@-linux-x64.tar.gz` | Linux x64 (glibc 2.35 or later, e.g. Ubuntu 22.04+, Debian 12+) |
| `openu3v-@VERSION@-linux-arm64.tar.gz` | Linux arm64: Raspberry Pi 5 (64-bit OS), NVIDIA Jetson (JetPack 6) |
| `openu3v-@VERSION@-macos-arm64.zip` | macOS 12 or later on Apple silicon |
| `openu3v-@VERSION@-macos-x64.zip` | macOS 12 or later on Intel |
| `openu3v-@VERSION@-python.zip` | Python 3.8+ package with the native library for all five platforms |

`SHA256SUMS.txt` lists the checksum of every package.

Each native package contains:

- `bin/`: the camera viewer `u3v_viewer`, the example programs and, on Windows, the library
- `lib/`: the library
- `include/`: the public headers
- `examples/`: the example sources
- `docs/`: the library and trigger guides
- the license files

## Getting started

**Windows:** install the WinUSB driver for the camera once with [Zadig](https://zadig.akeo.ie/) (see `docs/WINUSB_DRIVER_INSTALL.md`), then run `bin\u3v_viewer.exe`.

**Linux:** install libusb and the Qt 6 runtime, and the udev rule included in the package, then run `bin/u3v_viewer`:

```
sudo apt install libusb-1.0-0 libqt6widgets6 libqt6openglwidgets6
sudo cp 99-u3v.rules /etc/udev/rules.d/ && sudo udevadm control --reload-rules
```

**macOS:** nothing to install; open `bin/u3v_viewer.app`. On first launch, right-click the app and choose Open.

**Python:** unzip the Python package, run `pip install numpy`, add the folder to `PYTHONPATH`, and run `python examples/basic_capture.py`.

See the [README](https://github.com/anonymouselojz/openu3v#readme) and the [library guide](https://github.com/anonymouselojz/openu3v/blob/main/docs/DLL_USAGE.md) for details.

## License

LGPL-2.1-or-later with the openu3v plugin exception; examples under MIT. The viewer uses Qt under the LGPL-3.0.

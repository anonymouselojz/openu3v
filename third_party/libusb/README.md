# libusb

openu3v uses [libusb](https://libusb.info/) 1.0 (LGPL-2.1-or-later), always as
a separate shared library.

- **Linux / macOS:** install the system package (`libusb-1.0-0-dev` on
  Debian/Ubuntu, `brew install libusb` on macOS). CMake finds it through
  pkg-config.
- **Windows:** only the header is in this repository. Download the libusb
  Windows binaries (1.0.28 or later; 1.0.30 is the tested version) from
  https://github.com/libusb/libusb/releases and copy the MSVC x64 files to:

  ```
  third_party/libusb/lib/x64/libusb-1.0.dll
  third_party/libusb/lib/x64/libusb-1.0.lib
  ```

  Or point CMake at another tree with the same layout:
  `-DU3V_LIBUSB_ROOT=C:/path/to/libusb`.

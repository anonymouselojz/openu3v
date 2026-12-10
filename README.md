# openu3v

An open-source C library and Python package for USB3 Vision industrial
cameras, with a Qt viewer. It discovers cameras, configures the image and
trigger settings, and receives frames at full bus speed, on Windows, Linux and
macOS.

- Plain C API with a single header (`u3v_sdk.h`) and a Python package
  (`u3v_cam`) on top of the same library
- Free-run, software trigger and hardware trigger (Line inputs)
- Several cameras at once, each streaming independently
- Frame completeness checks: torn or short frames are reported, never
  returned as good images
- Automatic recovery when a free-running camera stops sending
- Processing plugins (demosaic, colour, custom processing) loaded at run time
  through a small, stable plugin interface
- Diagnostic tool (`u3v_probe`) that writes a device report for any camera

## Supported cameras

| Camera | Status |
|---|---|
| [InnoMaker U3V-CAM-IMX296-M](https://www.inno-maker.com/product/u3v-imx296-gs/) (Sony IMX296 global shutter, mono) | Verified, tested on every release |
| [InnoMaker U3V-CAM-IMX296-C](https://www.inno-maker.com/product/u3v-cam-imx296-c/) (Sony IMX296 global shutter, colour) | Verified, tested on every release |
| [InnoMaker U3V-CAM-GMAX4002-M](https://www.inno-maker.com/product/u3v-cam-gmax4002-m/) (Gpixel GMAX4002 global shutter, mono) | Supported |
| [InnoMaker U3V-CAM-GMAX4002-C](https://www.inno-maker.com/product/u3v-cam-gmax4002-c/) (Gpixel GMAX4002 global shutter, colour) | Supported |
| Other USB3 Vision cameras | Image acquisition and the basic settings read from the camera's own description file; coverage is being extended |

Using a camera that is not listed? Run `u3v_probe` (see
[sdk/tools/USAGE.md](sdk/tools/USAGE.md)) and open an issue with the two
files it writes.

## Platforms

| OS | Architectures |
|---|---|
| Windows 10 / 11 | x64 |
| Linux (glibc) | x64, arm64 (Raspberry Pi 5, Jetson) |
| macOS | arm64, x64 |

## Download

Prebuilt packages for every platform above, and a Python package that
bundles all of them, are on the
[releases page](https://github.com/anonymouselojz/openu3v/releases/latest).
To build from source instead, see [Building](#building).

## Repository layout

```
sdk/include/u3v/   public headers (include u3v_sdk.h)
sdk/src/           library source
sdk/examples/      C examples (MIT licensed)
sdk/tools/         u3v_probe, loss_bench
python/            Python package u3v_cam, examples (MIT licensed), tests
gui/               Qt 6 viewer
docs/              user guides
build-tools/       per-platform build and packaging scripts
third_party/       libusb header (the library itself is installed separately)
```

## Building

Requirements: CMake 3.16 or later, a C11 compiler, and libusb 1.0
(see [third_party/libusb/README.md](third_party/libusb/README.md)). The
viewer additionally needs Qt 6 (Widgets, OpenGLWidgets).

**Library and examples only** (no Qt needed):

```
cmake -S sdk -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

**Everything, including the viewer:**

```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=<path to Qt 6>
cmake --build build --config Release
```

Options:

| Option | Default | Effect |
|---|---|---|
| `U3V_BUILD_EXAMPLES` | ON | C example programs |
| `U3V_BUILD_TOOLS` | OFF | `u3v_probe` and `loss_bench` |
| `U3V_BUILD_PLUGIN_EXAMPLES` | OFF | Example processing plugin |

Per-platform build and packaging scripts are in `build-tools/`
(`make_windows_package.ps1`, `linux-x64-build/`, `pi-build/`, `mac-build/`,
`package_python.ps1`).

## Device access

- **Windows:** the camera needs the WinUSB driver. Install it once per camera
  with Zadig, see [docs/WINUSB_DRIVER_INSTALL.md](docs/WINUSB_DRIVER_INSTALL.md).
- **Linux:** allow non-root access with a udev rule:

  ```
  sudo cp build-tools/linux-x64-build/99-u3v.rules /etc/udev/rules.d/
  sudo udevadm control --reload-rules && sudo udevadm trigger
  ```

- **macOS:** no driver installation needed.

## Quick start

### C

```c
#include <u3v/u3v_sdk.h>

u3v_sdk_init();

u3v_camera_t *cam = NULL;
u3v_camera_open(&cam, 0);                       /* first camera */
u3v_camera_set_pixel_format(cam, PFNC_MONO8);
u3v_camera_set_exposure(cam, 10000);            /* microseconds */
u3v_camera_set_acq_mode(cam, U3V_ACQ_MODE_CONTINUOUS);

uint32_t payload = 0;
u3v_camera_get_payload_size(cam, &payload);

u3v_stream_t *stream = NULL;
u3v_stream_config_t cfg = { .num_buffers = 4, .timeout_ms = 5000, .transfer_size = 0 };
u3v_stream_create(&stream, cam, &cfg);

u3v_buffer_t buf;
u3v_buffer_alloc(&buf, payload);

u3v_camera_start(cam);
if (u3v_stream_grab(stream, &buf) == U3V_OK)
    u3v_buffer_save(&buf, "frame.pgm");
u3v_camera_stop(cam);

u3v_buffer_free(&buf);
u3v_stream_destroy(stream);
u3v_camera_close(cam);
u3v_sdk_shutdown();
```

Every call returns a `u3v_status_t`; check it in real code, as
[sdk/examples/basic_capture.c](sdk/examples/basic_capture.c) does.

### Python

```python
import u3v_cam

print(u3v_cam.list_cameras())

with u3v_cam.Camera(index=0) as cam:
    cam.exposure_us = 10000
    cam.start()
    frame = cam.read_frame()        # numpy array
    cam.stop()
```

The Python package finds the library through `U3V_CAM_DLL` (Windows) or
`U3V_CAM_LIB` (Linux / macOS), or in `u3v_cam/_libs/<platform>/`. See
[python/README.md](python/README.md).

## Documentation

- [docs/DLL_USAGE.md](docs/DLL_USAGE.md): library integration guide (C and Python)
- [docs/TRIGGER_USAGE.md](docs/TRIGGER_USAGE.md): software and hardware trigger
- [python/README.md](python/README.md): Python package
- [sdk/tools/USAGE.md](sdk/tools/USAGE.md): `u3v_probe` device reports

## Processing plugins

Plugins are shared libraries that the library loads at run time and runs on
every frame. They are written against the public interface in
[sdk/include/u3v/u3v_plugin.h](sdk/include/u3v/u3v_plugin.h); a minimal
example is in [sdk/examples/plugin_passthrough/](sdk/examples/plugin_passthrough/).
Plugins that use only this interface may be distributed under any license
(see the plugin exception in [LICENSE](LICENSE)).

Colour processing for colour cameras is provided by plugins that are
distributed separately. Without them, colour cameras deliver the raw Bayer
image, which you can convert with your own code.

## Contributing

Issues and pull requests are welcome. Commits must be signed off
(Developer Certificate of Origin); see [CONTRIBUTING.md](CONTRIBUTING.md).

## License

- Library, headers, Python package, viewer and tools: GNU Lesser General
  Public License 2.1 or later, with the openu3v plugin exception
  ([LICENSE](LICENSE), [COPYING.LGPL-2.1](COPYING.LGPL-2.1))
- Examples in `sdk/examples/` and `python/examples/`: MIT
- Third-party components: see [NOTICE](NOTICE)

USB3 Vision is a trademark of the Association for Advancing Automation (A3).
GenICam is a trademark of the European Machine Vision Association (EMVA).
openu3v is an independent project and is not certified by or affiliated with
either organisation.

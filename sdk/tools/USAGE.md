# u3v_probe — camera diagnostic and device-report tool

`u3v_probe` checks that a U3V camera works with openu3v and writes a
diagnostic report plus the camera's GenICam XML. Attach both files to a
device report when asking for support of a new camera.

## Quick commands

```
u3v_probe                          # list all U3V devices
u3v_probe 0                        # full report -> <serial>-diagnostic.txt + <serial>-camera.xml
u3v_probe 0 --full ov9281          # full report -> ov9281-diagnostic.txt + ov9281-camera.xml
u3v_probe 0 --info                 # USB + bootstrap registers only (stdout)
u3v_probe 0 --xml-out cam.xml      # save raw GenICam XML only
u3v_probe 0 --regmap               # 29-field curated regmap (stdout)
u3v_probe 0 --features             # full XML feature enumeration (stdout)
u3v_probe 0 --stream 60            # grab 60 frames, report fps (stdout)
u3v_probe -h | --help
```

## Output structure

`<prefix>-diagnostic.txt` contains 6 sections plus a one-line verdict:

| Section | Contents |
|---|---|
| Header | tool version, SDK version, date (UTC), OS/Arch |
| [1/6] USB descriptor | VID:PID, manufacturer / model / serial (both discovery + ABRM views), firmware version, sensor + max resolution |
| [2/6] Bootstrap registers | ABRM keys, SBRM contents, SIRM contents — the GenCP foundation |
| [3/6] GenICam XML | Download status, decompressed size, save path |
| [4/6] Curated regmap | The 29 SDK-tracked fields: name, address, live value |
| [5/6] Full feature enumeration | Every XML element with `<Address>`: name, address, tag type (IntReg / StringReg / …), length, access mode, live value (sorted by address) |
| [6/6] Stream test | Current config + frame grab benchmark: fps + drops + avg payload |
| Verdict | one-line health summary |

`<prefix>-camera.xml` is the raw GenICam XML with a 3-line traceable comment header injected before the XML body. ZIP-compressed XML is auto-decompressed before saving.

## Reporting a new camera

Run `u3v_probe 0` with the camera connected and attach the two files it
writes (`<serial>-diagnostic.txt` and `<serial>-camera.xml`) to a new
device-report issue on the project page.

## Building

Built when the `U3V_BUILD_TOOLS` CMake option is on (off by default):

```bash
cmake -S . -B build -DU3V_BUILD_TOOLS=ON
cmake --build build --target u3v_probe
```

The same option works with every platform build.

## Known limits

- The stream test uses **the camera's current config** at the moment of probe. If no prior configuration has been written, defaults are typically `width_max × height_max @ Mono8`. For meaningful fps numbers on a specific config, configure the camera with another tool first (or set known params before running `--stream`).
- The full enumeration ([5/6]) only includes XML elements with a **direct `<Address>` sub-tag**. Features exposed solely through `<pValue>` indirection are recorded under their backing `IntReg` name rather than the user-facing feature name. Same address, different label — useful for understanding the layering but not always intuitive.
- `WO` (write-only) registers are listed but not read.
- ZIP-compressed GenICam XML (common case) is **auto-decompressed** before saving — `<prefix>-camera.xml` is plain text, not the original ZIP blob.
- Probe inherits the SDK's driver requirements: WinUSB on Windows, libusb access on Linux. On Linux, run as root or install proper udev rules.
- Probe enumerates up to 16 devices and up to 2048 XML features. Bump the limits in source if hitting them (unlikely in practice).

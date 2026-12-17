# machine-copilot
Magnet-mounted ESP32-S3 module that learns a machine's healthy sound, vibration and temperature and flags drift on-device. No cloud in the decision loop.

## Development status

This is the v1 development tree. The build environments, portable core
interfaces, Python reference, CI, the `s3_raw` capture path and the portable
feature extraction are in place. The feature code is not wired into the normal
firmware yet; the real-recordings gold test and on-board FFT timing are pending
the prototype. Scoring, storage and networking follow; see
[docs/architecture.md](docs/architecture.md) for the design baseline and
[docs/features.md](docs/features.md) for the feature definitions.

## Building locally

Prerequisites: PlatformIO Core 6.2 and Python 3.10 or newer.

```bash
python -m pip install -r requirements-dev.txt
pio test -e native
python -m pytest tools/
pio run -e s3
```

The Python suite builds a small shared library from `lib/core` to compare the
C++ and Python features; a C++ compiler is needed. `pio run -e s3_raw` builds
the raw capture variant. The normal `s3` build still boots to a boot log; raw
capture lives in `s3_raw`.

On Windows, the ESP-IDF builder rejects a PlatformIO core directory whose path
contains spaces. If your user profile path has a space, point
`PLATFORMIO_CORE_DIR` at a directory without spaces before installing the
platform, for example `C:\pio`:

```powershell
$env:PLATFORMIO_CORE_DIR = "C:\pio"
```

## Raw capture

Flash the raw environment and connect the native USB port (the USB
Serial/JTAG port, not the UART bridge used for logs):

```bash
pio run -e s3_raw -t upload
python tools/capture.py --port COM5 --seconds 60 --label sano_v2 \
    --metadata fan_speed=2 --metadata mount=magnet
```

The capture tool sends `PING` and `START`, verifies block sequence continuity,
and saves the raw arrays and metadata in `data/<label>.npz`. The binary
protocol and the `.npz` array layout are documented in
[docs/raw-protocol.md](docs/raw-protocol.md).

The firmware and protocol are implemented, but the 60 s board acceptance still
has to be run on the prototype. No measurement from that run is published yet.

## License

Firmware, tests and tools are released under the MIT License; see
[LICENSE](LICENSE). Hardware design files under `hardware/` are released under
the CERN Open Hardware Licence Version 2 - Weakly Reciprocal
(CERN-OHL-W-2.0); see [hardware/LICENSE](hardware/LICENSE).

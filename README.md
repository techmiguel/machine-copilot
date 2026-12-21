# machine-copilot
Magnet-mounted ESP32-S3 module that learns a machine's healthy sound, vibration and temperature and flags drift on-device. No cloud in the decision loop.

## Development status

This is the v1 development tree. The portable core (features, signature,
scoring, hysteresis, states, guided learning, failure hints, flash record log),
the Python reference, CI and the `s3_raw` capture path are in place. The `s3`
firmware runs the whole local chain: sensing, features, guided learning,
decision, LED and buzzer, history and event logs in flash, and a password
protected web panel, plus Telegram and MQTT alerts with Home Assistant
discovery, and a battery cycle mode with deep sleep and wake-on-motion. None
of it has run on the prototype yet: the real-recordings gold test, on-board
timing and every measured result are pending the bench.

See [docs/architecture.md](docs/architecture.md) for the design baseline,
[docs/features.md](docs/features.md) for the feature definitions,
[docs/model.md](docs/model.md) for the model and learning,
[docs/web-api.md](docs/web-api.md) for the panel, API and storage,
[docs/alerts.md](docs/alerts.md) for Telegram and MQTT,
[docs/power.md](docs/power.md) for the power modes, and
[docs/bench-guide.md](docs/bench-guide.md) for flashing, first setup and the
learning procedure.

The v1 board is in [hardware/](hardware/README.md): design only, not
fabricated.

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

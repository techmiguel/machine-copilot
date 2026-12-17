# machine-copilot
Magnet-mounted ESP32-S3 module that learns a machine's healthy sound, vibration and temperature and flags drift on-device. No cloud in the decision loop.

## Development status

This is the v1 development skeleton. The build environments, the portable core
interfaces, the Python reference layout and CI are in place. Sensor capture,
feature extraction, scoring, storage and networking are added in later tasks;
see [docs/architecture.md](docs/architecture.md) for the design baseline.

## Building locally

Prerequisites: PlatformIO Core 6.2 and Python 3.10 or newer.

```bash
python -m pip install -r requirements-dev.txt
pio test -e native
python -m pytest tools/
pio run -e s3
```

`pio run -e s3_raw` builds the raw capture variant. The firmware currently
boots to a boot log and does not initialize sensors yet.

## License

Firmware, tests and tools are released under the MIT License; see
[LICENSE](LICENSE). Hardware design files under `hardware/` are released under
the CERN Open Hardware Licence Version 2 - Weakly Reciprocal
(CERN-OHL-W-2.0); see [hardware/LICENSE](hardware/LICENSE).


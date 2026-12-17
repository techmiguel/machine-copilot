# Testing

## Native core tests

`pio test -e native` builds `lib/core` with Unity and runs the host tests in
`test/test_core/`. MC-C1 checks the v1 feature counts, the empty signature
defaults, the scorer result defaults, the hysteresis defaults and the initial
state of the state machine. MC-C2 adds the CRC-32 vector and a golden raw block
that must match the Python encoder byte for byte.

The tests deliberately do not claim that feature extraction or scoring is
implemented; those algorithms arrive in MC-C3 and MC-C4.

On Windows, PlatformIO uses the host MinGW toolchain. If MinGW is installed
under a path containing spaces, the link step can fail while locating
`default-manifest.o`; use a MinGW installation under a path without spaces or
let the CI job run the native tests.

## Python reference tests

```bash
python -m pytest tools/
```

The tests cover the reference feature layout, the raw protocol encoder and
parser, sequence tracking, capture array building, `.npz` metadata and a fake
serial round trip. The numerical feature reference and the golden comparison
are added in MC-C3.

## Firmware build

```bash
pio run -e s3
pio run -e s3_raw
```

The `s3` environment targets the ESP32-S3 DevKitC-1 board with ESP-IDF 5.5.3
through PlatformIO platform 6.13.0. The `s3_raw` environment adds the raw
capture mode. The normal firmware currently prints a boot log; the raw
environment initializes the microphone, IMU and both NTC channels and streams
binary blocks over the native USB port.

The ESP-IDF builder also rejects whitespace in the PlatformIO core directory.
On Windows, set `PLATFORMIO_CORE_DIR` to a path without spaces when the user
profile path contains one.

The 60 s no-loss capture needs the assembled prototype and is tracked as the
MC-C2 hardware acceptance.

## Continuous integration

The GitHub Actions workflow has three jobs:

- Native core tests: `pio test -e native`
- Python reference tests: `python -m pytest tools/`
- Firmware build: `pio run -e s3` and `pio run -e s3_raw`

Sensor measurements, the golden feature test, the fan demonstration and the
24 h run require hardware and are tracked by their own tasks.

# Testing

## Native core tests

`pio test -e native` builds `lib/core` with Unity and runs the host tests in
`test/test_core/`. The MC-C1 tests check the v1 feature counts, the empty
signature defaults, the scorer result defaults, the hysteresis defaults and
the initial state of the state machine.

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

The MC-C1 tests cover the reference feature layout: band edges, feature counts
and unique feature names. The numerical reference and the golden comparison
are added in MC-C3.

## Firmware build

```bash
pio run -e s3
pio run -e s3_raw
```

The `s3` environment targets the ESP32-S3 DevKitC-1 board with ESP-IDF 5.5.3
through PlatformIO platform 6.13.0. The `s3_raw` environment is the raw
capture variant. The firmware currently prints a boot log and does not
initialize sensors.

## Continuous integration

The GitHub Actions workflow has three jobs:

- Native core tests: `pio test -e native`
- Python reference tests: `python -m pytest tools/`
- Firmware build: `pio run -e s3`

Sensor measurements, the golden feature test, the fan demonstration and the
24 h run require hardware and are tracked by their own tasks.

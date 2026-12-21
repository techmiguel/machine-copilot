# Testing

## Native core tests

`pio test -e native` builds `lib/core` with Unity and runs the host tests in
`test/test_core/`. MC-C1 checks the feature layout, signature defaults, scorer
defaults, hysteresis defaults and the initial state. MC-C2 adds the CRC-32
vector and a golden raw block that must match the Python encoder byte for
byte. MC-C3 adds the FFT bin test, synthetic audio/vibration/temperature
features and their expected values. MC-C4 adds Welford, D near 1 on healthy
synthetic data, the five-second spike and sustained-drift hysteresis cases,
state transitions, learned thresholds and the model serialization round trip.

`test/test_runtime/` (MC-C5) checks that the streaming audio accumulator gives
exactly the batch features, the rotation estimate against a blade-pass tone and
a mains line, the failure hints, the history and event record codecs, the flash
record log (wrap-around, remount, a torn write after a power cut) and a full
guided learning run on a synthetic machine (off baseline, rotation, three
starts, `T_start`, validation thresholds). MC-C6 adds the alert text and JSON,
and MC-C7 the hysteresis state kept across deep sleep.

On Windows, PlatformIO uses the host MinGW toolchain. If MinGW is installed
under a path containing spaces, the link step can fail while locating
`default-manifest.o`. Map the MinGW folder to a drive letter and point GCC at
it, for example in Git Bash:

```bash
subst W: "C:\path with spaces\mingw64"   # from PowerShell or cmd
export PATH="/w/bin:$PATH" GCC_EXEC_PREFIX="W:/lib/gcc/"
pio test -e native
```

## Python reference tests

```bash
python -m pytest tools/
```

The tests cover the reference feature layout, the raw protocol encoder and
parser, sequence tracking, capture array building, `.npz` metadata, a fake
serial round trip, the numerical feature extraction and the Python model
reference (Welford, scoring, hysteresis, state machine and thresholds).

### C++/Python feature equivalence

The feature test compiles the portable core into a shared helper library and
compares the C++ and Python features on three synthetic cases per signal. Build
it explicitly if you want to avoid the automatic build inside the test:

```bash
python tools/build_native_core.py
MC_NATIVE_CORE_LIB=build/native/libmccore.so python -m pytest tools/
```

On Windows the helper is `build/native/mccore.dll`; set the variable to that
path. Every scalar feature must agree within
`1e-6 + 1e-3 * |reference|`.

This is the algorithmic equivalence check. The real three-recording gold test
still has to run once the prototype and the MC-C2 captures exist; the small
recordings belong in `data/golden/`. On-board FFT timing and CPU load also need
the board.

## Firmware build

```bash
pio run -e s3
pio run -e s3_raw
```

The `s3` environment targets the ESP32-S3 DevKitC-1 board (8 MB flash, custom
`partitions.csv`) with ESP-IDF 5.5.3 through PlatformIO platform 6.13.0. It
runs the monitoring firmware: sensors, features, guided learning, decision,
LED/buzzer, flash logs and the web panel. The `s3_raw` environment adds the raw
capture mode, which initializes the microphone, IMU and both NTC channels and
streams binary blocks over the native USB port.

The ESP-IDF builder also rejects whitespace in the PlatformIO core directory.
On Windows, set `PLATFORMIO_CORE_DIR` to a path without spaces when the user
profile path contains one.

The 60 s no-loss capture needs the assembled prototype and is tracked as the
MC-C2 hardware acceptance.

## Continuous integration

The GitHub Actions workflow has three jobs:

- Native core tests: `pio test -e native`
- Python reference tests: builds the native helper library and runs
  `python -m pytest tools/`
- Firmware build: `pio run -e s3` and `pio run -e s3_raw`

Sensor measurements, the real golden feature test, the fan demonstration and
the 24 h run require hardware and are tracked by their own tasks.

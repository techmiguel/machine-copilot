# Architecture

Status: v1 design baseline. The repository currently contains the build
skeleton and interfaces; the signal chain is implemented in the tasks listed
at the end of this document.

## Summary

The module learns the healthy signature of a machine from sound, vibration and
temperature, then scores every new window against that signature. The decision
runs on the board. The network only publishes results and carries alerts; a
Wi-Fi outage does not stop the local decision.

The v1 model is statistical: mean and variance per feature and per machine
state, with hysteresis. It is not a neural network.

## Tasks and data flow

```text
 Sensors                          ESP32-S3 firmware                         Outputs
 ┌───────────────┐  I2S 48 kHz ┌──────────────┐   ┌──────────────────────────┐   ┌──────────────┐
 │ MEMS microphone├───────────►│ audio_task   ├──►│ decision_task (1 Hz)     ├──►│ LED / buzzer │
 └───────────────┘             │ FFT 1024     │   │ state: off/starting/work │   │ (no network) │
 ┌───────────────┐  I2C / SPI  │ bands 8–16k  │   │ signature per state      │   └──────────────┘
 │ IMU           ├───────────►│ vib_task     ├──►│ score D + EWMA           ├──►┌──────────────┐
 └───────────────┘  FIFO 1 kHz │ FFT 1024     │   │ hysteresis + hints       │   │ storage_task │
 ┌───────────────┐  ADC 1 Hz   └──────────────┘   └────────────┬─────────────┘   │ LittleFS     │
 │ NTC machine + ├───────────► temp_task ──────────────────────┘                 └──────┬───────┘
 │ NTC ambient   │                                                   events ──► net_task ──► web,
 └───────────────┘                                                   (never blocks the      MQTT, Telegram
                                                                      decision)
```

- `decision_task` does not depend on the network.
- The portable core in `lib/core/` has no ESP-IDF dependency and is tested on
  the host.
- `tools/ref/` mirrors the feature layout and algorithms in Python so the C++
  implementation can be compared against it on the same raw data.
- The `s3_raw` environment bypasses the feature and decision tasks and streams
  raw audio, vibration and temperature blocks over the native USB port for
  `tools/capture.py`. Its binary format is documented in
  [raw-protocol.md](raw-protocol.md).
- The exact feature definitions and units are in
  [features.md](features.md). The current portable implementation uses its own
  FFT for native tests; the ESP32 path still has to be timed with esp-dsp.
- The portable signature, scoring, hysteresis, state and persistence model is
  described in [model.md](model.md). The NVS and HTTP integration is not done.

## Sensors and features

| Signal | Sampling | Window | Features per second |
|---|---|---|---|
| Sound | I2S 48 kHz, 24-bit | 1024-sample FFT (21.3 ms, Hann), average power over 1 s | log energy in 8 bands of 1 kHz from 8 to 16 kHz; total level; kurtosis of the 8–16 kHz envelope |
| Vibration | IMU at 1 kHz through FIFO, highest-energy axis or magnitude | 1024-sample FFT (~1 s, ~1 Hz resolution) | amplitude at 1x, 2x and 3x of the learned rotation frequency; log energy in 5–50, 50–100, 100–200 and 200–500 Hz; RMS |
| Temperature | ADC at 1 Hz | 60 s | ΔT = T(machine) − T(ambient) and its slope in °C/min |

The vibration path is rotation-tracked. The design target is 5–200 Hz for
imbalance and harmonic tracking; the 200–500 Hz band is available with the
MPU6050 sampled at 1 kHz. The 50–100 Hz band is one band, not the full
vibration range. Monitoring only 50–100 Hz would miss the 1x component of a
desk fan at 15–23 Hz.

The statistical core is designed to keep under 2 KB of state. That statement
is about the statistical core, not about the audio I2S path and 1024-point
FFTs, which are separate. The memory budget is verified when the feature and
signature code is complete.

## States, signature and scoring

- **State:** `off` when vibration RMS and sound level are below the learned
  floor plus a margin; `starting` for the first `T_start` seconds after the
  machine turns on (`T_start` is learned); `working` after that.
- **Signature:** mean and variance per feature, learned with Welford's
  algorithm and a variance floor so the score does not divide by near-zero.
  Learning is guided: button or API, at least 20 min in `working` and
  3 starts.
- **Score:** D is the mean of z² over the features of the current state, with
  z = (x − μ) / σ. A healthy machine has D ≈ 1.
- **Hysteresis:** EWMA of D with α ≈ 0.1 (~10 s). The alarm is raised when
  EWMA stays above `T_on` for 10 decisions and cleared when it stays below
  `T_off` for 30. `T_on` is set from the healthy validation run: percentile
  99.9 × 1.5, minimum 3. `T_off = 0.6 × T_on`. The signature does not adapt
  during v1 operation.
- **Failure hints:** high 1x z → possible imbalance; high 2x z → possible
  misalignment; many harmonics or subharmonics → possible looseness or belt;
  8–16 kHz bands and kurtosis → possible bearing issue; rising ΔT in `working`
  → thermal drift. These are hints, never a diagnosis.

## Local decision and networking

The local LED and buzzer are driven without network access. Events are queued
persistently so they can be delivered after a network outage. The storage ring
is designed to keep roughly one record per minute (~16 bytes) in a LittleFS
ring; the web panel, MQTT with Home Assistant discovery and Telegram delivery
are added in the later tasks.

## Energy modes

The continuous mode runs on USB or a machine supply. Battery mode plans for a
deep sleep plus a short measurement window, with wake-on-motion from the IMU
interrupt. The estimated consumption table in the project guide is a design
estimate; measured values replace it in MC-T3.

## Open design points

- MC-T1 will produce the blind listening test and the fan demonstration. Until
  then, "before your ears catch it" is not used as a claim.
- One signature per fan speed in v1. A speed change is therefore a change of
  operating point, not a fault; this is a documented limitation.
- The PCB (MC-H1) replaces the prototype microphone and IMU with the parts
  selected there. The prototype keeps the INMP441 and MPU6050.

## Task map

| Task | Scope |
|---|---|
| MC-C1 | PlatformIO build, portable core interfaces, Python layout, CI |
| MC-C2 | Raw sensor capture and serial recording tool |
| MC-C3 | Feature extraction in C++ and Python, golden test |
| MC-C4 | States, signature, scoring, hysteresis and persistence |
| MC-C5 | Storage, web panel and security |
| MC-C6 | Telegram and MQTT notifications |
| MC-C7 | Battery modes and wake-on-motion |
| MC-T1 | Fan demonstration and blind listening test |
| MC-T3 | Measured power by mode |
| MC-T4 | 24 h healthy run without false alarms |
| MC-H1 | PCB v1 |

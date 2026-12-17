# Feature extraction

Status: the portable C++ extraction and the Python reference are implemented
and cross-checked on synthetic data in CI. The real three-recording gold test
and the on-board FFT timing still need the prototype.

The feature vector has 20 values: 10 audio, 8 vibration and 2 temperature.
The C++ definitions are in `lib/core/features.*`; the reference is
`tools/ref/features.py`. The same definitions are used by the native test
library.

## Units and shared processing

| Group | Feature | Unit |
|---|---|---|
| Audio | 8 band log energies | dBFS |
| Audio | total level | dBFS |
| Audio | envelope kurtosis | dimensionless |
| Vibration | 1x, 2x, 3x amplitudes | g peak |
| Vibration | 4 band log energies | dB relative to 1 g² |
| Vibration | RMS | g |
| Temperature | delta T | °C |
| Temperature | slope | °C/min |

FFT size is 1024 in both the audio and vibration paths. The window is the
periodic Hann window `w[n] = 0.5 - 0.5 cos(2*pi*n/1024)`. The power of a
one-sided bin is `2 * |X[k]|^2 / (N * sum(w^2))`; the DC and Nyquist terms, if
used, have factor 1 instead of 2. All logs use `10 * log10(power + 1e-12)`.
The floor maps a zero power to -120 dB.

The portable implementation uses a double-precision radix-2 FFT. The ESP32
build still has to switch this path to esp-dsp and measure it on the board;
that measurement is part of MC-C3 and is pending the prototype.

## Audio

The input is exactly one second: 48,000 signed int32 samples containing
24-bit microphone values. Samples are normalized by `2^23` before processing.

- Frames: 1024-sample Hann windows with hop 512. One second gives 92 frames,
  covering samples 0 through 47,615; the last 384 samples are used only for
  the total level.
- Band power: for each of the eight half-open bands 8-9, 9-10, ..., 15-16 kHz,
  sum the one-sided bins in the band for each frame, then average over the 92
  frames.
- The eight band log energies are `10 * log10(mean band power + 1e-12)`.
- Total level is the time-domain value
  `10 * log10(mean(x^2) + 1e-12)` over all 48,000 samples.
- The 8-16 kHz envelope is the per-frame square root of the sum of the eight
  band powers. Its kurtosis is the Pearson fourth moment over the 92 envelope
  values. It is reported as zero when the envelope mean is non-positive, the
  variance is at most `1e-30`, or the variance is at most `1e-20 * mean^2`.
  The relative floor prevents a steady tone from producing a huge kurtosis
  from floating-point noise.

## Vibration

The input is 1024 interleaved `x, y, z` int16 accelerometer samples at 1 kHz.
Values are converted to g with the supplied `lsb_per_g` (8,192 for the
prototype's +/-4 g range). Each axis has its mean removed. The axis with the
largest variance (AC energy) is selected.

The selected axis is windowed with the same 1024-sample Hann window and FFT.
RMS is computed on the unwindowed, mean-removed selected axis.

- Band log energies cover half-open bands 5-50, 50-100, 100-200 and
  200-500 Hz, using the same one-sided power normalization.
- For harmonic `h` in 1, 2, 3, the target is `h * rotation_hz`. The amplitude
  is the maximum of `2 * |X[k]| / sum(w)` in the three bins around the target
  bin. If the target is at or above the 500 Hz Nyquist frequency, that
  harmonic is reported as zero.

`rotation_hz` must be positive. It is an input to feature extraction; how it
is learned and stored is part of the signature / state work, not this module.
The highest-energy axis is used instead of the vector magnitude so that a
rotating 1x vibration is not converted into a DC term by the vector norm.

## Temperature

The input is 60 one-second samples of machine and ambient temperature.
`delta_c` is the mean of `T(machine) - T(ambient)`. The slope is the
least-squares slope of that difference against time, converted from °C/s to
°C/min. The temperature channels are not filtered.

## Cross-language verification

- `test/test_core/test_main.cpp` checks the FFT, audio tones, vibration
  harmonics/RMS, temperature ramps and the native feature counts.
- `tools/tests/test_features.py` checks the reference values.
- `tools/tests/test_native_equivalence.py` compiles `lib/core` into a small
  shared library through `tools/build_native_core.py` and compares C++ and
  Python on three synthetic cases per signal. Every scalar feature must agree
  within `1e-6 + 1e-3 * |reference|`.

The synthetic test covers the mathematical equivalence, not the real-machine
golden test. Three captured recordings still have to be added to
`data/golden/` and checked on the actual capture data.

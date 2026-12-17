"""Reference feature extraction for the v1 statistical model.

The algorithm is intentionally the same as lib/core/features.*:

- Audio: 1024-sample periodic Hann windows with 50% overlap, one-sided
  power spectra averaged over a 1 s block, eight 1 kHz bands from 8 to
  16 kHz, a time-domain full-band level and kurtosis of the 8-16 kHz
  short-time RMS envelope.
- Vibration: 1024 samples at 1 kHz on the highest-AC-energy axis, mean
  removed; 5-50, 50-100, 100-200 and 200-500 Hz band powers; 1x, 2x and
  3x peak amplitudes around the learned rotation frequency; RMS.
- Temperature: 60 one-second samples; delta T and its least-squares slope
  in degrees Celsius per minute.

Log energies are 10*log10(power + 1e-12) in dB (audio relative to full
scale, vibration relative to 1 g^2). The 1x/2x/3x vibration amplitudes
are peak values in g. The exact contract is documented in
docs/features.md.
"""

from __future__ import annotations

import math
from typing import Final

import numpy as np

AUDIO_SAMPLE_RATE_HZ: Final = 48_000
AUDIO_WINDOW_SIZE: Final = 1024
AUDIO_HOP_SIZE: Final = 512
AUDIO_FEATURE_SAMPLES: Final = AUDIO_SAMPLE_RATE_HZ
AUDIO_FFT_FRAMES: Final = (
    1 + (AUDIO_FEATURE_SAMPLES - AUDIO_WINDOW_SIZE) // AUDIO_HOP_SIZE
)
AUDIO_BAND_EDGES_HZ: Final[tuple[tuple[int, int], ...]] = tuple(
    (8_000 + index * 1_000, 9_000 + index * 1_000) for index in range(8)
)

VIBRATION_SAMPLE_RATE_HZ: Final = 1_000
VIBRATION_WINDOW_SIZE: Final = 1024
VIBRATION_BAND_EDGES_HZ: Final[tuple[tuple[int, int], ...]] = (
    (5, 50),
    (50, 100),
    (100, 200),
    (200, 500),
)

TEMPERATURE_SAMPLE_RATE_HZ: Final = 1
TEMPERATURE_FEATURE_SAMPLES: Final = 60

SPECTRAL_POWER_FLOOR: Final = 1e-12
KURTOSIS_VARIANCE_FLOOR: Final = 1e-30
KURTOSIS_RELATIVE_VARIANCE_FLOOR: Final = 1e-20
AUDIO_FULL_SCALE: Final = float(1 << 23)

AUDIO_FEATURE_NAMES: Final[tuple[str, ...]] = (
    "log_energy_8000_9000_hz",
    "log_energy_9000_10000_hz",
    "log_energy_10000_11000_hz",
    "log_energy_11000_12000_hz",
    "log_energy_12000_13000_hz",
    "log_energy_13000_14000_hz",
    "log_energy_14000_15000_hz",
    "log_energy_15000_16000_hz",
    "total_level",
    "envelope_kurtosis",
)

VIBRATION_FEATURE_NAMES: Final[tuple[str, ...]] = (
    "rotation_1x",
    "rotation_2x",
    "rotation_3x",
    "log_energy_5_50_hz",
    "log_energy_50_100_hz",
    "log_energy_100_200_hz",
    "log_energy_200_500_hz",
    "rms",
)

TEMPERATURE_FEATURE_NAMES: Final[tuple[str, ...]] = (
    "delta_t_c",
    "delta_t_slope_c_per_min",
)

FEATURE_NAMES: Final[tuple[str, ...]] = (
    AUDIO_FEATURE_NAMES + VIBRATION_FEATURE_NAMES + TEMPERATURE_FEATURE_NAMES
)


def _periodic_hann(size: int) -> np.ndarray:
    index = np.arange(size, dtype=np.float64)
    return 0.5 - 0.5 * np.cos(2.0 * np.pi * index / float(size))


_AUDIO_HANN = _periodic_hann(AUDIO_WINDOW_SIZE)


def _kurtosis(values: np.ndarray) -> float:
    if values.size == 0:
        return 0.0
    mean = float(values.mean())
    centered = values - mean
    variance = float(np.mean(centered * centered))
    if (
        mean <= 0.0
        or variance <= KURTOSIS_VARIANCE_FLOOR
        or variance <= KURTOSIS_RELATIVE_VARIANCE_FLOOR * mean * mean
    ):
        return 0.0
    fourth = float(np.mean(centered**4))
    return fourth / (variance * variance)


def _band_power(
    power: np.ndarray,
    frequencies: np.ndarray,
    edges: tuple[tuple[int, int], ...],
) -> np.ndarray:
    return np.stack(
        [
            power[..., (frequencies >= low) & (frequencies < high)].sum(axis=-1)
            for low, high in edges
        ],
        axis=-1,
    )


def extract_audio_features(samples: np.ndarray) -> np.ndarray:
    """Return the 10 audio features for exactly one second of 24-bit samples."""
    values = np.asarray(samples)
    if values.ndim != 1 or values.size != AUDIO_FEATURE_SAMPLES:
        raise ValueError(
            f"audio input must contain exactly {AUDIO_FEATURE_SAMPLES} samples"
        )

    normalized = values.astype(np.float64) / AUDIO_FULL_SCALE
    starts = np.arange(
        0,
        AUDIO_FEATURE_SAMPLES - AUDIO_WINDOW_SIZE + 1,
        AUDIO_HOP_SIZE,
    )
    frames = normalized[
        starts[:, np.newaxis] + np.arange(AUDIO_WINDOW_SIZE)[np.newaxis, :]
    ]
    spectra = np.fft.rfft(frames * _AUDIO_HANN, axis=1)
    power = (
        2.0
        / (AUDIO_WINDOW_SIZE * float(np.sum(_AUDIO_HANN * _AUDIO_HANN)))
        * np.abs(spectra) ** 2
    )
    power[:, 0] *= 0.5
    power[:, -1] *= 0.5

    frequencies = np.fft.rfftfreq(
        AUDIO_WINDOW_SIZE, d=1.0 / float(AUDIO_SAMPLE_RATE_HZ)
    )
    frame_band_power = _band_power(power, frequencies, AUDIO_BAND_EDGES_HZ)
    mean_band_power = frame_band_power.mean(axis=0)
    band_log_energy = 10.0 * np.log10(
        mean_band_power + SPECTRAL_POWER_FLOOR
    )
    envelope = np.sqrt(frame_band_power.sum(axis=1))
    total_level = 10.0 * np.log10(
        float(np.mean(normalized * normalized)) + SPECTRAL_POWER_FLOOR
    )
    envelope_kurtosis = _kurtosis(envelope)

    return np.asarray(
        [
            *band_log_energy.tolist(),
            total_level,
            envelope_kurtosis,
        ],
        dtype=np.float64,
    )


def extract_vibration_features(
    samples: np.ndarray,
    rotation_hz: float,
    lsb_per_g: float = 8192.0,
) -> np.ndarray:
    """Return the 8 vibration features for one 1024-sample window."""
    values = np.asarray(samples)
    if values.shape != (VIBRATION_WINDOW_SIZE, 3):
        raise ValueError(
            "vibration input must have shape "
            f"({VIBRATION_WINDOW_SIZE}, 3)"
        )
    if not math.isfinite(rotation_hz) or rotation_hz <= 0.0:
        raise ValueError("rotation_hz must be positive and finite")
    if not math.isfinite(lsb_per_g) or lsb_per_g <= 0.0:
        raise ValueError("lsb_per_g must be positive and finite")

    raw = values.astype(np.float64) / float(lsb_per_g)
    detrended = raw - raw.mean(axis=0)
    variances = np.mean(detrended * detrended, axis=0)
    axis = int(np.argmax(variances))
    signal = detrended[:, axis]

    rms = float(np.sqrt(np.mean(signal * signal)))
    spectrum = np.fft.rfft(signal * _AUDIO_HANN)
    power = (
        2.0
        / (
            VIBRATION_WINDOW_SIZE
            * float(np.sum(_AUDIO_HANN * _AUDIO_HANN))
        )
        * np.abs(spectrum) ** 2
    )
    power[0] *= 0.5
    power[-1] *= 0.5

    frequencies = np.fft.rfftfreq(
        VIBRATION_WINDOW_SIZE,
        d=1.0 / float(VIBRATION_SAMPLE_RATE_HZ),
    )
    band_power = _band_power(power, frequencies, VIBRATION_BAND_EDGES_HZ)
    band_log_energy = 10.0 * np.log10(band_power + SPECTRAL_POWER_FLOOR)

    amplitudes: list[float] = []
    window_sum = float(np.sum(_AUDIO_HANN))
    nyquist = VIBRATION_SAMPLE_RATE_HZ / 2.0
    for harmonic in (1, 2, 3):
        target = rotation_hz * harmonic
        if target <= 0.0 or target >= nyquist:
            amplitudes.append(0.0)
            continue
        center = int(
            math.floor(
                target * VIBRATION_WINDOW_SIZE / VIBRATION_SAMPLE_RATE_HZ + 0.5
            )
        )
        low = max(1, center - 1)
        high = min(VIBRATION_WINDOW_SIZE // 2 - 1, center + 1)
        if low > high:
            amplitudes.append(0.0)
            continue
        amplitudes.append(
            float(np.max(2.0 * np.abs(spectrum[low : high + 1]) / window_sum))
        )

    return np.asarray(
        [
            *amplitudes,
            *band_log_energy.tolist(),
            rms,
        ],
        dtype=np.float64,
    )


def combine_features(
    audio: np.ndarray,
    vibration: np.ndarray,
    temperature: np.ndarray,
) -> np.ndarray:
    """Flatten the three signal groups in the model's feature order."""
    audio_values = np.asarray(audio, dtype=np.float64)
    vibration_values = np.asarray(vibration, dtype=np.float64)
    temperature_values = np.asarray(temperature, dtype=np.float64)
    if (
        audio_values.shape != (len(AUDIO_FEATURE_NAMES),)
        or vibration_values.shape != (len(VIBRATION_FEATURE_NAMES),)
        or temperature_values.shape != (len(TEMPERATURE_FEATURE_NAMES),)
    ):
        raise ValueError("unexpected feature-group shape")
    return np.concatenate(
        (audio_values, vibration_values, temperature_values)
    )


def extract_temperature_features(
    machine_c: np.ndarray,
    ambient_c: np.ndarray,
) -> np.ndarray:
    """Return delta T and its slope from 60 one-second samples."""
    machine = np.asarray(machine_c)
    ambient = np.asarray(ambient_c)
    if machine.shape != (TEMPERATURE_FEATURE_SAMPLES,) or ambient.shape != (
        TEMPERATURE_FEATURE_SAMPLES,
    ):
        raise ValueError(
            "temperature input must contain exactly "
            f"{TEMPERATURE_FEATURE_SAMPLES} samples per channel"
        )

    difference = machine.astype(np.float64) - ambient.astype(np.float64)
    mean_difference = float(np.mean(difference))
    time_seconds = np.arange(TEMPERATURE_FEATURE_SAMPLES, dtype=np.float64)
    centered_time = time_seconds - np.mean(time_seconds)
    centered_difference = difference - mean_difference
    denominator = float(np.sum(centered_time * centered_time))
    slope_per_second = (
        float(np.sum(centered_time * centered_difference)) / denominator
        if denominator > 0.0
        else 0.0
    )
    return np.asarray(
        [mean_difference, slope_per_second * 60.0],
        dtype=np.float64,
    )

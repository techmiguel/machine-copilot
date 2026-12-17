"""Feature layout shared by the reference and the portable core.

The numerical extraction is added in MC-C3. The constants below are the
contract that the C++ and Python implementations must keep aligned.
"""

from __future__ import annotations

from typing import Final

AUDIO_SAMPLE_RATE_HZ: Final = 48_000
AUDIO_WINDOW_SIZE: Final = 1024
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

import math

import numpy as np
import pytest

from tools.ref.features import (
    AUDIO_FEATURE_SAMPLES,
    AUDIO_SAMPLE_RATE_HZ,
    TEMPERATURE_FEATURE_SAMPLES,
    VIBRATION_SAMPLE_RATE_HZ,
    VIBRATION_WINDOW_SIZE,
    combine_features,
    extract_audio_features,
    extract_temperature_features,
    extract_vibration_features,
)


def _audio_tone() -> np.ndarray:
    index = np.arange(AUDIO_FEATURE_SAMPLES, dtype=np.float64)
    signal = 0.5 * np.sin(
        2.0 * math.pi * 12_500.0 * index / AUDIO_SAMPLE_RATE_HZ
    )
    return np.rint(signal * float(1 << 23)).astype(np.int32)


def _vibration_tone() -> tuple[np.ndarray, float]:
    rotation_hz = 26.0 * VIBRATION_SAMPLE_RATE_HZ / VIBRATION_WINDOW_SIZE
    time = np.arange(VIBRATION_WINDOW_SIZE, dtype=np.float64) / float(
        VIBRATION_SAMPLE_RATE_HZ
    )
    x = (
        0.10 * np.sin(2.0 * math.pi * rotation_hz * time)
        + 0.03 * np.sin(2.0 * math.pi * 2.0 * rotation_hz * time)
        + 0.02 * np.sin(2.0 * math.pi * 3.0 * rotation_hz * time)
    )
    y = 0.004 * np.sin(2.0 * math.pi * 50.0 * time)
    z = 1.0 + 0.002 * np.sin(2.0 * math.pi * 100.0 * time)
    counts = np.rint(np.stack([x, y, z], axis=1) * 8192.0).astype(np.int16)
    return counts, rotation_hz


def test_audio_features_tone() -> None:
    features = extract_audio_features(_audio_tone())

    assert features.shape == (10,)
    assert np.argmax(features[:8]) == 4
    expected_level = 20.0 * math.log10(0.5 / math.sqrt(2.0))
    assert features[8] == pytest.approx(expected_level, abs=0.05)
    assert np.isfinite(features[9])


def test_vibration_features_tones() -> None:
    samples, rotation_hz = _vibration_tone()
    features = extract_vibration_features(samples, rotation_hz)

    assert features.shape == (8,)
    assert features[0] == pytest.approx(0.10, abs=0.002)
    assert features[1] == pytest.approx(0.03, abs=0.002)
    assert features[2] == pytest.approx(0.02, abs=0.002)
    expected_rms = math.sqrt((0.10**2 + 0.03**2 + 0.02**2) / 2.0)
    assert features[7] == pytest.approx(expected_rms, abs=0.002)
    assert np.all(np.isfinite(features[3:7]))


def test_temperature_features_ramp() -> None:
    machine = 25.0 + 0.01 * np.arange(TEMPERATURE_FEATURE_SAMPLES)
    ambient = np.full(TEMPERATURE_FEATURE_SAMPLES, 20.0)
    features = extract_temperature_features(machine, ambient)

    assert features.shape == (2,)
    assert features[0] == pytest.approx(5.295, abs=1e-6)
    assert features[1] == pytest.approx(0.6, abs=1e-6)


def test_combined_feature_order() -> None:
    audio = np.arange(10, dtype=np.float64)
    vibration = np.arange(8, dtype=np.float64) + 10.0
    temperature = np.arange(2, dtype=np.float64) + 18.0

    combined = combine_features(audio, vibration, temperature)

    assert combined.tolist() == [float(value) for value in range(20)]


def test_feature_extractors_reject_wrong_shapes() -> None:
    with pytest.raises(ValueError):
        extract_audio_features(np.zeros(AUDIO_FEATURE_SAMPLES - 1, dtype=np.int32))
    with pytest.raises(ValueError):
        extract_vibration_features(
            np.zeros((VIBRATION_WINDOW_SIZE - 1, 3), dtype=np.int16), 20.0
        )
    with pytest.raises(ValueError):
        extract_vibration_features(
            np.zeros((VIBRATION_WINDOW_SIZE, 3), dtype=np.int16), 0.0
        )
    with pytest.raises(ValueError):
        extract_temperature_features(
            np.zeros(TEMPERATURE_FEATURE_SAMPLES - 1),
            np.zeros(TEMPERATURE_FEATURE_SAMPLES - 1),
        )

import ctypes
import math
import os
from ctypes import POINTER, c_float, c_int16, c_int32, c_size_t
from pathlib import Path

import numpy as np
import pytest

from tools.build_native_core import build_native_core
from tools.ref.features import (
    AUDIO_FEATURE_SAMPLES,
    AUDIO_SAMPLE_RATE_HZ,
    TEMPERATURE_FEATURE_SAMPLES,
    VIBRATION_SAMPLE_RATE_HZ,
    VIBRATION_WINDOW_SIZE,
    extract_audio_features,
    extract_temperature_features,
    extract_vibration_features,
)


def _load_library():
    configured = os.environ.get("MC_NATIVE_CORE_LIB")
    if configured:
        path = Path(configured)
        if not path.exists():
            pytest.fail(f"MC_NATIVE_CORE_LIB does not exist: {path}")
    else:
        try:
            path = build_native_core()
        except Exception as error:  # noqa: BLE001 - report the environment limit
            pytest.skip(f"C++ compiler unavailable for native equivalence: {error}")

    library = ctypes.CDLL(str(path))
    library.mc_extract_audio_features.argtypes = [
        POINTER(c_int32),
        c_size_t,
        POINTER(c_float),
    ]
    library.mc_extract_audio_features.restype = ctypes.c_int
    library.mc_extract_vibration_features.argtypes = [
        POINTER(c_int16),
        c_size_t,
        ctypes.c_double,
        ctypes.c_double,
        POINTER(c_float),
    ]
    library.mc_extract_vibration_features.restype = ctypes.c_int
    library.mc_extract_temperature_features.argtypes = [
        POINTER(c_float),
        POINTER(c_float),
        c_size_t,
        POINTER(c_float),
    ]
    library.mc_extract_temperature_features.restype = ctypes.c_int
    return library


@pytest.fixture(scope="module")
def native():
    return _load_library()


def _assert_close(actual: np.ndarray, expected: np.ndarray) -> None:
    assert actual.shape == expected.shape
    for index, (left, right) in enumerate(zip(actual, expected)):
        tolerance = 1e-6 + 1e-3 * abs(float(right))
        assert abs(float(left) - float(right)) <= tolerance, (
            index,
            float(left),
            float(right),
        )


def _audio_cases() -> list[np.ndarray]:
    rng = np.random.default_rng(20261217)
    index = np.arange(AUDIO_FEATURE_SAMPLES, dtype=np.float64)
    cases = []
    for frequency, amplitude, noise in (
        (12_500.0, 0.50, 0.000),
        (9_300.0, 0.10, 0.010),
        (15_000.0, 0.25, 0.020),
    ):
        signal = amplitude * np.sin(
            2.0 * math.pi * frequency * index / AUDIO_SAMPLE_RATE_HZ
        )
        signal = signal + noise * rng.standard_normal(index.size)
        samples = np.clip(
            np.rint(signal * float(1 << 23)),
            -(1 << 23),
            (1 << 23) - 1,
        ).astype(np.int32)
        cases.append(np.ascontiguousarray(samples))
    return cases


def _vibration_cases() -> list[tuple[np.ndarray, float]]:
    rng = np.random.default_rng(20261218)
    time = np.arange(VIBRATION_WINDOW_SIZE, dtype=np.float64) / float(
        VIBRATION_SAMPLE_RATE_HZ
    )
    cases = []
    for bin_index, base_amplitude in ((26, 0.10), (32, 0.06), (47, 0.15)):
        rotation_hz = bin_index * VIBRATION_SAMPLE_RATE_HZ / VIBRATION_WINDOW_SIZE
        x = (
            base_amplitude
            * np.sin(2.0 * math.pi * rotation_hz * time)
            + 0.30 * base_amplitude
            * np.sin(2.0 * math.pi * 2.0 * rotation_hz * time)
            + 0.20 * base_amplitude
            * np.sin(2.0 * math.pi * 3.0 * rotation_hz * time)
        )
        x = x + 0.002 * rng.standard_normal(time.size)
        y = 0.004 * np.sin(2.0 * math.pi * 55.0 * time)
        z = 1.0 + 0.003 * np.sin(2.0 * math.pi * 110.0 * time)
        counts = np.rint(
            np.stack([x, y, z], axis=1) * 8192.0
        ).astype(np.int16)
        cases.append((np.ascontiguousarray(counts), rotation_hz))
    return cases


def _temperature_cases() -> list[tuple[np.ndarray, np.ndarray]]:
    index = np.arange(TEMPERATURE_FEATURE_SAMPLES, dtype=np.float32)
    cases = []
    for offset, slope, ambient in (
        (5.0, 0.01, 20.0),
        (3.0, -0.004, 22.0),
        (8.0, 0.02, 18.0),
    ):
        machine = ambient + offset + slope * index
        environment = np.full(TEMPERATURE_FEATURE_SAMPLES, ambient, dtype=np.float32)
        cases.append(
            (
                np.ascontiguousarray(machine, dtype=np.float32),
                np.ascontiguousarray(environment, dtype=np.float32),
            )
        )
    return cases


def test_audio_features_match_between_cpp_and_python(native) -> None:
    for samples in _audio_cases():
        output = np.empty(10, dtype=np.float32)
        success = native.mc_extract_audio_features(
            samples.ctypes.data_as(POINTER(c_int32)),
            samples.size,
            output.ctypes.data_as(POINTER(c_float)),
        )
        assert success == 1
        _assert_close(output, extract_audio_features(samples))


def test_vibration_features_match_between_cpp_and_python(native) -> None:
    for samples, rotation_hz in _vibration_cases():
        output = np.empty(8, dtype=np.float32)
        success = native.mc_extract_vibration_features(
            samples.ctypes.data_as(POINTER(c_int16)),
            samples.shape[0],
            rotation_hz,
            8192.0,
            output.ctypes.data_as(POINTER(c_float)),
        )
        assert success == 1
        _assert_close(
            output,
            extract_vibration_features(samples, rotation_hz, 8192.0),
        )


def test_temperature_features_match_between_cpp_and_python(native) -> None:
    for machine, ambient in _temperature_cases():
        output = np.empty(2, dtype=np.float32)
        success = native.mc_extract_temperature_features(
            machine.ctypes.data_as(POINTER(c_float)),
            ambient.ctypes.data_as(POINTER(c_float)),
            machine.size,
            output.ctypes.data_as(POINTER(c_float)),
        )
        assert success == 1
        _assert_close(output, extract_temperature_features(machine, ambient))

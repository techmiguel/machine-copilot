"""Reference signature, scoring, hysteresis and state logic for v1.

This module mirrors the portable C++ semantics in lib/core:

- Welford population mean/variance.
- z-score scoring with a variance floor and D = mean(z^2).
- EWMA initialized with the first distance, then consecutive-decision
  hysteresis.
- off/starting/working state machine with learned off thresholds and T_start.
- T_on = max(3, 1.5 * percentile_99.9(validation D)), T_off = 0.6 * T_on.
- Off thresholds = off-state mean + sigma_margin * standard deviation.

The real recording comparison and the NVS/HTTP bridge are still pending the
prototype.
"""

from __future__ import annotations

from dataclasses import dataclass, field
from enum import Enum
from typing import Final

import numpy as np

from tools.ref.features import (
    AUDIO_FEATURE_NAMES,
    FEATURE_NAMES,
    VIBRATION_FEATURE_NAMES,
)

AUDIO_TOTAL_LEVEL_INDEX: Final = AUDIO_FEATURE_NAMES.index("total_level")
VIBRATION_RMS_INDEX: Final = len(AUDIO_FEATURE_NAMES) + (
    VIBRATION_FEATURE_NAMES.index("rms")
)

VARIANCE_FLOOR: Final = 1e-6
OFF_SIGMA_MARGIN: Final = 3.0
MINIMUM_ALARM_THRESHOLD_ON: Final = 3.0
ALARM_ON_FACTOR: Final = 1.5
ALARM_OFF_FACTOR: Final = 0.6


class MachineState(Enum):
    OFF = "off"
    STARTING = "starting"
    WORKING = "working"


@dataclass
class WelfordStats:
    mean: float = 0.0
    variance: float = 0.0
    samples: int = 0

    def add(self, value: float) -> None:
        previous_samples = float(self.samples)
        self.samples += 1
        samples = float(self.samples)
        delta = value - self.mean
        self.mean += delta / samples
        delta_after = value - self.mean
        previous_m2 = self.variance * previous_samples
        self.variance = (previous_m2 + delta * delta_after) / samples


@dataclass
class Signature:
    state: MachineState = MachineState.OFF
    rotation_hz: float = 0.0
    mean: np.ndarray = field(
        default_factory=lambda: np.zeros(len(FEATURE_NAMES), dtype=np.float64)
    )
    variance: np.ndarray = field(
        default_factory=lambda: np.zeros(len(FEATURE_NAMES), dtype=np.float64)
    )
    samples: np.ndarray = field(
        default_factory=lambda: np.zeros(len(FEATURE_NAMES), dtype=np.uint64)
    )

    def add(self, features: np.ndarray) -> None:
        values = np.asarray(features, dtype=np.float64)
        if values.shape != (len(FEATURE_NAMES),):
            raise ValueError(
                f"feature vector must have {len(FEATURE_NAMES)} values"
            )
        previous_samples = self.samples.astype(np.float64)
        self.samples += 1
        samples = self.samples.astype(np.float64)
        delta = values - self.mean
        self.mean += delta / samples
        delta_after = values - self.mean
        previous_m2 = self.variance * previous_samples
        self.variance = (previous_m2 + delta * delta_after) / samples

    @property
    def complete(self) -> bool:
        return bool(np.all(self.samples > 0))


@dataclass
class ScoreResult:
    distance: float
    z: np.ndarray


def score_signature(
    signature: Signature,
    features: np.ndarray,
    variance_floor: float = VARIANCE_FLOOR,
) -> ScoreResult:
    values = np.asarray(features, dtype=np.float64)
    if values.shape != (len(FEATURE_NAMES),):
        raise ValueError(
            f"feature vector must have {len(FEATURE_NAMES)} values"
        )
    floor = max(float(variance_floor), 0.0)
    variance = np.maximum(signature.variance, floor)
    z = np.where(
        variance > 0.0,
        (values - signature.mean) / np.sqrt(variance),
        0.0,
    )
    return ScoreResult(distance=float(np.mean(z * z)), z=z)


@dataclass
class HysteresisConfig:
    alpha: float = 0.1
    threshold_on: float = MINIMUM_ALARM_THRESHOLD_ON
    threshold_off: float = MINIMUM_ALARM_THRESHOLD_ON * ALARM_OFF_FACTOR
    raise_count: int = 10
    clear_count: int = 30


class Hysteresis:
    def __init__(self, config: HysteresisConfig | None = None) -> None:
        self.config = config if config is not None else HysteresisConfig()
        self.ewma = 0.0
        self.alarm = False
        self._above_count = 0
        self._below_count = 0
        self._initialized = False

    def reset(self) -> None:
        self.ewma = 0.0
        self.alarm = False
        self._above_count = 0
        self._below_count = 0
        self._initialized = False

    def update(self, distance: float) -> bool:
        if not self._initialized:
            self.ewma = distance
            self._initialized = True
        else:
            self.ewma = (
                self.config.alpha * distance
                + (1.0 - self.config.alpha) * self.ewma
            )

        if not self.alarm:
            self._below_count = 0
            if self.ewma > self.config.threshold_on:
                self._above_count += 1
            else:
                self._above_count = 0
            if self._above_count >= self.config.raise_count:
                self.alarm = True
                self._above_count = 0
                self._below_count = 0
        else:
            self._above_count = 0
            if self.ewma < self.config.threshold_off:
                self._below_count += 1
            else:
                self._below_count = 0
            if self._below_count >= self.config.clear_count:
                self.alarm = False
                self._above_count = 0
                self._below_count = 0
        return self.alarm


@dataclass
class StateMachineConfig:
    t_start_seconds: float = 0.0
    vibration_off_threshold_g: float = 0.0
    sound_off_threshold_dbfs: float = 0.0


class StateMachine:
    def __init__(self, config: StateMachineConfig | None = None) -> None:
        self.config = config if config is not None else StateMachineConfig()
        self.state = MachineState.OFF
        self._starting_since_s = 0.0

    def reset(self) -> None:
        self.state = MachineState.OFF
        self._starting_since_s = 0.0

    def update(
        self,
        vibration_rms_g: float,
        sound_level_dbfs: float,
        timestamp_s: float,
    ) -> MachineState:
        is_off = (
            vibration_rms_g < self.config.vibration_off_threshold_g
            and sound_level_dbfs < self.config.sound_off_threshold_dbfs
        )
        if is_off:
            self.state = MachineState.OFF
            self._starting_since_s = 0.0
            return self.state

        if self.state is MachineState.OFF:
            if self.config.t_start_seconds <= 0.0:
                self.state = MachineState.WORKING
            else:
                self.state = MachineState.STARTING
                self._starting_since_s = timestamp_s
        elif (
            self.state is MachineState.STARTING
            and timestamp_s - self._starting_since_s
            >= self.config.t_start_seconds
        ):
            self.state = MachineState.WORKING
        return self.state


@dataclass
class OffThresholds:
    vibration_g: float
    sound_dbfs: float


def derive_off_thresholds(
    off_signature: Signature,
    sigma_margin: float = OFF_SIGMA_MARGIN,
    variance_floor: float = VARIANCE_FLOOR,
) -> OffThresholds:
    if off_signature.state is not MachineState.OFF:
        raise ValueError("the off signature must have state off")
    if (
        int(off_signature.samples[AUDIO_TOTAL_LEVEL_INDEX]) == 0
        or int(off_signature.samples[VIBRATION_RMS_INDEX]) == 0
    ):
        raise ValueError("the off signature is missing sound or vibration")
    floor = max(float(variance_floor), 0.0)
    sound_std = float(
        np.sqrt(
            max(
                float(off_signature.variance[AUDIO_TOTAL_LEVEL_INDEX]),
                floor,
            )
        )
    )
    vibration_std = float(
        np.sqrt(
            max(
                float(off_signature.variance[VIBRATION_RMS_INDEX]),
                floor,
            )
        )
    )
    return OffThresholds(
        vibration_g=float(
            off_signature.mean[VIBRATION_RMS_INDEX]
            + sigma_margin * vibration_std
        ),
        sound_dbfs=float(
            off_signature.mean[AUDIO_TOTAL_LEVEL_INDEX]
            + sigma_margin * sound_std
        ),
    )


@dataclass
class AlarmThresholds:
    threshold_on: float
    threshold_off: float


def derive_alarm_thresholds(
    validation_scores: np.ndarray,
) -> AlarmThresholds:
    scores = np.asarray(validation_scores, dtype=np.float64)
    if scores.ndim != 1 or scores.size == 0:
        raise ValueError("validation scores must be a non-empty vector")
    if not np.all(np.isfinite(scores)):
        raise ValueError("validation scores must be finite")
    percentile = float(np.percentile(scores, 99.9, method="linear"))
    threshold_on = max(
        MINIMUM_ALARM_THRESHOLD_ON, ALARM_ON_FACTOR * percentile
    )
    return AlarmThresholds(
        threshold_on=threshold_on,
        threshold_off=ALARM_OFF_FACTOR * threshold_on,
    )

import numpy as np
import pytest

from tools.ref.features import FEATURE_NAMES
from tools.ref.model import (
    AUDIO_TOTAL_LEVEL_INDEX,
    VIBRATION_RMS_INDEX,
    Hysteresis,
    MachineState,
    Signature,
    StateMachine,
    StateMachineConfig,
    WelfordStats,
    derive_alarm_thresholds,
    derive_off_thresholds,
    score_signature,
)


def _random_features(rng, count: int) -> np.ndarray:
    return rng.standard_normal((count, len(FEATURE_NAMES)))


def test_welford_scalar_matches_numpy() -> None:
    values = [2.0, 4.0, 4.0, 4.0, 5.0, 5.0, 7.0, 9.0]
    stats = WelfordStats()
    for value in values:
        stats.add(value)

    assert stats.samples == len(values)
    assert stats.mean == pytest.approx(np.mean(values), abs=1e-12)
    assert stats.variance == pytest.approx(np.var(values), abs=1e-12)


def test_signature_welford_matches_numpy() -> None:
    rng = np.random.default_rng(20261217)
    data = _random_features(rng, 2000)
    signature = Signature(state=MachineState.WORKING)
    for row in data:
        signature.add(row)

    assert signature.complete
    assert np.all(signature.samples == data.shape[0])
    np.testing.assert_allclose(signature.mean, data.mean(axis=0), atol=1e-12)
    np.testing.assert_allclose(
        signature.variance, data.var(axis=0, ddof=0), atol=1e-12
    )


def test_healthy_scores_are_near_one() -> None:
    rng = np.random.default_rng(12345)
    training = _random_features(rng, 2000)
    signature = Signature(state=MachineState.WORKING)
    for row in training:
        signature.add(row)

    distances = [
        score_signature(signature, row).distance
        for row in _random_features(rng, 2000)
    ]
    mean_distance = float(np.mean(distances))
    assert 0.9 < mean_distance < 1.1


def test_hysteresis_ignores_five_second_spike() -> None:
    hysteresis = Hysteresis()
    for _ in range(10):
        assert not hysteresis.update(1.0)
    for _ in range(5):
        assert not hysteresis.update(10.0)
    for _ in range(100):
        assert not hysteresis.update(1.0)


def test_hysteresis_triggers_and_clears() -> None:
    hysteresis = Hysteresis()
    for _ in range(10):
        hysteresis.update(1.0)
    for _ in range(20):
        hysteresis.update(10.0)
    assert hysteresis.alarm

    for _ in range(200):
        hysteresis.update(1.0)
    assert not hysteresis.alarm


def test_state_machine_transitions() -> None:
    config = StateMachineConfig(
        t_start_seconds=5.0,
        vibration_off_threshold_g=0.05,
        sound_off_threshold_dbfs=-40.0,
    )
    machine = StateMachine(config)

    assert machine.update(0.01, -60.0, 0.0) is MachineState.OFF
    assert machine.update(0.10, -20.0, 100.0) is MachineState.STARTING
    assert machine.update(0.10, -20.0, 104.9) is MachineState.STARTING
    assert machine.update(0.10, -20.0, 105.1) is MachineState.WORKING
    assert machine.update(0.01, -60.0, 106.0) is MachineState.OFF
    assert machine.update(0.10, -20.0, 107.0) is MachineState.STARTING

    immediate = StateMachine(
        StateMachineConfig(
            t_start_seconds=0.0,
            vibration_off_threshold_g=0.05,
            sound_off_threshold_dbfs=-40.0,
        )
    )
    assert immediate.update(0.10, -20.0, 0.0) is MachineState.WORKING


def test_off_thresholds() -> None:
    signature = Signature(state=MachineState.OFF)
    signature.mean[AUDIO_TOTAL_LEVEL_INDEX] = -60.0
    signature.variance[AUDIO_TOTAL_LEVEL_INDEX] = 4.0
    signature.samples[AUDIO_TOTAL_LEVEL_INDEX] = 12
    signature.mean[VIBRATION_RMS_INDEX] = 0.01
    signature.variance[VIBRATION_RMS_INDEX] = 1e-4
    signature.samples[VIBRATION_RMS_INDEX] = 12

    thresholds = derive_off_thresholds(signature)
    assert thresholds.sound_dbfs == pytest.approx(-54.0, abs=1e-9)
    assert thresholds.vibration_g == pytest.approx(0.04, abs=1e-9)

    with pytest.raises(ValueError):
        derive_off_thresholds(Signature(state=MachineState.OFF))


def test_alarm_thresholds() -> None:
    thresholds = derive_alarm_thresholds(np.arange(1.0, 101.0))
    assert thresholds.threshold_on == pytest.approx(149.8515, abs=1e-9)
    assert thresholds.threshold_off == pytest.approx(89.9109, abs=1e-9)

    low = derive_alarm_thresholds(np.ones(3))
    assert low.threshold_on == pytest.approx(3.0)
    assert low.threshold_off == pytest.approx(1.8)

    rng = np.random.default_rng(7)
    scores = rng.normal(1.0, 0.2, 1000)
    thresholds = derive_alarm_thresholds(scores)
    assert thresholds.threshold_on == pytest.approx(
        max(3.0, 1.5 * float(np.percentile(scores, 99.9, method="linear")))
    )


def test_score_uses_the_variance_floor() -> None:
    signature = Signature(state=MachineState.WORKING)
    feature = np.zeros(len(FEATURE_NAMES))
    feature[0] = 0.001
    result = score_signature(signature, feature, variance_floor=1e-6)
    assert result.z[0] == pytest.approx(1.0)
    assert result.distance == pytest.approx(1.0 / len(FEATURE_NAMES))

from tools.ref import features


def test_audio_band_edges_span_8_to_16_khz() -> None:
    assert features.AUDIO_BAND_EDGES_HZ == tuple(
        (8_000 + index * 1_000, 9_000 + index * 1_000) for index in range(8)
    )
    assert features.AUDIO_BAND_EDGES_HZ[0] == (8_000, 9_000)
    assert features.AUDIO_BAND_EDGES_HZ[-1] == (15_000, 16_000)


def test_vibration_band_edges_match_the_v1_layout() -> None:
    assert features.VIBRATION_BAND_EDGES_HZ == (
        (5, 50),
        (50, 100),
        (100, 200),
        (200, 500),
    )


def test_feature_counts_match_the_portable_core() -> None:
    assert len(features.AUDIO_FEATURE_NAMES) == 10
    assert len(features.VIBRATION_FEATURE_NAMES) == 8
    assert len(features.TEMPERATURE_FEATURE_NAMES) == 2
    assert len(features.FEATURE_NAMES) == 20


def test_feature_names_are_unique() -> None:
    assert len(features.FEATURE_NAMES) == len(set(features.FEATURE_NAMES))

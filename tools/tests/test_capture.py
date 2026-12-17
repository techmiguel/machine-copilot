import json
import struct
import sys
import types

import numpy as np

from tools import capture as capture_module
from tools.capture import (
    build_capture_arrays,
    parse_metadata,
    save_capture,
    validate_session,
)
from tools.raw_protocol import (
    BlockType,
    EndReason,
    FrameParser,
    encode_frame,
)


def _frames() -> list[bytes]:
    return [
        encode_frame(BlockType.SESSION_START, 0, 1_000, 0),
        encode_frame(
            BlockType.AUDIO,
            1,
            2_000,
            2,
            struct.pack("<2i", 12, -34),
        ),
        encode_frame(
            BlockType.IMU,
            2,
            3_000,
            2,
            struct.pack("<6h", 1, 2, 3, 4, 5, 6),
        ),
        encode_frame(
            BlockType.TEMPERATURE,
            3,
            4_000,
            1,
            struct.pack("<2f", 30.5, 24.0),
        ),
        encode_frame(
            BlockType.SESSION_END,
            4,
            5_000,
            0,
            bytes([int(EndReason.DURATION)]),
        ),
    ]


def _parsed():
    parser = FrameParser()
    frames = parser.feed(b"".join(_frames()))
    return parser, frames


def test_parse_metadata() -> None:
    assert parse_metadata(["fan_speed=2", "mass_g=1.00", "mount=magnet"]) == {
        "fan_speed": "2",
        "mass_g": "1.00",
        "mount": "magnet",
    }


def test_parse_metadata_rejects_malformed_values() -> None:
    try:
        parse_metadata(["fan_speed"])
    except ValueError:
        pass
    else:
        raise AssertionError("malformed metadata was accepted")


def test_build_capture_arrays_and_validate() -> None:
    parser, frames = _parsed()
    validation = validate_session(frames, parser)
    arrays = build_capture_arrays(frames)

    assert validation.errors == []
    assert validation.sequence_ok
    assert validation.audio_samples == 2
    assert validation.imu_samples == 2
    assert validation.temperature_samples == 1
    assert arrays["audio"].dtype == np.dtype("<i4")
    assert arrays["audio"].tolist() == [12, -34]
    assert arrays["imu_accel"].shape == (2, 3)
    assert arrays["imu_accel"].dtype == np.dtype("<i2")
    assert arrays["temperature"].shape == (1, 2)
    assert arrays["temperature"][0, 0] == np.float32(30.5)
    assert arrays["audio_sequences"].tolist() == [1]
    assert arrays["temperature_sequences"].tolist() == [3]
    assert arrays["session_start_us"].item() == 1_000
    assert arrays["session_end_us"].item() == 5_000


def test_validate_session_detects_a_sequence_gap() -> None:
    parser, frames = _parsed()
    gapped = [frame for frame in frames if frame.sequence != 2]
    validation = validate_session(gapped, FrameParser())

    assert not validation.sequence_ok
    assert validation.sequence_anomalies
    assert any("sequence" in error for error in validation.errors)


def test_save_capture_writes_npz_and_metadata(tmp_path) -> None:
    _, frames = _parsed()
    arrays = build_capture_arrays(frames)
    metadata = {
        "label": "test",
        "sequence_ok": True,
        "user_metadata": {"mount": "magnet"},
    }

    path = save_capture(tmp_path / "session", arrays, metadata)
    assert path.suffix == ".npz"
    with np.load(path, allow_pickle=False) as data:
        assert data["audio"].tolist() == [12, -34]
        assert data["imu_accel"].shape == (2, 3)
        stored = json.loads(str(data["metadata_json"]))
        assert stored["label"] == "test"
        assert stored["user_metadata"]["mount"] == "magnet"


def test_capture_round_trip_through_a_fake_serial(monkeypatch, tmp_path) -> None:
    response = b"PONG MC_RAW 1 READY 1\n" + b"".join(_frames())

    class FakeSerial:
        def __init__(self, port, baudrate, timeout):
            self.port = port
            self.baudrate = baudrate
            self.timeout = timeout
            self.rx = bytearray(response)
            self.tx = bytearray()

        def read(self, size=1):
            data = bytes(self.rx[:size])
            del self.rx[:size]
            return data

        def write(self, data):
            self.tx.extend(data)

        def reset_input_buffer(self):
            return None

        def close(self):
            return None

    fake_serial = types.ModuleType("serial")
    fake_serial.Serial = FakeSerial
    monkeypatch.setitem(sys.modules, "serial", fake_serial)

    result = capture_module.capture(
        port_name="COM_TEST",
        seconds=2,
        label="fake",
        metadata={"fan_speed": "2"},
        output=tmp_path / "fake.npz",
    )

    assert result.path.exists()
    assert result.validation.errors == []
    assert result.validation.sequence_ok
    assert result.metadata["label"] == "fake"
    assert result.metadata["user_metadata"] == {"fan_speed": "2"}

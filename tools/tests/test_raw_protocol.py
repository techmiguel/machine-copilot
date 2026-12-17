import struct

import pytest

from tools import raw_protocol
from tools.raw_protocol import (
    BlockType,
    EndReason,
    FrameParser,
    SequenceTracker,
    encode_frame,
)


def _audio(sequence: int, timestamp_us: int = 1000) -> bytes:
    return encode_frame(
        BlockType.AUDIO,
        sequence,
        timestamp_us,
        2,
        struct.pack("<2i", 17, -3),
    )


def _imu(sequence: int, timestamp_us: int = 2000) -> bytes:
    return encode_frame(
        BlockType.IMU,
        sequence,
        timestamp_us,
        2,
        struct.pack("<6h", 1, -2, 3, -4, 5, -6),
    )


def _temperature(sequence: int, timestamp_us: int = 3000) -> bytes:
    return encode_frame(
        BlockType.TEMPERATURE,
        sequence,
        timestamp_us,
        1,
        struct.pack("<2f", 31.5, 24.25),
    )


def _session_end(sequence: int, reason: EndReason = EndReason.DURATION) -> bytes:
    return encode_frame(
        BlockType.SESSION_END,
        sequence,
        4000,
        0,
        bytes([int(reason)]),
    )


def test_crc32_matches_the_standard_vector() -> None:
    assert raw_protocol.crc32(b"123456789") == 0xCBF43926


def test_golden_frame_matches_the_cpp_codec() -> None:
    payload = bytes.fromhex("1122334455667788")
    frame = encode_frame(
        BlockType.AUDIO,
        0x01020304,
        0x0102030405060708,
        2,
        payload,
    )

    assert frame.hex() == (
        "4d4301010403020108070605040302010200000008000000"
        "11223344556677882525c708"
    )
    assert len(frame) == 36


def test_parser_round_trip_with_noise_and_byte_by_byte_feed() -> None:
    frames = [
        encode_frame(BlockType.SESSION_START, 0, 100, 0),
        _audio(1),
        _imu(2),
        _temperature(3),
        _session_end(4),
    ]
    stream = b"boot text\n" + b"".join(frames) + b"trailing"

    parser = FrameParser()
    parsed = []
    for byte in stream:
        parsed.extend(parser.feed(bytes([byte])))

    assert [frame.type for frame in parsed] == [
        BlockType.SESSION_START,
        BlockType.AUDIO,
        BlockType.IMU,
        BlockType.TEMPERATURE,
        BlockType.SESSION_END,
    ]
    assert [frame.sequence for frame in parsed] == [0, 1, 2, 3, 4]
    assert parsed[1].sample_count == 2
    assert parsed[1].payload == struct.pack("<2i", 17, -3)
    assert parsed[2].payload == struct.pack("<6h", 1, -2, 3, -4, 5, -6)
    assert parsed[3].payload == struct.pack("<2f", 31.5, 24.25)
    assert parsed[-1].session_end_reason is EndReason.DURATION
    assert parser.discarded_bytes > 0
    assert parser.crc_errors == 0
    assert parser.invalid_headers == 0


def test_parser_reports_crc_error_and_resynchronizes() -> None:
    good = _audio(1)
    bad = bytearray(_audio(0))
    bad[-5] ^= 0xFF
    stream = bytes(bad) + good

    parser = FrameParser()
    parsed = parser.feed(stream)

    assert parser.crc_errors == 1
    assert len(parsed) == 1
    assert parsed[0].sequence == 1
    assert parsed[0].type is BlockType.AUDIO


def test_sequence_tracker_finds_gaps_and_duplicates() -> None:
    tracker = SequenceTracker()

    assert tracker.observe(0)
    assert tracker.observe(1)
    assert not tracker.observe(3)
    assert tracker.observe(4)
    assert not tracker.observe(4)
    assert tracker.anomalies == ((2, 3), (5, 4))

    tracker.reset()
    assert tracker.observe(10)
    assert tracker.anomalies == ()


def test_encoder_rejects_wrong_payload_shape() -> None:
    with pytest.raises(ValueError):
        encode_frame(BlockType.AUDIO, 0, 0, 2, b"\x00" * 4)
    with pytest.raises(ValueError):
        encode_frame(BlockType.SESSION_END, 0, 0, 0, b"")
    with pytest.raises(ValueError):
        encode_frame(BlockType.TEMPERATURE, 0, 0, 1, b"\x00" * 4)

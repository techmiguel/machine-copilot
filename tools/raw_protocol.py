"""Binary raw-capture protocol shared by the firmware and the host tool.

The layout is documented in docs/raw-protocol.md. The C++ side is
lib/core/raw_protocol.* and must keep the same field order and CRC.
"""

from __future__ import annotations

import struct
import zlib
from dataclasses import dataclass
from enum import IntEnum
from typing import Final

MAGIC: Final = b"MC"
VERSION: Final = 1
HEADER_STRUCT: Final = struct.Struct("<2sBBIQII")
HEADER_SIZE: Final = HEADER_STRUCT.size
CRC_STRUCT: Final = struct.Struct("<I")
CRC_SIZE: Final = CRC_STRUCT.size
MAX_PAYLOAD_BYTES: Final = 4096


class BlockType(IntEnum):
    AUDIO = 0x01
    IMU = 0x02
    TEMPERATURE = 0x03
    SESSION_START = 0x10
    SESSION_END = 0x11


class EndReason(IntEnum):
    DURATION = 0x00
    STOP_COMMAND = 0x01
    LINK_ERROR = 0x02
    SENSOR_ERROR = 0x03


@dataclass(frozen=True)
class RawFrame:
    type: BlockType
    sequence: int
    timestamp_us: int
    sample_count: int
    payload: bytes

    @property
    def payload_bytes(self) -> int:
        return len(self.payload)

    @property
    def session_end_reason(self) -> EndReason | None:
        if self.type is BlockType.SESSION_END and len(self.payload) == 1:
            try:
                return EndReason(self.payload[0])
            except ValueError:
                return None
        return None


class SequenceTracker:
    """Detects gaps and duplicates in the global block sequence."""

    def __init__(self) -> None:
        self._next: int | None = None
        self._anomalies: list[tuple[int, int]] = []

    @property
    def anomalies(self) -> tuple[tuple[int, int], ...]:
        return tuple(self._anomalies)

    def reset(self) -> None:
        self._next = None
        self._anomalies.clear()

    def observe(self, sequence: int) -> bool:
        """Return True when the sequence is the expected next value."""
        if self._next is None:
            self._next = (sequence + 1) & 0xFFFFFFFF
            return True

        expected = self._next
        self._next = (sequence + 1) & 0xFFFFFFFF
        if sequence != expected:
            self._anomalies.append((expected, sequence))
            return False
        return True


def crc32(data: bytes) -> int:
    return zlib.crc32(data) & 0xFFFFFFFF


def _valid_shape(block_type: BlockType, sample_count: int, payload: bytes) -> bool:
    payload_bytes = len(payload)
    if block_type is BlockType.AUDIO:
        return payload_bytes == sample_count * 4
    if block_type is BlockType.IMU:
        return payload_bytes == sample_count * 6
    if block_type is BlockType.TEMPERATURE:
        return sample_count == 1 and payload_bytes == 8
    if block_type is BlockType.SESSION_START:
        return payload_bytes == 0
    if block_type is BlockType.SESSION_END:
        return payload_bytes == 1
    return False


def encode_frame(
    block_type: BlockType,
    sequence: int,
    timestamp_us: int,
    sample_count: int,
    payload: bytes = b"",
) -> bytes:
    if block_type not in BlockType._value2member_map_:
        raise ValueError(f"unknown block type: {block_type!r}")
    if len(payload) > MAX_PAYLOAD_BYTES:
        raise ValueError("payload is larger than the protocol limit")
    if not _valid_shape(block_type, sample_count, payload):
        raise ValueError("payload does not match the block type and sample count")

    header = HEADER_STRUCT.pack(
        MAGIC,
        VERSION,
        int(block_type),
        sequence,
        timestamp_us,
        sample_count,
        len(payload),
    )
    body = header + payload
    return body + CRC_STRUCT.pack(crc32(body))


class FrameParser:
    """Incremental parser that resynchronizes on the next magic/CRC-valid frame."""

    def __init__(self) -> None:
        self._buffer = bytearray()
        self.discarded_bytes = 0
        self.crc_errors = 0
        self.invalid_headers = 0
        self.frames_parsed = 0

    def feed(self, data: bytes) -> list[RawFrame]:
        self._buffer.extend(data)
        frames: list[RawFrame] = []

        while True:
            if not self._buffer:
                break

            if self._buffer[:2] != MAGIC:
                index = self._buffer.find(MAGIC, 1)
                if index < 0:
                    # Keep a trailing 'M': it may be the first half of the
                    # magic split across two serial reads.
                    if self._buffer[-1:] == MAGIC[:1]:
                        discard = len(self._buffer) - 1
                    else:
                        discard = len(self._buffer)
                    self.discarded_bytes += discard
                    del self._buffer[:discard]
                    break
                self.discarded_bytes += index
                del self._buffer[:index]
                continue

            if len(self._buffer) < HEADER_SIZE:
                break

            (
                _magic,
                version,
                raw_type,
                sequence,
                timestamp_us,
                sample_count,
                payload_bytes,
            ) = HEADER_STRUCT.unpack_from(self._buffer)

            if (
                version != VERSION
                or raw_type not in BlockType._value2member_map_
                or payload_bytes > MAX_PAYLOAD_BYTES
            ):
                self.invalid_headers += 1
                self.discarded_bytes += 1
                del self._buffer[:1]
                continue

            total_size = HEADER_SIZE + payload_bytes + CRC_SIZE
            if len(self._buffer) < total_size:
                break

            body = bytes(self._buffer[: HEADER_SIZE + payload_bytes])
            expected_crc = CRC_STRUCT.unpack_from(
                self._buffer, HEADER_SIZE + payload_bytes
            )[0]
            if crc32(body) != expected_crc:
                self.crc_errors += 1
                self.discarded_bytes += 1
                del self._buffer[:1]
                continue

            block_type = BlockType(raw_type)
            payload = bytes(self._buffer[HEADER_SIZE : HEADER_SIZE + payload_bytes])
            frame = RawFrame(
                type=block_type,
                sequence=sequence,
                timestamp_us=timestamp_us,
                sample_count=sample_count,
                payload=payload,
            )
            if not _valid_shape(block_type, sample_count, payload):
                self.invalid_headers += 1
                self.discarded_bytes += 1
                del self._buffer[:1]
                continue

            frames.append(frame)
            self.frames_parsed += 1
            del self._buffer[:total_size]

        return frames

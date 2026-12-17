#!/usr/bin/env python3
"""Capture raw audio, vibration and temperature frames over USB CDC.

Usage:
    python tools/capture.py --port COM5 --seconds 60 --label sano_v2
    python tools/capture.py --port COM5 --seconds 30 --label 1g \
        --metadata fan_speed=2 --metadata mass_g=1 --metadata mount=magnet

The firmware side is the s3_raw environment. The script performs a PING/START
handshake, verifies block sequence continuity, and stores the raw arrays plus
metadata in a compressed .npz file.
"""

from __future__ import annotations

import argparse
import json
import sys
import time
from dataclasses import dataclass, field
from datetime import datetime, timezone
from pathlib import Path
from typing import Sequence

import numpy as np

if __package__ in (None, ""):
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from tools.raw_protocol import (  # noqa: E402
    VERSION,
    BlockType,
    EndReason,
    FrameParser,
    RawFrame,
    SequenceTracker,
)

AUDIO_SAMPLE_RATE_HZ = 48_000
AUDIO_BITS = 24
AUDIO_CHANNELS = 1
IMU_SAMPLE_RATE_HZ = 1_000
IMU_LSB_PER_G = 8_192
IMU_ACCEL_RANGE_G = 4
TEMPERATURE_SAMPLE_RATE_HZ = 1
TEMPERATURE_CHANNELS = ("machine_c", "ambient_c")
CAPTURE_MAGIC = "MC_RAW"


class CaptureError(RuntimeError):
    """The device did not complete a valid capture session."""


@dataclass
class SessionValidation:
    errors: list[str] = field(default_factory=list)
    sequence_ok: bool = True
    sequence_anomalies: tuple[tuple[int, int], ...] = ()
    end_reason: EndReason | None = None
    audio_samples: int = 0
    imu_samples: int = 0
    temperature_samples: int = 0
    audio_blocks: int = 0
    imu_blocks: int = 0
    temperature_blocks: int = 0
    elapsed_device_s: float = 0.0
    start_timestamp_us: int = 0
    end_timestamp_us: int = 0


@dataclass
class CaptureResult:
    path: Path
    validation: SessionValidation
    metadata: dict[str, object]


def parse_metadata(values: Sequence[str]) -> dict[str, str]:
    metadata: dict[str, str] = {}
    for value in values:
        if "=" not in value:
            raise ValueError(f"metadata must be KEY=VALUE, got: {value!r}")
        key, item = value.split("=", 1)
        key = key.strip()
        if not key:
            raise ValueError(f"metadata key cannot be empty: {value!r}")
        metadata[key] = item.strip()
    return metadata


def _empty(dtype: str, shape: tuple[int, ...] = ()) -> np.ndarray:
    return np.empty(shape, dtype=dtype)


def build_capture_arrays(frames: Sequence[RawFrame]) -> dict[str, np.ndarray]:
    audio_parts: list[np.ndarray] = []
    imu_parts: list[np.ndarray] = []
    temperature_parts: list[np.ndarray] = []

    audio_timestamps: list[int] = []
    audio_blocks: list[int] = []
    audio_sequences: list[int] = []
    imu_timestamps: list[int] = []
    imu_blocks: list[int] = []
    imu_sequences: list[int] = []
    temperature_timestamps: list[int] = []
    temperature_sequences: list[int] = []

    for frame in frames:
        if frame.type is BlockType.AUDIO:
            audio_parts.append(np.frombuffer(frame.payload, dtype="<i4"))
            audio_timestamps.append(frame.timestamp_us)
            audio_blocks.append(frame.sample_count)
            audio_sequences.append(frame.sequence)
        elif frame.type is BlockType.IMU:
            values = np.frombuffer(frame.payload, dtype="<i2")
            imu_parts.append(values.reshape(-1, 3))
            imu_timestamps.append(frame.timestamp_us)
            imu_blocks.append(frame.sample_count)
            imu_sequences.append(frame.sequence)
        elif frame.type is BlockType.TEMPERATURE:
            temperature_parts.append(
                np.frombuffer(frame.payload, dtype="<f4").reshape(1, 2)
            )
            temperature_timestamps.append(frame.timestamp_us)
            temperature_sequences.append(frame.sequence)

    audio = (
        np.concatenate(audio_parts)
        if audio_parts
        else _empty("<i4", (0,))
    )
    imu = (
        np.concatenate(imu_parts, axis=0)
        if imu_parts
        else _empty("<i2", (0, 3))
    )
    temperature = (
        np.concatenate(temperature_parts, axis=0)
        if temperature_parts
        else _empty("<f4", (0, 2))
    )

    start = next(
        (frame for frame in frames if frame.type is BlockType.SESSION_START),
        None,
    )
    end = next(
        (frame for frame in frames if frame.type is BlockType.SESSION_END),
        None,
    )

    return {
        "audio": audio,
        "audio_timestamps_us": np.asarray(audio_timestamps, dtype="<i8"),
        "audio_block_samples": np.asarray(audio_blocks, dtype="<u4"),
        "audio_sequences": np.asarray(audio_sequences, dtype="<u4"),
        "imu_accel": imu,
        "imu_timestamps_us": np.asarray(imu_timestamps, dtype="<i8"),
        "imu_block_samples": np.asarray(imu_blocks, dtype="<u4"),
        "imu_sequences": np.asarray(imu_sequences, dtype="<u4"),
        "temperature": temperature,
        "temperature_timestamps_us": np.asarray(
            temperature_timestamps, dtype="<i8"
        ),
        "temperature_sequences": np.asarray(
            temperature_sequences, dtype="<u4"
        ),
        "session_start_us": np.int64(start.timestamp_us if start else 0),
        "session_end_us": np.int64(end.timestamp_us if end else 0),
    }


def validate_session(frames: Sequence[RawFrame], parser: FrameParser) -> SessionValidation:
    validation = SessionValidation()
    validation.sequence_anomalies = ()
    validation.sequence_ok = True

    if not frames:
        validation.errors.append("no binary frames were received")
        return validation

    if frames[0].type is not BlockType.SESSION_START:
        validation.errors.append("first frame is not SESSION_START")
    if frames[-1].type is not BlockType.SESSION_END:
        validation.errors.append("last frame is not SESSION_END")
    else:
        validation.end_reason = frames[-1].session_end_reason
        if validation.end_reason is None:
            validation.errors.append("SESSION_END has an unknown reason")
        elif validation.end_reason is not EndReason.DURATION:
            validation.errors.append(
                f"session ended with reason {validation.end_reason.name}"
            )

    tracker = SequenceTracker()
    for frame in frames:
        tracker.observe(frame.sequence)
    validation.sequence_anomalies = tracker.anomalies
    validation.sequence_ok = not tracker.anomalies
    if tracker.anomalies:
        validation.errors.append(
            f"sequence has {len(tracker.anomalies)} gap(s) or duplicate(s)"
        )

    if parser.crc_errors:
        validation.errors.append(f"CRC errors: {parser.crc_errors}")
    if parser.invalid_headers:
        validation.errors.append(f"invalid frames: {parser.invalid_headers}")
    if parser.discarded_bytes:
        validation.errors.append(f"discarded bytes: {parser.discarded_bytes}")

    validation.audio_samples = sum(
        frame.sample_count for frame in frames if frame.type is BlockType.AUDIO
    )
    validation.imu_samples = sum(
        frame.sample_count for frame in frames if frame.type is BlockType.IMU
    )
    validation.temperature_samples = sum(
        1 for frame in frames if frame.type is BlockType.TEMPERATURE
    )
    validation.audio_blocks = sum(
        1 for frame in frames if frame.type is BlockType.AUDIO
    )
    validation.imu_blocks = sum(
        1 for frame in frames if frame.type is BlockType.IMU
    )
    validation.temperature_blocks = validation.temperature_samples

    start = next(
        (frame for frame in frames if frame.type is BlockType.SESSION_START),
        None,
    )
    end = next(
        (frame for frame in frames if frame.type is BlockType.SESSION_END),
        None,
    )
    if start is not None and end is not None:
        validation.start_timestamp_us = start.timestamp_us
        validation.end_timestamp_us = end.timestamp_us
        validation.elapsed_device_s = max(
            0.0, (end.timestamp_us - start.timestamp_us) / 1_000_000.0
        )

    if validation.elapsed_device_s <= 0.0:
        validation.errors.append("session has no positive device duration")
    if validation.audio_samples == 0:
        validation.errors.append("no audio samples were received")
    if validation.imu_samples == 0:
        validation.errors.append("no IMU samples were received")
    if validation.temperature_samples == 0:
        validation.errors.append("no temperature samples were received")

    return validation


def save_capture(
    path: Path,
    arrays: dict[str, np.ndarray],
    metadata: dict[str, object],
) -> Path:
    if path.suffix != ".npz":
        path = path.with_name(f"{path.name}.npz")
    path.parent.mkdir(parents=True, exist_ok=True)
    np.savez_compressed(
        path,
        **arrays,
        metadata_json=np.array(json.dumps(metadata, ensure_ascii=False)),
    )
    return path


def _read_line(port, deadline: float) -> str:
    line = bytearray()
    while time.monotonic() < deadline:
        byte = port.read(1)
        if not byte:
            continue
        if byte == b"\n":
            return line.decode("ascii", errors="replace").strip()
        if byte != b"\r":
            line.extend(byte)
    raise CaptureError("timed out waiting for a device response")


def _handshake(port, timeout: float = 2.0) -> None:
    port.reset_input_buffer()
    port.write(b"PING\n")
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        line = _read_line(port, deadline)
        if not line.startswith(f"PONG {CAPTURE_MAGIC}"):
            continue
        parts = line.split()
        if "READY" in parts:
            ready_index = parts.index("READY")
            ready = ready_index + 1 < len(parts) and parts[ready_index + 1] == "1"
            if not ready:
                raise CaptureError("device sensors are not ready; check the wiring")
        else:
            raise CaptureError(f"unexpected handshake response: {line!r}")
        return
    raise CaptureError("no PONG from the raw-capture firmware")


def _read_session(
    port,
    seconds: int,
    parser: FrameParser,
    read_size: int = 4096,
) -> list[RawFrame]:
    frames: list[RawFrame] = []
    deadline = time.monotonic() + seconds + 15.0
    while time.monotonic() < deadline:
        chunk = port.read(read_size)
        if not chunk:
            continue
        frames.extend(parser.feed(chunk))
        if frames and frames[-1].type is BlockType.SESSION_END:
            return frames
    raise CaptureError(
        f"capture did not finish within {seconds + 15} s; "
        "check that the s3_raw firmware is running and the port is the native USB port"
    )


def capture(
    port_name: str,
    seconds: int,
    label: str,
    metadata: dict[str, str],
    output: Path | None = None,
    baud: int = 115200,
) -> CaptureResult:
    import serial

    if seconds < 1:
        raise ValueError("seconds must be at least 1")

    requested_output = (
        output if output is not None else Path("data") / f"{label}.npz"
    )

    port = serial.Serial(port=port_name, baudrate=baud, timeout=0.2)
    try:
        _handshake(port)
        port.write(f"START {seconds}\n".encode("ascii"))

        parser = FrameParser()
        frames = _read_session(port, seconds, parser)
    finally:
        port.close()

    validation = validate_session(frames, parser)
    arrays = build_capture_arrays(frames)

    error_metadata = {
        "captured_at_utc": datetime.now(timezone.utc).isoformat(),
        "label": label,
        "port": port_name,
        "requested_seconds": seconds,
        "protocol_version": VERSION,
        "audio_sample_rate_hz": AUDIO_SAMPLE_RATE_HZ,
        "audio_bits": AUDIO_BITS,
        "audio_channels": AUDIO_CHANNELS,
        "imu_sample_rate_hz": IMU_SAMPLE_RATE_HZ,
        "imu_lsb_per_g": IMU_LSB_PER_G,
        "imu_accel_range_g": IMU_ACCEL_RANGE_G,
        "temperature_sample_rate_hz": TEMPERATURE_SAMPLE_RATE_HZ,
        "temperature_channels": list(TEMPERATURE_CHANNELS),
        "sequence_ok": validation.sequence_ok,
        "sequence_anomalies": [list(item) for item in validation.sequence_anomalies],
        "end_reason": (
            validation.end_reason.name if validation.end_reason is not None else None
        ),
        "audio_samples": validation.audio_samples,
        "imu_samples": validation.imu_samples,
        "temperature_samples": validation.temperature_samples,
        "audio_blocks": validation.audio_blocks,
        "imu_blocks": validation.imu_blocks,
        "temperature_blocks": validation.temperature_blocks,
        "elapsed_device_s": validation.elapsed_device_s,
        "parser_crc_errors": parser.crc_errors,
        "parser_invalid_headers": parser.invalid_headers,
        "parser_discarded_bytes": parser.discarded_bytes,
        "validation_errors": validation.errors,
        "user_metadata": metadata,
    }

    path = save_capture(requested_output, arrays, error_metadata)
    return CaptureResult(path=path, validation=validation, metadata=error_metadata)


def _positive_seconds(value: str) -> int:
    try:
        seconds = int(value)
    except ValueError as error:
        raise argparse.ArgumentTypeError("seconds must be an integer") from error
    if seconds < 1 or seconds > 3600:
        raise argparse.ArgumentTypeError("seconds must be between 1 and 3600")
    return seconds


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="Capture raw audio, vibration and temperature frames over USB CDC."
    )
    parser.add_argument("--port", required=True, help="Serial port, for example COM5")
    parser.add_argument(
        "--seconds",
        type=_positive_seconds,
        default=60,
        help="Capture duration in seconds (1 to 3600)",
    )
    parser.add_argument("--label", required=True, help="Dataset label")
    parser.add_argument(
        "--output",
        type=Path,
        default=None,
        help="Output .npz path; defaults to data/<label>.npz",
    )
    parser.add_argument(
        "--baud",
        type=int,
        default=115200,
        help="Serial baud rate; the USB CDC link ignores it",
    )
    parser.add_argument(
        "--metadata",
        action="append",
        default=[],
        metavar="KEY=VALUE",
        help="Recording metadata; can be repeated",
    )
    return parser


def main(argv: Sequence[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    try:
        metadata = parse_metadata(args.metadata)
        result = capture(
            port_name=args.port,
            seconds=args.seconds,
            label=args.label,
            metadata=metadata,
            output=args.output,
            baud=args.baud,
        )
    except (CaptureError, ValueError, OSError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1

    validation = result.validation
    print(f"saved {result.path}")
    print(
        "audio: "
        f"{validation.audio_samples} samples, "
        f"{validation.audio_samples / max(validation.elapsed_device_s, 1e-9):.1f} Hz"
    )
    print(
        "imu: "
        f"{validation.imu_samples} samples, "
        f"{validation.imu_samples / max(validation.elapsed_device_s, 1e-9):.1f} Hz"
    )
    print(f"temperature: {validation.temperature_samples} samples")
    print(
        "sequence: "
        + ("continuous" if validation.sequence_ok else "GAPS/Duplicates")
        + f" ({len(validation.sequence_anomalies)} anomalies)"
    )
    if validation.errors:
        for error in validation.errors:
            print(f"error: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

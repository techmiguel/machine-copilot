# Raw capture protocol (v1)

Status: implemented in MC-C2 and covered by protocol tests. The 60 s capture
on the prototype is still pending hardware.

The `s3_raw` environment waits for text commands on the native USB
Serial/JTAG port and streams binary blocks while a session is active. UART0 is
kept for logs, so the binary port carries no application log output.

## Control channel

Commands and responses are ASCII lines terminated by `\n` (CRLF is accepted on
input). Commands are case-sensitive.

| Command | Response while idle |
|---|---|
| `PING` | `PONG MC_RAW 1 READY <0 or 1>` |
| `START <seconds>` | Binary session starts; `seconds` is 1–3600 |
| `STOP` | No text response; an active session ends with `SessionEnd` reason 1 |
| `HELP` | `COMMANDS PING START STOP` |

At boot the firmware sends `MC_RAW_READY <0 or 1>`. While idle, an invalid
command produces `ERR <reason>`. During a binary session, no text is written
to the port.

The host opens the native USB CDC port, sends `PING`, waits for a PONG with
`READY 1`, then sends START. The UART bridge is not the capture port.

## Frame layout

All multi-byte fields are little endian. The header is 24 bytes, followed by
the payload and a 4-byte CRC.

| Offset | Size | Field | Notes |
|---:|---:|---|---|
| 0 | 2 | magic | ASCII `MC` |
| 2 | 1 | version | 1 |
| 3 | 1 | type | See the table below |
| 4 | 4 | sequence | Global per session, starts at 0 for `SessionStart` |
| 8 | 8 | timestamp_us | Device uptime in microseconds when the block is produced |
| 16 | 4 | sample_count | Number of samples or frames in the payload |
| 20 | 4 | payload_bytes | 0–4096 |
| 24 | variable | payload | Type-specific |
| 24 + payload_bytes | 4 | crc32 | IEEE CRC-32 over header and payload |

The CRC is the same value as Python's `zlib.crc32(header + payload)` or the
C++ `mc::raw::crc32()`. A session resets the sequence to zero. Every block,
including `SessionStart` and `SessionEnd`, increments it by one. The host
verifies that each block has the next sequence value.

`timestamp_us` is the device uptime at the moment the block is produced. For
audio and vibration it is not a per-sample hardware timestamp; the block start
is the useful reference.

## Block types

| Type | Value | sample_count | Payload |
|---|---:|---|---|
| Audio | `0x01` | 480 frames | 480 × int32 little endian |
| IMU | `0x02` | 1–170 samples | sample_count × 3 × int16 little endian (x, y, z) |
| Temperature | `0x03` | 1 | 2 × float32 little endian (machine °C, ambient °C) |
| SessionStart | `0x10` | 0 | empty |
| SessionEnd | `0x11` | 0 | 1 byte reason |

Audio is mono at 48 kHz. The INMP441 sends 24-bit, left-justified samples in
the left slot of a 32-bit stereo frame; the firmware shifts each left sample
right by 8 bits, so the int32 payload is a signed 24-bit value in the low 24
bits. A block is always 480 frames (10 ms).

Vibration is the MPU6050 accelerometer at 1 kHz, ±4 g, 8192 LSB/g, with the
260 Hz accelerometer digital low-pass filter. The FIFO is configured for
accelerometer samples only. The firmware drains whole FIFO samples every
capture loop; an overflow or a non-whole sample count ends the session with a
sensor error.

Temperature is the two NTC channels sampled once per second. The NTC is
10 kOhm B3950 in a divider: 10 kOhm to 3V3 and the NTC to ground. The firmware
converts the 12-bit ADC ratio to Celsius with the B-parameter equation. The
ADC conversion uses the nominal 12-bit full scale and does not apply
per-device calibration yet.

`SessionEnd` reason values:

| Value | Reason |
|---:|---|
| 0 | The requested duration elapsed |
| 1 | The host sent STOP |
| 2 | The USB write failed |
| 3 | A sensor or ADC read failed |

## Host capture and `.npz`

`tools/capture.py` performs the handshake, reads until `SessionEnd`, validates
sequence continuity, CRC errors and the three streams, and writes a compressed
`.npz`. A failed validation still saves the data for debugging, marks the
errors in metadata, and exits with status 1.

The `.npz` contains:

- `audio` — int32, raw 24-bit samples sign-extended into 32 bits.
- `audio_timestamps_us`, `audio_block_samples`, `audio_sequences` — per audio block.
- `imu_accel` — int16, shape `(N, 3)`, raw accelerometer counts.
- `imu_timestamps_us`, `imu_block_samples`, `imu_sequences` — per IMU block.
- `temperature` — float32, shape `(N, 2)`, machine and ambient Celsius.
- `temperature_timestamps_us`, `temperature_sequences` — per temperature block.
- `session_start_us`, `session_end_us` — session boundaries in device time.
- `metadata_json` — JSON with the label, user metadata, scales, counts,
  sequence/CRC status and validation errors.

The user metadata flags, for example `--metadata fan_speed=2`, are stored
verbatim under `user_metadata`.

## Known limits

- Loss detection is at block level through the global sequence and CRC. There
  is no per-sample sequence or USB flow control.
- The capture loop is a single task; if the host stops reading, the USB write
  eventually times out and the session ends.
- The 60 s no-loss run requires the assembled prototype and is not measured
  yet.

# Web panel and API

Status: implemented in the `s3` firmware (MC-C5). Not yet exercised on the
prototype.

## Access and security

- **First boot:** with no Wi-Fi configured, the module starts the access
  point `machine-copilot-XXXX` (last two MAC bytes) with WPA2. Its key is
  generated on the first boot, stored in NVS and printed on the UART log at
  every boot (`setup AP ... key: ...`), so whoever configures it needs the
  board in hand.
- **Setup:** `http://192.168.4.1/` serves a setup page until an admin password
  exists. The admin password (8-64 characters) is mandatory; Wi-Fi is
  optional. The module restarts after saving.
- **After setup:** every route, the panel included, needs HTTP Basic auth with
  user `admin`. The password is stored as a salted SHA-256 hash. A wrong
  password costs 500 ms, which slows down guessing.
- **Fallback:** if the station has not connected 30 s after boot, the setup
  access point is turned on as well, so the panel stays reachable.
- **Reset:** holding the BOOT button for more than 10 s forgets Wi-Fi and the
  admin password and reboots. The learned model and the logs are kept.

Limits, stated plainly: the panel is plain HTTP on the local network, so the
Basic auth password travels base64-encoded, not encrypted. Do not expose the
module to the Internet. Authenticated OTA with rollback is not implemented
yet; the partition table already has the two OTA slots.

## Routes

All responses are JSON unless noted. POST bodies are
`application/x-www-form-urlencoded`.

| Route | Method | Purpose |
|---|---|---|
| `/` | GET | Panel (HTML), or the setup page before the first setup |
| `/api/setup` | POST | First setup only: `admin`, optional `ssid`, `wifi_pw` |
| `/api/now` | GET | Current decision: state, D, EWMA, thresholds, alarm, top feature and hint, temperatures, learning progress, the 20 live features, network |
| `/api/history?hours=24` | GET | Up to 720 points over 1-168 h; each point is the newest record of its bucket with the peak EWMA, state, alarm and learning flags |
| `/api/events?n=50` | GET | Newest events first: boot, alarm raised/cleared, learning started/done/failed |
| `/api/learn` | POST | `action=start` or `action=cancel` |
| `/api/signature` | GET | Learned model: thresholds, `T_start`, off/on boundary and mean/std/samples per feature and state |
| `/api/config` | GET/POST | `mains_hz` (50/60), `fixed_rotation_hz` (0 = learn it, else 5-200), `buzzer`, `ssid`, `wifi_pw`, `admin` (new password), `telegram_token`, `telegram_chat`, `mqtt_uri`, `mqtt_user`, `mqtt_pw`. Changing Wi-Fi restarts the module |
| `/api/notify/test` | POST | Sends a test alert to Telegram and to the MQTT event topic; the result shows in `/api/now` under `notify` |

## Storage

| What | Where | Size |
|---|---|---|
| Configuration | NVS namespace `cfg` | — |
| Learned model | NVS namespace `model`, key `v1`: the `encode_model()` blob with version and CRC-32 | ~1.6 KB |
| History | raw `history` partition (subtype 0x40), one 16-byte record per minute | 1 MB = 65,536 records ≈ 45 days |
| Events | raw `events` partition (subtype 0x41), 16-byte records | 64 KB = 4,096 events |

The two logs use `RecordLog` from `lib/core/record_log.*`: fixed 16-byte
records with a sequence number and a CRC-8, written in order on NOR flash, the
oldest 4 KB sector erased just before it is reused. On boot the newest record
is found by sequence; a record torn by a power cut fails its CRC and is skipped,
never overwritten. This replaces the LittleFS ring of the design: a 1 MB file
rewritten in place would make LittleFS copy blocks on every write, while the
raw log writes 16 bytes per minute and erases one sector every ~4 h.

A history record holds the minute's peak EWMA of D, the state at the end of
the minute, the alarm and learning flags, ΔT and the index of the feature
with the largest |z|. The design asked for the top three features; one fits in
16 bytes with the CRC, and the full z vector is available live in `/api/now`.

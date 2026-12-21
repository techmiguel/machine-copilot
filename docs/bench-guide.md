# Bench guide (prototype)

How to take the `s3` firmware to the bench tests (MC-T0, MC-T1, MC-T4).
Nothing in this guide has been run on hardware yet; the numbers below are the
firmware's design values, not measurements.

## Wiring additions for the runtime firmware

The prototype wiring of MC-T0 stays as in the project guide. The normal
firmware also uses:

| Signal | GPIO | Note |
|---|---|---|
| Status LED | 12 | LED + 330 Ω to GND, high = on |
| Buzzer | 11 | NPN base through 1 kΩ (as in MC-T0) |
| Learn / reset button | 0 | The DevKitC BOOT button, no wiring |

## Flash and first setup

```bash
pio run -e s3 -t upload
pio device monitor -e s3        # UART port: shows the setup AP key
```

1. Read the `setup AP machine-copilot-XXXX key: ...` line on the UART log.
2. Join that network and open `http://192.168.4.1/`.
3. Set the admin password (and, optionally, the Wi-Fi). The module restarts.
4. On the Wi-Fi, the log prints `panel at http://<ip>/`. Log in as `admin`.

## LED and buzzer

| LED | Meaning |
|---|---|
| short flash every 3 s | No model yet: learn the machine |
| 1 Hz blink | Learning |
| on | Alarm |
| off | Monitoring, healthy |

The buzzer gives three beeps when the alarm is raised and one per minute while
it lasts (it can be switched off in the panel). None of this needs the network.

## Learning a machine (MC-T1 steps 1-3)

Start with the machine **off**, then press **Learn this machine** in the panel
or hold BOOT for 3-10 s. The panel shows the phase and what to do:

| Phase | What to do | Default length |
|---|---|---|
| `off_baseline` | Keep the machine off and the room quiet | 120 s |
| `wait_start` | Switch the machine on | — |
| `rotation` | Keep it running; the rotation speed is measured | 30 s |
| `collecting` | Keep it running; switch it off and on until 3 starts are recorded | ≥ 20 min running after the first minute of each start |
| `validating` | Let it run normally | 30 min of on-time |
| `done` | Monitoring | — |

- The first start is used for the rotation estimate, so the procedure has four
  switch-ons in total: the first one plus three recorded starts.
- The rotation estimate takes the strongest 5-200 Hz vibration peak (mains and
  its second harmonic excluded) and prefers its lowest subharmonic that keeps
  ≥ 20% of the peak, so a blade-pass tone does not hide 1×. Check the value in
  the panel against the fan's known speed (a phone tachometer or strobe app
  works). If it is wrong, set **Fixed rotation** in the settings and learn
  again.
- `T_start` is learned from the recorded starts: the last second where the
  vibration RMS was more than 3 working standard deviations away from its
  working mean, capped at 60 s.
- Validation sets `T_on = max(3, 1.5 × p99.9(D))` and `T_off = 0.6 × T_on`.
  Note both values for `docs/results/fan-demo.md`; `/api/signature` has them.
- The off state is never scored: the room, not the machine, sets that
  signature, and a noisy room must not raise a machine alarm.

## During the trials

- Record raw data with the `s3_raw` firmware and `tools/capture.py` (that
  firmware has no panel; flash `s3` again afterwards: the model and logs stay in
  NVS and in their partitions, as long as the partition table is not changed).
- `/api/events` gives the alarm raise and clear events; their times give the
  "time to alarm" and "time to clear" of MC-T1. Without Wi-Fi (no SNTP) events
  carry a sequence number instead of a time.
- `/api/history?hours=24` is the data for MC-T4; save the JSON in
  `docs/results/`.

## Known limits of this firmware version

- One signature per fan speed: a speed change looks like drift.
- Telegram and MQTT alerts are set up from the panel; see
  [alerts.md](alerts.md). The battery cycle mode and its limits are in
  [power.md](power.md); learn and run MC-T1/MC-T4 in continuous mode.
- FFT time and CPU load per task are not measured yet (MC-C3b).

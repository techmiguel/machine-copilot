# Power modes

Status: implemented in the `s3` firmware (MC-C7). Nothing here has been
measured; the current figures come in MC-T3.

## Continuous (default)

USB or a machine supply. Everything runs all the time: one decision per
second, panel, alerts.

## Cycle (battery)

Selected in the panel settings (**Power mode: cycle**). The cycle is:

1. Wake by timer, or by IMU motion when the machine was off at the last
   measurement (motion wake catches the next start; a running machine would keep
   the interrupt asserted, so it is not armed then).
2. `measure_s` decisions (default 10) with Wi-Fi off. The alarm counters of the
   hysteresis are kept in RTC memory across deep sleep, so ten decisions above
   `T_on` can add up over two wake windows.
3. One history record for the window.
4. Wi-Fi only if a configured channel has an alert event waiting, or once per
   hour for MQTT state and SNTP. It stays on until the events are delivered
   (and one MQTT state is published), 45 s at most.
5. Deep sleep until the next period (`cycle_s`, default 300 s).

Rules around it:

- After a power-on or a reset the module stays awake for 10 minutes with the
  panel on, then starts cycling. Press RESET to reach the panel again.
- Learning keeps the module awake until it ends: it needs continuous data.
  Learn in continuous mode, or in the 10-minute window after a reset.
- The ΔT slope (a 60 s feature) cannot be measured in a 10 s window; in cycle
  mode it is replaced by the learned mean (z = 0), so it is not scored. ΔT
  itself is still scored.
- The state machine restarts at every wake, so a machine that is on is in
  `starting` for its first `T_start` seconds of each window and is scored
  against the starting signature then.
- No boot event is logged on a deep-sleep wake, so cycle mode does not send one
  every few minutes.

## Motion wake

Before deep sleep the MPU6050 goes into its accelerometer-only low-power cycle
(5 Hz), with the motion interrupt (high-pass 5 Hz, `MOT_THR` = motion wake
threshold, default 20, about 2 mg per step on the datasheet scale) latched high
on INT → GPIO7, which is an RTC GPIO used as the `ext0` wake source. The
threshold is not calibrated yet: MC-T2/MC-T3 have to show it wakes on a start
and not on the room.

## Battery voltage

With the 2 × 1 MΩ + 100 nF divider fitted on GPIO10 (ADC1_CH9) and **Battery
divider on GPIO10: yes** in the settings, the battery voltage is read once per
second with the ADC curve-fitting calibration and shown in the panel,
`/api/now` (`battery_v`) and MQTT (plus a Home Assistant voltage sensor).
Changing this setting restarts the module.

## What still draws current in deep sleep

Design notes for MC-T3 and MC-H1, not measurements:

- the INMP441 has no power-down pin and stays powered;
- each NTC divider (10 kΩ + 10 kΩ from 3V3) draws about 165 µA while 3V3 is on;
- the MPU6050 in its 5 Hz cycle mode;
- the DevKitC's USB-UART bridge, power LED and LDO quiescent current.

The PCB should switch the NTC dividers and the microphone from a GPIO or a load
switch. Until MC-T3 measures each mode, the battery life table in the project
guide stays an estimate.

# Design intent

Read by the independent reviewer. Facts the schematic cannot show; keep it short.

- Purpose of the board: magnet-mounted predictive-maintenance module. ESP32-S3-WROOM-1-N8R8 with an I2S microphone, a 6-axis IMU and two temperature channels; same firmware as the DevKitC prototype except the IMU driver.
- Supply input (voltage range, source, max current): USB-C 5 V (sink only, CC 5.1 k), or 6-28 V DC on a screw terminal through a 5 V buck, or one 1S Li-ion/LiPo cell on JST-PH. The cell must have its own protection circuit; the board has none.
- Loads and their currents (motors, relays, LEDs, radios): ESP32-S3 Wi-Fi bursts up to about 500 mA from +3V3; charger about 213 mA (PROG 4.7 k); magnetic buzzer from +3V3 through Q2. Budget, not measured.
- External connectors and what plugs into them: J1 USB-C (power, flashing, native USB); J2 cell; J3 10 k NTC probe on the machine; J4 6-28 V DC supply.
- Environment (temperature, humidity, mains, battery, enclosure): indoor, on a machine housing, in a printed enclosure with magnets. No mains on the board.
- Target fab/assembly house and process: JLCPCB, 2 layers, 1.6 mm, top-side PCBA (SMD plus THT connectors).
- Decisions that look wrong but are intentional: listed below.
  - Q1 (P-MOSFET, gate on V5) is the load-sharing switch: with 5 V present the system runs from V5 through D3 and the cell is isolated; on battery Q1 conducts.
  - D1 and D2 OR the USB and buck supplies, so V5 is about 4.6 V. The charger still has headroom for a 4.2 V cell at 213 mA; it slows near the end of charge.
  - The regulator drops out below about 3.5 V on the cell; the firmware treats that as empty.
  - D6 (charge LED) sits between V5 and the open-drain STAT pin: it lights while charging.
  - NTC_EN (IO15) powers both NTC dividers so they draw nothing in deep sleep. The firmware must drive it high before reading.
  - The microphone stays powered in deep sleep (its sleep current when SCK stops).
  - The module antenna overhangs the top board edge; there is no copper under it.
  - H1 is the centre screw next to the IMU: it couples the vibration of the machine into the sensor.
  - The microphone port is on the bottom: the enclosure base needs an opening under MK1.

# Hardware

PCB v1 of the module (MC-H1). **Design only: not fabricated, not assembled, nothing measured.** Every current, runtime and cost below is an estimate.

![Board, top](machine-copilot/renders/machine-copilot-top.png)

| | |
|---|---|
| KiCad project | [machine-copilot/](machine-copilot/) (KiCad 10, one root sheet and three sub-sheets) |
| Schematic | [PDF](machine-copilot/renders/machine-copilot-schematic.pdf) |
| Board | 60 × 46 mm, 2 layers, 1.6 mm, all parts on top |
| Fabrication files | [Gerbers and drill (zip)](machine-copilot/fabrication/gerbers_JLCPCB.zip), [BOM](machine-copilot/fabrication/BOM_JLCPCB.csv), [CPL](machine-copilot/fabrication/CPL_JLCPCB.csv) |
| Verification | [requirements, pins, waivers](machine-copilot/verification/pcb/), run by [kicad-verify](https://github.com/techmiguel/kicad-verify) in CI (fab gate) |

The prototype stays as it is: ESP32-S3 DevKitC-1, INMP441 microphone, MPU6050 IMU, two NTC channels, LED, buzzer and an INA219 for power measurements.

State on 21/12/2026, KiCad 10.0.5: ERC 0 violations; DRC 0 errors, 0 unconnected, 83 warnings, all of them silkscreen (reference designators over other silkscreen, pads or the board edge: cosmetic); fab gate PASS. KiCad 10.0.9, used in CI, adds 4 ERC warnings about local labels that share their name with a power symbol. Eight findings are waived, each with its reason, in [waivers.yaml](machine-copilot/verification/pcb/waivers.yaml). The gate does not replace a review by a person: the four human sign-offs are open.

## Blocks

| Block | Part | Notes |
|---|---|---|
| MCU | ESP32-S3-WROOM-1-N8R8 | The antenna overhangs the top edge: no copper under it |
| Microphone | ICS-43434 (I2S) | Bottom port: the enclosure base needs an opening under MK1 |
| IMU | ICM-42688-P (SPI) | Next to the centre screw H1, 21 mm from the buzzer |
| Temperature | on-board 10 k NTC (RT1) and a 10 k NTC probe on J3 | Both dividers are powered from IO15 only while reading |
| USB-C | HRO TYPE-C-31-M-12, USBLC6-2SC6 | Power, flashing and native USB |
| DC input | LMR51430 buck, 6–28 V to 5.0 V | SS34 reverse protection, SMBJ28A TVS |
| Charger | MCP73831, about 213 mA (4.7 k) | 1S cell on J2 |
| 3.3 V | RT9080-33 | |
| Local alarm | red LED, magnetic buzzer | |

### Power path

USB (D1) and the buck (D2) are OR-ed into V5, about 4.6 V after the diode. With V5 present the system runs from it through D3 and Q1 isolates the cell; without it Q1 connects the cell. The regulator drops out below about 3.5 V on the cell, so that is the usable end of discharge.

**The board has no cell protection.** Use a cell with its own protection circuit.

### Connectors

| Ref | Use | Pin 1 | Pin 2 |
|---|---|---|---|
| J1 | USB-C | | |
| J2 | 1S Li-ion/LiPo cell (JST-PH) | cell + | GND |
| J3 | Machine NTC probe, 10 k B3950 (JST-PH) | NTC | GND |
| J4 | 6–28 V DC | + | GND |

JST-PH battery leads have no standard polarity: check every cell with a meter before plugging it in.

## Pin map

| Signal | GPIO | Signal | GPIO |
|---|---|---|---|
| Mic SCK / WS / SD | 4 / 5 / 6 | Machine NTC | 1 |
| IMU INT1 (RTC GPIO, wake) | 7 | Ambient NTC | 2 |
| IMU SDI / SCLK | 8 / 9 | NTC_EN | 15 |
| IMU SDO / CS | 13 / 14 | Battery divider (ADC1) | 10 |
| USB D− / D+ | 19 / 20 | Buzzer / LED | 11 / 12 |
| BOOT | 0 | | |

The firmware in this repository does not run the board unchanged. It needs an ICM-42688-P driver over SPI, and it must drive NTC_EN (IO15) high before reading either NTC.

## Mechanical

Board corner at (100, 100) in the KiCad file. Three 2.7 mm holes for M2.5: H1 (130, 127) in the centre, H2 (103.6, 103.6) and H3 (156.4, 103.6). H1 is what couples the machine's vibration into the IMU, so it must be screwed to the base. The base also needs the opening under the microphone and room for the 6 mm of module that overhangs the top edge.

## Differences from the plan

- **60 × 46 mm instead of about 45 × 35 mm.** The module, buzzer, terminal block, three connectors and the power section do not fit in the smaller outline with parts on one side.
- **USB pair without a verified 90 Ω impedance.** On a 2-layer 1.6 mm board a 90 Ω pair would be too wide for this layout. It is a short pair with 0.2 mm tracks over ground; the link is full speed (12 Mbit/s).
- NTC RT1 is 0805, both JST connectors are through-hole and both LEDs are red, because of part stock and library type.

## Cost estimate, 5 boards

Parts come from the JLCPCB parts list snapshot of 18/12/2026. The other lines are assumptions. Nothing has been quoted.

| Item | USD |
|---|---|
| Parts, 5 × 37.55 | 188 |
| Extended-part fees, 15 × 3 (assumed) | 45 |
| PCB, setup, stencil and hand soldering (assumed) | 20 |
| **Total, without shipping or taxes** | **about 253 (51 per board)** |

The ICM-42688-P is 22.65 USD, 60 % of the parts. The ICM-42670-P has the same package size and was 1.88 USD in the same snapshot; the change would need its pinout, noise and wake-on-motion checked against its datasheet first.

## Review guide before ordering

Fabrication is the owner's decision. Before it:

1. Open the schematic and the board, and compare the pins of U2, U3, U4, U6 and MK1 with their datasheets. [pins.yaml](machine-copilot/verification/pcb/pins.yaml) has the expected values.
2. Check the two local footprints: `ESP32-S3-WROOM-1` (thermal-via drill raised from 0.2 to 0.3 mm) and `ICS-43434_SegmentedRing` (ground ring drawn as 16 oval pads, original paste openings).
3. Read [waivers.yaml](machine-copilot/verification/pcb/waivers.yaml) and [approved_footprints.txt](machine-copilot/verification/pcb/approved_footprints.txt). They were written with the layout and are pending your approval.
4. Upload the zip, BOM and CPL to JLCPCB and check in the preview the rotation of U1–U6, MK1, J1, Q1, Q2, D1–D8 and BZ1. The CPL carries KiCad rotations, without corrections for the fab.
5. Check the stock and price of the extended parts again. The USBLC6-2SC6 had the lowest stock, about 1,400.

## Regenerating the outputs

```bash
"C:/Program Files/KiCad/10.0/bin/python.exe" hardware/machine-copilot/scripts/generate_fab.py
kicadverify verify hardware/machine-copilot --gate fab
```

## License

The hardware design files in this directory are released under the CERN Open Hardware Licence Version 2 - Weakly Reciprocal (CERN-OHL-W-2.0); see [LICENSE](LICENSE).

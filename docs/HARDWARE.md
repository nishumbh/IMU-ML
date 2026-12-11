# S3 knee pods: hardware

Status: **draft, not validated on hardware.** The schematics were checked by ERC and by reading the netlist back. Nothing here has been powered, measured or worn. This is a research prototype, not a medical device (see [Safety](#safety)).

The ESP32-C3 pod in `tech/designs/` (see `tech/designs/README_electronics.md`) is legacy. It is superseded by the two-pod ESP32-S3 design below and is not reused.

## 1. System overview

Two wireless pods, a thigh pod and a shank pod. Both carry the same parts: a Waveshare ESP32-C3-Zero, a GY-521 (MPU6050) IMU on I2C, a swappable protected 1S LiPo (charged outside the pod) and a slide switch. The microSD module and the tactile button were removed in CAD rev 7, so neither pod has an SD card or a button. The firmware, the ESP-NOW link and the phone sync are described in `firmware/README.md` and `docs/APP_PROTOCOL.md` (`plan.md` Phases 2 and 3 are the original plan).

```
  THIGH POD                                    SHANK POD
  +------------------------------------+       +------------------------------+
  | swappable protected 1S LiPo        |       | swappable protected 1S LiPo  |
  |   (charged outside the pod)        |       |   (charged outside the pod)  |
  |   cell -> slide SW -> SS14 -> 5V   |       |   cell -> slide SW -> SS14   |
  |   USB-C: programming only          |       |   USB-C: programming only    |
  |                                    |       |                              |
  |  ESP32-C3-Zero                     | ESP-NOW  ESP32-C3-Zero               |
  |   GPIO1 SDA / GPIO3 SCL -> GY-521  |<------>|   GPIO1 SDA / GPIO3 SCL ->   |
  |     (0x68)                         |       |     GY-521 (0x69)            |
  |   SD: removed in rev 7             |       |                              |
  |   button: removed in rev 7         |       |                              |
  |   GPIO0 <- battery divider         |       |   GPIO0 <- battery divider   |
  +------------------------------------+       +------------------------------+
```

No model runs on the pods (decided 2026-12-09): the phone app computes the knee angle and runs the form model on synced data. The SD card was removed in rev 7. Pod-to-pod data goes over ESP-NOW.

## 2. Power architecture

> **Current design (since CAD rev 3, still true in CAD rev 7: ESP32-C3-Zero, swappable batteries).** The pod no longer has a TP4056 charger or a USB charging path. The new power path is:
>
> ```
> protected 1S LiPo -> JST-PH -> slide switch -> SS14 (anode to cell side) -> C3-Zero 5V pad -> ME6217 LDO -> 3V3
> cell - -> GND
> ```
>
> Cells charge in an external charger at 1C or below. The SS14 stops USB 5 V reaching the cell when the C3-Zero is plugged in for programming with a battery fitted; it costs about 0.3 V, so with the C3-Zero's 3.7 V pad rating the cell must stay above about 4.0 V (decision pending, section 9). Section 3 has the current pins and wiring. The KiCad sheets in `tech/electronics_s3/` still show the old LOLIN S3 + TP4056 design and have not been redrawn yet.

Schematics: `tech/electronics_s3/thigh_pod.kicad_sch` and `tech/electronics_s3/shank_pod.kicad_sch`. These are wiring-level block schematics, not PCB layouts. The netlist was read back with `kicad_sch.read` and ERC is clean for both sheets (0 errors, 0 warnings).

## 3. Pin table (Waveshare ESP32-C3-Zero)

Source of truth: `firmware/knee_pod_s3/include/pins.h`. All kit boards are ESP32-C3-Zeros (esptool on the bench: ESP32-C3 QFN32 rev v0.4, 4 MB embedded flash, no PSRAM). The pad layout is only in Waveshare's pinout image: **check every pad against the board silkscreen before soldering.**

| Signal | C3-Zero pad | Thigh pod | Shank pod | Notes |
|---|---|---|---|---|
| I2C SDA | GPIO1 | GY-521 SDA | GY-521 SDA | |
| I2C SCL | GPIO3 | GY-521 SCL | GY-521 SCL | |
| Battery ADC | GPIO0 (ADC1_CH0) | divider midpoint | divider midpoint | ADC1 works while ESP-NOW is on |
| SD SCK | GPIO4 | removed in rev7 | not used | was thigh only |
| SD MISO | GPIO5 | removed in rev7 | not used | was thigh only |
| SD MOSI | GPIO6 | removed in rev7 | not used | was thigh only |
| SD CS | GPIO7 | removed in rev7 | not used | was thigh only |
| Button | GPIO20 | removed in rev7 | not used | was thigh only; UART0 RX, an input at boot, so safe |
| RGB LED | GPIO10 | on-board WS2812 | on-board WS2812 | not wired |
| IMU address | (strap) | AD0 to GND (0x68) | AD0 to 3V3 (0x69) | |
| Power in | 5V pad | battery line | battery line | rated 3.7–6 V (Waveshare) |
| 3V3 out | 3V3 pad | GY-521 VCC | GY-521 VCC | ME6217 LDO |
| Ground | GND | common | common | |

Avoided: GPIO2, GPIO8, GPIO9 (strapping; GPIO9 is the BOOT button), GPIO18/19 (USB), GPIO21 (UART0 TX, driven by the boot log). GPIO12–17 are not broken out (flash).

### Wiring (each pod)

```
protected 1S LiPo --JST-PH--+-- slide switch -- [SS14, see section 9] -- C3-Zero 5V pad
                            |
                            +-- 100k --+-- 100k -- GND
                                       |
                                     GPIO0

C3-Zero 3V3 -- GY-521 VCC        C3-Zero GND -- GY-521 GND, cell -
GPIO1 -- SDA   GPIO3 -- SCL      AD0: GND (thigh) / 3V3 (shank)

Removed in rev 7 (were thigh only; no microSD and no button on either pod):
  microSD: 3V3, GND, SCK GPIO4, MISO GPIO5, MOSI GPIO6, CS GPIO7
  button:  GPIO20 -- button -- GND
```

## 4. Bill of materials

Full list with quantities, example source types and rough prices: **`tech/BOM_S3.csv`**.

The list matches CAD rev 7 (`tech/cad/`): **swappable batteries, no charger in the pod.** Each pod holds one protected 1S LiPo; there is no battery door in rev 7: the battery is replaced by removing the lid. Cells are charged in an external charger, with one spare per pod.

- Columns: `kit` (thigh, shank, both or set), `qty_per_kit`, `total_qty_set`, `part`, `spec`, `example_source`, `unit_price_estimate_usd`, `line_total_estimate_usd`, `already_owned_qty`, `to_buy_qty`, `category` (electronics, mechanical, tool), `notes`.
- Already owned and excluded from the "to buy" totals: 2 Waveshare ESP32-C3-Zero, 1 GY-521.
- Prices are **rough estimates** for planning only. Verify before ordering.
- Rough "to buy" total: about **$129** including tools, **$74** without tools (estimate, not a quote). The TPU saddle plates and magnets are now recommended for comfort, not optional.
- No screws: the boards sit on their pedestal and posts with foam tape, and the lid snaps on (no battery door in rev 7).
- Battery line protection: one SS14 per pod is included by default (see section 2 note). Drop it only if you adopt the rule "remove the battery before plugging in USB".

## 5. Assembly and wiring steps

1. **Bench first.** Do not connect a battery until the wiring is checked with a multimeter (continuity and no short between 3V3 and GND, and between SYS_5V and GND).
2. Solder wires straight to the C3-Zero's castellated pads listed in section 3 (no headers: the board sits flat in the CAD cradle).
3. Wire the GY-521: VCC to 3V3, GND to GND, SCL to GPIO3, SDA to GPIO1, AD0 to GND (thigh) or 3V3 (shank). Leave INT, XDA and XCL unconnected.
4. Wire the battery divider: 100k from the cell socket (+) to GPIO0, 100k from GPIO0 to GND.
5. Wire the cell's JST socket (+) to the slide switch, the switch to the 5V pad (through the SS14 if you keep it, anode on the switch side), and the socket (-) to GND. There is no charger in the pod.
6. Fit a JST-PH socket for the cell. Confirm its polarity against the cells with a multimeter before plugging one in.
7. **Removed in rev 7 (was thigh only, do not wire):** the microSD breakout (VCC to 3V3, GND to GND, CS to IO10, MOSI to IO11, SCK to IO12, MISO to IO13). The button was also removed (it was on GPIO20); do not wire it.
8. Do not add I2C pull-ups. Most GY-521 boards carry 4.7k pull-ups already (`pins.h`), and adding more makes them too strong.
9. Mechanical: heat-set the M2 inserts into the printed pod (Phase 5), mount the modules, and secure the cell away from the electronics. Insulate the cell.
10. Secure all wires with strain relief. Do not run a cell or charge lead under the strap or across the skin.

## 6. Bring-up checks

Do these before any firmware or any wearing:

- Battery unplugged, USB only: 5V pin at about 4.7-5.0 V, 3V3 at 3.3 V.
- Battery only (switch on, USB off): SYS_5V about 0.3 V below the cell; 3V3 holds 3.3 V down to about 3.7 V cell.
- Cell voltage at ADC_BAT is about half the cell voltage.
- USB plugged in with the battery connected: no reverse current into the cell from the load path (measure the current in the B+ lead, which should be the charge current only).
- Charge cells only in the external charger, at 1C (350 mA for the LP552035) or below.
- I2C scan finds 0x68 (thigh) or 0x69 (shank).
- Serial monitor works on the C3-Zero USB-C port.

## 7. Safety

- **Not medical-grade.** These pods are a research prototype. They are not cleared or validated for clinical use. Do not use the outputs to decide how far to bend a surgically repaired knee or whether to keep exercising. Follow the treating clinician's prescribed range, load and protocol. See `docs/TWO_STRAP_TEAM_GUIDE.md` section 7.
- **Protected cells only.** Use a cell with built-in protection (or the DW01 module). Never use an unprotected cell. Never short, puncture, crush, heat or overcharge a LiPo.
- **Do not charge unattended.** Charge on a non-combustible surface, away from flammables, and supervise the charge.
- **Charge cells only in an external 1S LiPo charger, at 1C or below, never inside the pod** (section 2).
- **Do not put the pods on broken skin, on or near the incision, or over wounds.** Check skin under the straps regularly. Stop use if there is irritation or pain.
- **Battery handling.** Store cells at room temperature and partly charged. Dispose of damaged cells as hazardous waste.
- **Data.** SD logs contain motion recordings. Keep them on a controlled computer and do not commit patient recordings to git (see the team guide).

## 8. Files

| File | Purpose |
|---|---|
| `tech/electronics_s3/thigh_pod.kicad_sch` | Thigh pod wiring schematic (KiCad 9) |
| `tech/electronics_s3/shank_pod.kicad_sch` | Shank pod wiring schematic (KiCad 9) |
| `tech/electronics_s3/parts_s3.kicad_sym` | Project symbol library for module blocks |
| `tech/electronics_s3/out/*.pdf`, `*.svg` | Exported sheets |
| `tech/BOM_S3.csv` | Bill of materials for both pods |

## 9. Issues and verify before ordering

1. **TP4056 charge current (high priority).** *(Obsolete since rev 2: no charger module in the pod.)* Many TP4056 modules ship with a 1 A charge setting, which is about 2C for a 500 mAh cell. Set the charge current to 1C or below (about 500 mA or less, and lower is safer) by changing the PROG resistor, and check the datasheet value. This is not yet checked on the purchased module.
2. **Brownout window.** The SS14 battery path plus the LDO leaves about 3.7 V as the effective cut-off under load. Options to evaluate: a regulated boost to 3.3 V, or a lower-drop ideal-diode path. This is a design decision, not yet made.
3. **SS14 count.** The plan lists 2 SS14 diodes in total. This design needs two per pod (4 in total): one on the USB path and one on the battery path.
4. **LOLIN 5V net.** *(Obsolete since rev 2: no charger module in the pod.)* Check on the board's schematic whether the 5V pin is directly tied to its own USB-C VBUS. If it is, the USB-C port can also power SYS_5V. The diodes keep that from reaching the cell or the TP4056 input, but confirm it.
5. **Battery divider drain.** The divider draws about 21 uA continuously from the cell, because it sits before the slide switch. Move it behind the switch if zero drain when off matters more than reading the battery when off.
6. **Module pinout.** *(Obsolete since rev 2: no charger module in the pod.)* Verify the TP4056 module's pad labels (B+, B-, IN+, IN-, OUT+, OUT-) against the actual board. The DW01 output (OUT+/OUT-) is the protected side used for the load.
7. **GY-521 pull-ups.** Confirm the purchased module has its 4.7k pull-ups, and add none (`pins.h`).
8. **microSD breakout voltage.** Removed in rev 7 (no SD card).
9. **Protected cell.** The cell must have its own protection circuit (PCM): there is no protection board in the pod. The cell is the PKCELL LP552035 (350 mAh, 5.5 x 20 x 35 mm), decided 2026-12-07; the CAD (rev 7) pocket is 36.5 x 21 x 5.9 mm. Measure the real cell with calipers before printing.
10. **Pins.** The schematics match `pins.h` as it stood when this was written. Re-check if `pins.h` changes, and check the GPIO choices against the LOLIN silkscreen before soldering.
11. **Schematic layout.** The sheets are wiring-level blocks with net labels. They are correct (ERC clean, netlist checked), but the drawing is not tidy. Redraw if they go to a team review.
12. **M2 insert and screw counts** are placeholders (section 4).

13. **Battery diode on the C3-Zero (decision pending).** Waveshare rates the 5V pad at 3.7–6 V. With the SS14's 0.3 V drop, the cell would have to stay above about 4.0 V to stay inside that rating, which wastes most of its capacity. The ME6217 LDO probably works below the rating (VERIFY on the bench with a bench supply). Recommended: drop the diode and adopt the rule "remove the battery before plugging in USB".
14. **KiCad schematics are out of date.** `tech/electronics_s3/` still shows the LOLIN S3 Mini and TP4056. Section 3 is the current wiring until they are redrawn.

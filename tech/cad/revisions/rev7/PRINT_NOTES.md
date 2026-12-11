# Print notes: knee pods and strap plates (rev 7, not frozen yet)

Dimensions live in `common.py`. Change them there, then run
`.venv/bin/python tech/cad/build_all.py`, which rebuilds `out/` (STEP, STL, 3MF) and
`out/print/` (one 3MF per print job) and checks the fit and the printability.
This file is hand-written: update it by hand when the design changes.

## Revisions

Frozen iterations live in `revisions/<rev>/`. rev 7 is built but not frozen yet
(the lead freezes it after review). See `revisions/README.md`.

## What rev 7 is

A small pod: the ESP32-C3-Zero and the GY-521 IMU stacked and wired by hand, the
battery and the slide switch on the floor beside them, and a plain snap lid.
Both pods use the same body and the same lid.

- **Stack.** The IMU sits on a 2.5 mm header spacer and pedestal on the floor, pins up.
  The ESP sits 9.5 mm above the IMU PCB, pins down, on four 3 x 3 mm posts from the
  floor. The 9.5 mm gap holds both pin rows and the wire joints (1.0 mm between the
  pin tips, VERIFY). Wires are soldered to the tips and bent sideways.
- **Switch.** On the floor in front of the stack (-Y side), in the middle of the stack
  in X. Lever out through the -Y wall.
- **Battery.** PKCELL LP552035 (envelope 36.5 x 21 x 5.9) lying flat on the floor, long
  side along X, beside the stack on the +Y side. Its JST plug lies on the floor on the
  +X side of the stack.
- **USB-C.** Through the -X wall, centred on the connector (17.4 to 21.2 mm up).
- **LED.** A 3 mm window in the lid over the ESP's RGB LED (VERIFY the LED position).
- **Removed from rev 6:** internal deck and posts, battery door and keeper, wire slots,
  microSD bay and card opening, button holder and button, light pipe.

## Sizes (as built, rev 7)

| Part | Bounding box (mm) |
| --- | --- |
| Pod body with strap bars | 54.0 x 55.9 x 21.6 |
| Pod body without strap bars | 42.0 x 55.9 x 21.6 |
| Lid with snap tabs | 42.0 x 55.9 x 6.5 (3.0 mm plate) |
| Assembled pod, lid on | 42.0 x 55.9 x 24.6 (54.0 in X with the bars) |
| Strap plate, thigh / shank | 90 x 60 x 15.8 / 90 x 60 x 19.3 |

Rev 6 was 66 x 60 x 29.2 (78 long with the bars). Height did not drop to the 14 mm
estimated: two boards stacked with a header gap, plus 3.4 mm above the top board for
its parts, set the height at 24.6 mm. Going lower needs a shorter gap, and that leaves
no room to solder the wires.

## Clearances (checked in `assembly.py` and by hand)

| Pair | Clearance (mm) |
| --- | --- |
| IMU PCB top to ESP PCB underside (gap) | 9.5 |
| Pin tip to pin tip, IMU to ESP | 1.0 (wire room) |
| ESP parts to lid underside | 0.2 |
| Battery top to lid underside | 12.5 |
| Battery to the +Y inner wall | 0.7 |
| Battery to the X inner walls | 0.75 each side |
| Battery to the stack (Y) | 1.0 |
| Switch to the -Y inner wall | 0.2 |
| Switch to the stack (Y) | 1.0 |
| IMU to ESP posts (X) | 0.75 |
| ESP posts to ESP pin rows (Y) | 0.96 |
| Plug to the stack (X) | 1.0 |

## Print jobs

One 3MF per job in `out/print/`, numbered in the order to print them. Every part lies
flat on its largest face. Supports: **off** for the pod parts. The strap plates carry
their own break-away fins, so do not add slicer supports to them.

| # | File | Height | Bed contact | Supports |
| --- | --- | --- | --- | --- |
| 1 | `01_thigh_pod_body.3mf` | 21.6 mm | bottom face | none |
| 2 | `02_thigh_pod_lid.3mf` | 6.5 mm | outer face, tabs up | none |
| 3 | `03_shank_pod_body.3mf` | 21.6 mm | bottom face | none |
| 4 | `04_shank_pod_lid.3mf` | 6.5 mm | outer face, tabs up | none |
| 5 | `05_strap_plate_thigh.3mf` | 15.8 mm | flat saddle top | built in |
| 6 | `06_strap_plate_shank.3mf` | 19.3 mm | flat saddle top | built in |

Printability (build_all.py, section 4): the body and the lid have **no sloped
overhangs above 45 deg**. Their only flat faces are bridges: the magnet pockets' ceilings,
the snap pockets, the USB-C opening's top edge and the lever slot (up to about 11 mm).
The bottom and top edge chamfers are steeper than 45 deg from vertical so they print
without support. The strap plate still has its wing overhangs, as in rev 6, and is
covered by its built-in fins.

Jobs 1 and 2 are the fit test: check that the lid clicks on before printing the rest.

## Fit test (print jobs 1 and 2 first)

1. Lid: it should click on, hold, and come off with fingernail pressure on the bumps.
   Too tight: lower `SNAP_BUMP` (0.8) by 0.1 to 0.2 mm. Too loose: raise it.
2. Seat the wired stack on its pedestal and posts. Check the USB-C lines up with the
   -X opening and a cable plugs in. Check the LED shows through the window.
3. Slide the cell in along X with the lid off, plug it, and check the plug lies flat on
   the floor beside the stack. Snap the lid on with the cell in.

## Measurements to take before printing (VERIFY)

Every marked figure in `common.py`: the ESP PCB size and pin lengths, the IMU PCB size,
header pin length, the switch body (12 x 6 x 6), the battery (36 x 20 x 5.5 mm) and its
plug, the LED position, and the strap bars. Edit `common.py`, rebuild, and reprint
only the part that changed.

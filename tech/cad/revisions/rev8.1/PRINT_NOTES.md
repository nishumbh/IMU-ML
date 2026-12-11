# Print notes: knee pods and strap plates (rev 8.1)

Rev 8.1 = rev 8 with the USB-C opening in the -X wall moved 3 mm toward the wall centre (+Y). Nothing else changed.

Dimensions live in `common.py`. Change them there, then run
`.venv/bin/python tech/cad/build_all.py`, which rebuilds `out/` (STEP, STL, 3MF) and
`out/print/` (one 3MF per print job) and checks the fit and the printability.
This file is hand-written: update it by hand when the design changes.

## Revisions

Frozen iterations live in `revisions/<rev>/`. See `revisions/README.md`.

## What rev 8 is

Rev 7 trimmed to how the rev 7 print was actually built by hand. Both pods use the
same body and the same lid.

- **No inner supports.** The ESP posts and the IMU pedestal are gone. The ESP sits in
  the -X/-Y corner (USB-C at -X) on a small L-shaped ledge on those two walls: 2 mm
  out from the wall (the board overlaps it 1.2 mm), top 16.8 mm up, with a steep
  chamfer under it so it prints without support. The IMU lies on the floor under the
  ESP. A dot of hot glue or foam tape holds each board. This assumes the ESP has no
  header pins (wires soldered to its pads, as in the photos).
- **Switch at the top.** The SS12D00 sits at the top of the +X wall, beside the ESP's
  free end, long side along Y. Its lever leaves through a 6 mm notch open at the
  wall's rim (4 mm deep). Drop the switch in from the top onto its 2 mm ledge; the lid
  closes over it. The battery plug lies on the floor below it.
- **Battery right beside the stack.** PKCELL LP552035 (envelope 36.5 x 21 x 5.9) flat
  on the floor on the +Y side, 1 mm from the stack. The switch's floor band from rev 7
  is gone, which takes 7 mm off the width.
- **Lid tabs.** The two -Y snap tabs moved to the +Y wall (the ESP now runs along the
  -Y wall). The ±X tabs are unchanged.
- USB-C through the -X wall and the LED window in the lid follow the ESP's new spot.

## Sizes (as built, rev 8)

| Part | Bounding box (mm) |
| --- | --- |
| Pod body with strap bars | 54.0 x 48.9 x 21.6 |
| Pod body without strap bars | 42.0 x 48.9 x 21.6 |
| Lid with snap tabs | 42.0 x 48.9 x 6.5 (3.0 mm plate) |
| Assembled pod, lid on | 42.0 x 48.9 x 24.6 (54.0 in X with the bars) |
| Strap plate, thigh / shank | 90 x 60 x 15.8 / 90 x 60 x 19.3 |

Rev 7 was 42 x 55.9 x 24.6. The height is unchanged: the 9.5 mm wire gap between the
boards and the 3.4 mm above the ESP still set it.

## Clearances (checked in `assembly.py` and by hand)

| Pair | Clearance (mm) |
| --- | --- |
| IMU PCB top to ESP PCB underside (gap) | 9.5 |
| ESP to the -X and -Y inner walls | 0.8 (clears the corner radius) |
| ESP parts to lid underside | 0.2 |
| ESP ledge bottom to IMU pin tips | 2.8 |
| Battery to the stack (Y) | 1.0 |
| Battery to the +Y inner wall | 0.7 |
| Battery to the X inner walls | 0.75 each side |
| Battery top to lid underside | 12.5 |
| Switch to the ESP (X) | 6.5 |
| Switch to the battery band (Y) | 10.0 |
| Switch ledge bottom to plug top | 3.2 |
| Plug to the stack (X) | 0.7 |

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
the snap pockets and the USB-C opening's top edge (up to about 11 mm). The ESP and
switch ledges have chamfers 34 deg from vertical under them.
The bottom and top edge chamfers are steeper than 45 deg from vertical so they print
without support. The strap plate still has its wing overhangs, as in rev 6, and is
covered by its built-in fins.

Jobs 1 and 2 are the fit test: check that the lid clicks on before printing the rest.

## Fit test (print jobs 1 and 2 first)

1. Lid: it should click on, hold, and come off with fingernail pressure on the bumps.
   Too tight: lower `SNAP_BUMP` (0.8) by 0.1 to 0.2 mm. Too loose: raise it.
2. Lay the IMU on the floor and set the ESP on its corner ledge. Check the USB-C lines up with the
   -X opening and a cable plugs in. Check the LED shows through the window.
3. Drop the switch in at the top of the +X wall, lever through the notch, onto its
   ledge. Lay the cell in beside the stack, plug it, and check the plug lies flat on
   the floor under the switch. Snap the lid on and check it closes over the switch.

## Measurements to take before printing (VERIFY)

Every marked figure in `common.py`: the ESP PCB size, the IMU PCB size,
header pin length, the switch body (12 x 6 x 6), the battery (36 x 20 x 5.5 mm) and its
plug, the LED position, and the strap bars. Edit `common.py`, rebuild, and reprint
only the part that changed.

# Print notes: knee pods, battery doors and strap plates (rev 3.1)

Generated from `common.py` by `build_all.py`. Change dimensions in `common.py`, not here,
then run `.venv/bin/python tech/cad/build_all.py`. Exports are in `out/` (STEP, STL, 3MF).

## Design

- **Board: Waveshare ESP32-C3-Zero.** No mounting holes, so it sits in a cradle (pedestal
  plus locating rim) and is held with double-sided foam tape or a dot of hot glue.
  **No screws anywhere in the pod.**
- **Swappable battery.** Pull the battery door (fingernail notch under its flange), slide
  the cell out along +Y, unplug its JST lead, plug in a charged cell, slide it back to the
  stop posts, press the door in. The lid stays on. Cells charge in an external charger.
- **Snap lid.** Four cantilever tabs click into pockets in the walls (two on the -Y wall,
  one on each X wall towards +Y; the +Y wall carries the battery slot). To open: press the
  bumps in through their pockets and lift.
- **Strap bars** on both X ends take the 38 mm band.
- **Comfort (rev 3.1).** No sharp edges: 4 mm rounded vertical corners on body and lid,
  1.2 mm chamfer on the skin-side bottom edge, 1.5 mm chamfer on the lid top edge,
  chamfered strap bars. **Wear it on the saddle plate**: its top is flat under the
  pod and its underside follows the leg, so the pod is supported across its width
  instead of rocking (a flat 62 mm pod sits up to about 6 mm off a thigh at its ends).
  Put the foam or neoprene pad between the plate and the skin.

## Size margins

Parts that have not been measured get room on top of the 0.2 mm fit clearance
(`MARGIN` 0.5 mm per side, `MARGIN_Z` 0.4 mm on heights):

| Part | Nominal | Modelled envelope |
| --- | --- | --- |
| ESP32-C3-Zero | 23.5 x 18 | 24.5 x 19 |
| LiPo 503035 | 50.5 x 35.5 x 4.0 | 51 x 36 x 4.4 |
| GY-521 MPU6050 | 21 x 16 | 22 x 17 |
| microSD module | 25 x 15 x 4 | 26 x 16 x 4.4 |

If a real part is bigger still, raise `MARGIN` and rebuild: the layout asserts in
`common.py` stop the build if anything stops fitting.

## Parts per kit

| Part | File stem | Material | Qty |
| --- | --- | --- | --- |
| Thigh pod body | `thigh_pod_body` | PLA | 1 |
| Thigh pod lid | `thigh_pod_lid` | PLA | 1 |
| Shank pod body | `shank_pod_body` | PLA | 1 |
| Shank pod lid | `shank_pod_lid` | PLA | 1 |
| Battery door | `battery_door` | PLA | 2 |
| Saddle strap plate, thigh (recommended) | `strap_plate_thigh` | PLA | 1 |
| Saddle strap plate, shank (recommended) | `strap_plate_shank` | PLA | 1 |

## Sizes (as built)

| Part | Bounding box (mm) |
| --- | --- |
| Pod body with strap bars | 74 x 58 x 15.8 |
| Pod body without strap bars | 62 x 58 x 15.8 |
| Lid with snap tabs | 62 x 58 x 8.3 (4.8 mm plate) |
| Assembled pod | 62 x 58 x 20.6 (74 long with bars) |
| Battery door | 54.5 x 12 x 6.1 |

History: 88 mm long with the onboard charger (rev 1), 80 mm with the LOLIN S3 (rev 2).

## Print a fit test first
1. One body and one lid: the lid should click on, hold, and come off with fingernail
   pressure on the bumps. Too tight: lower `SNAP_BUMP` (0.8) by 0.1–0.2. Too loose: raise it.
2. One battery door: press in with a click, pull out with the notch. Adjust
   `BAT_DOOR_INTERFERENCE` (0.2) the same way.
3. Slide a real cell in and out with the lid on. Seat the board in its cradle and check
   the USB-C port lines up with the -X wall opening.

## Print-ready files (Bambu X1E, PLA, textured PEI plate)

**Only print from `tech/cad/out/print/`.** The files directly in `tech/cad/out/` are in
*assembly* orientation (lid tabs pointing down, plate arched) and print in mid-air.

One file per print job, numbered in the order to print them. Every part lies flat on its
largest flat face at its lowest height; nothing stands up.

| # | File | Height | Bed contact | Supports |
| --- | --- | --- | --- | --- |
| 1 | `01_thigh_pod_body.3mf` | 15.8 mm | bottom face | none |
| 2 | `02_thigh_pod_lid.3mf` | 8.3 mm | outer face, tabs up | none |
| 3 | `03_battery_doors_x2.3mf` | 6.1 mm | top face, upside down | none |
| 4 | `04_shank_pod_body.3mf` | 15.8 mm | bottom face | none |
| 5 | `05_shank_pod_lid.3mf` | 8.3 mm | outer face, tabs up | none |
| 6 | `06_strap_plate_thigh.3mf` | 15.8 mm | flat saddle top | **built in** |
| 7 | `07_strap_plate_shank.3mf` | 19.3 mm | flat saddle top | **built in** |

Jobs 1 and 2 are the fit test: check the lid clicks on before printing the rest.

**Built-in supports (jobs 6 and 7).** The strap plate's curved wings overhang when it lies
saddle-down, so each file carries break-away fins under both wings: 0.8 mm walls every
2 mm along X, tied by a 0.6 mm base sheet, each stopping 0.2 mm (one layer) below the
wing. Leave slicer supports **off**; the fins are already in the file. After printing,
flex the plate and peel each side's fins off in one piece. Lightly sand the wing undersides.

The bodies and lids only have short flat bridges (6–16 mm: snap pockets, USB, SD,
switch openings), which PLA on the X1E bridges cleanly.

### Bambu Studio settings
1. Printer **Bambu Lab X1E 0.4 nozzle**, plate **Textured PEI Plate**, filament
   **Bambu PLA Basic** (or Generic PLA). Process **0.20 mm Standard @BBL X1E**.
2. **Supports: off** for every job (the strap plates carry their own). If Bambu Studio
   warns about floating regions, check you loaded a file from `out/print/`, not `out/`.
3. **Brim:** none needed. Jobs 6 and 7: a 3 mm outer brim helps if the support base
   lifts at its corners.
4. Walls 3, top/bottom shells 5/4. Infill 25 % gyroid for bodies, 30 % for lids, 100 % for
   doors and strap plates.
5. Bed: textured PEI at 55–65 °C (Bambu default for PLA). Wipe the plate with dish soap
   and water first; fingerprints are the usual cause of parts lifting. Do not use glue on
   textured PEI with PLA. Leave the X1E chamber heater off and the door/lid **open or
   cracked** for PLA so it does not heat-creep.
6. Let the plate cool before taking parts off; PLA releases from textured PEI by itself.

### PLA caveats
- **Snap tabs:** PLA is much less flexible than PETG. With `SNAP_BUMP` 0.8 the 1.2 mm
  tab bends about 0.6 mm, which is well past what PLA takes before cracking. Print one
  lid and body first. If a tab cracks or the lid will not click on, lower `SNAP_BUMP`
  to 0.4–0.5 in `common.py` and rebuild. PETG is still the better material for the lids.
- **Strap plates in PLA are rigid**, not soft like TPU. Always wear the foam/neoprene
  pad between the plate and the skin, and check the saddle radius on the leg first.
- PLA softens around 55–60 °C: do not leave the pods in a hot car.

## Wall checks (build_all.py)
Outer wall 2.0, board cradle rim 1.6, lid skin over IMU 2.3, magnet floor 1.6, plate 3.0,
plate magnet skin 1.9: all at or above the 1.6 mm minimum. Snap tabs 1.2 mm on purpose.
The wall behind the door notch is 1.2 mm locally (16 x 1.8 mm).

## Assembly
- Board: foam tape on the cradle pedestal, board pressed in with USB-C to the -X wall.
- Cell lead: about 60 mm of slack along the +Y wall, clear of the door keeper.
- Light pipe: 1 mm clear rod in the -X wall bore, cut flush.
- Magnets (pod to saddle plate): check poles attract, then glue.

## Still to verify on the real parts
C3-Zero size, thickness, USB-C end and RGB LED position (light pipe); LiPo thickness and
lead length; GY-521, microSD module, SS12D00 switch and 6 x 6 button sizes; band thickness
against the 3 mm gap behind each strap bar (`STRAP_GAP`).

## Comfort checklist (on the wearer)
- Check the thigh and shank radii (`R_THIGH` 80, `R_SHANK` 65 mm) with a tape measure:
  circumference / 6.28. A wrong radius makes the saddle press on its edges.
- Band snug, not tight: two fingers under it. Elastic hook-and-loop, 38 mm.
- Wear the pad against the skin, not the TPU. Remove the pods between sessions; check the
  skin for marks after the first long wear.
- Keep pods clear of the kneecap and any incision.

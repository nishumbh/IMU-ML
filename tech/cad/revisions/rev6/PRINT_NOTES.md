# Print notes: knee pods, internal decks, battery doors and strap plates (rev 6)

Generated from `common.py` by `build_all.py`. Change dimensions in `common.py`, not here,
then run `.venv/bin/python tech/cad/build_all.py`. Exports are in `out/` (STEP, STL, 3MF).

## Revisions

Every finished iteration is frozen in `revisions/<rev>/`, with its own sources, these
notes and all its exports (`out/` and `out/print/`). To print an older one, take the
files from `revisions/<rev>/out/print/`. See `revisions/README.md`.

| Rev | What changed |
| --- | --- |
| rev3.1 | C3-Zero in a floor cradle, IMU in a lid pocket, battery on 4 pillars, 62 x 58 x 20.6 |
| rev4 | Wiring bay for pinned modules, internal deck on centre posts, switch and button holders, USB-C raised 6 mm, 66 x 60 x 27.7 |
| rev5 | SD bay resized for the DFRobot V1.0 module (28 x 20), card opening on the +X wall, switch holder removed, 3 deck posts moved (print new decks; rev 4 decks do not fit), light hole moved clear of USB-C. Same outside size |
| rev6 | Battery space for the PKCELL LP552035 (20 x 36 x 5.5), parking spot for its plug beside it, door keeper split around the lead, pod 1.5 mm taller (29.2) |

## Design (rev 6)

- **Wiring bay.** Every module has its header pins soldered on, pointing **down**. The
  C3-Zero, the GY-521 IMU and (thigh) the microSD module each sit on a central
  pedestal, 9.5 mm off the floor: 8.5 mm of header (2.5 mm plastic + 6 mm pin) plus
  1 mm for the wire joints at the pin tips. The pins and wires hang down beside the
  pedestal into the bay, where the wires run between modules. L-shaped corner guides
  just outside each board locate it; foam tape or a dot of hot glue on the pedestal
  holds it.
- **Internal deck** (new part, one per pod). Drops onto 7 support posts, three of them
  in the middle of the pod, and is keyed by a peg on each post. Its underside sits
  0.4 mm over the tallest part of every module, so no module can lift off its pedestal.
  The battery slides on its top between two rails and against a stop rib. Two wire
  slots next to the door let the battery lead down into the bay.
- **Holders.** The slide switch has no holder: glue it behind its lever slot on the
  -Y wall.  The button (thigh) sits on
  a shelf against the +Y wall with a back bar between its legs that takes the press.
- **USB-C** opening raised with the board: z 12.75-18.25 (was 6.8-11.8).
- **IMU moved** from the lid pocket to the bay (its pins would have hung into the
  battery). The lid is now a plain 3 mm plate; the arrow is still over the IMU.
- **Battery (rev 6):** PKCELL LP552035, lying on the deck with its wire end towards
  the door. Its plug parks flat on the deck beside the cell, not on top of it, and
  comes out through the same door opening. The door presses the cell's end at both
  corners and leaves a gap for the wires.
- **Swappable battery** and **snap lid** as before: pull the battery door, slide the
  cell out along +Y, swap, slide back, press the door in. The lid stays on.
- **Strap bars**, comfort chamfers and the saddle plates are unchanged.

## Assembly order (rev 6)

1. Solder the header pins (long side down) and the wires to the pin tips; bend the
   wires sideways under each board.
2. Glue the switch in place (lever out through the -Y slot; keep glue off the lever) and, on the thigh
   pod, the button into its seat (plunger in the +Y bore).
3. Tape each module onto its pedestal: C3-Zero with USB-C into the -X opening,
   IMU (+X axis along the lid arrow), microSD with its card slot at the +X opening.
   Route the wires in the bay; leave the battery lead coming up through a deck slot.
4. Drop the internal deck onto its pegs (rails up, stop rib towards -Y).
5. Snap the lid on. Slide the cell in through the +Y slot, wire end last. Plug its JST
   in and lay the plug flat on the deck beside the cell (+X side). Press the door in.

## Size margins

Parts that have not been measured get room on top of the 0.2 mm fit clearance
(`MARGIN` 0.5 mm per side, `MARGIN_Z` 0.4 mm on heights):

| Part | Nominal | Modelled envelope |
| --- | --- | --- |
| ESP32-C3-Zero | 23.5 x 18 | 24.5 x 19 |
| Header pins under a board | 2.5 plastic + 6 pin | 8.5 + 1 wire joint |
| PKCELL LP552035 LiPo | 20 x 36 x 5.5 | 21 x 36.5 x 5.9 |
| Battery plug (JST-PH, mated, lying flat) | about 6 x 12 x 4.5 | 6.5 x 12 x 5 |
| GY-521 MPU6050 | 21 x 16 | 22 x 17 |
| DFRobot microSD V1.0 | 28 x 20 | 29 x 21 |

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
| Internal deck | `internal_deck` | PLA | 2 |
| Saddle strap plate, thigh (recommended) | `strap_plate_thigh` | PLA | 1 |
| Saddle strap plate, shank (recommended) | `strap_plate_shank` | PLA | 1 |

## Sizes (as built, rev 6)

| Part | Bounding box (mm) |
| --- | --- |
| Pod body with strap bars | 78 x 60 x 26.2 |
| Pod body without strap bars | 66 x 60 x 26.2 |
| Lid with snap tabs | 66 x 60 x 6.5 (3.0 mm plate) |
| Assembled pod | 66 x 60 x 29.2 (78 long with bars) |
| Internal deck | 60 x 54 x 3.6 (2.0 mm plate) |
| Battery door | 54.5 x 12.75 x 7.6 |

History: 88 mm long with the onboard charger (rev 1), 80 mm with the LOLIN S3 (rev 2),
62 x 58 x 20.6 with no wiring room (rev 3.1).

## Print a fit test first
1. One body and one lid: the lid should click on, hold, and come off with fingernail
   pressure on the bumps. Too tight: lower `SNAP_BUMP` (0.8) by 0.1–0.2. Too loose: raise it.
2. One battery door: press in with a click, pull out with the notch. Adjust
   `BAT_DOOR_INTERFERENCE` (0.2) the same way.
3. Seat the wired board on its pedestal, drop the deck on and check the USB-C port
   lines up with the -X wall opening and a cable plugs in. Check the deck sits flat on
   all 7 pegs (if a module holds it up, its parts are taller than 3.4 mm: raise
   `MOD_KEEP_TOP`). Slide a real cell in and out with the lid on.

## Print-ready files (Bambu X1E, PLA, textured PEI plate)

**Only print from `tech/cad/out/print/`.** The files directly in `tech/cad/out/` are in
*assembly* orientation (lid tabs pointing down, plate arched) and print in mid-air.

One file per print job, numbered in the order to print them. Every part lies flat on its
largest flat face at its lowest height; nothing stands up.

| # | File | Height | Bed contact | Supports |
| --- | --- | --- | --- | --- |
| 1 | `01_thigh_pod_body.3mf` | 26.2 mm | bottom face | none |
| 2 | `02_thigh_pod_lid.3mf` | 6.5 mm | outer face, tabs up | none |
| 3 | `03_internal_decks_x2.3mf` | 3.6 mm | bottom face, rails up | none |
| 4 | `04_battery_doors_x2.3mf` | 7.6 mm | top face, upside down | none |
| 5 | `05_shank_pod_body.3mf` | 26.2 mm | bottom face | none |
| 6 | `06_shank_pod_lid.3mf` | 6.5 mm | outer face, tabs up | none |
| 7 | `07_strap_plate_thigh.3mf` | 15.8 mm | flat saddle top | **built in** |
| 8 | `08_strap_plate_shank.3mf` | 19.3 mm | flat saddle top | **built in** |

Jobs 1 and 2 are the fit test: check the lid clicks on before printing the rest.

**Built-in supports (jobs 7 and 8).** The strap plate's curved wings overhang when it lies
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
3. **Brim:** none needed. Jobs 7 and 8: a 3 mm outer brim helps if the support base
   lifts at its corners.
4. Walls 3, top/bottom shells 5/4. Infill 25 % gyroid for bodies, 30 % for lids, 100 % for
   doors, internal decks and strap plates.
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
Outer wall 2.0, lid skin under the arrow 2.4, internal deck 2.0, button holder walls 1.6,
magnet floor 1.6, plate 3.0, plate magnet skin 1.9: all at or above the 1.6 mm minimum.
Snap tabs 1.2 mm (flex parts), corner guides and battery rails 1.2 mm (locating only).
The wall behind the door notch is 1.2 mm locally (16 x 1.8 mm).

## Assembly checks (assembly.py)
Every module, its top parts, its pin rows (with the wire joints), the switch, button
and battery are modelled as envelopes and checked against the body, deck, door and lid,
and the battery's removal path is checked clear. A check run against a post planted
under the board, and against modules 0.5 mm taller than the deck gap, flags both.
`out/assembly_thigh.step` and `out/assembly_shank.step` show the fit (lid off).

## Still to verify on the real parts
C3-Zero size, thickness, USB-C end and RGB LED position (light pipe); header pin
length under each board (`HEADER_BELOW` 8.5; Dupont plugs need about 17) and which edge
carries the GY-521 and microSD pins; part height above each board (`MOD_KEEP_TOP` 3.4); LiPo thickness and
lead length; GY-521, microSD module, SS12D00 switch and 6 x 6 button sizes; band thickness
against the 3 mm gap behind each strap bar (`STRAP_GAP`).

## Comfort checklist (on the wearer)
- Check the thigh and shank radii (`R_THIGH` 80, `R_SHANK` 65 mm) with a tape measure:
  circumference / 6.28. A wrong radius makes the saddle press on its edges.
- Band snug, not tight: two fingers under it. Elastic hook-and-loop, 38 mm.
- Wear the pad against the skin, not the TPU. Remove the pods between sessions; check the
  skin for marks after the first long wear.
- Keep pods clear of the kneecap and any incision.

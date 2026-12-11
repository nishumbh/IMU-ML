# CAD revisions

Each folder is one frozen iteration of the knee pod CAD: the Python sources, its
`PRINT_NOTES.md`, and every export (`out/*.step|stl|3mf`, print jobs in `out/print/`).
The live, editable design is the parent folder (`tech/cad/`); its `out/` is always the
latest build.

| Rev | Pod (L x W x H, mm) | Summary |
| --- | --- | --- |
| [rev3.1](rev3.1/) | 62 x 58 x 20.6 | C3-Zero in a floor cradle, IMU in a lid pocket, battery on 4 pillars |
| [rev4](rev4/) | 66 x 60 x 27.7 | Wiring bay for pinned modules, internal deck on centre posts, switch and button holders, USB-C raised 6 mm |
| [rev5](rev5/) | 66 x 60 x 27.7 | SD bay for the DFRobot V1.0 module, card opening on the +X wall, switch holder removed |
| [rev6](rev6/) | 66 x 60 x 29.2 | Battery space for the PKCELL LP552035 with a plug parking spot, door keeper split around the lead |
| [rev7](rev7/) | 42 x 55.9 x 24.6 | Small stack: ESP over IMU on posts with a 9.5 mm wire gap, battery and switch on the floor, no deck, no door, no SD, no button, no light pipe; one body and lid for both pods |
| [rev8](rev8/) | 42 x 48.9 x 24.6 | No inner supports: ESP on an L ledge in the -X/-Y corner, IMU on the floor; switch moved to the top of the +X wall (notch open at the rim, lid closes it); battery right beside the stack; -Y snap tabs moved to +Y |
| [rev8.1](rev8.1/) | 42 x 48.9 x 24.6 | Rev 8 with the USB-C opening in the -X wall moved 3 mm toward the wall centre (+Y) |

## Print an older revision
Use the files in `revisions/<rev>/out/print/` and that folder's `PRINT_NOTES.md`.

## Start a new iteration
1. Set `REVISION` in `tech/cad/common.py` to the new name (e.g. `rev5`).
2. Edit, then build: `.venv/bin/python tech/cad/build_all.py`
3. Freeze it: `.venv/bin/python tech/cad/freeze_revision.py` (never overwrites a frozen rev).
4. Add a row to the table above.

## Rebuild a frozen revision
`cd tech/cad/revisions/<rev> && ../../../../.venv/bin/python build_all.py`
writes into that revision's own `out/`.

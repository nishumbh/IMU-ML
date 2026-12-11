"""Snap-in battery door for the +Y wall slot (both pods).

The door is a plug that fills the battery slot, with:
  * a flange outside the wall that stops it at the right depth,
  * two snap bumps on the plug's X ends that overlap the slot edges by
    BAT_DOOR_INTERFERENCE, so the door clicks in and holds,
  * a keeper block on the inside that pushes the cell against the stop rib (two pads,
    with a gap between them for the cell's lead).
A fingernail notch in the body wall under the flange lets you pull the door out.

To change the battery: pull the door out, slide the cell out along +Y, unplug its
JST lead, plug in a charged cell, slide it back, press the door in. The lid stays on.

Coordinates: pod-local frame (same as thigh_pod_body.py), door in its installed place.
Print: upside down, on the common top face of plug, flange and keeper (7.6 mm tall).
"""
import build123d as bd
import common as C


def _box(size, center):
    return bd.Box(size[0], size[1], size[2]).moved(bd.Pos(*center))


def build_door() -> bd.Part:
    z0, z1 = C.BAT_SLOT_Z
    clear = C.BAT_DOOR_CLEAR
    plug_w = C.BAT_SLOT_W - 2 * clear
    plug_h = (z1 - z0) - 2 * clear
    plug_zc = (z0 + z1) / 2
    z_top = z1 - clear             # plug top; flange and keeper tops match it so the
                                   # door prints flat on this face (7.6 mm tall)
    wall_in = C.INT_Y / 2          # inner face of the +Y wall
    wall_out = C.OUT_Y / 2         # outer face of the +Y wall
    x0 = C.BAT_SLOT_X

    # Plug through the wall thickness.
    door = _box((plug_w, C.WALL, plug_h), (x0, (wall_in + wall_out) / 2, plug_zc))

    # Flange outside the wall, top level with the plug top (just under the lid).
    m = C.BAT_DOOR_FLANGE_MARGIN
    fl_w = C.BAT_SLOT_W + 2 * m
    fl_z0 = z0 - m
    fl_h = z_top - fl_z0
    door = door + _box((fl_w, C.BAT_DOOR_FLANGE_T, fl_h),
                       (x0, wall_out + C.BAT_DOOR_FLANGE_T / 2, fl_z0 + fl_h / 2))

    # No pull lip on the outer face: it would lift the flange off the print bed.
    # A fingernail notch in the body wall under the flange is used instead
    # (thigh_pod_body.py, BAT_NOTCH_*).

    # Snap bumps on the plug ends, inside the wall thickness.
    bump = clear + C.BAT_DOOR_INTERFERENCE
    for s in (1, -1):
        bx = x0 + s * (plug_w / 2 + bump / 2)
        door = door + _box((bump, C.WALL - 0.8, 1.2),
                           (bx, (wall_in + wall_out) / 2, plug_zc))

    # Keeper block: reaches from the wall to the cell's +Y edge and holds it on the stops.
    cell_edge = C.LIPO_CENTER[1] + C.LIPO_W / 2 + C.FIT
    keep_len = wall_in - cell_edge
    keep_z0 = z0 + clear + 0.2
    # Two pads with a gap in the middle, so the keeper presses the cell's end at its
    # corners and not on the lead leaving its protection board.
    pad_w = (C.BAT_KEEPER_W - C.BAT_KEEPER_GAP) / 2
    for side in (1, -1):
        door = door + _box((pad_w, keep_len, z_top - keep_z0),
                           (x0 + side * (C.BAT_KEEPER_GAP + pad_w) / 2,
                            cell_edge + keep_len / 2, (keep_z0 + z_top) / 2))

    door.label = "battery_door"
    door.color = "#d9822b"
    return door


if __name__ == "__main__":
    print(build_door().bounding_box().size)

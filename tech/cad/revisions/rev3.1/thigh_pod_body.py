"""Pod body (tray) for the thigh pod. Also builds the shank body with thigh=False.

Pod-local frame: origin at the bottom face centre, Z up. The magnet face is z = 0.
Features (rev 2, swappable battery):
  * ESP32-C3-Zero in a snap-in cradle against the -X wall (no screws), with a
    USB-C opening in the -X wall for programming.
  * LiPo on four pillars, removed through a slot in the +Y wall (battery door
    part: battery_door.py). Two stop posts on the -Y side locate the cell.
  * Snap pockets through the walls for the lid tabs (no lid screws).
  * Strap bars on both X ends for a 38 mm band.
  * Switch lever slot (-Y wall), microSD slot (-Y wall, thigh only), button bore
    (+Y wall below the battery slot, thigh only), LED light-pipe bore (-X wall),
    three magnet pockets on the bottom face.

Print: PETG, bottom face on the bed. See tech/cad/PRINT_NOTES.md.
"""
import build123d as bd
import common as C


def _box(size, center):
    return bd.Box(size[0], size[1], size[2]).moved(bd.Pos(*center))


def _post(r, z0, z1, xy):
    """Vertical cylinder from z0 to z1 at xy. z0 sits inside the floor so it fuses."""
    return _cyl(r, z1 - z0, (xy[0], xy[1], (z0 + z1) / 2))


def _cyl(r, h, center, axis="z"):
    shape = bd.Cylinder(r, h)
    if axis == "x":
        shape = shape.rotate(bd.Axis.Y, 90)
    elif axis == "y":
        shape = shape.rotate(bd.Axis.X, 90)
    return shape.moved(bd.Pos(*center))


def _span(z):
    """(height, centre) of a z interval."""
    return z[1] - z[0], (z[0] + z[1]) / 2


def snap_pockets() -> list[bd.Part]:
    """Rectangular pockets cut through the wall, one per lid tab."""
    h, zc = _span(C.SNAP_POCKET_Z)
    cut = []
    for x, y, n in C.SNAP_TABS:
        if n in ("+x", "-x"):
            s = 1 if n == "+x" else -1
            cut.append(_box((C.WALL + 1.0, C.SNAP_POCKET_W, h),
                            (s * (C.INT_X / 2 + C.WALL / 2), y, zc)))
        else:
            s = 1 if n == "+y" else -1
            cut.append(_box((C.SNAP_POCKET_W, C.WALL + 1.0, h),
                            (x, s * (C.INT_Y / 2 + C.WALL / 2), zc)))
    return cut


def strap_bars() -> bd.Part:
    """Bar plus two posts on each X end, all from z = 0 (flat on the bed)."""
    t = C.STRAP_BAR_T
    bar_len = C.STRAP_INNER + 2 * C.STRAP_POST_W
    post_y = C.STRAP_INNER / 2 + C.STRAP_POST_W / 2
    parts = None
    for s in (1, -1):
        bar_x = s * (C.OUT_X / 2 + C.STRAP_GAP + t / 2)
        bar = _box((t, bar_len, t), (bar_x, 0, t / 2))
        bar = bd.chamfer(bar.edges().filter_by(bd.Axis.Y), length=C.BAR_CHAMFER)
        post_len = C.STRAP_GAP + 0.5   # 0.5 mm into the wall so it fuses
        post_x = s * (C.OUT_X / 2 + C.STRAP_GAP / 2 - 0.25)
        for py in (post_y, -post_y):
            bar = bar + _box((post_len, C.STRAP_POST_W, t), (post_x, py, t / 2))
        parts = bar if parts is None else parts + bar
    return parts


def board_cradle() -> bd.Part:
    """Pedestal plus locating rim for the board. The -X edge faces the wall."""
    bx, by = C.BOARD_CENTER
    L, W = C.S3_L, C.S3_W
    z_floor = C.FLOOR - 0.5
    z_board = C.BOARD_BOTTOM_Z
    z_rim_top = z_board + C.S3_T + C.BOARD_CRADLE_LIP + 0.2
    inset = C.BOARD_PEDESTAL_INSET
    ped_h = z_board - z_floor
    cradle = _box((L - 2 * inset, W - 2 * inset, ped_h), (bx, by, z_floor + ped_h / 2))
    r = C.BOARD_CRADLE_RIM
    rim_h = z_rim_top - z_floor
    rzc = z_floor + rim_h / 2
    # +Y and -Y rails along the long edges.
    # Rails run on past the board's +X end by the rim thickness so they overlap the
    # end stops: pieces that only touch along a line leave a non-manifold mesh edge.
    for s in (1, -1):
        cradle = cradle + _box((L + r, r, rim_h), (bx + r / 2, by + s * (W / 2 + r / 2), rzc))
    # +X end stop, leaving the middle open for wires from the board's +X pads.
    stop_w = (W - 8.0) / 2 + r        # reaches across the rail thickness too
    for s in (1, -1):
        cradle = cradle + _box((r, stop_w, rim_h),
                               (bx + L / 2 + r / 2, by + s * (W / 2 + r - stop_w / 2), rzc))
    # No clip lips by default: the board edges carry the soldered pads (common.py).
    lip = C.BOARD_CRADLE_LIP
    if lip > 0 and C.BOARD_CRADLE_LIP_L > 0:
        lip_z = z_board + C.S3_T + 0.2 + lip / 2
        for s in (1, -1):
            for xo in (-L / 4, L / 4):
                cradle = cradle + _box((C.BOARD_CRADLE_LIP_L, lip, lip),
                                       (bx + xo, by + s * (W / 2 - lip / 2), lip_z))
    return cradle


def build_body(thigh: bool = True) -> bd.Part:
    h_cav = C.CAV_Z_TOP
    outer = _box((C.OUT_X, C.OUT_Y, h_cav), (0, 0, h_cav / 2))
    # Comfort: rounded vertical corners, chamfered skin-side bottom edge.
    outer = bd.fillet(outer.edges().filter_by(bd.Axis.Z), radius=C.CORNER_R)
    outer = bd.chamfer(outer.edges().group_by(bd.Axis.Z)[0], length=C.BOTTOM_CHAMFER)
    cav_h = h_cav - C.FLOOR + 1.0
    cavity = _box((C.INT_X, C.INT_Y, cav_h), (0, 0, C.FLOOR + cav_h / 2))
    cavity = bd.fillet(cavity.edges().filter_by(bd.Axis.Z), radius=C.CAVITY_R)
    body = outer - cavity

    # Board cradle (ESP32-C3-Zero has no mounting holes): pedestal under the board,
    # locating rim round its +X, +Y and -Y edges. Held with foam tape, no screws.
    body = body + board_cradle()

    # LiPo support pillars, top at LIPO_Z. The cell slides on their tops.
    for x, y in C.LIPO_PILLARS:
        body = body + _post(C.PILLAR_D / 2, C.FLOOR - 0.5, C.LIPO_Z, (x, y))

    # Cell stop posts on the -Y side: the cell slides in until it touches them.
    stop_y = C.LIPO_CENTER[1] - C.LIPO_W / 2 - C.FIT - C.BAT_STOP_D / 2
    for x in C.BAT_STOP_XS:
        body = body + _post(C.BAT_STOP_D / 2, C.FLOOR - 0.5, C.BAT_STOP_TOP, (x, stop_y))

    # Strap bars on both X ends.
    body = body + strap_bars()

    # Magnet pockets on the bottom face (open at z = 0).
    for x, y in C.MAG_POS:
        body = body - _cyl(C.POD_MAG_D / 2, C.POD_MAG_POCKET + 1.0,
                           (x, y, (C.POD_MAG_POCKET - 1.0) / 2))

    # Battery slot through the +Y wall, from LIPO_Z - 0.2 up to the lid underside.
    sh, szc = _span(C.BAT_SLOT_Z)
    body = body - _box((C.BAT_SLOT_W, C.WALL + 1.0, sh + 0.01),
                       (C.BAT_SLOT_X, C.INT_Y / 2 + C.WALL / 2, szc + 0.005))

    # Fingernail notch under the battery door flange, on the +Y outer face.
    fl_bottom = C.BAT_SLOT_Z[0] - C.BAT_DOOR_FLANGE_MARGIN
    body = body - _box((C.BAT_NOTCH_W, C.BAT_NOTCH_DEPTH * 2, C.BAT_NOTCH_H),
                       (C.BAT_SLOT_X, C.OUT_Y / 2, fl_bottom - C.BAT_NOTCH_H / 2 + 0.01))

    # Snap pockets for the lid tabs.
    for cut in snap_pockets():
        body = body - cut

    # USB-C opening on the -X wall (programming only).
    uh, uzc = _span(C.USB_OPEN_Z)
    body = body - _box((C.WALL + 1.0, C.USB_OPEN_W, uh),
                       (-C.OUT_X / 2 + C.WALL / 2, C.USB_OPEN_Y, uzc))
    # Switch lever slot on the -Y wall.
    lw, lh = C.SW_LEVER_SLOT
    body = body - _box((lw, C.WALL + 1.0, lh),
                       (C.SW_CENTER[0], -C.OUT_Y / 2 + C.WALL / 2, C.FLOOR + C.SW_H / 2))
    # LED light-pipe bore through the -X wall.
    body = body - _cyl(C.LED_PIPE_D / 2, C.WALL + 2.0,
                       (-C.OUT_X / 2 + C.WALL / 2, C.LED_PIPE_Y, C.LED_PIPE_Z), "x")

    if thigh:
        # microSD card slot on the -Y wall (card edge faces out).
        body = body - _box((16.0, C.WALL + 1.0, 4.5),
                           (C.SD_CENTER[0], -C.OUT_Y / 2 + C.WALL / 2, C.FLOOR + 2.25))
        # Button bore on the +Y wall, below the battery slot.
        body = body - _cyl(C.BTN_HOLE_D / 2, C.WALL + 2.0,
                           (C.BTN_CENTER[0], C.OUT_Y / 2 - C.WALL / 2,
                            C.FLOOR + C.BTN_H / 2 + 0.25), "y")

    body.label = "thigh_pod_body" if thigh else "shank_pod_body"
    body.color = "#2f6f8f"
    return body


if __name__ == "__main__":
    b = build_body(True)
    print(b.bounding_box().size)

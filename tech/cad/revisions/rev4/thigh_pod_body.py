"""Pod body (tray) for the thigh pod. Also builds the shank body with thigh=False.

Pod-local frame: origin at the bottom face centre, Z up. The magnet face is z = 0.
Features (rev 4, wiring bay):
  * Wiring bay: each pinned module (ESP32-C3-Zero, GY-521, microSD on the thigh)
    sits on a central pedestal over the bay, with its header pins hanging down
    beside the pedestal, located by L-shaped corner guides outside its outline.
  * Support posts with locating pegs carry the internal deck (internal_deck.py),
    which caps the modules and carries the battery.
  * Switch holder (-Y wall) and button holder (+Y wall, thigh only).
  * USB-C opening in the -X wall, raised with the board; LED light-pipe bore.
  * Battery slot in the +Y wall (battery_door.py), snap pockets for the lid tabs,
    strap bars on both X ends, three magnet pockets on the bottom face.

Print: PLA or PETG, bottom face on the bed. See tech/cad/PRINT_NOTES.md.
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


def modules(thigh: bool = True):
    """Every pinned module in the bay: (name, (cx, cy), L, W, pcb_t, pin edges,
    sides without corner guides because a wall is right there)."""
    mods = [
        ("C3-Zero board", C.BOARD_CENTER, C.S3_L, C.S3_W, C.S3_T, C.BOARD_PIN_EDGES, ("-x",)),
        ("MPU6050", C.IMU_CENTER, C.MPU_L, C.MPU_W, C.MPU_H, C.IMU_PIN_EDGES, ()),
    ]
    if thigh:
        mods.append(("microSD", C.SD_CENTER, C.SD_L, C.SD_W, C.SD_H, C.SD_PIN_EDGES, ("-y",)))
    return mods


def module_mount(center, L, W, pcb_t, no_guide=()) -> bd.Part:
    """Central pedestal (inset clear of the pin rows) plus L-shaped corner guides
    just outside the board outline. Pins and wires hang down between them."""
    cx, cy = center
    z_floor = C.FLOOR - 0.5
    ped_h = C.MOD_BOTTOM_Z - z_floor
    m = _box((L - 2 * C.PED_INSET, W - 2 * C.PED_INSET, ped_h),
             (cx, cy, z_floor + ped_h / 2))
    g, leg = C.GUIDE_T, C.GUIDE_LEG
    top = C.MOD_BOTTOM_Z + pcb_t + C.GUIDE_ABOVE
    gh = top - z_floor
    gzc = z_floor + gh / 2
    for sx in (1, -1):
        for sy in (1, -1):
            xs, ys = ("+x" if sx > 0 else "-x"), ("+y" if sy > 0 else "-y")
            if xs in no_guide or ys in no_guide:
                continue
            ox = cx + sx * (L / 2 + C.FIT + g / 2)      # guide wall facing the X edge
            oy = cy + sy * (W / 2 + C.FIT + g / 2)      # guide wall facing the Y edge
            m = m + _box((g, leg + g, gh), (ox, cy + sy * (W / 2 + C.FIT + g - (leg + g) / 2), gzc))
            m = m + _box((leg + g, g, gh), (cx + sx * (L / 2 + C.FIT + g - (leg + g) / 2), oy, gzc))
    return m


def switch_holder() -> bd.Part:
    """Pocket against the -Y wall: end walls take the sliding force, a back wall with
    a window for the legs keeps the switch pressed into its lever slot."""
    sx, sy = C.SW_CENTER
    t, f = C.HOLDER_T, C.FIT
    z0 = C.FLOOR - 0.5
    h = C.FLOOR + C.SW_H - z0
    zc = z0 + h / 2
    y_back = sy + C.SW_W / 2 + f                  # back face of the switch
    y_wall = -C.INT_Y / 2 - 0.5                   # into the wall so it fuses
    end_len = y_back + t - y_wall
    holder = None
    for s in (1, -1):
        e = _box((t, end_len, h), (sx + s * (C.SW_L / 2 + f + t / 2), y_wall + end_len / 2, zc))
        holder = e if holder is None else holder + e
    back = _box((C.SW_L + 2 * f + 2 * t, t, h), (sx, y_back + t / 2, zc))
    back = back - _box((C.SW_L - 4.0, t + 1.0, 3.5), (sx, y_back + t / 2, C.FLOOR + C.SW_H / 2))
    return holder + back


def button_holder() -> bd.Part:
    """Seat for the 6x6 button against the +Y wall, plunger out through the bore:
    a shelf under it, side walls, and a back bar between the legs that takes the press."""
    bx, by = C.BTN_CENTER
    t, f = C.HOLDER_T, C.FIT
    z0 = C.FLOOR - 0.5
    body_z0 = C.BTN_Z - C.BTN_W / 2 - f
    body_z1 = C.BTN_Z + C.BTN_W / 2 + f
    y_back = by - C.BTN_H / 2 - f
    y_wall = C.INT_Y / 2 + 0.5
    depth = y_wall - (y_back - t)
    yc = (y_wall + y_back - t) / 2
    shelf = _box((C.BTN_L + 2 * f + 2 * t, depth, body_z0 - z0), (bx, yc, (z0 + body_z0) / 2))
    h = body_z1 + t - z0
    for s in (1, -1):
        shelf = shelf + _box((t, depth, h), (bx + s * (C.BTN_L / 2 + f + t / 2), yc, z0 + h / 2))
    shelf = shelf + _box((2.5, t, h), (bx, y_back - t / 2, z0 + h / 2))
    return shelf


def deck_posts() -> bd.Part:
    """Support posts for the internal deck, each with a locating peg on top."""
    posts = None
    for x, y in C.DECK_POSTS:
        p = _post(C.DECK_POST_D / 2, C.FLOOR - 0.5, C.DECK_Z0, (x, y))
        p = p + _post(C.DECK_PEG_D / 2, C.DECK_Z0 - 0.2, C.DECK_Z0 + C.DECK_PEG_H, (x, y))
        posts = p if posts is None else posts + p
    return posts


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

    # Pinned modules on pedestals over the wiring bay, located by corner guides.
    for _, ctr, L, W, t, _, no_guide in modules(thigh):
        body = body + module_mount(ctr, L, W, t, no_guide)
    # Holders for the switch (both pods) and the button (thigh).
    body = body + switch_holder()
    if thigh:
        body = body + button_holder()
    # Support posts for the internal deck (the battery lies on the deck).
    body = body + deck_posts()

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
        sh2, szc2 = _span(C.SD_OPEN_Z)
        body = body - _box((C.SD_OPEN_W, C.WALL + 1.0, sh2),
                           (C.SD_CENTER[0], -C.OUT_Y / 2 + C.WALL / 2, szc2))
        # Button bore on the +Y wall, below the battery slot.
        body = body - _cyl(C.BTN_HOLE_D / 2, C.WALL + 2.0,
                           (C.BTN_CENTER[0], C.OUT_Y / 2 - C.WALL / 2, C.BTN_Z), "y")

    body.label = "thigh_pod_body" if thigh else "shank_pod_body"
    body.color = "#2f6f8f"
    return body


if __name__ == "__main__":
    b = build_body(True)
    print(b.bounding_box().size)

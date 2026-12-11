"""Pod body (tray). The same body builds both pods: build_body(False) gives the shank
label, the geometry is identical (shank_pod_body.py imports this).

Pod-local frame: origin at the bottom face centre, Z up. The magnet face is z = 0.
Features (rev 7, small stack):
  * IMU on a short pedestal on the floor, under the ESP. Its header pins point up
    through the stack gap (common.py: STACK_GAP).
  * ESP support: four 3 x 3 mm posts from the floor, under the ESP's ends and
    between its pin rows. The ESP rests on them (dot of hot glue or foam tape).
  * Battery: a plain floor bay beside the stack, held by the walls and the lid.
  * Switch: floor bed in front of the stack; lever slot in the -Y wall.
  * USB-C opening in the -X wall, centred on the ESP connector.
  * Snap pockets for the lid tabs, strap bars on both X ends, three magnet pockets
    on the bottom face.

Print: PLA or PETG, bottom face on the bed. No internal supports: every feature is
vertical, or a flat bridge of 3 to 11 mm. See tech/cad/PRINT_NOTES.md.
"""
import build123d as bd
import common as C


def _box(size, center):
    return bd.Box(size[0], size[1], size[2]).moved(bd.Pos(*center))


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
        top_long = [e for e in bar.edges().filter_by(bd.Axis.Y) if e.center().Z > t / 2]
        bar = bd.chamfer(top_long, length=C.BAR_CHAMFER)
        post_len = C.STRAP_GAP + 0.5   # 0.5 mm into the wall so it fuses
        post_x = s * (C.OUT_X / 2 + C.STRAP_GAP / 2 - 0.25)
        for py in (post_y, -post_y):
            bar = bar + _box((post_len, C.STRAP_POST_W, t), (post_x, py, t / 2))
        parts = bar if parts is None else parts + bar
    return parts


def imu_pedestal() -> bd.Part:
    """Floor pedestal under the IMU, inset clear of its pin row (the -X edge)."""
    cx, cy = C.IMU_CENTER
    z0 = C.FLOOR - 0.5
    w = C.MPU_W - 2 * C.PED_INSET
    l = C.MPU_L - 2 * C.PED_INSET
    return _box((w, l, C.IMU_Z0 - z0), (cx, cy, (z0 + C.IMU_Z0) / 2))


def esp_posts() -> bd.Part:
    """Four square posts from the floor to the ESP underside, under its ends."""
    z0 = C.FLOOR - 0.5
    h = C.ESP_Z0 - z0
    posts = None
    for x in C.POST_X:
        for y in C.POST_Y:
            p = _box((C.POST_W, C.POST_W, h), (x, y, z0 + h / 2))
            posts = p if posts is None else posts + p
    return posts


def build_body(thigh: bool = True) -> bd.Part:
    h_cav = C.CAV_Z_TOP
    outer = _box((C.OUT_X, C.OUT_Y, h_cav), (0, 0, h_cav / 2))
    # Comfort: rounded vertical corners, chamfered skin-side bottom edge.
    outer = bd.fillet(outer.edges().filter_by(bd.Axis.Z), radius=C.CORNER_R)
    outer = bd.chamfer(outer.edges().group_by(bd.Axis.Z)[0], length=C.BOTTOM_CHAMFER,
                       length2=C.BOTTOM_CHAMFER_V)
    cav_h = h_cav - C.FLOOR + 1.0
    cavity = _box((C.INT_X, C.INT_Y, cav_h), (0, 0, C.FLOOR + cav_h / 2))
    cavity = bd.fillet(cavity.edges().filter_by(bd.Axis.Z), radius=C.CAVITY_R)
    body = outer - cavity

    body = body + imu_pedestal()
    body = body + esp_posts()
    body = body + strap_bars()

    # Magnet pockets on the bottom face (open at z = 0).
    for x, y in C.MAG_POS:
        body = body - _cyl(C.POD_MAG_D / 2, C.POD_MAG_POCKET + 1.0,
                           (x, y, (C.POD_MAG_POCKET - 1.0) / 2))

    # Snap pockets for the lid tabs.
    for cut in snap_pockets():
        body = body - cut

    # USB-C opening on the -X wall, centred on the connector (programming only).
    uh, uzc = _span(C.USB_OPEN_Z)
    body = body - _box((C.WALL + 1.0, C.USB_OPEN_W, uh),
                       (-C.OUT_X / 2 + C.WALL / 2, C.USB_OPEN_Y, uzc))
    # Switch lever slot on the -Y wall, at the switch's middle (X) and height.
    lw, lh = C.SW_LEVER_SLOT
    body = body - _box((lw, C.WALL + 1.0, lh),
                       (C.SW_CENTER[0], -C.OUT_Y / 2 + C.WALL / 2, C.FLOOR + C.SW_H / 2))

    body.label = "thigh_pod_body" if thigh else "shank_pod_body"
    body.color = "#2f6f8f"
    return body


if __name__ == "__main__":
    b = build_body(True)
    print(b.bounding_box().size)

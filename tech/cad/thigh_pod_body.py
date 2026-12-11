"""Pod body (tray). The same body builds both pods: build_body(False) gives the shank
label, the geometry is identical (shank_pod_body.py imports this).

Pod-local frame: origin at the bottom face centre, Z up. The magnet face is z = 0.
Features (rev 8):
  * No inner supports. The ESP rests on an L-shaped ledge on the -X and -Y walls (its
    corner, USB-C at -X); the IMU lies on the floor under it. Glue or foam tape.
  * Battery: a plain floor bay right beside the stack, held by the walls and the lid.
  * Switch: at the top of the +X wall on a small ledge; lever notch open at the rim.
  * USB-C opening in the -X wall, centred on the ESP connector.
  * Snap pockets for the lid tabs, strap bars on both X ends, three magnet pockets
    on the bottom face.

Print: PLA or PETG, bottom face on the bed. No internal supports: the ledges have steep
chamfers under them; the rest is vertical, or a flat bridge of 3 to 11 mm. See tech/cad/PRINT_NOTES.md.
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
        post_len = C.STRAP_GAP + 1.5   # 1.5 mm into the wall: fuses past the corner fillet
        post_x = s * (C.OUT_X / 2 + C.STRAP_GAP / 2 - 0.75)
        for py in (post_y, -post_y):
            bar = bar + _box((post_len, C.STRAP_POST_W, t), (post_x, py, t / 2))
        parts = bar if parts is None else parts + bar
    return parts


def _ledge(length: float, axis: str, wall: str, x_or_y: float, z_top: float,
           width: float) -> bd.Part:
    """Shelf on an inner wall: flat top at z_top, `width` out from the wall, LEDGE_T
    thick, then a chamfer under it back to the wall (LEDGE_DROP x width tall, about
    34 deg from vertical) (prints without support).
    `axis` is the direction the shelf runs along ("x" or "y"); `wall` the wall it hangs
    on ("-x", "-y", "+y"); `x_or_y` its centre along `axis`. Overlaps the wall 0.5 mm."""
    t, w = C.LEDGE_T, width
    # Profile in (u, z): u = distance out from the wall face (negative = into the wall).
    d = C.LEDGE_DROP * w   # chamfer height: steeper than 45 deg from vertical
    pts = [(-0.5, z_top), (w, z_top), (w, z_top - t), (0.0, z_top - t - d), (-0.5, z_top - t - d)]
    with bd.BuildPart() as p:
        with bd.BuildSketch(bd.Plane.XZ):
            bd.Polygon(*pts, align=None)
        bd.extrude(amount=length / 2, both=True)
    shelf = p.part                      # profile u along +X, runs along Y
    s = 1 if wall[0] == "+" else -1
    if wall[1] == "y":
        # u (+X) must point -s*Y, into the cavity; it then runs along X
        shelf = shelf.rotate(bd.Axis.Z, 90 if s < 0 else -90)
        return shelf.moved(bd.Pos(x_or_y, s * C.INT_Y / 2, 0))
    shelf = shelf if s < 0 else shelf.rotate(bd.Axis.Z, 180)
    return shelf.moved(bd.Pos(s * C.INT_X / 2, x_or_y, 0))


def esp_ledge() -> bd.Part:
    """L-shaped ledge in the -X/-Y corner, top at the ESP underside: under the ESP's
    USB-C end (-X wall) and its -Y long edge (-Y wall)."""
    ex, ey = C.BOARD_CENTER
    y_lo = -C.INT_Y / 2
    y_hi = ey + C.S3_W / 2
    x_lo = -C.INT_X / 2
    x_hi = ex + C.S3_L / 2
    a = _ledge(y_hi - y_lo, "y", "-x", (y_lo + y_hi) / 2, C.ESP_Z0, C.LEDGE_W)
    b = _ledge(x_hi - x_lo, "x", "-y", (x_lo + x_hi) / 2, C.ESP_Z0, C.LEDGE_W)
    return a + b


def switch_ledge() -> bd.Part:
    """Shelf under the switch, on the +X wall at the top, as long as the switch."""
    return _ledge(C.SW_L + 0.4, "y", "+x", C.SW_CENTER[1], C.SW_Z0, C.SW_LEDGE_W)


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

    body = body + esp_ledge()
    body = body + switch_ledge()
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
    # Switch lever notch at the top of the +X wall, open at the rim (the lid closes it).
    lw, lh = C.SW_LEVER_SLOT
    body = body - _box((C.WALL + 1.0, lw, lh + 1.0),
                       (C.OUT_X / 2 - C.WALL / 2, C.SW_CENTER[1], C.CAV_Z_TOP - lh / 2 + 0.5))

    body.label = "thigh_pod_body" if thigh else "shank_pod_body"
    body.color = "#2f6f8f"
    return body


if __name__ == "__main__":
    b = build_body(True)
    print(b.bounding_box().size)

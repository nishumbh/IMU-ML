"""Snap-on lid for both pods (shank_pod_lid.py imports build_lid(False)).

Flat 3.0 mm plate with four cantilever snap tabs on the underside. Each tab has an
outward bump that clicks into a pocket cut through the body wall (thigh_pod_body.py).
No screws. To open: press each bump in through its pocket and lift the lid. The
battery is changed by lifting the lid off (rev 7 has no battery door).

Rev 7: a 3.0 mm window over the ESP32-C3-Zero RGB LED, so the status light shows. The
axis arrow is engraved 0.6 mm into the top, over the IMU.

Print: outer face on the bed. The tabs then grow straight up, and the window is a
vertical hole, so no supports are needed.
"""
import build123d as bd
import common as C


def _box(size, center):
    return bd.Box(size[0], size[1], size[2]).moved(bd.Pos(*center))


def _arrow() -> bd.Part:
    L, W = C.AXIS_ARROW_LEN, C.AXIS_ARROW_W
    shaft, head = 0.9, 2.0
    pts = [
        (-L / 2, -shaft / 2), (L / 2 - head, -shaft / 2), (L / 2 - head, -W / 2),
        (L / 2, 0.0), (L / 2 - head, W / 2), (L / 2 - head, shaft / 2), (-L / 2, shaft / 2),
    ]
    with bd.BuildPart() as p:
        with bd.BuildSketch():
            bd.Polygon(*pts)
        bd.extrude(amount=C.AXIS_ARROW_H + 0.5)
    return p.part


def snap_tabs() -> bd.Part:
    """Tabs hanging from the lid underside, each with an outward bump."""
    z_top = C.CAV_Z_TOP
    tab_zc = z_top - C.SNAP_L / 2 + 0.25          # 0.5 mm into the lid so it fuses
    tab_h = C.SNAP_L + 0.5
    bh = C.SNAP_BUMP_Z[1] - C.SNAP_BUMP_Z[0]
    bzc = (C.SNAP_BUMP_Z[0] + C.SNAP_BUMP_Z[1]) / 2
    tabs = None
    for x, y, n in C.SNAP_TABS:
        s = 1 if n[0] == "+" else -1
        if n[1] == "x":
            tab = _box((C.SNAP_T, C.SNAP_W, tab_h), (x, y, tab_zc))
            bump_x = x + s * (C.SNAP_T / 2 + C.SNAP_BUMP / 2)
            tab = tab + _box((C.SNAP_BUMP, C.SNAP_W, bh), (bump_x, y, bzc))
        else:
            tab = _box((C.SNAP_W, C.SNAP_T, tab_h), (x, y, tab_zc))
            bump_y = y + s * (C.SNAP_T / 2 + C.SNAP_BUMP / 2)
            tab = tab + _box((C.SNAP_W, C.SNAP_BUMP, bh), (x, bump_y, bzc))
        tabs = tab if tabs is None else tabs + tab
    return tabs


def build_lid(thigh: bool = True) -> bd.Part:
    z0 = C.CAV_Z_TOP
    lid = _box((C.OUT_X, C.OUT_Y, C.LID_T), (0, 0, z0 + C.LID_T / 2))
    # Comfort: corners match the body; top edge chamfered (prints cleanly face-down).
    lid = bd.fillet(lid.edges().filter_by(bd.Axis.Z), radius=C.CORNER_R)
    lid = bd.chamfer(lid.edges().group_by(bd.Axis.Z)[-1], length=C.LID_TOP_R,
                     length2=C.LID_TOP_V)
    lid = lid + snap_tabs()
    px, py = C.IMU_CENTER   # arrow over the IMU, along the pod X axis (VERIFY vs the IMU)
    arrow = _arrow().moved(bd.Pos(px, py, C.OUT_Z - C.AXIS_ARROW_H))
    lid = lid - arrow
    # RGB LED window: a vertical hole through the lid skin.
    wx, wy = C.LED_WIN
    lid = lid - bd.Cylinder(C.LED_WIN_D / 2, C.LID_T + 2.0).moved(
        bd.Pos(wx, wy, C.CAV_Z_TOP - 1.0 + (C.LID_T + 2.0) / 2))
    lid.label = "thigh_pod_lid" if thigh else "shank_pod_lid"
    lid.color = "#2f6f8f"
    return lid


if __name__ == "__main__":
    print(build_lid(True).bounding_box().size)

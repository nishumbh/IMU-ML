"""Snap-on lid for the thigh pod (and shank with thigh=False).

Flat 4.8 mm plate with four cantilever snap tabs on the underside. Each tab has an
outward bump that clicks into a pocket cut through the body wall (thigh_pod_body.py).
No screws. To open: press each bump in through its pocket and lift the lid.

IMU pocket on the underside (depth 2.5 mm, so the MPU6050 sits inside the lid and is
not in the cavity). The axis arrow is engraved 0.6 mm into the top (not embossed):
printed face-down, an embossed arrow would hold the whole outer face 0.6 mm off the
bed. The arrow points along the IMU +X axis.

Print: outer face on the bed. The tabs then grow straight up from the lid and need
no support.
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
    lid = bd.chamfer(lid.edges().group_by(bd.Axis.Z)[-1], length=C.LID_TOP_R)
    lid = lid + snap_tabs()
    px, py = C.IMU_POCKET_XY
    pw, pd = C.MPU_L + C.FIT, C.MPU_W + C.FIT
    lid = lid - _box((pw, pd, C.MPU_POCKET_DEPTH + 0.01),
                     (px, py, z0 - 0.01 + (C.MPU_POCKET_DEPTH + 0.01) / 2))
    # Engraved arrow: cut from the top face, depth AXIS_ARROW_H.
    arrow = _arrow().moved(bd.Pos(px, py, C.OUT_Z - C.AXIS_ARROW_H))
    lid = lid - arrow
    lid.label = "thigh_pod_lid" if thigh else "shank_pod_lid"
    lid.color = "#2f6f8f"
    return lid


if __name__ == "__main__":
    print(build_lid(True).bounding_box().size)

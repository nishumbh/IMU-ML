"""Magnetic strap plate (TPU 95A) for one limb.

Curved plate: a sector of a cylinder ring whose axis is the limb axis (Y), with a
saddle under the pod: the top is flat across the pod's footprint (the pod's magnet
face sits on it), the underside follows the limb. Curvature comes from the radius R
(inner surface, against the limb). Thigh and shank use different R (common.py).

Two through-slots at X = +/- PLATE_SLOT_X carry the 38 mm strap (strap runs through
the slot, around the limb, back through the other slot). Three magnet pockets (Ø6.2 x
1.1 mm) face the pod on the centre column.

Print: flat saddle top down, with the break-away fins from build_supports() under
the wings (both in the print frame). See PRINT_NOTES.md.
"""
import math

import build123d as bd
from build123d import Mode
import common as C


def build_plate(R: float = C.R_THIGH, name: str = "strap_plate_thigh") -> bd.Part:
    T = C.PLATE_T
    W = C.PLATE_W
    Ro = R + T                       # outer radius
    half_chord = C.PLATE_CHORD / 2
    alpha = math.asin(min(half_chord / Ro, 0.999))  # half angle of the sector
    big = 3.0 * Ro

    # Ring (annulus) in the XZ plane, extruded along Y. Ring centre at (0, 0, -Ro).
    with bd.BuildPart() as ring:
        with bd.BuildSketch(bd.Plane.XZ):
            with bd.Locations((0, -Ro)):
                bd.Circle(Ro)
                bd.Circle(R, mode=Mode.SUBTRACT)
        bd.extrude(amount=W / 2, both=True)

    # Sector wedge with its apex at the ring centre, opening towards +Z.
    pts = [
        (0.0, -Ro),
        (-big * math.sin(alpha), -Ro + big * math.cos(alpha)),
        (big * math.sin(alpha), -Ro + big * math.cos(alpha)),
    ]
    with bd.BuildPart() as wedge:
        with bd.BuildSketch(bd.Plane.XZ):
            bd.Polygon(*pts)
        bd.extrude(amount=W / 2 + 1.0, both=True)

    plate = ring.part & wedge.part

    # Saddle: fill between the curved plate and a flat top (z = 0) under the pod's
    # footprint, so the flat-bottomed pod is supported across its whole width instead
    # of rocking on the crown, while the underside keeps the limb curve. TPU 95A, so the
    # filled part stays soft against the leg.
    sag = Ro - math.sqrt(max(Ro ** 2 - (C.OUT_X / 2) ** 2, 0.0))
    fill_h = sag + T + 1.0
    fill = bd.Box(C.OUT_X, W, fill_h).moved(bd.Pos(0, 0, -fill_h / 2))
    with bd.BuildPart() as limb:
        with bd.BuildSketch(bd.Plane.XZ):
            with bd.Locations((0, -Ro)):
                bd.Circle(R)
        bd.extrude(amount=W / 2 + 1.0, both=True)
    plate = plate + (fill - limb.part)

    # Strap slots, through the plate thickness near each end (outside the pod footprint).
    for sx in (-C.PLATE_SLOT_X, C.PLATE_SLOT_X):
        slot = bd.Box(C.PLATE_SLOT_W, C.PLATE_SLOT_L, 40.0).moved(bd.Pos(sx, 0, -10.0))
        plate = plate - slot

    # Magnet pockets on the outer face at the centre column (open upward at z = 0).
    depth = C.PLATE_MAG_POCKET + 0.5
    for x, y in C.MAG_POS:
        pocket = bd.Cylinder(C.PLATE_MAG_D / 2, depth).moved(
            bd.Pos(x, y, 0.5 - depth / 2))
        plate = plate - pocket

    plate.label = name
    plate.color = "#7a5fb0"
    return plate


def build_supports(R: float = C.R_THIGH) -> bd.Part:
    """Break-away support fins under both wings, in the PRINT frame: the plate turned
    saddle top down (rotated 180 deg about X), saddle top at z = 0.

    In that frame the wing underside is z(x) = Ro - sqrt(Ro^2 - x^2) for |x| > OUT_X/2.
    Each fin is a wall along Y whose top is SUPPORT_Z_GAP below the lowest point of
    the wing over its width, so it holds the wing up without fusing to it. A thin base
    sheet on the bed ties each side's fins together so they come off in one piece.
    """
    Ro = R + C.PLATE_T
    x_in = C.OUT_X / 2 + C.SUPPORT_XY_GAP          # clear of the saddle side face
    x_out = C.PLATE_CHORD / 2                       # wing tip (outer surface end)
    t, pitch, gap = C.SUPPORT_FIN_T, C.SUPPORT_PITCH, C.SUPPORT_Z_GAP
    length = C.PLATE_W - 1.0
    under = lambda x: Ro - math.sqrt(Ro ** 2 - x ** 2)
    fins = []
    for side in (1, -1):
        x = x_in + t / 2
        xs = []
        while x + t / 2 <= x_out:
            xs.append(x)
            x += pitch
        for xc in xs:
            h = under(xc - t / 2) - gap
            fins.append(bd.Box(t, length, h).moved(bd.Pos(side * xc, 0, h / 2)))
        base_w = xs[-1] + t / 2 - x_in
        fins.append(bd.Box(base_w, length, C.SUPPORT_BASE_T).moved(
            bd.Pos(side * (x_in + base_w / 2), 0, C.SUPPORT_BASE_T / 2)))
    sup = fins[0]
    for f in fins[1:]:
        sup = sup + f
    sup.label = "plate_supports"
    sup.color = "#bbbbbb"
    return sup


if __name__ == "__main__":
    for nm, r in (("thigh", C.R_THIGH), ("shank", C.R_SHANK)):
        p = build_plate(r, f"strap_plate_{nm}")
        print(nm, p.bounding_box().size, "solids", len(p.solids()), "valid", p.is_valid)

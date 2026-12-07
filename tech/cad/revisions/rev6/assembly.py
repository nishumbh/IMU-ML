"""Assemble one pod on its strap plate, place the component envelopes and check fit.

Reports: bounding boxes, every envelope-vs-body and envelope-vs-envelope overlap
(volume), envelopes outside the cavity, and the closest gap between components.
Exits with status 1 if any interference is found.

Run: .venv/bin/python tech/cad/assembly.py
"""
import sys

import build123d as bd
import common as C
from thigh_pod_body import build_body
from thigh_pod_lid import build_lid
from strap_mount import build_plate
from battery_door import build_door
from internal_deck import build_deck
from thigh_pod_body import modules


def _box(size, lo):
    """Box of `size` whose minimum corner is `lo` (x, y, z)."""
    cx = lo[0] + size[0] / 2
    cy = lo[1] + size[1] / 2
    cz = lo[2] + size[2] / 2
    return bd.Box(size[0], size[1], size[2]).moved(bd.Pos(cx, cy, cz))


def _pin_rows(center, L, W, edges):
    """Header pin rows under a module, from its PCB down HEADER_BELOW + WIRE_CLEAR."""
    cx, cy = center
    h = C.HEADER_BELOW + C.WIRE_CLEAR
    z = C.MOD_BOTTOM_Z - h
    rows = []
    for e in edges:
        s = 1 if e[0] == "+" else -1
        if e[1] == "y":
            rows.append(_box((L, C.PIN_ROW_W, h), (cx - L / 2, cy + s * W / 2 - (C.PIN_ROW_W if s > 0 else 0), z)))
        else:
            rows.append(_box((C.PIN_ROW_W, W, h), (cx + s * L / 2 - (C.PIN_ROW_W if s > 0 else 0), cy - W / 2, z)))
    return rows


def envelopes(thigh: bool) -> dict[str, bd.Part]:
    """Component envelopes in pod-local coordinates (z = 0 magnet face)."""
    env = {}
    for name, (cx, cy), L, W, t, pins, _ in modules(thigh):
        env[name] = _box((L, W, t), (cx - L / 2, cy - W / 2, C.MOD_BOTTOM_Z))
        env[f"{name} top parts"] = _box((L, W, C.MOD_KEEP_TOP),
                                        (cx - L / 2, cy - W / 2, C.MOD_BOTTOM_Z + t))
        for i, row in enumerate(_pin_rows((cx, cy), L, W, pins)):
            env[f"{name} pins+wires {i}"] = row
    lx, ly = C.LIPO_CENTER
    env["LiPo"] = _box((C.LIPO_L, C.LIPO_W, C.LIPO_T),
                       (lx - C.LIPO_L / 2, ly - C.LIPO_W / 2, C.LIPO_Z))
    px, py = C.PLUG_CENTER
    env["battery plug"] = _box((C.PLUG_L, C.PLUG_W, C.PLUG_H),
                               (px - C.PLUG_L / 2, py - C.PLUG_W / 2, C.LIPO_Z))
    sx, sy = C.SW_CENTER
    env["switch"] = _box((C.SW_L, C.SW_W, C.SW_H),
                         (sx - C.SW_L / 2, sy - C.SW_W / 2, C.FLOOR))
    if thigh:
        bx2, by2 = C.BTN_CENTER
        env["button"] = _box((C.BTN_L, C.BTN_H, C.BTN_W),
                             (bx2 - C.BTN_L / 2, by2 - C.BTN_H / 2, C.BTN_Z - C.BTN_W / 2))
    return env


def view(thigh: bool = True, with_lid: bool = False) -> bd.Compound:
    """Body, deck, door (and lid) with the component envelopes, for looking at the fit."""
    name = "thigh" if thigh else "shank"
    parts = [build_body(thigh), build_deck(), build_door()]
    if with_lid:
        parts.append(build_lid(thigh))
    for label, e in envelopes(thigh).items():
        e.label = label
        e.color = ("#c0392b" if "pins" in label else "#27ae60" if "LiPo" in label
                   else "#e0b030" if "top parts" in label else "#3060c0")
        parts.append(e)
    c = bd.Compound(parts)
    c.label = f"{name}_pod_assembly"
    return c


def check(thigh: bool = True, verbose: bool = True) -> int:
    name = "thigh" if thigh else "shank"
    body = build_body(thigh)
    lid = build_lid(thigh)
    plate = build_plate(C.R_THIGH if thigh else C.R_SHANK, f"strap_plate_{name}")
    door = build_door()
    deck = build_deck()
    env = envelopes(thigh)
    problems = []
    out = print if verbose else (lambda *a, **k: None)

    out(f"== {name} pod ==")
    for label, shape in (("body", body), ("lid", lid), ("battery door", door),
                         ("internal deck", deck), ("strap plate", plate)):
        s = shape.bounding_box().size
        out(f"  {label:12s} bbox {s.X:7.2f} x {s.Y:6.2f} x {s.Z:6.2f} mm")

    # Envelopes against the body and the lid (pocket must be clear).
    for label, e in env.items():
        for other_label, other in (("body", body), ("lid", lid), ("battery door", door),
                                   ("internal deck", deck)):
            v = (e & other).volume
            if v > 1e-3:
                problems.append(f"{label} overlaps {other_label}: {v:.3f} mm^3")
        # Envelope must lie inside the cavity (below the lid underside, inside the walls)
        bb = e.bounding_box()
        if bb.min.X < -C.INT_X / 2 or bb.max.X > C.INT_X / 2 \
                or bb.min.Y < -C.INT_Y / 2 or bb.max.Y > C.INT_Y / 2:
            problems.append(f"{label} outside cavity footprint")
        if bb.max.Z > C.CAV_Z_TOP + 1e-6:
            problems.append(f"{label} above the lid underside ({bb.max.Z:.2f})")

    # Envelope against envelope (pairs that touch only at a face are allowed).
    items = list(env.items())
    min_gaps = []
    for i in range(len(items)):
        for j in range(i + 1, len(items)):
            (na, a), (nb, b) = items[i], items[j]
            v = (a & b).volume
            if v > 1e-3:
                problems.append(f"{na} overlaps {nb}: {v:.3f} mm^3")
            try:
                gap = a.distance_to(b)
            except Exception:
                gap = float("nan")
            min_gaps.append((gap, na, nb))

    # Plate against the body (only the touching magnet face is allowed).
    v = (plate & body).volume
    if v > 1e-3:
        problems.append(f"strap plate overlaps body: {v:.3f} mm^3")

    # Lid against body: the snap tabs must sit in their pockets, not in the wall.
    v = (lid & body).volume
    if v > 1e-3:
        problems.append(f"lid overlaps body: {v:.3f} mm^3")
    # Internal deck against body (pegs in holes), lid and door.
    for other_label, other in (("body", body), ("lid", lid), ("battery door", door)):
        v = (deck & other).volume
        if v > 1e-3:
            problems.append(f"internal deck overlaps {other_label}: {v:.3f} mm^3")
    # Deck captures the modules: its underside is DECK_GAP over every top keep-out.
    out(f"  deck underside {C.DECK_Z0:.2f}, module tops {C.MOD_BOTTOM_Z + C.MOD_PCB_T + C.MOD_KEEP_TOP:.2f}"
        f" (lift-off limited to {C.DECK_GAP:.1f} mm)")
    # Lid against door.
    v = (lid & door).volume
    if v > 1e-3:
        problems.append(f"lid overlaps battery door: {v:.3f} mm^3")

    # Door against body: only the deliberate snap-bump interference is allowed.
    bump_h, bump_d = 1.2, C.WALL - 0.8
    allowed = 2 * C.BAT_DOOR_INTERFERENCE * bump_h * bump_d
    v = (door & body).volume
    out(f"  battery door snap interference: {v:.3f} mm^3 (designed {allowed:.3f})")
    if v > allowed * 1.05 + 1e-3:
        problems.append(f"battery door overlaps body beyond the snap bumps: {v:.3f} mm^3")

    # Battery removal path: the cell must slide out along +Y with the lid on and the
    # door removed, touching nothing but the deck it slides on.
    lx, ly = C.LIPO_CENTER
    y0 = ly - C.LIPO_W / 2
    y1 = C.OUT_Y / 2 + C.LIPO_W + 1.0
    path = _box((C.LIPO_L, y1 - y0, C.LIPO_T), (lx - C.LIPO_L / 2, y0, C.LIPO_Z))
    for other_label, other in (("body", body), ("lid", lid), ("internal deck", deck)):
        v = (path & other).volume
        if v > 1e-3:
            problems.append(f"battery removal path blocked by {other_label}: {v:.3f} mm^3")
    for label, e in env.items():
        if label in ("LiPo", "battery plug"):
            continue
        v = (path & e).volume
        if v > 1e-3:
            problems.append(f"battery removal path blocked by {label}: {v:.3f} mm^3")
    # The parked plug must come out through the slot too, beside the cell.
    px, py = C.PLUG_CENTER
    ppath = _box((C.PLUG_L, y1 - (py - C.PLUG_W / 2), C.PLUG_H),
                 (px - C.PLUG_L / 2, py - C.PLUG_W / 2, C.LIPO_Z))
    for other_label, other in (("body", body), ("lid", lid), ("internal deck", deck)):
        v = (ppath & other).volume
        if v > 1e-3:
            problems.append(f"plug removal path blocked by {other_label}: {v:.3f} mm^3")
    out("  battery removal path (+Y, lid on): checked")

    close = sorted(min_gaps, key=lambda t: t[0] if t[0] == t[0] else 1e9)[:4]
    out("  closest component gaps (mm):")
    for g, a, b in close:
        out(f"    {g:6.2f}  {a} / {b}")
    out("  interferences:" + ("  none" if not problems else ""))
    for p in problems:
        out(f"    {p}")
    return len(problems)


if __name__ == "__main__":
    n = check(True) + check(False)
    sys.exit(1 if n else 0)

"""Assemble one pod on its strap plate, place the component envelopes and check fit.

Reports: bounding boxes, every envelope-vs-body and envelope-vs-envelope overlap
(volume), envelopes outside the cavity, the battery removal path, and the closest gap
between components. Exits with status 1 if any interference is found.

Both pods use the same body and lid, so the check runs once (for the thigh pod name).

Run: .venv/bin/python tech/cad/assembly.py
"""
import sys

import build123d as bd
import common as C
from thigh_pod_body import build_body
from thigh_pod_lid import build_lid
from strap_mount import build_plate


def _box(size, lo):
    """Box of `size` whose minimum corner is `lo` (x, y, z)."""
    cx = lo[0] + size[0] / 2
    cy = lo[1] + size[1] / 2
    cz = lo[2] + size[2] / 2
    return bd.Box(size[0], size[1], size[2]).moved(bd.Pos(cx, cy, cz))


def envelopes() -> dict[str, bd.Part]:
    """Component envelopes in pod-local coordinates (z = 0 magnet face)."""
    env = {}

    # ESP32-C3-Zero on top: PCB and parts above it (header pins only if fitted; rev 8
    # has none, the wires go to its pads).
    ex, ey = C.BOARD_CENTER
    env["ESP32-C3-Zero"] = _box((C.S3_L, C.S3_W, C.S3_T), (ex - C.S3_L / 2, ey - C.S3_W / 2, C.ESP_Z0))
    env["ESP top parts"] = _box((C.S3_L, C.S3_W, C.MOD_KEEP_TOP),
                                (ex - C.S3_L / 2, ey - C.S3_W / 2, C.ESP_TOP))
    for i, s in enumerate((1, -1) if C.ESP_HEADERS else ()):
        y0 = ey + s * (C.S3_W / 2) - (C.PIN_ROW_W if s > 0 else 0)
        env[f"ESP pins down {i}"] = _box((C.S3_L, C.PIN_ROW_W, C.ESP_PIN_DOWN),
                                         (ex - C.S3_L / 2, y0, C.ESP_Z0 - C.ESP_PIN_DOWN))

    # IMU under the ESP: PCB, parts on top, header pins up through the gap on the -X edge,
    # and the header plastic underneath, resting on the floor.
    ix, iy = C.IMU_CENTER
    x_pins = ix - C.MPU_W / 2
    env["MPU6050"] = _box((C.MPU_W, C.MPU_L, C.MPU_H), (ix - C.MPU_W / 2, iy - C.MPU_L / 2, C.IMU_Z0))
    env["MPU top parts"] = _box((C.MPU_W - C.PIN_ROW_W, C.MPU_L, C.MOD_KEEP_TOP),
                                (x_pins + C.PIN_ROW_W, iy - C.MPU_L / 2, C.IMU_TOP))
    env["MPU pins up"] = _box((C.PIN_ROW_W, C.MPU_L, C.IMU_PIN_UP),
                              (x_pins, iy - C.MPU_L / 2, C.IMU_TOP))
    env["MPU header plastic"] = _box((C.PIN_ROW_W, C.MPU_L, C.HEADER_SPACER),
                                     (x_pins, iy - C.MPU_L / 2, C.FLOOR))

    # Slide switch at the top of the +X wall (long side along Y), on its ledge, under the lid.
    sx, sy = C.SW_CENTER
    env["switch"] = _box((C.SW_D, C.SW_L, C.SW_H), (sx - C.SW_D / 2, sy - C.SW_L / 2, C.SW_Z0))

    # Battery flat on the floor, long side along X, beside the stack in +Y.
    lx, ly = C.LIPO_CENTER
    env["LiPo"] = _box((C.LIPO_L, C.LIPO_W, C.LIPO_T), (lx - C.LIPO_L / 2, ly - C.LIPO_W / 2, C.LIPO_Z))

    # Battery plug, lying flat on the floor beside the stack (+X side).
    px, py = C.PLUG_CENTER
    env["battery plug"] = _box((C.PLUG_L, C.PLUG_W, C.PLUG_H),
                               (px - C.PLUG_L / 2, py - C.PLUG_W / 2, C.FLOOR))
    return env


def view(with_lid: bool = False) -> bd.Compound:
    """Body and the component envelopes (lid optional), for looking at the fit."""
    parts = [build_body(True)]
    if with_lid:
        parts.append(build_lid(True))
    for label, e in envelopes().items():
        e.label = label
        e.color = ("#c0392b" if "pins" in label or "plastic" in label
                   else "#27ae60" if "LiPo" in label
                   else "#e0b030" if "top parts" in label else "#3060c0")
        parts.append(e)
    c = bd.Compound(parts)
    c.label = "pod_assembly"
    return c


def check(verbose: bool = True) -> int:
    body = build_body(True)
    lid = build_lid(True)
    plate = build_plate(C.R_THIGH, "strap_plate_thigh")
    env = envelopes()
    problems = []
    out = print if verbose else (lambda *a, **k: None)

    out("== pod (same body and lid for both pods) ==")
    for label, shape in (("body", body), ("lid", lid), ("strap plate", plate)):
        s = shape.bounding_box().size
        out(f"  {label:12s} bbox {s.X:7.2f} x {s.Y:6.2f} x {s.Z:6.2f} mm")

    # Envelopes against the body and the lid (pocket must be clear), inside the cavity.
    for label, e in env.items():
        for other_label, other in (("body", body), ("lid", lid)):
            v = (e & other).volume
            if v > 1e-3:
                problems.append(f"{label} overlaps {other_label}: {v:.3f} mm^3")
        bb = e.bounding_box()
        if bb.min.X < -C.INT_X / 2 or bb.max.X > C.INT_X / 2 \
                or bb.min.Y < -C.INT_Y / 2 or bb.max.Y > C.INT_Y / 2:
            problems.append(f"{label} outside cavity footprint")
        if bb.max.Z > C.CAV_Z_TOP + 1e-6:
            problems.append(f"{label} above the lid underside ({bb.max.Z:.2f})")
        if bb.min.Z < C.FLOOR - 1e-6:
            problems.append(f"{label} below the floor ({bb.min.Z:.2f})")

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

    # Strap plate against the body: only the touching magnet face is allowed.
    v = (plate & body).volume
    if v > 1e-3:
        problems.append(f"strap plate overlaps body: {v:.3f} mm^3")
    # Lid against body: the snap tabs must sit in their pockets, not in the wall.
    v = (lid & body).volume
    if v > 1e-3:
        problems.append(f"lid overlaps body: {v:.3f} mm^3")

    # Stack heights, for the report.
    out(f"  stack: floor {C.FLOOR:.2f}, IMU {C.IMU_Z0:.2f}-{C.IMU_TOP:.2f}, "
        f"gap {C.STACK_GAP:.2f} (pin tips {C.IMU_TOP + C.IMU_PIN_UP:.2f} / "
        f"{C.ESP_Z0 - C.ESP_PIN_DOWN:.2f}, wire room {C.STACK_GAP - C.ESP_PIN_DOWN - C.IMU_PIN_UP:.2f}), "
        f"ESP {C.ESP_Z0:.2f}-{C.ESP_TOP:.2f}, lid underside {C.CAV_Z_TOP:.2f}")

    # Battery removal: with the lid off, the cell lifts straight up off the floor and
    # touches nothing (the plug is unplugged first, it sits on the floor beside the stack).
    lx, ly = C.LIPO_CENTER
    up = _box((C.LIPO_L, C.LIPO_W, C.OUT_Z - C.LIPO_Z), (lx - C.LIPO_L / 2, ly - C.LIPO_W / 2, C.LIPO_Z))
    for other_label, other in (("body", body),):
        v = (up & other).volume
        if v > 1e-3:
            problems.append(f"battery lift-out blocked by {other_label}: {v:.3f} mm^3")
    for label, e in env.items():
        if label in ("LiPo", "battery plug", "switch"):
            continue
        v = (up & e).volume
        if v > 1e-3:
            problems.append(f"battery lift-out blocked by {label}: {v:.3f} mm^3")
    out("  battery lift-out (lid off, straight up): checked")

    close = sorted(min_gaps, key=lambda t: t[0] if t[0] == t[0] else 1e9)[:4]
    out("  closest component gaps (mm):")
    for g, a, b in close:
        out(f"    {g:6.2f}  {a} / {b}")
    out("  interferences:" + ("  none" if not problems else ""))
    for p in problems:
        out(f"    {p}")
    return len(problems)


if __name__ == "__main__":
    sys.exit(1 if check(True) else 0)

"""Regenerate every CAD part, export STL / 3MF / STEP to tech/cad/out/, and report.

Run:  .venv/bin/python tech/cad/build_all.py [--no-export]

Steps: (1) interference check of the assembly (assembly.py), (2) build each part,
(3) export STEP (build123d), STL (build123d) and 3MF (written here, since build123d has
no 3MF exporter), plus one numbered print-job 3MF per plate in out/print/, (4) printability summary: overhang faces and wall-thickness rules,
(5) bounding boxes.
"""
import math
import os
import sys
import zipfile
from xml.sax.saxutils import escape

import build123d as bd
import common as C
import assembly
from thigh_pod_body import build_body
from thigh_pod_lid import build_lid
from strap_mount import build_plate, build_supports
from battery_door import build_door
from internal_deck import build_deck

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "out")
MAX_OVERHANG_DEG = 45.0


def weld(verts, tris, decimals=3):
    """Merge duplicate vertices (each face is tessellated with its own copy of its
    edge vertices) so the mesh is closed and manifold for slicers. Drops triangles
    that collapse to a line or point after merging."""
    index, out_v, remap = {}, [], []
    for p in verts:
        key = (round(p.X, decimals), round(p.Y, decimals), round(p.Z, decimals))
        if key not in index:
            index[key] = len(out_v)
            out_v.append(key)
        remap.append(index[key])
    out_t = []
    for a, b, c in tris:
        a, b, c = remap[a], remap[b], remap[c]
        if a != b and b != c and a != c:
            out_t.append((a, b, c))
    return out_v, out_t


def write_3mf(shape, path, tol=0.02, ang=0.2):
    write_3mf_multi([("part", shape)], path, tol, ang)


def write_3mf_multi(named_shapes, path, tol=0.02, ang=0.2):
    """3MF with one object per (name, shape), so a slicer loads each as its own object."""
    objs, items = [], []
    for i, (name, shape) in enumerate(named_shapes, start=1):
        verts, tris = weld(*shape.tessellate(tol, ang))
        v_xml = "".join(
            f'<vertex x="{x:.4f}" y="{y:.4f}" z="{z:.4f}"/>' for x, y, z in verts)
        t_xml = "".join(f'<triangle v1="{a}" v2="{b}" v3="{c}"/>' for a, b, c in tris)
        objs.append(f'<object id="{i}" name="{escape(name)}" type="model"><mesh>'
                    f"<vertices>{v_xml}</vertices><triangles>{t_xml}</triangles>"
                    "</mesh></object>")
        items.append(f'<item objectid="{i}"/>')
    model = (
        '<?xml version="1.0" encoding="UTF-8"?>\n'
        '<model unit="millimeter" xml:lang="en-US" '
        'xmlns="http://schemas.microsoft.com/3dmanufacturing/core/2015/02">'
        f'<resources>{"".join(objs)}</resources>'
        f'<build>{"".join(items)}</build></model>')
    content = (
        '<?xml version="1.0" encoding="UTF-8"?>\n'
        '<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">'
        '<Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/>'
        '<Default Extension="model" ContentType="application/vnd.ms-package.3dmanufacturing-3dmodel+xml"/>'
        "</Types>")
    rels = (
        '<?xml version="1.0" encoding="UTF-8"?>\n'
        '<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">'
        '<Relationship Target="/3D/3dmodel.model" Id="rel0" '
        'Type="http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel"/>'
        "</Relationships>")
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("[Content_Types].xml", content)
        z.writestr("_rels/.rels", rels)
        z.writestr("3D/3dmodel.model", model)


def overhang_faces(shape):
    """Area (mm^2) of surface needing support: triangles facing down more than 45 deg
    from vertical, excluding the bed contact (triangles at the minimum z).

    Works on the tessellation, so curved faces (the plate arc) are judged per triangle.
    Returns (triangle count, area, bridge area) where bridge area is the part of that
    which faces straight down (horizontal ceilings, printed as bridges).
    """
    zmin = shape.bounding_box().min.Z
    verts, tris = shape.tessellate(0.05, 0.1)
    pts = [(v.X, v.Y, v.Z) for v in verts]
    limit = -math.cos(math.radians(MAX_OVERHANG_DEG))
    count, area, bridge = 0, 0.0, 0.0
    for a, b, c in tris:
        p, q, r = pts[a], pts[b], pts[c]
        ux, uy, uz = q[0] - p[0], q[1] - p[1], q[2] - p[2]
        vx, vy, vz = r[0] - p[0], r[1] - p[1], r[2] - p[2]
        nx, ny, nz = uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx
        length = math.sqrt(nx * nx + ny * ny + nz * nz)
        if length < 1e-12:
            continue
        ta = 0.5 * length
        nz /= length
        cz = (p[2] + q[2] + r[2]) / 3.0
        if nz > limit or cz < zmin + 0.05:
            continue
        count += 1
        area += ta
        if nz < -0.99:
            bridge += ta
    return count, area, bridge


def flip(shape):
    """Turn a part so its outer top face is on the bed (lid, plate)."""
    s = shape.rotate(bd.Axis.X, 180)
    bb = s.bounding_box()
    return s.moved(bd.Pos(0, 0, -bb.min.Z))


def on_bed(shape):
    """Centre a part on X/Y and sit its lowest point at z = 0."""
    bb = shape.bounding_box()
    return shape.moved(bd.Pos(-(bb.min.X + bb.max.X) / 2, -(bb.min.Y + bb.max.Y) / 2, -bb.min.Z))


# One print job per file, numbered in the order to print them. Each entry:
# (file stem, [part stems on that plate]). Print 1 and 2 first as the fit test.
PRINT_JOBS = [
    ("01_thigh_pod_body", ["thigh_pod_body"]),
    ("02_thigh_pod_lid", ["thigh_pod_lid"]),
    ("03_internal_decks_x2", ["internal_deck", "internal_deck"]),
    ("04_battery_doors_x2", ["battery_door", "battery_door"]),
    ("05_shank_pod_body", ["shank_pod_body"]),
    ("06_shank_pod_lid", ["shank_pod_lid"]),
    ("07_strap_plate_thigh", ["strap_plate_thigh"]),
    ("08_strap_plate_shank", ["strap_plate_shank"]),
]
JOB_GAP = 8.0


def print_ready(parts, orient, stem):
    """A part turned to its print orientation, with its built-in supports if any."""
    s = orient[stem][1](parts[stem])
    if stem.startswith("strap_plate"):
        R = C.R_THIGH if stem.endswith("thigh") else C.R_SHANK
        sup = build_supports(R)
        assert (s & sup).volume < 1e-6, f"{stem}: supports fuse to the plate"
        s = bd.Compound([s, sup])
    return on_bed(s)


def write_jobs(parts, orient):
    """One 3MF per print job in out/print/, parts laid out in a row, centred."""
    d = os.path.join(OUT, "print")
    os.makedirs(d, exist_ok=True)
    for old in os.listdir(d):
        if old.endswith(".3mf"):
            os.remove(os.path.join(d, old))
    for job, stems in PRINT_JOBS:
        shapes = [print_ready(parts, orient, st) for st in stems]
        total = sum(s.bounding_box().size.X for s in shapes) + JOB_GAP * (len(shapes) - 1)
        x, placed = -total / 2, []
        for st, s in zip(stems, shapes):
            w = s.bounding_box().size.X
            placed.append((st, s.moved(bd.Pos(x + w / 2, 0, 0))))
            x += w + JOB_GAP
        write_3mf_multi(placed, os.path.join(d, job + ".3mf"))
        h = max(s.bounding_box().size.Z for s in shapes)
        print(f"  out/print/{job}.3mf  ({len(stems)} part{'s' if len(stems) > 1 else ''},"
              f" {total:.0f} mm wide, {h:.1f} mm tall)")


def export(part, stem):
    os.makedirs(OUT, exist_ok=True)
    bd.export_step(part, os.path.join(OUT, stem + ".step"))
    bd.export_stl(part, os.path.join(OUT, stem + ".stl"), tolerance=0.02, angular_tolerance=0.2)
    write_3mf(part, os.path.join(OUT, stem + ".3mf"))


def main() -> int:
    do_export = "--no-export" not in sys.argv

    print("== 1. assembly interference check ==")
    n_problems = assembly.check(True) + assembly.check(False)
    if n_problems:
        print(f"FAILED: {n_problems} interference(s)")
        return 1

    print("\n== 2. build parts ==")
    parts = {
        "thigh_pod_body": build_body(True),
        "thigh_pod_lid": build_lid(True),
        "shank_pod_body": build_body(False),
        "shank_pod_lid": build_lid(False),
        "strap_plate_thigh": build_plate(C.R_THIGH, "strap_plate_thigh"),
        "strap_plate_shank": build_plate(C.R_SHANK, "strap_plate_shank"),
        "battery_door": build_door(),
        "internal_deck": build_deck(),
    }
    orient = {
        "thigh_pod_body": ("bottom on bed", lambda s: s),
        "shank_pod_body": ("bottom on bed", lambda s: s),
        "thigh_pod_lid": ("outer face on bed", flip),
        "shank_pod_lid": ("outer face on bed", flip),
        "strap_plate_thigh": ("saddle top on bed, built-in fins under the wings", flip),
        "strap_plate_shank": ("saddle top on bed, built-in fins under the wings", flip),
        "battery_door": ("top face down, lying flat", flip),
        "internal_deck": ("bottom on bed, rails up", on_bed),
    }

    print("\n== 3. export ==")
    for stem, part in parts.items():
        if do_export:
            export(part, stem)
            print(f"  {stem}.step / .stl / .3mf written to tech/cad/out/ (assembly orientation)")
    if do_export:
        for th in (True, False):
            stem = f"assembly_{'thigh' if th else 'shank'}"
            bd.export_step(assembly.view(th), os.path.join(OUT, stem + ".step"))
            print(f"  {stem}.step written (body, deck, door and component envelopes, lid off)")
        print("  print jobs, in order:")
        write_jobs(parts, orient)

    print("\n== 4. printability (as oriented) ==")
    wall_rules = {
        "outer wall": C.WALL,
        "lid skin under arrow": C.LID_T - C.AXIS_ARROW_H,
        "internal deck": C.DECK_T,
        "switch / button holder walls": C.HOLDER_T,
        "magnet floor under 1.6 mm pocket": C.FLOOR - C.POD_MAG_POCKET,
        "plate thickness": C.PLATE_T,
        "plate magnet skin": C.PLATE_T - C.PLATE_MAG_POCKET,
    }
    for label, value in wall_rules.items():
        flag = "ok" if value >= C.MIN_WALL - 1e-9 else "BELOW 1.6"
        print(f"  {label:42s} {value:4.2f} mm  {flag}")
    # Snap tabs are flex parts, thinner than a wall on purpose.
    print(f"  {'snap tab (flex part, 3 perimeters)':42s} {C.SNAP_T:4.2f} mm  flex, test print")
    print(f"  {'module corner guides / battery rails (3 lines)':42s} {C.GUIDE_T:4.2f} mm  locating only")
    for stem, part in parts.items():
        label, fn = orient[stem]
        oriented = fn(part)
        n, area, bridge = overhang_faces(oriented)
        print(f"  {stem:20s} [{label}] surfaces >45deg from vertical: {n:4d} triangles,"
              f" {area:7.1f} mm^2 (flat bridges {bridge:6.1f} mm^2)")

    print("\n== 5. bounding boxes (mm, as built) ==")
    for stem, part in parts.items():
        s = part.bounding_box().size
        print(f"  {stem:20s} {s.X:7.2f} x {s.Y:6.2f} x {s.Z:6.2f}")
    print(f"\nDone ({C.REVISION}). Freeze this revision with: python tech/cad/freeze_revision.py")
    return 0


if __name__ == "__main__":
    sys.exit(main())

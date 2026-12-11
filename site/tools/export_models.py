"""Export the site's 3D models from the CAD STEP files (B-rep), not from the STL meshes.

Each CAD face is tessellated on its own, with normals taken from the true surface, so
flat faces stay flat and curved ones shade smoothly. The outlines are the real CAD
edges, never triangle edges. Output: public/models/<rev>/<part>.json.

Run from the repo root: .venv/bin/python site/tools/export_models.py
"""
import json
import shutil
import zipfile
from pathlib import Path

import build123d as bd
from OCP.BRep import BRep_Tool
from OCP.BRepAdaptor import BRepAdaptor_Surface
from OCP.BRepLProp import BRepLProp_SLProps
from OCP.BRepMesh import BRepMesh_IncrementalMesh
from OCP.TopAbs import TopAbs_REVERSED
from OCP.TopLoc import TopLoc_Location

ROOT = Path(__file__).resolve().parents[2]
SITE = ROOT / "site" / "public"
REVS = ["rev3.1", "rev4", "rev6", "rev7", "rev8.1"]


def mesh(shape):
    BRepMesh_IncrementalMesh(shape.wrapped, 0.02, False, 0.12, True)
    pos, nor, idx = [], [], []
    for face in shape.faces():
        loc = TopLoc_Location()
        tri = BRep_Tool.Triangulation_s(face.wrapped, loc)
        if tri is None:
            raise RuntimeError("face without triangulation")
        trsf = loc.Transformation()
        surf = BRepAdaptor_Surface(face.wrapped)
        flip = face.wrapped.Orientation() == TopAbs_REVERSED
        base = len(pos) // 3
        for i in range(1, tri.NbNodes() + 1):
            p = tri.Node(i).Transformed(trsf)
            uv = tri.UVNode(i)
            props = BRepLProp_SLProps(surf, uv.X(), uv.Y(), 1, 1e-6)
            n = (0.0, 0.0, 1.0)
            if props.IsNormalDefined():
                d = props.Normal()
                s = -1 if flip else 1
                n = (s * d.X(), s * d.Y(), s * d.Z())
            pos += [round(p.X(), 3), round(p.Y(), 3), round(p.Z(), 3)]
            nor += [round(v, 3) for v in n]
        for i in range(1, tri.NbTriangles() + 1):
            a, b, c = tri.Triangle(i).Get()
            if flip:
                b, c = c, b
            idx += [base + a - 1, base + b - 1, base + c - 1]
    lines = []
    for edge in shape.edges():
        straight = edge.geom_type == bd.GeomType.LINE
        n = 1 if straight else 24
        try:
            pts = [edge.position_at(k / n) for k in range(n + 1)]
        except Exception:  # degenerated edge (a pole): nothing to draw
            continue
        for a, b in zip(pts, pts[1:]):
            lines += [round(v, 3) for v in (a.X, a.Y, a.Z, b.X, b.Y, b.Z)]
    return {"p": pos, "n": nor, "i": idx, "e": lines}


def export(step: Path, out: Path):
    shape = bd.import_step(step).clean()  # merge faces that a boolean split in two
    out.parent.mkdir(parents=True, exist_ok=True)
    data = mesh(shape)
    out.write_text(json.dumps(data, separators=(",", ":")))
    print(f"{out.relative_to(ROOT)}: {len(shape.faces())} faces, {len(data['i']) // 3} triangles, "
          f"{out.stat().st_size // 1024} KiB")


for rev in REVS:
    src = ROOT / "tech/cad/revisions" / rev / "out"
    export(src / "thigh_pod_body.step", SITE / "models" / rev / "body.json")
    export(src / "thigh_pod_lid.step", SITE / "models" / rev / "lid.json")
latest = ROOT / "tech/cad/revisions" / REVS[-1] / "out"
export(latest / "strap_plate_thigh.step", SITE / "models" / REVS[-1] / "plate.json")

with zipfile.ZipFile(SITE / "downloads/braceyourself-rev8.1-step-files.zip", "w", zipfile.ZIP_DEFLATED) as z:
    for name in ("thigh_pod_body", "thigh_pod_lid", "shank_pod_body", "shank_pod_lid",
                 "strap_plate_thigh", "strap_plate_shank"):
        z.write(latest / f"{name}.step", f"{name}.step")

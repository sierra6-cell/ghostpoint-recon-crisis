"""Import → export round trip of an MLOD model through the add-on.

Run inside Blender with the PoseidonFormats library available:
    blender --background --python tests/BlenderAddon/blender_export_roundtrip.py

Writes a small soldier-like model (quads and triangles, two textures, flat and
smooth faces, weighted bone selections, a weapon proxy on the hand, a geometry
LOD with mass, a memory LOD), imports it, exports it and checks that every
triangle, selection weight, property, mass and LOD comes back the same.
"""

import os
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "apps", "tools", "BlenderAddon"))

import bpy
import io_import_p3d
from io_import_p3d import mlod, p3d_lib
from io_import_p3d.export_p3d import do_export
from io_import_p3d.import_p3d import do_import


def sample_model():
    F, V = mlod.Face, mlod.FaceVertex
    pts = [(-0.5, 0, -0.5, 0), (0.5, 0, -0.5, 0), (0.5, 0, 0.5, 0), (-0.5, 0, 0.5, 0)]
    pts += [(x, 1, z, 0) for x, _, z, _ in pts]
    sides = [(0, 1, 2, 3), (4, 7, 6, 5), (0, 4, 5, 1), (1, 5, 6, 2), (2, 6, 7, 3), (3, 7, 4, 0)]
    normals = [(0, -1, 0), (0, 1, 0), (0, 0, -1), (1, 0, 0), (0, 0, 1), (-1, 0, 0)]
    uv = [(0, 0), (1, 0), (1, 1), (0, 1)]
    faces = []
    for i, (a, b, c, d) in enumerate(sides):
        tex = "gr\\body.paa" if i < 3 else "gr\\head_co.paa"
        if i == 4:
            faces.append(F([V(a, i, 0, 0), V(b, i, 1, 0), V(c, i, 1, 1)], tex))
            faces.append(F([V(a, i, 0, 0), V(c, i, 1, 1), V(d, i, 0, 1)], tex))
        else:
            faces.append(F([V(p, i, *uv[k]) for k, p in enumerate((a, b, c, d))], tex, 0x200000 if i % 2 else 0))
    pts += [(0.6, 0.9, 0, 0), (0.6, 1.0, 0, 0), (0.6, 0.9, 0.1, 0)]
    faces.append(F([V(8), V(9), V(10)]))
    nf = len(faces)
    hand = [0] * 8 + [1] * 3
    upper = [0] * 4 + [0.75] * 4 + [1] * 3
    selections = [
        mlod.Selection("telo", [1] * 4 + [0.25] * 4 + [0] * 3, [True] + [False] * (nf - 1)),
        mlod.Selection("pruka", upper, [False] * (nf - 1) + [True]),
        mlod.Selection("proxy:\\gr\\m16.01", hand, [False] * (nf - 1) + [True]),
    ]
    visual = mlod.Lod(1.0, pts, normals, faces, selections, [("class", "man")])
    geometry = mlod.Lod(
        mlod.LOD_GEOMETRY,
        pts[:8],
        [],
        [F([V(p) for p in s]) for s in sides],
        [mlod.Selection("telo", [1] * 8, [True] * 6)],
        [("autocenter", "0")],
        mass=[10.0] * 8,
    )
    memory = mlod.Lod(
        mlod.LOD_MEMORY,
        [(0, 1.7, 0, 0), (0, 1.6, 0.1, 0)],
        selections=[mlod.Selection("pilot", [1, 0], []), mlod.Selection("zamerny", [0, 1], [])],
    )
    return mlod.write_mlod([visual, geometry, memory])


def canonical(path):
    """Per LOD: triangles (winding kept), selections by position, properties, points, mass."""
    model = p3d_lib.P3DModel(path)
    with open(path, "rb") as f:
        masses = mlod.read_lod_masses(f.read())
    lods = []
    for li in range(model.lod_count):
        verts = model.get_vertices(li)
        normals, uvs = model.get_normals(li), model.get_uvs(li)

        def pos(i, verts=verts):
            return tuple(round(c, 4) for c in verts[i])

        proxy_points = set()
        sels = {}
        for si in range(model.selection_count(li)):
            name = model.selection_name(li, si)
            idx, w = model.get_selection_vertices(li, si)
            if name.startswith("proxy:"):
                proxy_points |= set(idx)
            sels[name] = sorted({(pos(i), round(x, 2)) for i, x in zip(idx, w)})
        special = model.lod_resolution(li) > 10000  # normals of geometry/memory LODs are unused
        textures = [model.material_texture(li, m) for m in range(model.material_count(li))]
        mats, flags = model.get_face_materials(li), model.get_face_flags(li)
        tris = []
        for fi, face in enumerate(model.get_faces(li)):
            if set(face) <= proxy_points:
                # The engine orders proxy points by distance; winding and texture don't matter.
                tris.append(("proxy", tuple(sorted(pos(i) for i in face))))
                continue
            corners = [
                (
                    pos(i),
                    () if special else tuple(round(c, 4) for c in normals[i]),
                    tuple(round(c, 4) for c in uvs[i]),
                )
                for i in face
            ]
            k = corners.index(min(corners))
            tris.append((tuple(corners[k:] + corners[:k]), textures[mats[fi]] if textures else "", flags[fi]))
        props = sorted(
            (model.property_name(li, p), model.property_value(li, p)) for p in range(model.property_count(li))
        )
        points = sorted({pos(i) for i in range(len(verts))})
        mass = round(masses[li], 3) if li < len(masses) else 0
        lods.append((model.lod_resolution(li), sorted(tris, key=repr), sels, props, points, mass))
    model.close()
    return lods


def main():
    tmp = tempfile.mkdtemp(prefix="p3d_roundtrip_")
    src, out = os.path.join(tmp, "sample.p3d"), os.path.join(tmp, "exported.p3d")
    with open(src, "wb") as f:
        f.write(sample_model())

    bpy.ops.wm.read_factory_settings(use_empty=True)
    io_import_p3d.register()
    options = {
        "lod_filter": "ALL",
        "max_lod_resolution": 1e30,
        "import_materials": True,
        "import_normals": True,
        "import_selections": True,
        "import_proxies": True,
        "import_properties": True,
        "game_data_dir": "",
    }
    assert do_import(bpy.context, src, options) == {"FINISHED"}
    do_export(
        bpy.context,
        out,
        {"selected_only": False, "apply_modifiers": True, "texture_folder": "", "default_resolution": 1.0},
    )

    a, b = canonical(src), canonical(out)
    failures = []
    if len(a) != len(b):
        failures.append(f"LOD count {len(a)} → {len(b)}")
    for la, lb in zip(a, b):
        for name, x, y in zip(("resolution", "triangles", "selections", "properties", "points", "mass"), la, lb):
            if x != y:
                failures.append(f"LOD {la[0]:g}: {name} differ")
    for f in failures:
        print("FAIL", f)
    print("P3D round trip:", "FAILED" if failures else "OK")
    if failures:
        sys.exit(1)


main()

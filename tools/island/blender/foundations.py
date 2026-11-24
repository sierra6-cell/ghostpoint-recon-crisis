"""Hand-made foundations for Everon XL buildings, in Blender.

  prepare: one .blend per building model, ready to model a foundation in
      blender -b --python foundations.py -- prepare --out DIR --repo REPO --catalogue buildings.tsv
              [--generated DIR_OF_GENERATED_P3D] [--counts counts.tsv]
  export: the foundation in each <model>.blend in DIR as <model>.p3d next to it
      blender -b --python foundations.py -- export --dir DIR --repo REPO

Frame (both ways): Blender X = game x, Blender Y = game z, Blender Z = game y (height).
The building is placed with its ground point (the point the game sets on the ground) at
Blender's origin, in the game's orientation. A foundation is whatever mesh is in the
"foundation" collection: its top should be at Z = 0 (the building's base), and it should
reach well down (5-6 m) so it never shows its bottom on steep ground.

The game model written from it has the mesh as its visible LOD, its bounding box as the
collision, view and fire geometry, and its upward-facing faces as the walkable roadway.
Faces use the texture whose file name matches a game texture (beton_universal.png ->
data\\beton_universal.pac); anything else gets the concrete texture.
"""

import ctypes
import math
import os
import sys
import tempfile

import bpy
import bmesh

TEXTURE = r"data\beton_universal.pac"
KNOWN_TEXTURES = {"beton_universal": TEXTURE}


def _setup(repo: str, game: str | None = None):
    sys.path.insert(0, os.path.join(repo, "apps", "tools", "BlenderAddon", "io_import_p3d"))
    island = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    sys.path.insert(0, island)
    dll = os.path.join(repo, "dist", "x64-win-rwdi", "PoseidonFormats.dll")
    if os.path.isfile(dll):
        os.environ.setdefault("POSEIDON_FORMATS_DLL", dll)
    import p3d_lib

    p3d_lib.load()
    if game and not p3d_lib.vfs_mounted():
        p3d_lib.vfs_mount(game)
    return p3d_lib


def _read_vfs(p3d_lib, model: str, folder: str) -> str | None:
    dll = p3d_lib.get()
    size = dll.pf_vfs_read(model.encode(), None, 0)
    if size <= 0:
        return None
    buf = (ctypes.c_uint8 * size)()
    dll.pf_vfs_read(model.encode(), buf, size)
    path = os.path.join(folder, os.path.basename(model))
    with open(path, "wb") as f:
        f.write(bytes(buf))
    return path


def _clear():
    bpy.ops.wm.read_homefile(use_empty=True)


def _image(p3d_lib, texture: str, out_dir: str):
    """A Blender image for a game texture, saved as PNG next to the blends."""
    stem = os.path.splitext(os.path.basename(texture))[0]
    png = os.path.join(out_dir, "textures", stem + ".png")
    img = bpy.data.images.get(stem)
    if img is not None:
        return img
    if not os.path.isfile(png):
        try:
            t = p3d_lib.VFSImage(texture)
            w, h, rgba = t.width, t.height, t.get_rgba()
            t.close()
        except Exception:
            return None
        os.makedirs(os.path.dirname(png), exist_ok=True)
        img = bpy.data.images.new(stem, width=w, height=h, alpha=True)
        px = [c / 255.0 for c in rgba]
        rows = [px[r * w * 4:(r + 1) * w * 4] for r in range(h)]
        img.pixels[:] = [v for row in reversed(rows) for v in row]
        img.filepath_raw = png
        img.file_format = "PNG"
        img.save()
        img.name = stem
        return img
    img = bpy.data.images.load(png)
    img.name = stem
    return img


def _material(name: str, img):
    mat = bpy.data.materials.get(name) or bpy.data.materials.new(name)
    mat.use_nodes = True
    if img is not None:
        nodes, links = mat.node_tree.nodes, mat.node_tree.links
        bsdf = next(n for n in nodes if n.type == "BSDF_PRINCIPLED")
        tex = nodes.new("ShaderNodeTexImage")
        tex.image = img
        links.new(tex.outputs["Color"], bsdf.inputs["Base Color"])
    return mat


def _mesh_from_model(p3d_lib, path: str, name: str, lift: float, out_dir: str, collection):
    """The model's first LOD as a mesh, in the game's frame about its centre, lifted so
    its ground point is at Z = 0."""
    m = p3d_lib.P3DModel(path)
    try:
        pts = m.get_vertices(0)
        faces = m.get_faces(0)
        uvs = m.get_uvs(0)
        mats = m.get_face_materials(0) if hasattr(m, "get_face_materials") else []
        textures = [m.material_texture(0, k) for k in range(m.material_count(0))]
    finally:
        m.close()
    verts = [(x, z, y + lift) for x, y, z in pts]
    mesh = bpy.data.meshes.new(name)
    # the axis swap mirrors the model: reverse each face so it still faces out
    mesh.from_pydata(verts, [], [tuple(reversed(f)) for f in faces])
    mesh.update()
    if uvs:
        layer = mesh.uv_layers.new(name="UVMap")
        for poly in mesh.polygons:
            for li, vi in zip(poly.loop_indices, poly.vertices):
                if vi < len(uvs):
                    u, v = uvs[vi]
                    layer.data[li].uv = (u, 1.0 - v)
    for t in textures:
        mesh.materials.append(_material(os.path.basename(t) or "untextured", _image(p3d_lib, t, out_dir) if t else None))
    if mats and textures:
        for poly, mi in zip(mesh.polygons, mats):
            poly.material_index = max(0, min(int(mi), len(textures) - 1))
    obj = bpy.data.objects.new(name, mesh)
    collection.objects.link(obj)
    return obj


def prepare(out_dir: str, repo: str, catalogue_path: str, generated: str | None, counts_path: str | None):
    p3d_lib = _setup(repo, os.path.join(repo, "packages", "CWA"))
    from gpisland import catalogue
    cat = catalogue.load(catalogue_path)
    counts = {}
    if counts_path and os.path.isfile(counts_path):
        for line in open(counts_path, encoding="utf-8").read().splitlines()[1:]:
            parts = line.split("\t")
            counts[parts[0]] = parts
    os.makedirs(out_dir, exist_ok=True)
    tmp = tempfile.mkdtemp(prefix="gp_found_")
    names = list(counts) if counts else sorted(cat)
    done = 0
    for name in names:
        b = cat.get(name)
        if b is None or math.isnan(b.centre_y):
            continue
        src = _read_vfs(p3d_lib, name, tmp)
        if src is None:
            print(f"[foundations] {name}: not in the game files")
            continue
        _clear()
        scene = bpy.context.scene
        stem = os.path.splitext(os.path.basename(name))[0].replace(" ", "_")
        building = bpy.data.collections.new("building (reference)")
        scene.collection.children.link(building)
        obj = _mesh_from_model(p3d_lib, src, stem, b.centre_y, out_dir, building)
        obj.hide_select = True
        for label, (x, z) in (("ground point (Z = 0 is the building's base)", (0.0, 0.0)),
                              ("door / way in", (b.door_x, b.door_z))):
            e = bpy.data.objects.new(label, None)
            e.empty_display_type = "ARROWS" if "ground" in label else "SINGLE_ARROW"
            e.empty_display_size = 1.5
            e.location = (x, z, 0.0)
            building.objects.link(e)
        if generated:
            gen = os.path.join(generated, stem + ".p3d")
            if os.path.isfile(gen):
                ref = bpy.data.collections.new("generated foundation (reference)")
                scene.collection.children.link(ref)
                g = _mesh_from_model(p3d_lib, gen, stem + "_generated_foundation", 0.0, out_dir, ref)
                g.hide_set(True)
                g.hide_render = True
        mine = bpy.data.collections.new("foundation")
        scene.collection.children.link(mine)
        _material("concrete", _image(p3d_lib, TEXTURE, out_dir)).use_fake_user = True  # kept for the foundation
        scene["gp_model"] = name
        bpy.ops.wm.save_as_mainfile(filepath=os.path.join(out_dir, stem + ".blend"))
        done += 1
    print(f"[foundations] wrote {done} blends to {out_dir}")


def _game_texture(mat) -> str:
    if mat is None or not mat.use_nodes:
        return TEXTURE
    for n in mat.node_tree.nodes:
        if n.type == "TEX_IMAGE" and n.image is not None:
            stem = os.path.splitext(os.path.basename(n.image.filepath or n.image.name))[0].lower()
            if stem in KNOWN_TEXTURES:
                return KNOWN_TEXTURES[stem]
    return TEXTURE


def export(folder: str, repo: str) -> None:
    """Each <model>.blend's "foundation" collection as <model>.p3d next to it."""
    _setup(repo)
    from gpisland import mlod

    done = 0
    for file in sorted(os.listdir(folder)):
        if not file.lower().endswith(".blend"):
            continue
        blend = os.path.join(folder, file)
        target = os.path.splitext(blend)[0] + ".p3d"
        if os.path.isfile(target) and os.path.getmtime(target) >= os.path.getmtime(blend):
            continue
        bpy.ops.wm.open_mainfile(filepath=blend)
        col = bpy.data.collections.get("foundation")
        objs = [o for o in (col.all_objects if col else []) if o.type == "MESH"]
        if not objs:
            continue
        visual = mlod.Lod(1.0, properties=[("autocenter", "0")])
        road = mlod.Lod(mlod.LOD_ROADWAY)
        lo, hi = [1e9] * 3, [-1e9] * 3
        depsgraph = bpy.context.evaluated_depsgraph_get()
        for o in objs:
            ev = o.evaluated_get(depsgraph)
            me = ev.to_mesh()
            bm = bmesh.new()
            bm.from_mesh(me)
            bm.transform(o.matrix_world)
            bm.normal_update()
            bmesh.ops.triangulate(bm, faces=[f for f in bm.faces if len(f.verts) > 4])
            uv = bm.loops.layers.uv.active
            base = len(visual.points)
            index = {}
            for v in bm.verts:
                index[v.index] = len(visual.points)
                p = (v.co.x, v.co.z, v.co.y)  # Blender (X, Y, Z) -> game (x, y, z)
                visual.points.append(p)
                for k in range(3):
                    lo[k], hi[k] = min(lo[k], p[k]), max(hi[k], p[k])
            for f in bm.faces:
                n = f.normal
                visual.normals.append((-n.x, -n.z, -n.y))  # stored pointing in, as on stock models
                ni = len(visual.normals) - 1
                tex = _game_texture(o.material_slots[f.material_index].material if o.material_slots else None)
                verts = []
                for loop in f.loops:
                    u, v = loop[uv].uv if uv else (0.0, 0.0)
                    verts.append((index[loop.vert.index], ni, u, 1.0 - v))
                visual.faces.append((tex, verts))
                if n.z > 0.7:  # walkable
                    road.points += [visual.points[index[l.vert.index]] for l in f.loops]
                    road.normals.append((0.0, -1.0, 0.0))
                    rb = len(road.points) - len(f.loops)
                    road.faces.append((tex, [(rb + i, len(road.normals) - 1, 0.0, 0.0) for i in range(len(f.loops))]))
            bm.free()
            ev.to_mesh_clear()
        geometry = mlod.Lod(mlod.LOD_GEOMETRY, properties=[("autocenter", "0")])
        mlod.box(geometry, lo, hi, component="Component01", mass=20000.0)
        view = mlod.Lod(mlod.LOD_VIEW_GEOMETRY)
        mlod.box(view, lo, hi, component="Component01")
        fire = mlod.Lod(mlod.LOD_FIRE_GEOMETRY)
        mlod.box(fire, lo, hi, component="Component01")
        lods = [visual, geometry, view, fire] + ([road] if road.faces else [])
        with open(target, "wb") as fh:
            fh.write(mlod.write(lods))
        print(f"[foundations] {file} -> {os.path.basename(target)} ({len(visual.faces)} faces, top {hi[1]:.2f} m, bottom {lo[1]:.2f} m)")
        done += 1
    print(f"[foundations] exported {done}")


def _main(argv):
    import argparse

    p = argparse.ArgumentParser(prog="foundations")
    sub = p.add_subparsers(dest="cmd", required=True)
    a = sub.add_parser("prepare")
    a.add_argument("--out", required=True)
    a.add_argument("--repo", required=True)
    a.add_argument("--catalogue", required=True)
    a.add_argument("--generated", default="")
    a.add_argument("--counts", default="")
    e = sub.add_parser("export")
    e.add_argument("--dir", required=True)
    e.add_argument("--repo", required=True)
    args = p.parse_args(argv)
    if args.cmd == "prepare":
        prepare(args.out, args.repo, args.catalogue, args.generated or None, args.counts or None)
    else:
        export(args.dir, args.repo)


if __name__ == "__main__" and "--" in sys.argv:
    _main(sys.argv[sys.argv.index("--") + 1:])

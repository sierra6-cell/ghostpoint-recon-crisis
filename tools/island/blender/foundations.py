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


def _game_texture(mat, paths: dict | None = None) -> str:
    """The game texture for a material: one named after a texture of the building (as the
    prepared blends name them, e.g. domek_zluty1.pac, also with Blender's .001 endings),
    or the concrete."""
    if mat is not None and paths:
        name = mat.name.lower()
        while name and name not in paths and "." in name[-4:]:
            name = name.rsplit(".", 1)[0]
        if name in paths:
            return paths[name]
    if mat is None or not mat.use_nodes:
        return TEXTURE
    for n in mat.node_tree.nodes:
        if n.type == "TEX_IMAGE" and n.image is not None:
            stem = os.path.splitext(os.path.basename(n.image.filepath or n.image.name))[0].lower()
            if stem in KNOWN_TEXTURES:
                return KNOWN_TEXTURES[stem]
    return TEXTURE


_OWN_FACES: list = []  # the building's unchanged faces (triangles, Blender world space), set per file
ON_FACE = 0.03  # metres: a hand-made face this close to the plane of one of the model's own lies on it
# (Yev 2026-11-26: faces 1-3 cm apart still flicker at a distance, at the barns' and houses' bases)
DUPLICATE = 0.03  # metres: two hand-made faces this close in one plane, overlapping, fight
LIFT = 0.04  # metres: a face partly over another is moved this far off it, along its normal


class _OwnFaces:
    """The building's own triangles, bucketed by 2 m squares, to find hand-made faces that
    lie on them."""

    def __init__(self, tris, tolerance: float | None = None):
        self.cells = {}
        self.tolerance = tolerance
        for t in tris:
            self.add(t)

    def add(self, t) -> None:
        n = _normal(t)
        if n is None:
            return
        x0, x1 = min(p[0] for p in t), max(p[0] for p in t)
        y0, y1 = min(p[1] for p in t), max(p[1] for p in t)
        for i in range(int(x0 // 2), int(x1 // 2) + 1):
            for j in range(int(y0 // 2), int(y1 // 2) + 1):
                self.cells.setdefault((i, j), []).append((t, n))

    def touches(self, pts) -> bool:
        """Partly over one of the faces: its middle or one of its corners lies on one."""
        n = _normal(pts)
        if n is None:
            return False
        tolerance = ON_FACE if self.tolerance is None else self.tolerance
        c = tuple(sum(p[k] for p in pts) / len(pts) for k in range(3))
        for q in [c] + list(pts):
            for t, m in self.cells.get((int(q[0] // 2), int(q[1] // 2)), ()):
                if (abs(n[0] * m[0] + n[1] * m[1] + n[2] * m[2]) >= 0.999
                        and abs(sum(m[k] * (c[k] - t[0][k]) for k in range(3))) <= tolerance and _inside(q, t, m, -0.01)):
                    return True
        return False

    def covers(self, pts) -> bool:
        tolerance = ON_FACE if self.tolerance is None else self.tolerance
        n = _normal(pts)
        if n is None:
            return False
        c = tuple(sum(p[k] for p in pts) / len(pts) for k in range(3))
        for t, m in self.cells.get((int(c[0] // 2), int(c[1] // 2)), ()):
            if abs(n[0] * m[0] + n[1] * m[1] + n[2] * m[2]) < 0.999:
                continue
            if abs(sum(m[k] * (c[k] - t[0][k]) for k in range(3))) > tolerance:
                continue
            # wholly on it: a face only partly over another keeps its own part (no hole)
            if all(_inside(p, t, m) for p in pts):
                return True
        return False


def _normal(pts):
    a, b, c = pts[0], pts[1], pts[2]
    u = [b[k] - a[k] for k in range(3)]
    v = [c[k] - a[k] for k in range(3)]
    n = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
    s = (n[0] ** 2 + n[1] ** 2 + n[2] ** 2) ** 0.5
    return None if s < 1e-9 else (n[0] / s, n[1] / s, n[2] / s)


def _inside(p, t, n, margin: float = 0.01) -> bool:
    """Whether p (on t's plane) is inside the convex face t, up to margin metres outside
    (a negative margin: that far inside, so a shared edge does not count)."""
    for i in range(len(t)):
        a, b = t[i], t[(i + 1) % len(t)]
        e = [b[k] - a[k] for k in range(3)]
        w = [p[k] - a[k] for k in range(3)]
        cr = (e[1] * w[2] - e[2] * w[1], e[2] * w[0] - e[0] * w[2], e[0] * w[1] - e[1] * w[0])
        length = sum(x * x for x in e) ** 0.5 or 1.0
        if (cr[0] * n[0] + cr[1] * n[1] + cr[2] * n[2]) / length < -margin:
            return False
    return True


def _added_to_building(reader, model: str, tmp: str):
    """What was added to the building's own mesh (a longer staircase drawn onto the house):
    the faces that are not in the game's model, as a new object; None if nothing was."""
    ref = next((o for o in bpy.data.objects if o.type == "MESH" and o.users_collection
                and o.users_collection[0].name == "building (reference)"), None)
    if ref is None or reader is None or not model:
        return None
    src = _read_vfs(reader, model, tmp)
    if src is None:
        return None
    m = reader.P3DModel(src)
    try:
        pts = m.get_vertices(0)
        faces = m.get_faces(0)
    finally:
        m.close()
    bm = bmesh.new()
    bm.from_mesh(ref.data)
    bm.transform(ref.matrix_world)
    if not pts or not bm.verts:
        bm.free()
        return None
    # The prepared blend holds the game model's vertices in the model's own order (vertex i
    # is model vertex i, lifted so the ground point is at 0) and its faces likewise. A face
    # is the model's own if its vertex numbers make one of the model's faces and none of
    # those vertices moved; anything else was added or changed by hand. Vertices added in
    # Blender come after the model's.
    import statistics

    bm.verts.ensure_lookup_table()
    n = min(len(pts), len(bm.verts))
    lift = statistics.median(bm.verts[i].co.z - pts[i][1] for i in range(n))
    moved = {i for i in range(n)
             if abs(bm.verts[i].co.x - pts[i][0]) > 0.001 or abs(bm.verts[i].co.y - pts[i][2]) > 0.001
             or abs(bm.verts[i].co.z - pts[i][1] - lift) > 0.001}
    stock = {frozenset(f) for f in faces}
    bmesh.ops.triangulate(bm, faces=[f for f in bm.faces if len(f.verts) > 3])
    old = [f for f in bm.faces
           if frozenset(v.index for v in f.verts) in stock and not any(v.index in moved for v in f.verts)]
    # the model's own faces, where they are: a hand-made face lying on one of them is a
    # copy of the house's surface and only fights with it (z-fighting)
    _OWN_FACES[:] = [[tuple(v.co) for v in f.verts] for f in old]
    if len(old) == len(bm.faces):
        bm.free()
        return None
    bmesh.ops.delete(bm, geom=old, context="FACES_ONLY")
    bmesh.ops.delete(bm, geom=[v for v in bm.verts if not v.link_faces], context="VERTS")
    mesh = bpy.data.meshes.new("added to the building")
    bm.to_mesh(mesh)
    bm.free()
    for slot in ref.material_slots:
        mesh.materials.append(slot.material)
    obj = bpy.data.objects.new("added to the building", mesh)
    bpy.context.scene.collection.objects.link(obj)
    print(f"[foundations] {model}: {len(mesh.polygons)} faces added to the building itself are exported with it")
    return obj


def export(folder: str, repo: str) -> None:
    """Each <model>.blend's "foundation" collection as <model>.p3d next to it."""
    sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))  # gpisland
    import json

    from gpisland import mlod

    reader = None
    try:  # the model reader, for the building's own texture paths (optional)
        reader = _setup(repo, os.path.join(repo, "packages", "CWA"))
    except Exception as e:
        print(f"[foundations] no model reader ({e}): parts textured like the building get the concrete")
    tmp = tempfile.mkdtemp(prefix="gp_export_")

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
        # meshes left outside the reference collections count too (e.g. in the Scene Collection)
        reference = {"building (reference)", "generated foundation (reference)"}
        objs += [o for o in bpy.context.scene.objects if o.type == "MESH" and o not in objs
                 and not any(c.name in reference for c in o.users_collection)]
        _OWN_FACES.clear()
        added_to_building = _added_to_building(reader, bpy.context.scene.get("gp_model", ""), tmp)
        if added_to_building is not None:
            objs.append(added_to_building)
        own = _OwnFaces(_OWN_FACES)
        on_own = 0
        drawn = _OwnFaces([], DUPLICATE)  # faces already exported: two hand-made pieces overlapping (Yev's
        twice = 0  # stodola2 steps) would fight too, so the first one is kept
        lifted = 0
        if not objs:
            continue
        paths = {}
        model = bpy.context.scene.get("gp_model", "")
        if reader is not None and model:
            src = _read_vfs(reader, model, tmp)
            if src:
                m = reader.P3DModel(src)
                try:
                    for k in range(m.material_count(0)):
                        t = m.material_texture(0, k)
                        if t:
                            paths[os.path.basename(t).lower()] = t
                finally:
                    m.close()
        visual = mlod.Lod(1.0, properties=[("autocenter", "0")])
        road = mlod.Lod(mlod.LOD_ROADWAY)
        pieces = []  # boxes for collision, view and fire geometry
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
                visual.points.append((v.co.x, v.co.z, v.co.y))  # Blender (X, Y, Z) -> game (x, y, z)
            # solid boxes: one under each walkable top (a step, the top of a block), down to
            # the object's bottom; an object with no top gets its outline's box
            bottom = min(p[1] for p in visual.points[base:]) if len(visual.points) > base else 0.0
            tops = set()
            for f in bm.faces:
                if f.normal.z > 0.99:  # level tops only: a ramp is walked on (roadway), not a block
                    vs = [visual.points[index[v.index]] for v in f.verts]
                    tops.add((round(min(q[0] for q in vs), 2), round(max(q[0] for q in vs), 2),
                              round(min(q[2] for q in vs), 2), round(max(q[2] for q in vs), 2),
                              round(max(q[1] for q in vs), 2)))
            for x0, x1, z0, z1, top in sorted(tops):
                if x1 - x0 > 0.05 and z1 - z0 > 0.05 and top - bottom > 0.05:
                    pieces.append(([x0, bottom, z0], [x1, top, z1]))
            if not tops and len(visual.points) > base:
                pts = visual.points[base:]
                pieces.append(([min(q[k] for q in pts) for k in range(3)], [max(q[k] for q in pts) for k in range(3)]))
            for f in bm.faces:
                corners = [tuple(v.co) for v in f.verts]
                if own.cells and own.covers(corners):
                    on_own += 1  # a copy of the house's own surface: the house draws it already
                    continue
                if drawn.covers(corners):
                    twice += 1
                    continue
                n = f.normal
                # partly over another hand-made face: lifted off it a little, on points of its own
                lift = (own.cells and own.touches(corners)) or drawn.touches(corners)
                drawn.add(corners)
                if lift:
                    lifted += 1
                visual.normals.append((-n.x, -n.z, -n.y))  # stored pointing in, as on stock models
                ni = len(visual.normals) - 1
                tex = _game_texture(o.material_slots[f.material_index].material if o.material_slots else None, paths)
                verts = []
                for loop in f.loops:
                    u, v = loop[uv].uv if uv else (0.0, 0.0)
                    p = index[loop.vert.index]
                    if lift:
                        q = visual.points[p]
                        visual.points.append((q[0] + n.x * LIFT, q[1] + n.z * LIFT, q[2] + n.y * LIFT))
                        p = len(visual.points) - 1
                    verts.append((p, ni, u, 1.0 - v))
                visual.faces.append((tex, verts))
                # and its back: hand-made faces may be wound either way (copied from a house,
                # extruded, flipped), and a face seen from its back is not drawn at all
                visual.normals.append((n.x, n.z, n.y))
                bi = len(visual.normals) - 1
                visual.faces.append((tex, [(p, bi, u, w) for p, _, u, w in reversed(verts)]))
                if n.z > 0.7:  # walkable
                    road.points += [visual.points[index[l.vert.index]] for l in f.loops]
                    road.normals.append((0.0, -1.0, 0.0))
                    rb = len(road.points) - len(f.loops)
                    road.faces.append((tex, [(rb + i, len(road.normals) - 1, 0.0, 0.0) for i in range(len(f.loops))]))
            bm.free()
            ev.to_mesh_clear()
        if not pieces or not visual.faces:
            print(f"[foundations] {file}: nothing solid in its foundation, skipped")
            continue
        geometry = mlod.Lod(mlod.LOD_GEOMETRY, properties=[("autocenter", "0")])
        view = mlod.Lod(mlod.LOD_VIEW_GEOMETRY)
        fire = mlod.Lod(mlod.LOD_FIRE_GEOMETRY)
        for k, (lo, hi) in enumerate(pieces, 1):
            comp = f"Component{k:02d}"
            mlod.box(geometry, lo, hi, component=comp, mass=20000.0 / len(pieces))
            mlod.box(view, lo, hi, component=comp)
            mlod.box(fire, lo, hi, component=comp)
        lo = [min(b[0][k] for b in pieces) for k in range(3)]
        hi = [max(b[1][k] for b in pieces) for k in range(3)]
        lods = [visual, geometry, view, fire] + ([road] if road.faces else [])
        with open(target, "wb") as fh:
            fh.write(mlod.write(lods))
        # does it have a block of its own (a top covering half the building), or is it only
        # steps and the like, to go on the building's own base?
        ref = [o for o in bpy.data.objects if o.type == "MESH" and o.users_collection
               and o.users_collection[0].name == "building (reference)"]
        block = True
        if ref:
            ws = [ref[0].matrix_world @ v.co for v in ref[0].data.vertices]
            area = (max(v.x for v in ws) - min(v.x for v in ws)) * (max(v.y for v in ws) - min(v.y for v in ws))
            # the tops at the foundation's top level, together (several blocks under an L-shaped house)
            top = max(b[1][1] for b in pieces)
            covered = sum((b[1][0] - b[0][0]) * (b[1][2] - b[0][2]) for b in pieces if b[1][1] >= top - 0.5)
            block = covered >= 0.5 * area
        with open(os.path.splitext(target)[0] + ".json", "w", encoding="utf-8") as fh:
            json.dump({"block": block, "pieces": len(pieces)}, fh)
        print(f"[foundations] {file} -> {os.path.basename(target)} ({len(visual.faces)} faces, {len(pieces)} solid boxes, "
              f"top {hi[1]:.2f} m, bottom {lo[1]:.2f} m, {'with its own block' if block else 'no block: goes on the building'}; "
              f"{on_own} faces left out lying on the house's own, {twice} lying on another hand-made face, "
              f"{lifted} lifted {LIFT * 1000:.0f} mm off one they partly cover)")
        done += 1
    print(f"[foundations] exported {done}")



def _entrances(p3d_lib, model: str, b, tmp: str):
    """The model's ways in (Paths LOD In1, In2...), grouped into doorways: points on the
    same wall within 3 m of each other. Each: (wall point x, z, outward x, z)."""
    path = _read_vfs(p3d_lib, model, tmp)
    m = p3d_lib.P3DModel(path)
    points = []
    try:
        for lod in range(m.lod_count):
            if abs(m.lod_resolution(lod) - 4e15) / 4e15 >= 0.01:
                continue
            verts = m.get_vertices(lod)
            for k in range(m.selection_count(lod)):
                name = m.selection_name(lod, k)
                if name.lower().startswith("in") and name[2:].isdigit():
                    sel = m.get_selection_vertices(lod, k)
                    if sel:
                        i = sel[0][0] if isinstance(sel[0], (list, tuple)) else sel[0]
                        points.append((verts[i][0], verts[i][2]))
    finally:
        m.close()
    doors = []
    for x, z in points:
        walls = [(abs(x - b.foot_x0), "x0"), (abs(x - b.foot_x1), "x1"), (abs(z - b.foot_z0), "z0"), (abs(z - b.foot_z1), "z1")]
        wall = min(walls)[1]
        along = z if wall in ("x0", "x1") else x
        for d in doors:
            if d[0] == wall and abs(d[1] - along) < 3.0:
                d[2].append(along)
                break
        else:
            doors.append([wall, along, [along]])
    out = []
    for wall, _, alongs in doors:
        c = sum(alongs) / len(alongs)
        if wall == "x0":
            out.append((b.foot_x0, c, -1.0, 0.0))
        elif wall == "x1":
            out.append((b.foot_x1, c, 1.0, 0.0))
        elif wall == "z0":
            out.append((c, b.foot_z0, 0.0, -1.0))
        else:
            out.append((c, b.foot_z1, 0.0, 1.0))
    return out


def adapt(folder: str, repo: str, catalogue_path: str, source: str, targets: list[str]) -> None:
    """Fit the foundation drawn in <source>.blend to other models: its main block (the
    object without "step" in its name) stretched from the source's ground floor to each
    target's, its steps kept their size and set under each of the target's doorways,
    facing out from the wall as they do on the source."""
    p3d_lib = _setup(repo, os.path.join(repo, "packages", "CWA"))
    from gpisland import catalogue

    cat = catalogue.load(catalogue_path)
    tmp = tempfile.mkdtemp(prefix="gp_adapt_")
    by_stem = {os.path.splitext(os.path.basename(k))[0].replace(" ", "_"): k for k in cat}
    src_model = by_stem[source]
    sb = cat[src_model]
    src_doors = _entrances(p3d_lib, src_model, sb, tmp)
    if not src_doors:
        raise SystemExit(f"{source} has no ways in to take the steps from")
    sx, sz, sux, suz = src_doors[0]
    src_blend = os.path.join(folder, source + ".blend")
    for stem in targets:
        model = by_stem[stem]
        b = cat[model]
        doors = _entrances(p3d_lib, model, b, tmp)
        blend = os.path.join(folder, stem + ".blend")
        bpy.ops.wm.open_mainfile(filepath=blend)
        col = bpy.data.collections["foundation"]
        for o in list(col.all_objects):
            bpy.data.objects.remove(o)
        with bpy.data.libraries.load(src_blend, link=False) as (data_from, data_to):
            data_to.objects = [n for n in data_from.objects if n in ("Foundation", "Steps") or n.lower().startswith(("foundation", "step"))]
        made = []
        for o in data_to.objects:
            if o is None or o.type != "MESH":
                continue
            o.data = o.data.copy()
            mw = o.matrix_basis.copy()  # appended objects have no world matrix until they are in a scene
            for v in o.data.vertices:
                w = mw @ v.co
                if "step" not in o.name.lower():
                    # stretch from the source's ground floor to this one's (Blender X = x, Y = z)
                    w.x = b.foot_x0 + (w.x - sb.foot_x0) / (sb.foot_x1 - sb.foot_x0) * (b.foot_x1 - b.foot_x0)
                    w.y = b.foot_z0 + (w.y - sb.foot_z0) / (sb.foot_z1 - sb.foot_z0) * (b.foot_z1 - b.foot_z0)
                v.co = w
            o.matrix_basis.identity()
            if "step" in o.name.lower():
                template = [v.co.copy() for v in o.data.vertices]
                o_mesh = o.data
                o.data = o_mesh  # the first doorway uses this object, more get copies
                for k, (dx, dz, ux, uz) in enumerate(doors):
                    target = o if k == 0 else bpy.data.objects.new(o.name + f".{k}", o_mesh.copy())
                    # turn the source's outward direction onto this doorway's
                    a = math.atan2(uz, ux) - math.atan2(suz, sux)
                    ca, sa = math.cos(a), math.sin(a)
                    for v, t in zip(target.data.vertices, template):
                        rx, rz = t.x - sx, t.y - sz
                        v.co.x = dx + rx * ca - rz * sa
                        v.co.y = dz + rx * sa + rz * ca
                        v.co.z = t.z
                    if k:
                        col.objects.link(target)
                        made.append(target)
                if not doors:
                    continue  # no way in: no steps
            col.objects.link(o)
            made.append(o)
        for o in made:
            o.data.update()
        bpy.context.scene["gp_adapted_from"] = f"adapted from {source} by Claude"
        note = bpy.data.texts.get("NOTE") or bpy.data.texts.new("NOTE")
        note.clear()
        note.write(f"Foundation adapted from {source} by Claude: its block stretched to this building's ground floor, "
                   f"its steps under each way in ({len(doors)}). Adjust freely; delete this note when it is yours.\n")
        bpy.ops.wm.save_mainfile()
        print(f"[foundations] adapted {source} -> {stem}: {len(doors)} doorway(s) with steps")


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
    d = sub.add_parser("adapt")
    d.add_argument("--dir", required=True)
    d.add_argument("--repo", required=True)
    d.add_argument("--catalogue", required=True)
    d.add_argument("--source", required=True)
    d.add_argument("targets", nargs="+")
    e = sub.add_parser("export")
    e.add_argument("--dir", required=True)
    e.add_argument("--repo", required=True)
    args = p.parse_args(argv)
    if args.cmd == "adapt":
        adapt(args.dir, args.repo, args.catalogue, args.source, args.targets)
        return
    if args.cmd == "prepare":
        prepare(args.out, args.repo, args.catalogue, args.generated or None, args.counts or None)
    else:
        export(args.dir, args.repo)


if __name__ == "__main__" and "--" in sys.argv:
    _main(sys.argv[sys.argv.index("--") + 1:])

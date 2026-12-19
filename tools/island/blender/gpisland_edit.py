"""Edit an enlarged island's objects in Blender.

As an add-on (View3D sidebar > Island): set the island file, the edits file and the
area, press "Load island area", move, rotate, delete or duplicate objects (Shift+D, also
from the "Island library" collection), then press "Save edits". The island build applies
the edits file after every rebuild (`gpisland enlarge --edits`).

As a script (what `gpisland blender-export` and `blender-import` run):
    blender -b --factory-startup --python gpisland_edit.py -- export --island X.wrp --at X Z --size S --out area.blend [...]
    blender -b area.blend --python gpisland_edit.py -- save [--edits edits.json]

Models are read from the game's archives with the P3D importer add-on
(apps/tools/BlenderAddon) and shown as instances; a model it can't read is a box of the
model's size, named after it. The engine is Y-up; Blender is Z-up: a matrix goes across
as S M S, with S swapping Y and Z, as the importer does.
"""

bl_info = {
    "name": "Ghostpoint island editor",
    "author": "Ghostpoint Recon Crisis",
    "version": (1, 0, 0),
    "blender": (4, 0, 0),
    "location": "View3D > Sidebar > Island",
    "description": "Move, add and delete objects of an island built with tools/island",
    "category": "Import-Export",
}

import json
import math
import os
import sys
import tempfile
import uuid

import bpy
from mathutils import Matrix

S = Matrix(((1, 0, 0, 0), (0, 0, 1, 0), (0, 1, 0, 0), (0, 0, 0, 1)))
AREA = "Island area"
LIBRARY = "Island library"
MODELS = "Island models"
SKIP_KINDS = ("bush",)  # too many and too small to be worth moving


def _repo(scene) -> str:
    """The repository folder (tools/island and apps/tools/BlenderAddon live in it)."""
    root = bpy.path.abspath(scene.gp_repo) if scene.gp_repo else ""
    if not root:
        here = os.path.dirname(os.path.abspath(__file__))
        if os.path.isdir(os.path.join(here, "..", "gpisland")):
            root = os.path.normpath(os.path.join(here, "..", "..", ".."))
    return root


def _gpisland(scene):
    path = os.path.join(_repo(scene), "tools", "island")
    if path not in sys.path:
        sys.path.insert(0, path)
    import gpisland.classify
    import gpisland.edits
    import gpisland.wrp

    return gpisland


def engine_to_blender(m, offset=(0.0, 0.0, 0.0)) -> Matrix:
    """An engine matrix as a Blender one. The loaded area is shifted by `offset` (engine
    x, y, z of its centre) so that it sits at Blender's origin."""
    ox, oy, oz = offset
    r = Matrix(((m[0], m[3], m[6], m[9] - ox), (m[1], m[4], m[7], m[10] - oy), (m[2], m[5], m[8], m[11] - oz), (0, 0, 0, 1)))
    return S @ r @ S


def blender_to_engine(b: Matrix, offset=(0.0, 0.0, 0.0)) -> list[float]:
    r = S @ b @ S
    ox, oy, oz = offset
    return [r[0][0], r[1][0], r[2][0], r[0][1], r[1][1], r[2][1], r[0][2], r[1][2], r[2][2], r[0][3] + ox, r[1][3] + oy, r[2][3] + oz]


def _offset(scene) -> tuple[float, float, float]:
    return tuple(json.loads(scene.get("gp_offset", "[0, 0, 0]")))


def _hide_sources() -> None:
    """The models' own copies are only there to be instanced: keep them out of the view
    (excluded from every view layer), and take out Blender's default cube."""
    store = bpy.data.collections.get(MODELS)
    for scene in bpy.data.scenes:
        for layer in scene.view_layers:
            def walk(lc):
                for child in lc.children:
                    if child.collection == store:
                        child.exclude = True
                    else:
                        walk(child)

            walk(layer.layer_collection)
    cube = bpy.data.objects.get("Cube")
    if cube is not None and cube.type == "MESH" and len(cube.data.vertices) == 8 and "gp_model" not in cube:
        bpy.data.objects.remove(cube)


PAINTABLE = ("pol", "zbh", "o\\beton.pac")  # field, Morton's paving, the Resistance concrete slabs
NAMES = {"tn": "grass", "pl": "forest floor", "sz": "sand", "ps": "sea bed", "st": "rock", "ss": "gravel",
         "sp": "dry grass", "tv": "meadow", "pol": "field", "zbh": "paving (Morton)", "o\\beton.pac": "concrete slabs",
         "rwr": "runway", "rw5": "runway", "rwn": "runway end", "rwb": "runway", "rwe": "runway", "rw1": "runway",
         "rw2": "runway", "rw3": "runway", "me1": "town ground", "bpl": "yard", "hlp": "helipad"}
COLOURS = {"tn": (0.36, 0.48, 0.22), "pl": (0.16, 0.28, 0.13), "sz": (0.86, 0.78, 0.55), "ps": (0.42, 0.40, 0.33),
           "st": (0.52, 0.50, 0.46), "ss": (0.70, 0.66, 0.52), "sp": (0.62, 0.60, 0.40), "tv": (0.30, 0.52, 0.30),
           "pol": (0.70, 0.62, 0.30), "zbh": (0.48, 0.42, 0.33), "o\\beton.pac": (0.62, 0.62, 0.62)}


def ground_key(isl, tiles, t, groundlib) -> str:
    """A square's ground type: its base type (for a border tile, the commonest corner), or
    its own texture's name."""
    c = tiles.corners(t)
    if c is not None:
        from collections import Counter

        return Counter(c).most_common(1)[0][0]
    name = isl.textures[t] if 0 <= t < len(isl.textures) else ""
    stem = groundlib.stem(name)
    return name.lower() if "\\" in name and not name.lower().startswith(("eden\\", "landtext\\")) else stem


def _ground_material(key, isl, groundlib, importer):
    name = f"ground: {NAMES.get(key, key)} [{key}]"
    mat = bpy.data.materials.get(name)
    if mat is not None:
        return mat
    mat = bpy.data.materials.new(name)
    mat["gp_ground"] = key
    colour = COLOURS.get(key, (0.75, 0.3, 0.3) if key.startswith("rw") else (0.55, 0.5, 0.45))
    mat.diffuse_color = (*colour, 1.0)
    # the game's own texture for the material preview, where it can be read
    path = next((t for t in isl.textures if t and (groundlib.stem(t) == key or t.lower() == key)), key if "\\" in key else None)
    if path and importer.p3d is not None:
        try:
            import_p3d, _ = importer.p3d
            img = import_p3d._load_paa_as_blender_image(None, os.path.basename(path), vfs_path=path)
            if img is not None:
                mat.use_nodes = True
                nodes, links = mat.node_tree.nodes, mat.node_tree.links
                bsdf = next(nd for nd in nodes if nd.type == "BSDF_PRINCIPLED")
                tex = nodes.new("ShaderNodeTexImage")
                tex.image = img
                links.new(tex.outputs["Color"], bsdf.inputs["Base Color"])
        except Exception as e:
            print(f"[island] texture {path}: {e}")
    return mat


def _frame(scene, size: float) -> None:
    """Every 3D view: see far enough, and look at the loaded area."""
    for screen in bpy.data.screens:
        for area in screen.areas:
            for space in area.spaces:
                if space.type != "VIEW_3D":
                    continue
                space.clip_start = 0.1
                space.clip_end = max(5000.0, size * 4)
                r3d = space.region_3d
                if r3d is not None:
                    r3d.view_location = (0.0, 0.0, 0.0)
                    r3d.view_distance = size * 1.1


# ---------------------------------------------------------------- models


class _Importer:
    """Imports each model once, as a collection to instance."""

    def __init__(self, scene, sizes: dict):
        self.scene = scene
        self.sizes = sizes
        self.store = bpy.data.collections.get(MODELS) or bpy.data.collections.new(MODELS)
        if self.store.name not in scene.collection.children:
            scene.collection.children.link(self.store)
        self._exclude(self.store)
        self.cache = {c["gp_model"]: c for c in self.store.children if "gp_model" in c}
        self.p3d = None
        self.game = bpy.path.abspath(scene.gp_game) if scene.gp_game else ""
        try:
            addon = os.path.join(_repo(scene), "apps", "tools", "BlenderAddon")
            if addon not in sys.path:
                sys.path.insert(0, addon)
            dll = os.path.join(_repo(scene), "dist", "x64-win-rwdi", "PoseidonFormats.dll")
            if os.path.isfile(dll):
                os.environ.setdefault("POSEIDON_FORMATS_DLL", dll)
            from io_import_p3d import import_p3d, p3d_lib

            p3d_lib.load()
            if self.game and not p3d_lib.vfs_mounted():
                p3d_lib.vfs_mount(self.game)
            self.p3d = (import_p3d, p3d_lib)
        except Exception as e:  # no importer: boxes only
            print(f"[island] model importer not available ({e}); using boxes")

    def _exclude(self, col):
        def walk(lc):
            for child in lc.children:
                if child.collection == col:
                    child.exclude = True
                    return True
                if walk(child):
                    return True
            return False

        walk(bpy.context.view_layer.layer_collection)

    def collection(self, model: str):
        if model in self.cache:
            return self.cache[model]
        col = self._import(model) or self._box(model)
        col["gp_model"] = model
        if col.name not in self.store.children:
            self.store.children.link(col)
        if col.name in bpy.context.scene.collection.children:
            bpy.context.scene.collection.children.unlink(col)
        self.cache[model] = col
        return col

    def _import(self, model: str):
        if self.p3d is None:
            return None
        import_p3d, p3d_lib = self.p3d
        from ctypes import c_uint8

        dll = p3d_lib.get()
        path = model.encode("utf-8")
        size = dll.pf_vfs_read(path, None, 0)
        if size <= 0:
            return None
        buf = (c_uint8 * size)()
        dll.pf_vfs_read(path, buf, size)
        folder = tempfile.mkdtemp(prefix="gp_island_")
        file = os.path.join(folder, os.path.basename(model))
        with open(file, "wb") as f:
            f.write(bytes(buf))
        before = set(bpy.data.collections.keys())
        options = {"lod_filter": "FIRST", "max_lod_resolution": 1e30, "import_materials": True, "import_normals": True,
                   "import_selections": False, "import_proxies": False, "import_properties": False, "game_data_dir": self.game}
        try:
            result = import_p3d.do_import(bpy.context, file, options)
        except Exception as e:
            print(f"[island] {model}: {e}")
            return None
        made = [bpy.data.collections[n] for n in set(bpy.data.collections.keys()) - before]
        if "FINISHED" not in result or not made:
            return None
        return next((c for c in made if c.name in bpy.context.scene.collection.children), made[0])

    def _box(self, model: str):
        w, d, h = self.sizes.get(model, (1.0, 1.0, 1.0))
        name = os.path.splitext(os.path.basename(model))[0]
        mesh = bpy.data.meshes.new(name)
        x, y, z = w / 2, d / 2, h / 2
        verts = [(sx * x, sy * y, sz * z) for sx in (-1, 1) for sy in (-1, 1) for sz in (-1, 1)]
        faces = [(0, 1, 3, 2), (4, 6, 7, 5), (0, 4, 5, 1), (2, 3, 7, 6), (0, 2, 6, 4), (1, 5, 7, 3)]
        mesh.from_pydata(verts, [], faces)
        obj = bpy.data.objects.new(name, mesh)
        obj.display_type = "WIRE"
        col = bpy.data.collections.new(name)
        col.objects.link(obj)
        bpy.context.scene.collection.children.link(col)
        return col


# ---------------------------------------------------------------- load


def load_area(scene) -> str:
    gp = _gpisland(scene)
    island_path = bpy.path.abspath(scene.gp_island)
    isl = gp.wrp.read(island_path)
    cls = gp.classify.Classifier()
    cx, cz, half = scene.gp_x, scene.gp_z, scene.gp_size / 2
    g = 50.0
    offset = (cx, round(isl.height_at(cx, cz, g), 2), cz)  # the area's centre is Blender's origin
    scene["gp_offset"] = json.dumps(offset)
    sizes = {}
    if scene.gp_catalogue:
        import gpisland.catalogue as catalogue

        for b in catalogue.load(bpy.path.abspath(scene.gp_catalogue)).values():
            sizes[b.model] = (b.width, b.depth, b.height)
    for name in (AREA, LIBRARY):
        old = bpy.data.collections.get(name)
        if old:
            for o in list(old.objects):
                bpy.data.objects.remove(o)
            bpy.data.collections.remove(old)
    area = bpy.data.collections.new(AREA)
    library = bpy.data.collections.new(LIBRARY)
    scene.collection.children.link(area)
    scene.collection.children.link(library)
    # the ground
    x0, x1 = max(int((cx - half) // g), 0), min(int((cx + half) // g) + 1, isl.grid - 1)
    z0, z1 = max(int((cz - half) // g), 0), min(int((cz + half) // g) + 1, isl.grid - 1)
    verts = [(x * g - offset[0], z * g - offset[2], isl.h(x, z) - offset[1]) for z in range(z0, z1 + 1) for x in range(x0, x1 + 1)]
    nx = x1 - x0 + 1
    faces = [(j * nx + i, j * nx + i + 1, (j + 1) * nx + i + 1, (j + 1) * nx + i) for j in range(z1 - z0) for i in range(nx - 1)]
    mesh = bpy.data.meshes.new("Island ground")
    mesh.from_pydata(verts, [], faces)
    importer = _Importer(scene, sizes)
    # each 50 m square shows its ground type, so it can be painted
    import gpisland.ground as groundlib

    tiles = groundlib.Tiles(isl.textures)
    keys = []
    for j in range(z1 - z0):
        for i in range(nx - 1):
            keys.append(ground_key(isl, tiles, isl.t(x0 + i, z0 + j), groundlib))
    palette = sorted({c[0] for c in tiles.by_corners if len(set(c)) == 1}) + [k for k in PAINTABLE if k not in keys] + sorted(set(keys))
    palette = list(dict.fromkeys(palette))
    scene["gp_palette"] = json.dumps(palette)
    slot = {}
    for k in palette:
        mesh.materials.append(_ground_material(k, isl, groundlib, importer))
        slot[k] = len(mesh.materials) - 1
    uv = mesh.uv_layers.new(name="cells")
    for f, poly in enumerate(mesh.polygons):
        poly.material_index = slot[keys[f]]
        for corner, li in zip(((0, 0), (1, 0), (1, 1), (0, 1)), poly.loop_indices):
            uv.data[li].uv = corner
    ground = bpy.data.objects.new("Island ground", mesh)
    ground.lock_location = ground.lock_rotation = ground.lock_scale = (True, True, True)
    ground["gp_cells"] = json.dumps({"x0": x0, "z0": z0, "w": nx - 1, "h": z1 - z0, "keys": keys})
    area.objects.link(ground)
    # the objects
    loaded = []
    for o in isl.objects:
        if abs(o.x - cx) > half or abs(o.z - cz) > half or cls.kind(o.name) in SKIP_KINDS:
            continue
        model = o.name.lower()
        inst = bpy.data.objects.new(os.path.splitext(os.path.basename(model))[0], None)
        inst.instance_type = "COLLECTION"
        inst.instance_collection = importer.collection(model)
        inst.matrix_world = engine_to_blender(o.matrix, offset)
        area.objects.link(inst)
        inst["gp_id"] = o.id
        inst["gp_model"] = model
        inst["gp_name"] = inst.name
        inst["gp_matrix"] = json.dumps([round(v, 4) for v in o.matrix])
        # what Blender made of it: a forest block's slanted (sheared) matrix can't be held
        # exactly, so an untouched block is compared with this, not with the island's matrix
        inst["gp_seen"] = json.dumps([round(v, 4) for v in blender_to_engine(inst.matrix_world, offset)])
        loaded.append([o.id, model, round(o.x, 3), round(o.z, 3)])
    # a library to duplicate from: every model in the area, plus the catalogue's houses
    models = sorted({m for _, m, _, _ in loaded} | {m for m in sizes if "hous" in m or m.startswith("data3d\\dum")})
    for k, model in enumerate(models):
        inst = bpy.data.objects.new("lib " + os.path.splitext(os.path.basename(model))[0], None)
        inst.instance_type = "COLLECTION"
        inst.instance_collection = importer.collection(model)
        lx, lz = cx - half + (k % 20) * 25.0, cz + half + 60.0 + (k // 20) * 30.0
        inst.matrix_world = engine_to_blender([1, 0, 0, 0, 1, 0, 0, 0, 1, lx, offset[1], lz], offset)
        library.objects.link(inst)
        inst["gp_model"] = model
        inst["gp_name"] = inst.name
        inst["gp_library"] = 1
    scene["gp_loaded"] = json.dumps(loaded)
    scene["gp_session"] = uuid.uuid4().hex
    _hide_sources()
    _frame(scene, scene.gp_size)
    return f"loaded {len(loaded)} objects and {len(models)} library models"


# ---------------------------------------------------------------- save


def save_edits(scene, edits_path: str | None = None) -> str:
    gp = _gpisland(scene)
    path = bpy.path.abspath(edits_path or scene.gp_edits)
    isl = gp.wrp.read(bpy.path.abspath(scene.gp_island))
    data = gp.edits.load(path)
    session = scene.get("gp_session", "")
    data["new"] = [e for e in data["new"] if e.get("session") != session]
    loaded = {row[0]: row for row in json.loads(scene.get("gp_loaded", "[]"))}
    seen = set()
    moved = added = deleted = 0
    offset = _offset(scene)
    for obj in scene.objects:
        if "gp_model" not in obj:
            continue
        original = obj.name == obj.get("gp_name") and "gp_id" in obj
        if obj.get("gp_library") and obj.name == obj.get("gp_name"):
            continue
        m = blender_to_engine(obj.matrix_world, offset)
        ground = isl.height_at(m[9], m[11], 50.0)
        if original:
            oid = int(obj["gp_id"])
            seen.add(oid)
            before = json.loads(obj["gp_matrix"])
            seen_as = json.loads(obj["gp_seen"]) if "gp_seen" in obj else before
            if max(abs(a - b) for a, b in zip(m, seen_as)) > 1e-3:
                gp.edits.record_move(data, oid, obj["gp_model"], (before[9], before[11]), m, ground)
                moved += 1
        else:
            gp.edits.record_new(data, obj["gp_model"], m, ground)
            data["new"][-1]["session"] = session
            added += 1
    for oid, row in loaded.items():
        if oid not in seen:
            gp.edits.record_delete(data, oid, row[1], (row[2], row[3]))
            deleted += 1
    painted, raised = _save_ground(scene, isl, data, offset)
    gp.edits.save(data, path)
    return f"saved {path}: {moved} moved, {deleted} deleted, {added} added, {painted} squares painted, {raised} heights changed"


def _save_ground(scene, isl, data, offset) -> tuple[int, int]:
    """Squares whose ground type was changed, and grid points that were raised or lowered."""
    ground = bpy.data.objects.get("Island ground")
    if ground is None or "gp_cells" not in ground:
        return 0, 0
    if ground.mode == "EDIT":
        ground.update_from_editmode()
    info = json.loads(ground["gp_cells"])
    x0, z0, w = info["x0"], info["z0"], info["w"]
    painted = 0
    for f, poly in enumerate(ground.data.polygons):
        mat = ground.data.materials[poly.material_index]
        key = mat.get("gp_ground") if mat else None
        cell = f"{x0 + f % w},{z0 + f // w}"
        if key and key != info["keys"][f]:
            data["ground"][cell] = key
            painted += 1
    raised = 0
    nx = w + 1
    for k, v in enumerate(ground.data.vertices):
        i, j = x0 + k % nx, z0 + k // nx
        h = v.co.z + offset[1]
        if abs(h - isl.h(i, j)) > 0.05:
            data["heights"][f"{i},{j}"] = round(h, 3)
            raised += 1
    return painted, raised


_PALETTE = []  # Blender needs the list kept alive between calls


def _palette_items(self, context):
    keys = json.loads(context.scene.get("gp_palette", "[]")) if context and context.scene else []
    items = [(k, f"{NAMES.get(k, k)} [{k}]", "") for k in keys] or [("tn", "grass [tn]", "")]
    if items != _PALETTE:
        _PALETTE[:] = items
    return _PALETTE


class GP_OT_paint(bpy.types.Operator):
    """Give the selected squares of the ground (Edit Mode, face select) the chosen ground type"""

    bl_idname = "gpisland.paint"
    bl_label = "Paint selected squares"

    def execute(self, context):
        import bmesh

        ground = bpy.data.objects.get("Island ground")
        if ground is None or ground.mode != "EDIT":
            self.report({"ERROR"}, "Select squares of 'Island ground' in Edit Mode (Tab, then face select) first")
            return {"CANCELLED"}
        key = context.scene.gp_ground_type
        slot = next((i for i, m in enumerate(ground.data.materials) if m and m.get("gp_ground") == key), None)
        if slot is None:
            self.report({"ERROR"}, f"No material for {key}: load the area again")
            return {"CANCELLED"}
        bm = bmesh.from_edit_mesh(ground.data)
        n = 0
        for face in bm.faces:
            if face.select:
                face.material_index = slot
                n += 1
        bmesh.update_edit_mesh(ground.data)
        self.report({"INFO"}, f"{n} squares are now {NAMES.get(key, key)}")
        return {"FINISHED"}


# ---------------------------------------------------------------- the panel


class GP_OT_load_area(bpy.types.Operator):
    bl_idname = "gpisland.load_area"
    bl_label = "Load island area"

    def execute(self, context):
        try:
            self.report({"INFO"}, load_area(context.scene))
        except Exception as e:
            self.report({"ERROR"}, f"Loading failed: {e}")
            return {"CANCELLED"}
        return {"FINISHED"}


class GP_OT_save_edits(bpy.types.Operator):
    bl_idname = "gpisland.save_edits"
    bl_label = "Save edits"

    def execute(self, context):
        try:
            self.report({"INFO"}, save_edits(context.scene))
        except Exception as e:
            self.report({"ERROR"}, f"Saving failed: {e}")
            return {"CANCELLED"}
        return {"FINISHED"}


class GP_PT_island(bpy.types.Panel):
    bl_label = "Island"
    bl_space_type = "VIEW_3D"
    bl_region_type = "UI"
    bl_category = "Island"

    def draw(self, context):
        s = context.scene
        col = self.layout.column()
        for prop in ("gp_island", "gp_edits", "gp_game", "gp_catalogue", "gp_repo", "gp_x", "gp_z", "gp_size"):  # where
            col.prop(s, prop)
        col.operator("gpisland.load_area")
        col.separator()
        col.label(text="Ground: select squares of Island ground in Edit Mode")
        col.prop(s, "gp_ground_type")
        col.operator("gpisland.paint")
        col.separator()
        col.operator("gpisland.save_edits")


PROPS = {
    "gp_ground_type": bpy.props.EnumProperty(name="Ground type", items=_palette_items),
    "gp_island": bpy.props.StringProperty(name="Island file", subtype="FILE_PATH"),
    "gp_edits": bpy.props.StringProperty(name="Edits file", subtype="FILE_PATH"),
    "gp_game": bpy.props.StringProperty(name="Game folder", subtype="DIR_PATH"),
    "gp_catalogue": bpy.props.StringProperty(name="Building catalogue", subtype="FILE_PATH"),
    "gp_repo": bpy.props.StringProperty(name="Repository", subtype="DIR_PATH"),
    "gp_x": bpy.props.FloatProperty(name="Centre X (east)", default=8600.0),
    "gp_z": bpy.props.FloatProperty(name="Centre Z (north)", default=10600.0),
    "gp_size": bpy.props.FloatProperty(name="Size (m)", default=600.0, min=50.0, max=4000.0),
}
CLASSES = (GP_OT_load_area, GP_OT_save_edits, GP_OT_paint, GP_PT_island)


def register():
    for name, prop in PROPS.items():
        setattr(bpy.types.Scene, name, prop)
    for c in CLASSES:
        bpy.utils.register_class(c)


def unregister():
    for c in reversed(CLASSES):
        bpy.utils.unregister_class(c)
    for name in PROPS:
        delattr(bpy.types.Scene, name)


# ---------------------------------------------------------------- run as a script


def _render(scene, path: str) -> None:
    """A picture of the loaded area from above at an angle (workbench, no lighting setup)."""
    size = scene.gp_size
    cam = bpy.data.objects.get("gp_check_camera")
    if cam is None:
        cam = bpy.data.objects.new("gp_check_camera", bpy.data.cameras.new("gp_check_camera"))
        scene.collection.objects.link(cam)
    cam.data.clip_end = size * 6
    cam.location = (0.0, -size * 0.9, size * 0.7)
    cam.rotation_euler = (math.radians(52), 0.0, 0.0)
    scene.camera = cam
    scene.render.engine = "BLENDER_WORKBENCH"
    scene.render.resolution_x, scene.render.resolution_y = 1280, 800
    scene.render.filepath = path
    bpy.ops.render.render(write_still=True)


def _main(argv):
    import argparse

    p = argparse.ArgumentParser(prog="gpisland_edit")
    sub = p.add_subparsers(dest="cmd", required=True)
    e = sub.add_parser("export")
    e.add_argument("--island", required=True)
    e.add_argument("--at", nargs=2, type=float, required=True)
    e.add_argument("--size", type=float, default=600.0)
    e.add_argument("--out", required=True)
    e.add_argument("--edits", default="")
    e.add_argument("--game", default="")
    e.add_argument("--catalogue", default="")
    e.add_argument("--repo", default="")
    r = sub.add_parser("render")
    r.add_argument("--out", required=True)
    s = sub.add_parser("save")
    s.add_argument("--edits", default="")
    s.add_argument("--script", default="", help="a Python file to run on the scene first (for tests)")
    a = p.parse_args(argv)
    register()
    scene = bpy.context.scene
    if a.cmd == "export":
        scene.gp_island, scene.gp_edits, scene.gp_game = a.island, a.edits, a.game
        scene.gp_catalogue, scene.gp_repo = a.catalogue, a.repo
        scene.gp_x, scene.gp_z, scene.gp_size = a.at[0], a.at[1], a.size
        print("[island]", load_area(scene))
        bpy.ops.wm.save_as_mainfile(filepath=os.path.abspath(a.out))
        print("[island] wrote", a.out)
    elif a.cmd == "render":
        _render(scene, a.out)
    else:
        if a.script:
            exec(compile(open(a.script, encoding="utf-8").read(), a.script, "exec"), {"bpy": bpy, "scene": scene})
        print("[island]", save_edits(scene, a.edits or None))


if __name__ == "__main__":
    if "--" in sys.argv:
        _main(sys.argv[sys.argv.index("--") + 1 :])
    else:
        register()

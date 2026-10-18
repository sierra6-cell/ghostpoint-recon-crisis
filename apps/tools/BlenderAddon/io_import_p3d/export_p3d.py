"""Export Blender meshes as an editable (MLOD) P3D model.

The exact inverse of import_p3d: every mesh object is one LOD (objects that
share a resolution are merged), its proxy children become proxy triangles, and
coordinates, winding and UVs are turned back the way the importer turned them.
"""

import os

import bmesh
import bpy
from bpy.props import BoolProperty, StringProperty
from bpy_extras.io_utils import ExportHelper

from . import mlod

FF_FLATLIGHT = 0x200000

# Custom properties the importer and exporter use themselves; every other
# cwr_<name> property on a LOD object is written as a named property.
_INTERNAL_KEYS = {
    "cwr_lod_index",
    "cwr_lod_resolution",
    "cwr_format",
    "cwr_center_offset",
    "cwr_has_noshadow_faces",
    "cwr_nolight_face_count",
    "cwr_mass",
    "cwr_proxy_path",
    "cwr_proxy_selection",
}


# Blender: X=right, Y=forward, Z=up → CWR: X=right, Y=up, Z=forward
def _to_cwr(v):
    return (v[0], v[2], v[1])


def _is_proxy(obj):
    return "cwr_proxy_path" in obj or "cwr_proxy_selection" in obj


def _proxy_selection_name(obj):
    name = obj.get("cwr_proxy_selection", "")
    if name:
        return name
    path = obj.get("cwr_proxy_path", "")
    if not path.startswith("proxy:"):
        path = "proxy:" + path
    if "." not in os.path.basename(path.replace("\\", "/")):
        path += ".01"
    return path


def _texture_path(mat, texture_folder):
    """Game path of a material's texture: the imported path, else the image's name as .paa."""
    if mat is None:
        return ""
    tex = mat.get("cwr_texture", "")
    if tex:
        return tex
    if mat.node_tree:
        for node in mat.node_tree.nodes:
            if node.type == "TEX_IMAGE" and node.image:
                src = node.image.filepath or node.image.name
                stem = os.path.splitext(os.path.basename(bpy.path.abspath(src).replace("\\", "/")))[0]
                folder = texture_folder.strip("\\/").replace("/", "\\")
                return f"{folder}\\{stem}.paa" if folder else f"{stem}.paa"
    return ""


def _evaluated_mesh(obj, depsgraph, apply_modifiers):
    """Triangulated-where-needed copy of the object's mesh (faces of 3 or 4 corners)."""
    src = obj.evaluated_get(depsgraph) if apply_modifiers else obj
    mesh = bpy.data.meshes.new_from_object(src, preserve_all_data_layers=True, depsgraph=depsgraph)
    ngons = [p.index for p in mesh.polygons if len(p.vertices) > 4]
    if ngons:
        bm = bmesh.new()
        bm.from_mesh(mesh)
        bm.faces.ensure_lookup_table()
        bmesh.ops.triangulate(bm, faces=[bm.faces[i] for i in ngons])
        bm.to_mesh(mesh)
        bm.free()
    return mesh


class _LodBuilder:
    """Collects points, normals, faces and selections of one LOD from several meshes."""

    def __init__(self, resolution):
        self.lod = mlod.Lod(resolution=resolution)
        self._point_keys = {}
        self._normal_keys = {}
        self._point_groups = []  # per point: {selection name: weight}
        self._face_points = []  # per face: point indices
        self._face_selections = []  # per face: names it belongs to regardless of points (proxies)
        self._properties = {}
        self._mass = []
        self._has_mass = False

    def _point(self, co, groups):
        # Weld corners the importer split at UV/normal seams back into one
        # point, so closed geometry LOD components stay closed.
        key = (round(co[0], 6), round(co[1], 6), round(co[2], 6), tuple(sorted(groups.items())))
        index = self._point_keys.get(key)
        if index is None:
            index = len(self.lod.points)
            self._point_keys[key] = index
            self.lod.points.append((co[0], co[1], co[2], 0))
            self._point_groups.append(dict(groups))
            self._mass.append(0.0)
        return index

    def _normal(self, n):
        key = (round(n[0], 5), round(n[1], 5), round(n[2], 5))
        index = self._normal_keys.get(key)
        if index is None:
            index = len(self.lod.normals)
            self._normal_keys[key] = index
            self.lod.normals.append(key)
        return index

    def add_mesh(self, obj, mesh, matrix, offset, texture_folder, forced_selection=None):
        groups_by_index = {vg.index: vg.name for vg in obj.vertex_groups}
        uv_layer = mesh.uv_layers.active
        flags_attr = mesh.attributes.get("cwr_face_flags")
        if flags_attr and (flags_attr.domain != "FACE" or flags_attr.data_type != "INT"):
            flags_attr = None
        corner_normals = mesh.corner_normals

        vertex_points = {}
        first_point = len(self.lod.points)
        for v in mesh.vertices:
            co = _to_cwr(matrix @ v.co)
            co = (co[0] + offset[0], co[1] + offset[1], co[2] + offset[2])
            groups = {}
            for g in v.groups:
                name = groups_by_index.get(g.group)
                if name and g.weight > 0.0:
                    groups[name] = round(g.weight, 4)
            if forced_selection:
                groups[forced_selection] = 1.0
            vertex_points[v.index] = self._point(co, groups)

        normal_matrix = matrix.to_3x3().inverted_safe().transposed()
        for poly in mesh.polygons:
            if len(poly.vertices) < 3:
                continue
            mat = (
                obj.material_slots[poly.material_index].material
                if poly.material_index < len(obj.material_slots)
                else None
            )
            texture = _texture_path(mat, texture_folder)
            if len(texture) >= mlod.TEXTURE_FIELD:
                raise ValueError(
                    f"{obj.name}: texture path '{texture}' is longer than 31 characters; "
                    "shorten it or set the material's cwr_texture property"
                )
            corners = []
            # The importer reverses the winding (mirrored axes), so reverse it back.
            for li in reversed(poly.loop_indices):
                loop = mesh.loops[li]
                n = (normal_matrix @ corner_normals[li].vector).normalized()
                # The importer flips V; a mesh without UVs keeps (0, 0).
                u, v = uv_layer.data[li].uv if uv_layer else (0.0, 1.0)
                corners.append(
                    mlod.FaceVertex(
                        point=vertex_points[loop.vertex_index],
                        normal=self._normal(_to_cwr(n)),
                        u=u,
                        v=1.0 - v,
                    )
                )
            flags = flags_attr.data[poly.index].value if flags_attr else 0
            flags = (flags & ~FF_FLATLIGHT) | (0 if poly.use_smooth else FF_FLATLIGHT)
            if forced_selection:
                flags = 0
            self.lod.faces.append(mlod.Face(vertices=corners, texture=texture, flags=flags))
            self._face_points.append([c.point for c in corners])
            self._face_selections.append({forced_selection} if forced_selection else set())

        if "cwr_mass" in obj:
            new_points = range(first_point, len(self.lod.points))
            if new_points:
                each = float(obj["cwr_mass"]) / len(new_points)
                for p in new_points:
                    self._mass[p] += each
                self._has_mass = True

        for key in obj.keys():
            if key.startswith("cwr_") and key not in _INTERNAL_KEYS and not key.startswith("cwr_centroid_"):
                self._properties[key[4:]] = str(obj[key])

    def finish(self):
        names = []
        for groups in self._point_groups:
            for name in groups:
                if name not in names:
                    names.append(name)
        for name in names:
            weights = [groups.get(name, 0.0) for groups in self._point_groups]
            if name.startswith("proxy:"):
                # A proxy selection holds exactly its own triangle.
                faces = [name in s for s in self._face_selections]
            else:
                faces = [all(weights[p] > 0 for p in pts) for pts in self._face_points]
            self.lod.selections.append(mlod.Selection(name=name, point_weights=weights, faces=faces))
        self.lod.properties = sorted(self._properties.items())
        if self._has_mass:
            self.lod.mass = self._mass
        return self.lod


def collect_lods(context, objects, options):
    """Group mesh objects by LOD resolution and build the MLOD LODs."""
    depsgraph = context.evaluated_depsgraph_get()
    builders = {}
    temp_meshes = []
    try:
        for obj in objects:
            if obj.type != "MESH" or _is_proxy(obj):
                continue
            res = float(obj.get("cwr_lod_resolution", options["default_resolution"]))
            builder = builders.setdefault(res, _LodBuilder(res))
            offset = tuple(obj.get("cwr_center_offset", (0.0, 0.0, 0.0)))

            mesh = _evaluated_mesh(obj, depsgraph, options["apply_modifiers"])
            temp_meshes.append(mesh)
            builder.add_mesh(obj, mesh, obj.matrix_world, offset, options["texture_folder"])

            for child in obj.children:
                if not _is_proxy(child):
                    continue
                if child.type != "MESH" or len(child.data.vertices) != 3:
                    options.setdefault("warnings", []).append(f"{child.name}: proxy without a triangle, skipped")
                    continue
                pmesh = _evaluated_mesh(child, depsgraph, False)
                temp_meshes.append(pmesh)
                builder.add_mesh(
                    child, pmesh, child.matrix_world, offset, "", forced_selection=_proxy_selection_name(child)
                )
    finally:
        for mesh in temp_meshes:
            bpy.data.meshes.remove(mesh)
    return [builders[res].finish() for res in sorted(builders)]


def do_export(context, filepath, options):
    if options["selected_only"]:
        objects = list(context.selected_objects)
    else:
        objects = list(context.scene.objects)
    lods = collect_lods(context, objects, options)
    if not lods:
        raise ValueError("no mesh objects to export")
    data = mlod.write_mlod(lods)
    with open(filepath, "wb") as f:
        f.write(data)
    return lods


class ExportP3D(bpy.types.Operator, ExportHelper):
    """Export meshes as a Poseidon P3D model (MLOD)"""

    bl_idname = "export_scene.p3d"
    bl_label = "Export P3D"
    bl_options = {"REGISTER", "PRESET"}

    filename_ext = ".p3d"
    filter_glob: StringProperty(default="*.p3d", options={"HIDDEN"})

    selected_only: BoolProperty(
        name="Selected Only",
        description="Export the selected objects only (proxies come with their parent)",
        default=True,
    )
    apply_modifiers: BoolProperty(name="Apply Modifiers", default=True)
    texture_folder: StringProperty(
        name="Texture Folder",
        description="Game folder for textures of materials made in Blender (e.g. gr), "
        "used as <folder>\\<image name>.paa. Imported materials keep their own path",
        default="",
    )

    def execute(self, context):
        if context.active_object and context.active_object.mode != "OBJECT":
            bpy.ops.object.mode_set(mode="OBJECT")
        options = {
            "selected_only": self.selected_only,
            "apply_modifiers": self.apply_modifiers,
            "texture_folder": self.texture_folder,
            "default_resolution": 1.0,
        }
        try:
            lods = do_export(context, self.filepath, options)
        except ValueError as e:
            self.report({"ERROR"}, str(e))
            return {"CANCELLED"}
        for warning in options.get("warnings", []):
            self.report({"WARNING"}, warning)
        faces = sum(len(lod.faces) for lod in lods)
        self.report({"INFO"}, f"Exported {len(lods)} LODs, {faces} faces to {os.path.basename(self.filepath)}")
        return {"FINISHED"}


_LOD_TYPES = [
    ("VISUAL", "Visual", "Visual LOD; the number is its resolution (1 = most detailed)"),
    ("VIEW_PILOT", "View Pilot", "First-person / driver view", mlod.LOD_VIEW_PILOT),
    ("VIEW_GUNNER", "View Gunner", "Gunner view", mlod.LOD_VIEW_GUNNER),
    ("VIEW_CARGO", "View Cargo", "Cargo view", mlod.LOD_VIEW_CARGO),
    ("GEOMETRY", "Geometry", "Collision; closed convex parts, needs mass (cwr_mass)", mlod.LOD_GEOMETRY),
    ("MEMORY", "Memory", "Named points only (camera, muzzle, hands...)", mlod.LOD_MEMORY),
    ("LAND_CONTACT", "Land Contact", "Points touching the ground", mlod.LOD_LAND_CONTACT),
    ("ROADWAY", "Roadway", "Surfaces units can walk on", mlod.LOD_ROADWAY),
    ("PATHS", "Paths", "AI paths through buildings", mlod.LOD_PATHS),
    ("HIT_POINTS", "Hit Points", "Damage points", mlod.LOD_HIT_POINTS),
    ("VIEW_GEOMETRY", "View Geometry", "What blocks AI sight", mlod.LOD_VIEW_GEOMETRY),
    ("FIRE_GEOMETRY", "Fire Geometry", "What stops bullets", mlod.LOD_FIRE_GEOMETRY),
]
_LOD_RESOLUTIONS = {t[0]: t[3] for t in _LOD_TYPES if len(t) > 3}


def lod_type_name(res):
    for key, label, _desc, *value in _LOD_TYPES:
        if value and abs(res - value[0]) <= value[0] * 1e-6:
            return label
    return f"Visual {res:g}" if res < 1000 else f"{res:g}"


class POSEIDON_OT_set_lod(bpy.types.Operator):
    """Set which P3D LOD the selected objects export as"""

    bl_idname = "poseidon.set_lod"
    bl_label = "Set P3D LOD"
    bl_options = {"REGISTER", "UNDO"}

    lod_type: bpy.props.EnumProperty(name="LOD", items=[t[:3] for t in _LOD_TYPES], default="VISUAL")
    resolution: bpy.props.FloatProperty(name="Resolution", default=1.0, min=0.0, max=999.0)
    mass: bpy.props.FloatProperty(name="Mass (kg)", description="Geometry LOD only", default=10.0, min=0.0)

    def execute(self, context):
        res = self.resolution if self.lod_type == "VISUAL" else _LOD_RESOLUTIONS[self.lod_type]
        objs = [o for o in context.selected_objects if o.type == "MESH" and not _is_proxy(o)]
        for obj in objs:
            obj["cwr_lod_resolution"] = res
            if self.lod_type == "GEOMETRY":
                obj["cwr_mass"] = self.mass
        self.report({"INFO"}, f"{len(objs)} objects export as {lod_type_name(res)}")
        return {"FINISHED"}

    def invoke(self, context, event):
        return context.window_manager.invoke_props_dialog(self)


class POSEIDON_PT_export(bpy.types.Panel):
    bl_label = "P3D Export"
    bl_idname = "POSEIDON_PT_export"
    bl_space_type = "VIEW_3D"
    bl_region_type = "UI"
    bl_category = "Poseidon"
    bl_order = 1

    def draw(self, context):
        layout = self.layout
        obj = context.active_object
        if obj and obj.type == "MESH" and not _is_proxy(obj):
            res = float(obj.get("cwr_lod_resolution", 1.0))
            layout.label(text=f"{obj.name}: {lod_type_name(res)}", icon="MESH_DATA")
            if "cwr_lod_resolution" in obj:
                layout.prop(obj, '["cwr_lod_resolution"]', text="Resolution")
            if res >= mlod.LOD_GEOMETRY * 0.999 and res <= mlod.LOD_GEOMETRY * 1.001:
                if "cwr_mass" in obj:
                    layout.prop(obj, '["cwr_mass"]', text="Mass (kg)")
                else:
                    layout.label(text="Geometry needs a mass: Set P3D LOD", icon="ERROR")
        layout.operator(POSEIDON_OT_set_lod.bl_idname, icon="SORTSIZE")
        layout.operator(ExportP3D.bl_idname, text="Export P3D...", icon="EXPORT")

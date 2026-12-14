"""Asset kit: builds the project's edited models from a player's own game installs.

Run by Blender:
    blender -b --python assetkit.py -- <command> ...

    extract  --tools PoseidonTools.exe --ghost-recon DIR --cwa DIR --work DIR [--all | --kit DIR]
    build    --kit DIR --work DIR --out DIR [--only NAME]
    record   --models DIR --work DIR --kit DIR [--only NAME]       (for whoever made the models)
    check    --models DIR --built DIR [--only NAME]                (compares both, object by object)

See README.md for the recipe format.
"""
import argparse
import collections
import glob
import json
import os
import re
import shutil
import sys

import bpy
import mathutils
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import match  # noqa: E402
from sources import Sources  # noqa: E402

FORMAT = 1
OWN_FACES = 0.05  # an object is new work if fewer of its faces than this come from a stock mesh
OWN_TEXTURE = 0.05  # and this share of its texture edges at most is found in one,
OWN_SHAPE = 0.25  # and this share of its triangles' shapes (see match.Index.likeness)
SURE_SHAPE = 0.12  # above this, whoever made it is asked to confirm it
SAME_NORMAL = 0.97  # cosine: a corner shaded as in the stock mesh


def r(x, n=6):
    return round(float(x), n) + 0.0


def wanted(path, only):
    return not only or re.search(only, os.path.basename(path), re.I)


# --- reading a .blend ---------------------------------------------------------


def image_of(material):
    if material and material.node_tree:
        for node in material.node_tree.nodes:
            if node.type == "TEX_IMAGE" and node.image:
                return os.path.basename((node.image.filepath or node.image.name).replace("\\", "/"))
    return ""


def mean_colour(material):
    """The average colour of a material's picture, for its stand-in."""
    for node in material.node_tree.nodes:
        if node.type == "TEX_IMAGE" and node.image and node.image.size[0]:
            copy = node.image.copy()
            copy.scale(32, 32)
            p = np.array(copy.pixels[:]).reshape(-1, copy.channels)
            bpy.data.images.remove(copy)
            p = p[p[:, 3] > 0.5] if p.shape[1] == 4 and (p[:, 3] > 0.5).any() else p
            p = p[p[:, :3].max(1) > 0.04] if (p[:, :3].max(1) > 0.04).any() else p
            return [int(x) for x in (p[:, :3].mean(0) * 255).round()]
    return [90, 90, 88]


class Read:
    """An object's mesh as plain lists."""

    def __init__(self, ob):
        me = ob.data
        self.points = np.array([v.co for v in me.vertices], "f8").reshape(-1, 3)
        self.faces = [list(p.vertices) for p in me.polygons]
        self.slots = [p.material_index for p in me.polygons]
        self.smooth = [p.use_smooth for p in me.polygons]
        uv = me.uv_layers.active
        data = np.zeros(len(me.loops) * 2)
        if uv:
            uv.data.foreach_get("uv", data)
        data = data.reshape(-1, 2)
        nrm = np.array([n.vector for n in me.corner_normals], "f8").reshape(-1, 3)
        self.uvs = [data[p.loop_start:p.loop_start + p.loop_total] for p in me.polygons]
        self.normals = [nrm[p.loop_start:p.loop_start + p.loop_total] for p in me.polygons]
        self.sharp = [list(e.vertices) for e in me.edges if e.use_edge_sharp]


def matrix_list(m):
    return [[r(x, 7) for x in row] for row in m]


# --- record -------------------------------------------------------------------


def record(a):
    work = Sources(a.work)
    print("reading the stock meshes", flush=True)
    index = match.Index.of(work)
    print("%d stock meshes" % len(index.meshes), flush=True)
    sheets_file = os.path.join(a.kit, "sheets.json")
    sheets = json.load(open(sheets_file, encoding="utf8")) if os.path.exists(sheets_file) else {}
    confirmed = {s.lower() for s in sheets.get("own_parts", [])}
    derived = {s.lower() for s in sheets.get("derived_parts", [])}
    own_sheets, blocked = {s.lower() for s in sheets.get("own", [])}, {k.lower(): v for k, v in
                                                                      sheets.get("blocked", {}).items()}
    for d in ("recipes", "parts", "reports"):
        os.makedirs(os.path.join(a.kit, d), exist_ok=True)
    for path in sorted(glob.glob(os.path.join(a.models, "*.blend"))):
        if wanted(path, a.only):
            record_model(a, work, index, path, own_sheets, blocked, confirmed, derived)


def texture_entry(work, image, own_sheets, blocked):
    low = image.lower()
    if low in own_sheets:
        return {"own": image}
    if low in blocked:
        game = work.game_texture(image)
        return {"withheld": image, **({"game": game} if game else {})}
    game = work.game_texture(image)
    return {"game": game, "file": image} if game else {"undecided": image}


def hidden(ob):
    """Left out of the render, and so by `gr mod` (stock detail levels kept for reference)."""
    if ob.hide_render:
        return True
    # (as `gr mod`: the folder it's in, not the ones above)
    if any(c.hide_render or c.name.lower() == "ignore" for c in ob.users_collection):
        return True
    return False


def record_model(a, work, index, path, own_sheets, blocked, confirmed, derived):
    bpy.ops.wm.open_mainfile(filepath=path, load_ui=False, use_scripts=False)
    stem = os.path.splitext(os.path.basename(path))[0]
    recipe = dict(format=FORMAT, model=stem, materials={}, collections={}, objects=[], empties=[])
    parts, report, seen = {}, [], {}
    for c in bpy.data.collections:
        recipe["collections"][c.name] = dict(children=[x.name for x in c.children], hide=c.hide_render)
    recipe["top"] = [c.name for c in bpy.context.scene.collection.children]

    def common(ob):
        out = dict(name=ob.name, matrix=matrix_list(ob.matrix_world),
                   collections=[c.name for c in ob.users_collection if c.name in recipe["collections"]])
        if ob.parent:
            out["parent"] = ob.parent.name
        if ob.hide_render:
            out["hide"] = True
        return out

    for ob in sorted(bpy.context.scene.objects, key=lambda o: o.name):
        if ob.type == "EMPTY":
            recipe["empties"].append(dict(common(ob), display=ob.empty_display_type,
                                          size=r(ob.empty_display_size)))
            continue
        if ob.type != "MESH" or not ob.data.polygons or hidden(ob):
            continue
        mesh = Read(ob)
        entry = dict(common(ob), data=ob.data.name, materials=[])
        for s in ob.material_slots:
            m = s.material
            entry["materials"].append(m.name if m else "")
            if m and m.name not in recipe["materials"]:
                image = image_of(m)
                recipe["materials"][m.name] = texture_entry(work, image, own_sheets, blocked) if image else {}
                if recipe["materials"][m.name] and "file" not in recipe["materials"][m.name]:
                    recipe["materials"][m.name]["colour"] = mean_colour(m)
        scale = np.abs(np.array(ob.matrix_world.to_scale()))
        scale = np.where(scale < 1e-9, 1, scale)
        key = (len(mesh.faces), mesh.points.tobytes(), scale.round(6).tobytes())
        if key not in seen:
            seen[key] = match.find(index, mesh.points * scale, mesh.faces, mesh.uvs)
        pieces, done = seen[key]
        total, found = len(mesh.faces), int(done.sum())
        shape, edge = index.likeness(mesh.points * scale, mesh.faces, mesh.uvs)
        helper = not any(len(set(map(tuple, np.round(u, 4).tolist()))) > 2 for u in mesh.uvs)
        named, modified = (any(re.fullmatch(c, (stem + "/" + ob.name).lower()) for c in names)
                           for names in (confirmed, derived))
        new = found < OWN_FACES * total and edge < OWN_TEXTURE and shape < OWN_SHAPE
        if modified or (new and not named and shape >= SURE_SHAPE):
            # (made from somebody else's, or nobody has said: kept out)
            state = "derived" if modified else "own?"
            entry["pieces"], entry["missing"], pieces = [], total, []
            entry["withheld"] = state
        elif named or new:
            entry["part"] = ob.name
            parts[ob.name] = part(mesh)
            state = "own"
        else:
            entry["pieces"] = [piece(index, p, mesh, scale) for p in pieces]
            state = "rebuilt" if found == total else "partly" if found else "unclear"
            if found < total:
                entry["missing"] = total - found
        recipe["objects"].append(entry)
        report.append((state, ob.name, total, found, shape, edge, sum(len(p["other_uv"]) for p in pieces), helper,
                       sorted({recipe["materials"].get(entry["materials"][s], {}).get("undecided")
                               or recipe["materials"].get(entry["materials"][s], {}).get("withheld") or ""
                               for s in mesh.slots if s < len(entry["materials"])} - {""})))
    used = {m for o in recipe["objects"] for m in o["materials"]}
    recipe["materials"] = {k: v for k, v in recipe["materials"].items() if k in used}
    recipe["sources"] = sorted({p["source"].split("#")[0] for o in recipe["objects"] for p in o.get("pieces", [])})
    write(os.path.join(a.kit, "recipes", stem + ".json"), recipe)
    if parts:
        write(os.path.join(a.kit, "parts", stem + ".json"), parts)
    with open(os.path.join(a.kit, "reports", stem + ".txt"), "w", encoding="utf8", newline="\n") as f:
        for state, name, total, found, shape, edge, off, helper, sheets in sorted(report):
            f.write("%-10s %-40s faces %5d  from stock %5d  like stock: shape %3d%% texture %3d%%  other UVs %d%s%s\n" % (
                state, name, total, found, round(100 * shape), round(100 * edge), off,
                "  (no texture layout)" if helper else "", "  sheets: " + ", ".join(sheets) if sheets else ""))
    c = collections.Counter()
    for x in report:
        kept = x[0] in ("own?", "derived")
        c[x[0]] += x[2]
        c["stock"] += x[2] if x[0] != "own" and not kept else 0
        c["found"] += x[3] if x[0] != "own" and not kept else 0
    print("%s: own %d faces, stock %d, of them rebuilt %d, to confirm %d, derived %d" % (
        stem, c["own"], c["stock"], c["found"], c["own?"], c["derived"]), flush=True)


def write(path, data):
    """JSON with short lines for the long lists."""
    text = json.dumps(data, ensure_ascii=False, separators=(",", ":"))
    text = re.sub(r'(\{"name":|"(?:pieces|points|faces|uvs|normals|sources|empties|objects|materials|collections)":)',
                  r"\n\1", text)
    with open(path, "w", encoding="utf8", newline="\n") as f:
        f.write(text.lstrip() + "\n")


def part(mesh):
    """An original part, whole."""
    out = dict(points=[[r(x) for x in p] for p in mesh.points], faces=mesh.faces,
               uvs=[[[r(x) for x in u] for u in f] for f in mesh.uvs], slots=mesh.slots,
               normals=[[[r(x, 4) for x in n] for n in f] for f in mesh.normals])
    return out


def piece(index, p, mesh, scale):
    src = next(m for m in index.meshes if m.name == p["source"])
    turn = np.linalg.inv(p["matrix"]).T
    rows, uv = collections.defaultdict(list), []
    nscale = scale / np.linalg.norm(scale)
    for i, refs in p["faces"].items():
        key = "%d %s" % (mesh.slots[i], shading(src, refs, mesh, i, turn, nscale))
        js = {j for j, _ in refs}
        if i in p["other_uv"]:
            # (laid out anew by whoever made the model: these are theirs)
            uv.append([[r(x, 5) for x in u] for u in mesh.uvs[i]])
            key += " own"
        if len(js) == 1:
            j = refs[0][0]
            cs = [c for _, c in refs]
            rows[key].append(j if cs == list(range(len(src.faces[j]))) else [j, *cs])
        else:
            rows[key].append([list(x) for x in refs])
    local = np.c_[p["matrix"], p["move"]] / scale[:, None]
    out = dict(source=p["source"], place=[[r(x, 7) for x in row] for row in local], flip=int(p["flip"]),
               faces=dict(sorted(rows.items())))
    if uv:
        # (in the order of the "own" rows)
        order = collections.defaultdict(list)
        for i, u in zip([i for i in p["faces"] if i in p["other_uv"]], uv):
            order["%d %s own" % (mesh.slots[i], shading(src, p["faces"][i], mesh, i, turn, nscale))].append(u)
        out["uvs"] = dict(sorted(order.items()))
    return out


def shading(src, refs, mesh, i, turn, scale):
    """How a face is lit: "stock" as in the game's mesh, "back" the same turned round, else "flat" or "smooth"."""
    ours = mesh.normals[i] / scale
    ours = ours / np.maximum(np.linalg.norm(ours, axis=1), 1e-9)[:, None]
    if src.normals:
        theirs = np.array([src.normals[j][c] for j, c in refs]) @ turn.T
        theirs = theirs / np.maximum(np.linalg.norm(theirs, axis=1), 1e-9)[:, None]
        agree = (ours * theirs).sum(1)
        if agree.min() > SAME_NORMAL:
            return "stock"
        if agree.max() < -SAME_NORMAL:
            return "back"
    return "smooth" if mesh.smooth[i] and (ours @ ours[0]).min() < 0.999 else "flat"


# --- build --------------------------------------------------------------------


def build(a):
    work = Sources(a.work)
    os.makedirs(os.path.join(a.out, "textures"), exist_ok=True)
    for path in sorted(glob.glob(os.path.join(a.kit, "recipes", "*.json"))):
        if wanted(path, a.only):
            build_model(a, work, path)


def build_model(a, work, path):
    recipe = json.load(open(path, encoding="utf8"))
    if recipe["format"] != FORMAT:
        print("%s: recipe format %s, this tool reads %d" % (recipe["model"], recipe["format"], FORMAT))
        return
    side = os.path.join(a.kit, "parts", recipe["model"] + ".json")
    parts = json.load(open(side, encoding="utf8")) if os.path.exists(side) else {}
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    collections_ = {n: bpy.data.collections.new(n) for n in recipe["collections"]}
    for n, c in recipe["collections"].items():
        collections_[n].hide_render = c["hide"]
        for child in c["children"]:
            collections_[n].children.link(collections_[child])
    for n in recipe["top"]:
        scene.collection.children.link(collections_[n])
    notes = []
    materials = {n: material(a, work, n, m, notes) for n, m in recipe["materials"].items()}
    objects = {}

    def place(ob, entry):
        for n in entry["collections"] or [None]:
            (collections_[n] if n else scene.collection).objects.link(ob)
        ob.hide_render = entry.get("hide", False)
        objects[entry["name"]] = ob

    missing = total = 0
    for entry in recipe["empties"]:
        ob = bpy.data.objects.new(entry["name"], None)
        ob.empty_display_type, ob.empty_display_size = entry["display"], entry["size"]
        place(ob, entry)
    for entry in recipe["objects"]:
        mesh = bpy.data.meshes.new(entry["data"])
        if "part" in entry:
            got = parts.get(entry["part"])
            geometry = from_part(got) if got else None
            lost = 0
        else:
            geometry, lost = from_pieces(work, entry, notes)
            lost += entry.get("missing", 0)
        if geometry:
            fill(mesh, *geometry)
        else:
            notes.append("%s: %s" % (entry["name"], "not in the kit" if "withheld" in entry else "empty"))
        missing += lost
        total += len(mesh.polygons) + lost
        for n in entry["materials"]:
            mesh.materials.append(materials.get(n))
        place(bpy.data.objects.new(entry["name"], mesh), entry)
    for entry in recipe["empties"] + recipe["objects"]:
        ob = objects[entry["name"]]
        ob.parent = objects.get(entry.get("parent"))
    bpy.context.view_layer.update()
    # (parents first, so that a child's place in the world comes out as recorded)
    def depth(e):
        n, ob = 0, objects[e["name"]]
        while ob.parent:
            n, ob = n + 1, ob.parent
        return n
    for entry in sorted(recipe["empties"] + recipe["objects"], key=depth):
        objects[entry["name"]].matrix_world = mathutils.Matrix(entry["matrix"])
        bpy.context.view_layer.update()
    bpy.context.preferences.filepaths.save_version = 0
    out = os.path.abspath(os.path.join(a.out, recipe["model"] + ".blend"))
    bpy.ops.wm.save_as_mainfile(filepath=out, relative_remap=False)
    print("%s: %d faces, %d could not be rebuilt%s" % (recipe["model"], total - missing, missing,
                                                       "".join("\n  " + n for n in sorted(set(notes)))), flush=True)


def material(a, work, name, entry, notes):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    source = None
    file = entry.get("file") or entry.get("own") or entry.get("withheld") or entry.get("undecided")
    if "own" in entry:
        source = os.path.join(a.kit, "textures", entry["own"])
        if not os.path.exists(source):
            notes.append("texture not in the kit: " + entry["own"])
            source = None
    elif entry.get("game"):
        source = work.textures().get(entry["game"])
        if not source:
            notes.append("texture not in your games: " + entry["game"])
    elif file:
        notes.append("texture not shared, a plain colour instead: " + file)
    if not source and file:
        source = stand_in(a, file, entry.get("colour"))
    if source:
        # (gr mod goes by the file's own name)
        target = os.path.abspath(os.path.join(a.out, "textures", os.path.splitext(file)[0] + ".png"))
        (os.replace if os.path.basename(source).startswith("plain_") else shutil.copyfile)(source, target)
        node = m.node_tree.nodes.new("ShaderNodeTexImage")
        node.image = bpy.data.images.load(target, check_existing=True)
        shader = next((n for n in m.node_tree.nodes if n.type == "BSDF_PRINCIPLED"), None)
        if shader:
            m.node_tree.links.new(shader.inputs["Base Color"], node.outputs["Color"])
    return m


def stand_in(a, file, colour):
    """A small plain picture in place of a sheet that isn't shared."""
    path = os.path.abspath(os.path.join(a.out, "textures", "plain_" + os.path.splitext(file)[0] + ".png"))
    image = bpy.data.images.new("plain", 8, 8)
    c = [x / 255 for x in (colour or [90, 90, 88])] + [1.0]
    image.pixels = c * 64
    image.filepath_raw, image.file_format = path, "PNG"
    image.save()
    bpy.data.images.remove(image)
    return path


def from_part(p):
    return np.array(p["points"]), p["faces"], p["uvs"], p["slots"], p["normals"]


def from_pieces(work, entry, notes):
    points, faces, uvs, slots, normals = [], [], [], [], []
    lost = 0
    for p in entry["pieces"]:
        count = sum(len(x) for x in p["faces"].values())
        src = work.mesh(p["source"])
        if src is None:
            notes.append("not in your games: " + p["source"])
            lost += count
            continue
        place = np.array(p["place"])
        moved = src.points @ place[:, :3].T + place[:, 3]
        turn = np.linalg.inv(place[:, :3]).T
        index = {}
        for key, rows in p["faces"].items():
            slot, shade = key.split()[:2]
            given = iter(p.get("uvs", {}).get(key, []))
            for row in rows:
                if isinstance(row, int):
                    refs = [(row, c) for c in range(len(src.faces[row]))]
                elif isinstance(row[0], int):
                    refs = [(row[0], c) for c in row[1:]]
                else:
                    refs = row
                face = []
                uv = next(given, None)
                for j, c in refs:
                    v = src.faces[j][c]
                    if v not in index:
                        index[v] = len(points)
                        points.append(moved[v])
                    face.append(index[v])
                if len(set(face)) < 3:
                    lost += 1
                    continue
                faces.append(face)
                slots.append(int(slot))
                uvs.append(uv or [(src.uvs[j][c][0], 1 - src.uvs[j][c][1] if p["flip"] else src.uvs[j][c][1])
                            for j, c in refs])
                if shade in ("stock", "back") and src.normals:
                    ns = [(1 if shade == "stock" else -1) * turn @ np.array(src.normals[j][c]) for j, c in refs]
                    normals.append([n / max(np.linalg.norm(n), 1e-9) for n in ns])
                else:
                    normals.append(shade == "smooth")
    return ((np.array(points), faces, uvs, slots, normals) if faces else None), lost


def fill(mesh, points, faces, uvs, slots, normals):
    mesh.from_pydata([tuple(p) for p in points], [], faces)
    layer = mesh.uv_layers.new(name="UVMap")
    layer.data.foreach_set("uv", np.nan_to_num(np.concatenate([np.asarray(u, "f8") for u in uvs])).ravel())
    mesh.polygons.foreach_set("material_index", slots)
    given = [not isinstance(n, bool) for n in normals]
    mesh.polygons.foreach_set("use_smooth", [True if g else n for g, n in zip(given, normals)])
    mesh.update()
    if any(given):
        # (0, 0, 0: as Blender works it out)
        flat = [tuple(x) for g, n, f in zip(given, normals, faces) for x in (n if g else [(0.0, 0.0, 0.0)] * len(f))]
        mesh.normals_split_custom_set(flat)


# --- check --------------------------------------------------------------------


def check(a):
    for path in sorted(glob.glob(os.path.join(a.built, "*.blend"))):
        if not wanted(path, a.only):
            continue
        stem = os.path.basename(path)
        sets = []
        for f in (os.path.join(a.models, stem), path):
            bpy.ops.wm.open_mainfile(filepath=f, load_ui=False, use_scripts=False)
            out = {}
            for ob in bpy.context.scene.objects:
                if ob.type != "MESH" or not ob.data.polygons or hidden(ob):
                    continue
                m = Read(ob)
                w = np.array(ob.matrix_world)
                pts = m.points @ w[:3, :3].T + w[:3, 3]
                nt = np.linalg.inv(w[:3, :3]).T
                rows = []
                for face, uv, ns in zip(m.faces, m.uvs, m.normals):
                    n = (ns @ nt.T).mean(0)
                    rows.append(np.r_[pts[face].mean(0), match.clean(uv).mean(0), n / max(np.linalg.norm(n), 1e-9)])
                out[ob.name] = np.array(rows)
            sets.append(out)
        ours, theirs = sets
        total = near = uv = nrm = extra = 0
        for name, x in ours.items():
            total += len(x)
            y = theirs.get(name)
            if y is None or not len(y):
                continue
            extra += max(0, len(y) - len(x))
            for row in x:
                d = np.linalg.norm(y[:, :3] - row[:3], axis=1)
                ok = d < 0.004
                if not ok.any():
                    continue
                near += 1
                z = y[ok]
                uv += np.abs(z[:, 3:5] - row[3:5]).max(1).min() < 0.005
                nrm += (z[:, 5:] @ row[5:]).max() > 0.94
        print("%s: %d faces, in place %.1f%%, same texture spot %.1f%%, same shading %.1f%%, %d too many" % (
            stem, total, 100 * near / max(total, 1), 100 * uv / max(total, 1), 100 * nrm / max(total, 1), extra),
            flush=True)


def extract(a):
    names = None
    if not a.all:
        names = {s for p in glob.glob(os.path.join(a.kit, "recipes", "*.json"))
                 for s in json.load(open(p, encoding="utf8"))["sources"]}
    Sources(a.work).extract(a.tools, a.ghost_recon, a.cwa, names)


def main():
    p = argparse.ArgumentParser(prog="assetkit")
    sub = p.add_subparsers(dest="command", required=True)
    for name, run, need in (("extract", extract, "tools ghost-recon cwa work"), ("build", build, "kit work out"),
                            ("record", record, "models work kit"), ("check", check, "models built")):
        s = sub.add_parser(name)
        for n in need.split():
            s.add_argument("--" + n, required=True)
        s.add_argument("--only", help="models whose file name has this in it (a regular expression)")
        if name == "extract":
            s.add_argument("--all", action="store_true")
            s.add_argument("--kit")
        s.set_defaults(run=run)
    a = p.parse_args(sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else [])
    if a.command == "extract" and not (a.all or a.kit):
        p.error("extract needs --kit or --all")
    a.run(a)


main()

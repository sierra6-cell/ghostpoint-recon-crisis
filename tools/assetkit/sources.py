"""The stock meshes and textures of the player's own installed games.

Everything here is read from the installs into a work folder on the same machine;
nothing of it goes into a recipe.
"""
import glob
import os
import pickle
import struct
import subprocess
from concurrent.futures import ThreadPoolExecutor

import numpy as np

# Addons whose models the recipes have used so far (`extract` reads only what the
# recipes name; `extract --all` reads these).
CWA_PBOS = ("6g30 abox apac biscamel bizon bmp2 brmd ch47 g36a humr hunter kolo kozl laserguided m2a2 mini mm-1 noe o "
            "oh58 o_wp steyr su25 trab vulcan xms data data3d misc merged landtext").split()


class Mesh:
    """One detail level: points, faces (corner -> point), UVs and normals by corner, texture by face."""

    def __init__(self, name, points, faces, uvs, normals=None, textures=None, selections=None):
        self.name = name
        self.points = np.asarray(points, "f8").reshape(-1, 3)
        self.faces = faces
        self.uvs = uvs
        self.normals = normals
        self.textures = textures
        self.selections = selections or {}


def read_mlod(path):
    """The detail levels of an unpacked .p3d (SP3X levels, as `model mlod` writes them)."""
    data = open(path, "rb").read()
    count = struct.unpack_from("<I", data, 8)[0]
    at = 12
    out = []
    for _ in range(count):
        if data[at:at + 4] != b"SP3X":
            raise ValueError("not an SP3X level: " + path)
        _, _, points, normals, faces, _ = struct.unpack_from("<6i", data, at + 4)
        at += 28
        pos = np.frombuffer(data, "<f4", points * 4, at).reshape(-1, 4)[:, :3].astype("f8")
        at += 16 * points
        nrm = np.frombuffer(data, "<f4", normals * 3, at).reshape(-1, 3).astype("f8")
        at += 12 * normals
        corner, uv, ns, tex = [], [], [], []
        for _ in range(faces):
            tex.append(data[at:at + 32].split(b"\0")[0].decode("latin1"))
            n = struct.unpack_from("<i", data, at + 32)[0]
            c = [struct.unpack_from("<2i2f", data, at + 36 + 16 * j) for j in range(n)]
            corner.append([x[0] for x in c])
            ns.append([tuple(nrm[x[1]]) if 0 <= x[1] < normals else (0.0, 0.0, 0.0) for x in c])
            uv.append([(x[2], x[3]) for x in c])
            at += 104
        at += 4
        sel = {}
        while True:
            name = data[at:at + 64].split(b"\0")[0].decode("latin1")
            size = struct.unpack_from("<i", data, at + 64)[0]
            at += 68
            if name == "#EndOfFile#":
                break
            if not name.startswith("#"):
                w = np.frombuffer(data, "u1", points, at).astype(int)
                sel[name] = ((256 - w) % 256) / 255.0
            at += size
        res = struct.unpack_from("<f", data, at)[0]
        at += 4
        out.append((res, Mesh("", pos, corner, uv, ns, tex, sel)))
    return out


def read_obj(path):
    """An .obj as `gr obj` writes it."""
    v, t, n, faces, uvs, ns, tex = [], [], [], [], [], [], []
    material = ""
    for line in open(path, errors="ignore"):
        p = line.split()
        if not p:
            continue
        if p[0] == "v":
            v.append([float(x) for x in p[1:4]])
        elif p[0] == "vt":
            t.append((float(p[1]), float(p[2])))
        elif p[0] == "vn":
            n.append(tuple(float(x) for x in p[1:4]))
        elif p[0] == "usemtl":
            material = line.split(None, 1)[1].strip()
        elif p[0] == "f":
            c = [(x.split("/") + ["", ""])[:3] for x in p[1:]]
            faces.append([int(x[0]) - 1 for x in c])
            uvs.append([t[int(x[1]) - 1] if x[1] else (0.0, 0.0) for x in c])
            ns.append([n[int(x[2]) - 1] if x[2] else (0.0, 0.0, 0.0) for x in c])
            tex.append(material)
    return Mesh("", v, faces, uvs, ns, tex)


def flat(path, root):
    return os.path.relpath(path, root).replace("\\", "__").replace("/", "__")


class Sources:
    def __init__(self, work):
        self.work = work
        self._files = {}

    def dir(self, *parts):
        return os.path.join(self.work, *parts)

    # --- reading the installs -------------------------------------------------

    def extract(self, tools, ghost_recon, cwa, names=None):
        """Unpacks the models and textures. `names`: only these sources (a recipe's), else all."""
        def run(args):
            if os.path.exists(args[-1]) and not os.path.isdir(args[-1]):
                return 0
            try:
                return subprocess.run([tools, *args], capture_output=True, timeout=180).returncode
            except (OSError, subprocess.TimeoutExpired):
                return -1

        def go(what, jobs):
            with ThreadPoolExecutor(max(1, (os.cpu_count() or 4) - 2)) as pool:
                codes = list(pool.map(run, jobs))
            print("  %s: %d, %d could not be read" % (what, len(codes), sum(1 for c in codes if c)), flush=True)

        for d in ("gr", "grtex", "cwa", "mlod", "cwatex"):
            os.makedirs(self.dir(d), exist_ok=True)
        want = None if names is None else {n.split("@")[0].lower() for n in names}
        files = [p for p in glob.glob(os.path.join(ghost_recon, "**", "*"), recursive=True) if os.path.isfile(p)]
        go("Ghost Recon models", [["gr", "obj", p, self.dir("gr", flat(p, ghost_recon) + ".obj")] for p in files
                                  if p.lower().endswith((".qob", ".chr", ".pob"))
                                  and (want is None or "gr/" + flat(p, ghost_recon).lower() in want)])
        go("Ghost Recon textures", [["gr", "texture", p, self.dir("grtex", flat(p, ghost_recon) + ".png")]
                                    for p in files if p.lower().endswith(".rsb")])
        pbos = set(CWA_PBOS) if want is None else {n[4:].split("__")[0] for n in want if n.startswith("cwa/")}
        # (the models' textures are mostly in these two)
        pbos |= {"data", "data3d"}
        packs = [p for sub in ("AddOns", "DTA") for p in glob.glob(os.path.join(cwa, sub, "*"))
                 if p.lower().endswith(".pbo") and os.path.splitext(os.path.basename(p))[0].lower() in pbos]
        go("Cold War Assault addons", [["pbo", "extract", p, self.dir("cwa", os.path.splitext(os.path.basename(p))[0])]
                                       for p in packs])
        files = [p for p in glob.glob(os.path.join(self.dir("cwa"), "**", "*"), recursive=True) if os.path.isfile(p)]
        root = self.dir("cwa")
        go("Cold War Assault models", [["model", "mlod", p, self.dir("mlod", flat(p, root))] for p in files
                                       if p.lower().endswith(".p3d")
                                       and (want is None or "cwa/" + flat(p, root).lower() in want)])
        go("Cold War Assault textures", [["image", "convert", p, self.dir("cwatex", flat(p, root) + ".png")]
                                         for p in files if p.lower().endswith((".paa", ".pac"))])

    # --- meshes ---------------------------------------------------------------

    def _load(self, key):
        """Every level of a source file ("gr/..." or "cwa/..."), case ignored."""
        if key not in self._files:
            kind, name = key.split("/", 1)
            levels = []
            if kind == "gr":
                path = self._find("gr", name + ".obj")
                levels = [("%s#0" % key, read_obj(path))] if path else []
            else:
                path = self._find("mlod", name)
                if not path:
                    rel = self._raw().get(name.lower())
                    path = rel
                if path:
                    levels = [("%s#%d" % (key, i), m) for i, (_, m) in enumerate(read_mlod(path))]
            for n, m in levels:
                m.name = n
            self._files[key] = levels
        return self._files[key]

    def _find(self, folder, name):
        if folder not in self.__dict__.setdefault("_names", {}):
            d = self.dir(folder)
            self._names[folder] = {n.lower(): os.path.join(d, n) for n in os.listdir(d)} if os.path.isdir(d) else {}
        return self._names[folder].get(name.lower())

    def _raw(self):
        if "_rawnames" not in self.__dict__:
            root = self.dir("cwa")
            self._rawnames = {flat(p, root).lower(): p
                              for p in glob.glob(os.path.join(root, "**", "*.p3d"), recursive=True)}
        return self._rawnames

    def mesh(self, name):
        """A level by its recipe name, "<gr|cwa>/<file>#<level>"; None if the install lacks it."""
        key, level = name.rsplit("#", 1)
        levels = self._load(key)
        return levels[int(level)][1] if int(level) < len(levels) else None

    def all_meshes(self):
        cache = self.dir("meshes.pkl")
        if os.path.exists(cache):
            return pickle.load(open(cache, "rb"))
        keys = ["gr/" + n[:-4].lower() for n in sorted(os.listdir(self.dir("gr"))) if n.lower().endswith(".obj")]
        cwa = {n.lower() for n in os.listdir(self.dir("mlod")) if n.lower().endswith(".p3d")} | set(self._raw())
        keys += ["cwa/" + n for n in sorted(cwa)]
        out = []
        for key in keys:
            try:
                out += [m for _, m in self._load(key) if m.faces]
            except (ValueError, struct.error, AssertionError):
                continue
        pickle.dump(out, open(cache, "wb"), protocol=4)
        return out

    # --- textures -------------------------------------------------------------

    def textures(self):
        """Game texture file by its bare name, lower case ("blck_sum")."""
        if "_textures" not in self.__dict__:
            self._textures = {}
            for d in ("grtex", "cwatex"):
                if os.path.isdir(self.dir(d)):
                    for n in sorted(os.listdir(self.dir(d))):
                        stem = n.lower().split("__")[-1].split(".")[0]
                        self._textures.setdefault(stem, os.path.join(self.dir(d), n))
        return self._textures

    def game_texture(self, image):
        """The game texture a Blender image is (by name, also with the model's name in front), or None."""
        stem = os.path.basename(image.replace("\\", "/")).lower().split(".")[0]
        for suffix in ("_upscaled", "_up"):
            if stem.endswith(suffix):
                stem = stem[:-len(suffix)]
        names = self.textures()
        while True:
            if stem in names:
                return stem
            if "_" not in stem:
                return None
            stem = stem.split("_", 1)[1]

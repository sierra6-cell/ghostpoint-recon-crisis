"""Every building model the game ships: its size, and whether soldiers can go inside.

A placed building is a real AI building only if (ObjectClasses.cpp, NewObject; House.cpp):
  - the model's class property is "house" or "church";
  - a CfgVehicles class names exactly that model (else it becomes a plain object);
  - its Paths LOD has entry points (In1, In2...) and positions (Pos1, Pos2...).

The catalogue is made from the game's own files by running PoseidonTools on extracted
models, and is written to a text file outside the repository.
"""

from __future__ import annotations

import re
import subprocess
from concurrent.futures import ThreadPoolExecutor
import math
from dataclasses import asdict, dataclass, fields
from pathlib import Path

from . import config
from .classify import Classifier

ROLES = ("small house", "big house", "barn", "shed", "church", "industrial", "military", "landmark", "ruin", "fence", "other")

# Models the campaign or the map depend on: never swapped (Campaign.cpp looks these up by name).
LANDMARKS = re.compile(
    r"^(hospital|hlaska|repair_center|molo_|helfenburk|fuelstation|benzina|hangar|kasarna|majak|vysilac|zvonice)"
)
ROLE_RULES: list[tuple[str, str]] = [
    ("landmark", LANDMARKS.pattern),
    ("ruin", r"ruin|ruiny|zboren"),
    ("church", r"^(kostel|kaple|kostelin|kaplicka)"),
    ("barn", r"^(stodola|zluty_statek)"),
    ("shed", r"^(statek_kulna|bouda|kulna|kolna|posed|hlidac|hlidbud|garaz|aut_zast|ryb_domek)"),
    ("military", r"^(bunkr|kasarna|kbud|vez|strazni|voj)"),
    ("industrial", r"^(tovarna|sklad|nadrz|stanice|silo|elektr|hasic)"),
]
ROLE_PATTERNS = [(k, re.compile(p)) for k, p in ROLE_RULES]

# Kept out of the catalogue: walls, graves and street furniture that live with the houses.
NOT_BUILDINGS = re.compile(
    r"^(zidka|plot|bordel_zidka|dd_pletivo|brana|hrob|nahrobek|nam_|stozar|sloup|drevo_|kasna|most|"
    r"invisible|znacka|lampa|zed|ohrada|vlnity|krizovatka|pomnik|kriz|schody|lavic|autobus)"
)
# Straight fence panels, for fencing new lots (no gates or ends).
FENCES = re.compile(r"^(plot_green_draty|plot_rust_draty|ohrada_sama|zed2|zed_kamenna|statek_plot|pletivo$|plutek|newplot2?$|zidka01$)")
PROFILE = re.compile(r"^\s*x (-?[\d.]+)\.\.(-?[\d.]+): y (-?[\d.]+)\.\.(-?[\d.]+)\s+z (-?[\d.]+)\.\.(-?[\d.]+)")
LOD = re.compile(r"^LOD \d+ \(Resolution: ([^)]+)\)")
SELECTION = re.compile(r"^\s*\[\d+\] (\S+) \(\d+ points\)")
CLASS_PROPERTY = re.compile(rb"class\0([A-Za-z]+)\0", re.I)
DOOR = re.compile(r"in1: \d+ points, centre \((-?[\d.]+), -?[\d.]+, (-?[\d.]+)\)", re.I)


@dataclass
class Building:
    model: str  # as a placed object names it: data3d\dum01.p3d, o\hous\domek_sedy.p3d
    role: str
    width: float  # x extent, metres
    depth: float  # z extent
    height: float
    entries: int  # In1, In2...
    positions: int  # Pos1, Pos2...
    class_property: str  # the model's "class" property
    vehicle_class: str  # CfgVehicles class with this model, "" if none
    door_x: float = 0.0  # the first way in, in model space
    door_z: float = 0.0
    # where its origin sits above flat ground, from the stock islands (nan: unknown)
    ground_offset: float = float("nan")
    # the model's bounding centre height: the game sets the model's own origin on the
    # ground, so this is how high a placed object's position is above it (nan: unknown)
    centre_y: float = float("nan")
    # the ground floor's outline (model space, about the model's centre): its walls at the
    # model's ground point, for a foundation under it (nan: unknown)
    foot_x0: float = float("nan")
    foot_x1: float = float("nan")
    foot_z0: float = float("nan")
    foot_z1: float = float("nan")
    # the rest of the bounding centre (the game samples the ground under the model's own
    # origin, at minus this about its centre), and the model's lowest point about its centre
    centre_x: float = float("nan")
    centre_z: float = float("nan")
    bottom_y: float = float("nan")
    # how far above the model's ground point each outside wall of its ground floor starts
    # (a gap a flat foundation leaves under it); 0 where the wall reaches down
    skirt_x0: float = 0.0
    skirt_x1: float = 0.0
    skirt_z0: float = 0.0
    skirt_z1: float = 0.0
    # how far the model's own outside walls reach below its ground point on every side (a
    # stone base or basement): ground falling less than this under it needs no foundation
    plinth: float = 0.0

    @property
    def seat_offset(self) -> float:
        """The height to set its origin above the lowest ground under it: as on the stock
        islands, else from the model's centre, plus any correction seen in game."""
        base = self.ground_offset if not math.isnan(self.ground_offset) else self.centre_y
        return base + HEIGHT_FIX.get(self.model.lower(), 0.0)

    @property
    def enterable(self) -> bool:
        return (
            self.class_property.lower() in ("house", "church")
            and bool(self.vehicle_class)
            and self.entries > 0
            and self.positions > 0
        )

    @property
    def usable(self) -> bool:
        """Enterable with room for more than one man (excludes archways and passages)."""
        return self.enterable and self.positions >= 2

    @property
    def resistance(self) -> bool:
        return self.model.startswith("o\\")

    @property
    def base(self) -> str:
        return Classifier.base(self.model)

    @property
    def area(self) -> float:
        return self.width * self.depth


def shape_name(model: str) -> str:
    """A config `model` as the engine names the shape (ParamFileExt.cpp, GetShapeName)."""
    name = model.replace("/", "\\")
    if name.startswith("\\"):
        name = name[1:]
    elif not name.lower().startswith("data3d\\"):
        name = "data3d\\" + name
    if "." not in name:
        name += ".p3d"
    return name.lower()


def vehicle_classes(config_texts: list[str]) -> dict[str, str]:
    """shape name -> CfgVehicles class, from configs as text."""
    out: dict[str, str] = {}
    for text in config_texts:
        vehicles = config.parse(text).get("CfgVehicles")
        if not isinstance(vehicles, config.ConfigClass):
            continue
        for name, cls in vehicles.entries.items():
            if isinstance(cls, config.ConfigClass) and not cls.forward:
                model = cls.entries.get("model")
                if isinstance(model, str) and model:
                    out.setdefault(shape_name(model), name)
    return out


def role_of(base: str, width: float, depth: float, height: float) -> str:
    if FENCES.search(base):
        return "fence"
    for role, rx in ROLE_PATTERNS:
        if rx.search(base):
            return role
    if not re.search(r"dum|domek|hospoda|budova|panelak|mesto|chata|skola|radnice|zalchata|orlhot|statek|podhradi", base):
        return "other"
    return "big house" if width * depth >= 150 or height >= 12 else "small house"


def wanted(model: str, cls: Classifier | None = None) -> bool:
    cls = cls or Classifier()
    base = cls.base(model)
    if FENCES.search(base):
        return True
    if NOT_BUILDINGS.search(base):
        return False
    return cls.kind(model) in ("building", "other") and (model.startswith("o\\hous\\") or cls.kind(model) == "building")


def parse_inspect(text: str) -> tuple[int, int]:
    """(In points, Pos points) of a model's Paths LOD, from `model inspect -s`."""
    entries = positions = 0
    in_paths = False
    for line in text.splitlines():
        m = LOD.match(line.strip())
        if m:
            try:
                in_paths = float(m.group(1)) == 4e15
            except ValueError:
                in_paths = False
        elif in_paths:
            s = SELECTION.match(line)
            if s:
                name = s.group(1).lower()
                if re.fullmatch(r"in\d+", name):
                    entries += 1
                elif re.fullmatch(r"pos\d+", name):
                    positions += 1
    return entries, positions


def parse_profile(text: str) -> tuple[float, float, float] | None:
    """Width, depth, height from `model probe --profile 0` (slices along x)."""
    xs, ys, zs = [], [], []
    for line in text.splitlines():
        m = PROFILE.match(line)
        if m:
            v = [float(g) for g in m.groups()]
            xs += v[:2]
            ys += v[2:4]
            zs += v[4:6]
    if not xs:
        return None
    return max(xs) - min(xs), max(zs) - min(zs), max(ys) - min(ys)


def _describe(tools: str, path: Path, model: str, classes: dict[str, str]) -> Building | None:
    run = lambda *a: subprocess.run([tools, "model", *a], capture_output=True, text=True, errors="replace").stdout
    size = parse_profile(run("probe", str(path), "--profile", "0"))
    if size is None:
        return None
    entries, positions = parse_inspect(run("inspect", str(path), "-s"))
    door = (0.0, 0.0)
    if entries:
        m = DOOR.search(run("probe", str(path), "--sel", "in1"))
        if m:
            door = (float(m.group(1)), float(m.group(2)))
    found = CLASS_PROPERTY.findall(path.read_bytes())
    prop = max(found, key=found.count).decode("latin-1") if found else ""
    base = Classifier.base(model)
    return Building(model, role_of(base, *size), *[round(v, 2) for v in size], entries, positions, prop, classes.get(model, ""), *door)


def build(tools: str, model_roots: dict[str, str], config_texts: list[str]) -> list[Building]:
    """`model_roots` maps a game folder prefix (o\\hous) to a folder of extracted .p3d."""
    classes = vehicle_classes(config_texts)
    cls = Classifier()
    jobs = []
    for prefix, root in model_roots.items():
        for p in sorted(Path(root).glob("*.p3d")):
            model = f"{prefix}\\{p.name}".lower()
            if wanted(model, cls):
                jobs.append((p, model))
    with ThreadPoolExecutor(8) as pool:
        results = pool.map(lambda j: _describe(tools, j[0], j[1], classes), jobs)
    return sorted((b for b in results if b), key=lambda b: (b.role, b.model))


COLUMNS = [f.name for f in fields(Building)]


def save(items: list[Building], path: str | Path) -> None:
    lines = ["\t".join(COLUMNS)]
    for b in items:
        lines.append("\t".join(str(v) for v in asdict(b).values()))
    Path(path).write_text("\n".join(lines) + "\n", encoding="utf-8")


def load(path: str | Path) -> dict[str, Building]:
    rows = Path(path).read_text(encoding="utf-8").splitlines()
    head = rows[0].split("\t")
    out = {}
    for row in rows[1:]:
        v = dict(zip(head, row.split("\t")))
        out[v["model"].lower()] = Building(
            v["model"], v["role"], float(v["width"]), float(v["depth"]), float(v["height"]), int(v["entries"]),
            int(v["positions"]), v["class_property"], v["vehicle_class"], float(v["door_x"]), float(v["door_z"]),
            float(v.get("ground_offset", "nan")), float(v.get("centre_y", "nan")),
            *(float(v.get(k, "nan")) for k in ("foot_x0", "foot_x1", "foot_z0", "foot_z1", "centre_x", "centre_z", "bottom_y")),
            *(float(v.get(k, "0")) for k in ("skirt_x0", "skirt_x1", "skirt_z0", "skirt_z1", "plinth")),
        )
    return out


# Corrections seen in game (metres, + raises): stock heights that leave a model looking
# sunk or floating where it stands on level ground.
HEIGHT_FIX = {
    r"o\hous\domek_radnice.p3d": -0.5,  # town hall
    r"o\hous\kostelin.p3d": 1.0,  # church
    r"data3d\hospoda_mesto.p3d": 0.8,  # town hotel / bar (Yev 2026-11-26: still a bit low at 0.5)
    r"o\hous\domek_hospoda.p3d": 0.3,  # village pub
    r"o\hous\tovarna1.p3d": 1.0,  # factory: its ground floor doors were half buried
    r"data3d\garaz.p3d": -0.3,  # fire station garage row
    r"data3d\budova4_in.p3d": 0.3,  # barracks (Yev 2026-11-25: a bit too low)
    # Yev 2026-11-26: a bit too low in game; raised rather than let the ground reach the door
    r"o\hous\domek05.p3d": 0.3,
    r"data3d\hospital.p3d": 0.3,
    r"data3d\dum_mesto2.p3d": 0.3,
}


FOOT_BELOW, FOOT_ABOVE = 50.0, 1.2  # a model up to 1.2 m above its ground point (basement walls included) is its ground floor


def centres(items: dict[str, Building], read_model) -> int:
    """Each model's bounding centre height and ground floor outline, from
    `read_model(model) -> ((x, y, z) centre, [(x, y, z), ...] first LOD points) | None`
    (the game's own model reader; points about the centre). Returns models measured."""
    n = 0
    for name, b in items.items():
        got = read_model(name)
        if got is None:
            continue
        c, points = got
        b.centre_x, b.centre_y, b.centre_z = (round(float(v), 3) for v in c)
        if points:
            b.bottom_y = round(min(p[1] for p in points), 3)
        ground = -b.centre_y  # the model's own ground point, about its centre
        floor = [(x, z) for x, y, z in points if ground - FOOT_BELOW <= y <= ground + FOOT_ABOVE] or [(x, z) for x, _, z in points]
        if floor:
            b.foot_x0, b.foot_x1 = round(min(p[0] for p in floor), 3), round(max(p[0] for p in floor), 3)
            b.foot_z0, b.foot_z1 = round(min(p[1] for p in floor), 3), round(max(p[1] for p in floor), 3)
            # each outside wall's lowest point near the ground floor, above the ground point
            bottoms = []
            for key, axis, edge in (("skirt_x0", 0, b.foot_x0), ("skirt_x1", 0, b.foot_x1),
                                    ("skirt_z0", 2, b.foot_z0), ("skirt_z1", 2, b.foot_z1)):
                wall = [p[1] - ground for p in points if abs(p[axis] - edge) < 0.35 and p[1] < ground + 3.0]
                setattr(b, key, round(max(0.0, min(wall)), 3) if wall else 0.0)
                bottoms.append(min(wall) if wall else 0.0)
            b.plinth = round(max(0.0, -max(bottoms)), 3)
        n += 1
    return n


def ground_offsets(items: dict[str, Building], islands, land_grid: float = 50.0) -> int:
    """How high each model's origin sits above flat ground where the stock islands place
    it, so a new one can be set with its base on the ground. Returns models measured."""
    import statistics

    found: dict[str, list[float]] = {}
    for isl in islands:
        for o in isl.objects:
            name = o.name.lower()
            if name not in items:
                continue
            h = isl.height_at(o.x, o.z, land_grid)
            around = [isl.height_at(o.x + dx, o.z + dz, land_grid) for dx, dz in ((8, 0), (-8, 0), (0, 8), (0, -8))]
            if max(abs(a - h) for a in around) < 0.3:  # flat: the stock editor put it straight on the ground
                found.setdefault(name, []).append(o.y - h)
    for name, values in found.items():
        items[name].ground_offset = round(statistics.median(values), 3)
    return len(found)

"""Buildings on an enlarged island: swap in enterable models, grow towns, add hamlets.

Everything here works from the building catalogue (catalogue.py), made from the game's
files. Placed Y is set a little high on purpose: on load the engine drops any object
above the ground onto it (Landscape::ObjectCreate), which is exact for any model.
"""

from __future__ import annotations

import math
import random
from collections import Counter
from dataclasses import dataclass, field
from pathlib import Path

from . import ground, roads
from .catalogue import LANDMARKS, Building
from .classify import Classifier
from .wrp import Island, WorldObject

HOUSE_ROLES = ("small house", "big house", "barn", "shed")
FIT_MARGIN = 0.3  # a replacement may stick out of the old footprint by this much
THROUGH_ROADS = {"silnice25": "silnice", "asfaltka25": "asfaltka"}
SIDE_ROAD = {("silnice", "asfaltka"): "kr_silnice_asfaltka_t", ("silnice", "cesta"): "kr_silnice_cesta_t",
             ("silnice", "silnice"): "kr_silnice_silnice_t", ("asfaltka", "asfaltka"): "kr_asfaltka_asfaltka_t",
             ("asfaltka", "cesta"): "kr_asfaltka_cesta_t", ("asfaltka", "silnice"): "kr_asfaltka_sil_t"}
ORCHARD = (r"data3d\str_jablon.p3d", r"data3d\oliva.p3d", r"data3d\hrusen.p3d")
FOREST_BLOCKS = (r"data3d\les ctverec pruchozi_t1.p3d", r"data3d\les ctverec pruchozi_t2.p3d")
FOREST_HALF = 25.0  # a forest block is one 50 m cell
HAMLET_NAMES = (
    "Beaumont", "La Croix", "Saint Martin", "Les Granges", "Vauclair", "Montfort", "Bellevue", "Le Pre", "Les Ormes",
    "La Ferte", "Sainte Anne", "Valmont", "Les Saules", "Le Moulin", "Fontenay", "La Roche", "Saint Remy", "Les Aulnes",
    "Bonneval", "Le Clos", "Rochefort", "La Garenne", "Saint Denis", "Les Tilleuls", "Mirabel", "Le Vivier",
)


@dataclass
class SettleOptions:
    growth: float = 0.75  # new buildings per existing building in a town
    streets_per_town: int = 4
    near_town: float = 120.0  # new lots stay this close to an existing building
    hamlet_spacing: tuple[float, float] = (1500.0, 3000.0)
    seed: int = 1
    city: bool = False  # a new city on the biggest flat empty land
    city_buildings: int = 300
    farms: int = 0  # farmsteads with fields on empty farmland
    keep_capital: str | None = None  # a Names entry that stays the campaign's capital over a bigger new city
    town_growth: dict = field(default_factory=dict)  # town name -> its own growth, in place of `growth`


@dataclass
class Hamlet:
    name: str
    x: float
    z: float
    buildings: int
    kind: str = ""  # Names type; "" lets the campaign size it by its buildings


@dataclass
class SettleReport:
    buildings_before: int = 0
    enterable_before: int = 0
    swapped: dict[str, tuple[str, int]] = field(default_factory=dict)
    skipped: dict[str, str] = field(default_factory=dict)
    kept: dict[str, int] = field(default_factory=dict)
    towns: list[tuple[str, int, int]] = field(default_factory=list)  # name, buildings, added
    hamlets: list[Hamlet] = field(default_factory=list)
    streets: int = 0
    junctions: int = 0
    trees_cleared: int = 0
    forest_added: int = 0
    forest_blocked: int = 0  # forest floor with a road or building in the way of a block
    poles: int = 0
    signs: int = 0
    lamps: int = 0
    road_ends_joined: int = 0
    road_ends_looped: int = 0  # joined to another dead end further off
    road_ends_capped: int = 0  # given a house or a farm at the end
    masts: int = 0
    paved: int = 0  # ground cells given the town-square paving
    square: list[str] = field(default_factory=list)  # what stands round the city's main square
    joined: list[str] = field(default_factory=list)  # towns whose parts got joined by new streets
    city: Hamlet | None = None
    city_streets: int = 0
    city_forest_cleared: int = 0
    farms: list[Hamlet] = field(default_factory=list)
    fields: int = 0  # field cells
    buildings_after: int = 0
    enterable_after: int = 0

    def text(self) -> str:
        lines = [f"Buildings: {self.buildings_before} before ({self.enterable_before} enterable), "
                 f"{self.buildings_after} after ({self.enterable_after} enterable)"]
        lines.append(f"Swaps: {sum(n for _, n in self.swapped.values())} buildings")
        lines += [f"  {old} -> {new}: {n}" for old, (new, n) in sorted(self.swapped.items())]
        lines += [f"  not swapped, {m}: {why}" for m, why in sorted(self.skipped.items())]
        lines.append(f"Town growth: {self.streets} new streets, {self.junctions} new junctions, {self.trees_cleared} trees and bushes cleared")
        lines += [f"  {name}: {n} buildings, {added} added" for name, n, added in self.towns]
        if self.city:
            c = self.city
            lines.append(f"City: {c.name} at ({c.x:.0f}, {c.z:.0f}), {c.buildings} buildings on {self.city_streets} streets, "
                         f"{self.city_forest_cleared} forest blocks cleared for it{', Names type ' + c.kind if c.kind else ''}")
        if self.square:
            lines.append("City square and main road: " + ", ".join(self.square))
        if self.farms:
            lines.append(f"Farmland: {len(self.farms)} farms, {self.fields} field cells")
            lines += [f"  farm: {f.buildings} buildings at ({f.x:.0f}, {f.z:.0f})" for f in self.farms]
        lines.append(f"Forest floor: {self.forest_added} forest blocks added, {self.forest_blocked} cells left bare by a road or building")
        lines.append(f"Power poles: {self.poles}; street lamps: {self.lamps}; road signs: {self.signs}; "
                     f"radio masts: {self.masts}; road ends joined: {self.road_ends_joined}, looped: {self.road_ends_looped}, ended at a house or farm: {self.road_ends_capped}; paved ground cells: {self.paved}")
        if self.joined:
            lines.append("Towns joined into one by new streets: " + ", ".join(self.joined))
        lines.append(f"Hamlets ({len(self.hamlets)}):")
        lines += [f"  {h.name}: {h.buildings} buildings at ({h.x:.0f}, {h.z:.0f})" for h in self.hamlets]
        return "\n".join(lines)


# ---------------------------------------------------------------- swaps


def fits(old: Building, new: Building) -> tuple[bool, bool]:
    """Whether `new` fits in `old`'s footprint as it is, and turned a quarter."""
    straight = new.width <= old.width + FIT_MARGIN and new.depth <= old.depth + FIT_MARGIN
    turned = new.depth <= old.width + FIT_MARGIN and new.width <= old.depth + FIT_MARGIN
    return straight, turned


def auto_swaps(catalogue: dict[str, Building], placed: dict[str, int]) -> tuple[dict[str, str], dict[str, str]]:
    """A swap table for the models placed on an island: (old -> new, old -> why not)."""
    table, skipped = {}, {}
    usable = [b for b in catalogue.values() if b.usable and b.role in HOUSE_ROLES]
    for model in placed:
        old = catalogue.get(model)
        if old is None:
            continue
        if old.enterable:
            continue
        if LANDMARKS.search(old.base):
            skipped[model] = "landmark: the campaign or map depends on it"
            continue
        if old.role in ("ruin", "church", "other", "fence", "landmark"):
            skipped[model] = f"kept as a {old.role}"
            continue
        group = HOUSE_ROLES[:2] if old.role in HOUSE_ROLES[:2] else (old.role, "small house") if old.role == "shed" else (old.role,)
        if old.role in ("industrial", "military"):
            group = HOUSE_ROLES[:2]
        options = [b for b in usable if b.role in group and any(fits(old, b)) and b.model != model and b.area >= 0.4 * old.area]
        if not options:
            skipped[model] = f"nothing enterable fits {old.width:.1f} x {old.depth:.1f} m"
            continue

        def score(b: Building) -> tuple:
            # the model's own family first (budova4 -> budova4_in), then Resistance, then the biggest
            return (b.base[:6] == old.base[:6], b.resistance and b.area >= 0.5 * old.area, b.area, b.positions)

        table[model] = max(options, key=score).model
    return table, skipped


def save_swaps(table: dict[str, str], skipped: dict[str, str], path: str | Path) -> None:
    lines = ["# old model -> enterable replacement. Edit freely; first column may be just the model's name.", ""]
    lines += [f"{old}  {new}" for old, new in sorted(table.items())]
    lines += ["", "# not swapped:"] + [f"# {m}: {why}" for m, why in sorted(skipped.items())]
    Path(path).write_text("\n".join(lines) + "\n", encoding="utf-8")


def load_swaps(path: str | Path) -> dict[str, str]:
    table = {}
    for line in Path(path).read_text(encoding="utf-8").splitlines():
        line = line.split("#", 1)[0].strip()
        if line:
            old, new = line.split()[:2] if " " in line or "\t" in line else (line, "")
            if new:
                table[old.lower()] = new.lower()
    return table


# ---------------------------------------------------------------- what is where


@dataclass
class Rect:
    x: float
    z: float
    hw: float  # half size along the local x axis
    hd: float  # along z
    ca: float
    sa: float

    @property
    def radius(self) -> float:
        return math.hypot(self.hw, self.hd)

    def axes(self):
        return (self.ca, -self.sa), (self.sa, self.ca)

    def corners(self):
        (ax, az), (dx, dz) = self.axes()
        return [(self.x + i * self.hw * ax + j * self.hd * dx, self.z + i * self.hw * az + j * self.hd * dz)
                for i, j in ((-1, -1), (1, -1), (1, 1), (-1, 1))]

    def overlaps(self, o: "Rect", margin: float = 0.0) -> bool:
        if math.hypot(self.x - o.x, self.z - o.z) > self.radius + o.radius + 2 * margin:
            return False
        dx, dz = o.x - self.x, o.z - self.z
        (a1x, a1z), (b1x, b1z) = self.axes()
        (a2x, a2z), (b2x, b2z) = o.axes()
        for ux, uz in ((a1x, a1z), (b1x, b1z), (a2x, a2z), (b2x, b2z)):
            distance = abs(dx * ux + dz * uz)
            r1 = self.hw * abs(a1x * ux + a1z * uz) + self.hd * abs(b1x * ux + b1z * uz)
            r2 = o.hw * abs(a2x * ux + a2z * uz) + o.hd * abs(b2x * ux + b2z * uz)
            if distance > r1 + r2 + margin:
                return False
        return True


def object_rect(o: WorldObject, hw: float, hd: float) -> Rect:
    return Rect(o.x, o.z, hw, hd, o.matrix[0], -o.matrix[2])


class World:
    """The objects of the new island, indexed for placing more."""

    CELL = 25.0

    def __init__(self, island: Island, catalogue: dict[str, Building], cls: Classifier, land_grid: float, opt: SettleOptions):
        self.island = island
        self.catalogue = catalogue
        self.cls = cls
        self.g = land_grid
        self.opt = opt
        self.rng = random.Random(opt.seed)
        self.solid: dict[tuple[int, int], list[Rect]] = {}
        self.plants: dict[tuple[int, int], list[WorldObject]] = {}
        self.gone: set[int] = set()
        self.next_id = island.max_object_id() + 1
        self.new: list[WorldObject] = []
        self.report = SettleReport()
        self.journal: list = []
        self.forest_rects: dict[int, Rect] = {}
        self.road_rects: dict[int, Rect] = {}
        self.paint: dict[int, str] = {}  # cell -> ground type, applied by apply_paint
        self.paving: dict[int, str] = {}  # cell -> paving texture, applied by apply_paint
        for o in island.objects:
            self._index(o)

    def texture_index(self, name: str) -> int | None:
        """The island's texture for a name (a stem like zbh, or a full path such as
        o\\beton.pac from the Resistance addon), added to its table if need be."""
        textures = self.island.textures
        for i, t in enumerate(textures):
            if t and (t.lower() == name.lower() or ground.stem(t) == name.lower()):
                return i
        if "\\" not in name or len(textures) >= 512:
            return None
        textures.append(name)
        return len(textures) - 1

    def clear_forest(self, x: float, z: float, r: float) -> int:
        """Take out the forest blocks within r of (x, z), and mark their ground as grass."""
        cleared = 0
        for o in self.island.objects:
            if id(o) in self.forest_rects and id(o) not in self.gone and math.hypot(o.x - x, o.z - z) <= r:
                self.remove(o)
                rect = self.forest_rects[id(o)]
                for c in self._cells(rect):
                    if rect in self.solid.get(c, ()):
                        self.solid[c].remove(rect)
                self.paint[int(o.z // self.g) * self.island.grid + int(o.x // self.g)] = ""
                cleared += 1
        return cleared

    def apply_paint(self) -> None:
        """Give the marked cells a new ground type ("" for the bridge type, grass), keeping
        every border on a stock tile; then lay the paving, which like the stock squares is
        a texture of its own with a plain edge."""
        isl = self.island
        for cell, name in self.paving.items():
            index = self.texture_index(name)
            if index is not None and ground.corners_of(isl.textures[isl.tex[cell]]) is not None:
                isl.tex[cell] = index
                self.report.paved += 1
        self.paving.clear()
        if not self.paint:
            return
        m = isl.grid
        tiles = ground.Tiles(isl.textures)
        if not tiles.has_transitions:
            return
        vertices = ground.vertex_types(tiles, isl.tex, m)
        bridge = ground.bridge_type(tiles)
        side = m + 1
        touched = set()
        for cell, kind in self.paint.items():
            z, x = divmod(cell, m)
            for dx, dz in ((0, 0), (1, 0), (0, 1), (1, 1)):
                vertices[(z + dz) * side + x + dx] = kind or bridge
            for cz in range(z - 1, z + 2):
                for cx in range(x - 1, x + 2):
                    if 0 <= cx < m and 0 <= cz < m:
                        touched.add(cz * m + cx)
        special = {i for i in range(m * m) if tiles.corners(isl.tex[i]) is None}
        ground.relax(vertices, m, tiles, special, Counter(vertices))
        for i in range(m * m):
            if i in special:
                continue
            z, x = divmod(i, m)
            c = tuple(vertices[(z + dz) * side + x + dx] for dx, dz in ((0, 0), (1, 0), (0, 1), (1, 1)))
            if i in touched or tiles.tile(c) != isl.tex[i]:
                found = tiles.tile(c)
                if found is not None:
                    isl.tex[i] = found
        self.paint.clear()

    def _cells(self, r: Rect):
        rad = r.radius
        for x in range(int((r.x - rad) // self.CELL), int((r.x + rad) // self.CELL) + 1):
            for z in range(int((r.z - rad) // self.CELL), int((r.z + rad) // self.CELL) + 1):
                yield (x, z)

    def _add_solid(self, r: Rect) -> None:
        for c in self._cells(r):
            self.solid.setdefault(c, []).append(r)

    def _index(self, o: WorldObject) -> None:
        kind = self.cls.kind(o.name)
        if kind in ("tree", "bush"):
            self.plants.setdefault((int(o.x // self.CELL), int(o.z // self.CELL)), []).append(o)
        elif kind == "forest":
            rect = object_rect(o, 25.0, 25.0)
            self.forest_rects[id(o)] = rect
            self._add_solid(rect)
        elif kind == "road":
            rect = road_rect(o, self.cls)
            self.road_rects[id(o)] = rect
            self._add_solid(rect)
        elif kind in ("building", "fence", "bridge"):
            b = self.catalogue.get(o.name.lower())
            hw, hd = (b.width / 2, b.depth / 2) if b else (5.0, 5.0) if kind != "fence" else (2.0, 0.5)
            self._add_solid(object_rect(o, hw, hd))

    def hits(self, r: Rect, margin: float = 0.0) -> bool:
        seen = set()
        for c in self._cells(Rect(r.x, r.z, r.hw + margin, r.hd + margin, r.ca, r.sa)):
            for s in self.solid.get(c, ()):
                if id(s) not in seen:
                    seen.add(id(s))
                    if r.overlaps(s, margin):
                        return True
        return False

    def ground_ok(self, r: Rect, spread: float = 2.0, sea: float = 3.0) -> bool:
        hs = [self.island.height_at(x, z, self.g) for x, z in r.corners()] + [self.island.height_at(r.x, r.z, self.g)]
        return min(hs) >= sea and max(hs) - min(hs) <= spread

    def clear_plants(self, r: Rect, margin: float = 2.5) -> None:
        grown = Rect(r.x, r.z, r.hw + margin, r.hd + margin, r.ca, r.sa)
        for x in range(int((r.x - grown.radius) // self.CELL), int((r.x + grown.radius) // self.CELL) + 1):
            for z in range(int((r.z - grown.radius) // self.CELL), int((r.z + grown.radius) // self.CELL) + 1):
                for o in self.plants.get((x, z), ()):
                    if id(o) not in self.gone and grown.overlaps(Rect(o.x, o.z, 0.5, 0.5, 1.0, 0.0)):
                        self.gone.add(id(o))
                        self.journal.append(("plant", o))
                        self.report.trees_cleared += 1

    def add(self, name: str, x: float, z: float, angle: float, lift: float = 0.0, rect: Rect | None = None) -> WorldObject:
        ca, sa = math.cos(angle), math.sin(angle)
        y = self.island.height_at(x, z, self.g) + lift
        o = WorldObject(self.next_id, name, [ca, 0.0, -sa, 0.0, 1.0, 0.0, sa, 0.0, ca, x, y, z])
        self.next_id += 1
        self.new.append(o)
        self.journal.append(("object", o))
        if rect is not None:
            self._add_solid(rect)
            self.journal.append(("solid", rect))
        return o

    def undo(self, mark: int) -> None:
        while len(self.journal) > mark:
            what, item = self.journal.pop()
            if what == "object":
                self.new.remove(item)
            elif what == "plant":
                self.gone.discard(id(item))
                self.report.trees_cleared -= 1
            elif what == "gone":
                self.gone.discard(item)
            elif what == "solid":
                for c in self._cells(item):
                    self.solid[c].remove(item)
            elif what == "unsolid":
                self._add_solid(item)

    def building(self, b: Building, x: float, z: float, angle: float, margin: float = 3.0) -> WorldObject | None:
        """Add a building if the ground and the space allow it."""
        ca, sa = math.cos(angle), math.sin(angle)
        r = Rect(x, z, b.width / 2, b.depth / 2, ca, sa)
        if not self.ground_ok(r) or self.hits(r, margin):
            return None
        self.clear_plants(r)
        o = self.add(b.model, x, z, angle, b.height + 5.0, r)
        self.seat(o, b, r)
        return o

    def seat(self, o: WorldObject, b: Building, r: Rect) -> None:
        """Set a building's base on the lowest ground under it (the uphill side goes into the
        slope, as on stock islands), when the stock islands tell how high its origin sits.
        Otherwise it stays high and the engine drops its origin onto the ground on load."""
        if math.isnan(b.seat_offset):
            return
        low = min(self.island.height_at(cx, cz, self.g) for cx, cz in r.corners() + [(r.x, r.z)])
        o.matrix[10] = low + b.seat_offset

    def remove(self, o: WorldObject) -> None:
        self.gone.add(id(o))
        self.journal.append(("gone", id(o)))

    def remove_road(self, o: WorldObject) -> None:
        """Take out a road piece and the space it held."""
        self.remove(o)
        rect = self.road_rects.pop(id(o), None)
        if rect is not None:
            for c in self._cells(rect):
                if rect in self.solid.get(c, ()):
                    self.solid[c].remove(rect)
            self.journal.append(("unsolid", rect))

    def flatten(self, x: float, z: float, r: float, fade: float = 60.0) -> float:
        """Level the ground within r of (x, z) to its mean, fading out over `fade` metres,
        keeping everything standing there at its height above the ground. Returns the level."""
        isl = self.island
        g = self.g
        m = isl.grid
        near = [o for o in isl.objects + self.new if id(o) not in self.gone and math.hypot(o.x - x, o.z - z) < r + fade + g]
        before = [isl.height_at(o.x, o.z, g) for o in near]
        verts = [(i, j) for j in range(max(int((z - r - fade) // g), 0), min(int((z + r + fade) // g) + 2, m))
                 for i in range(max(int((x - r - fade) // g), 0), min(int((x + r + fade) // g) + 2, m))]
        inner = [isl.heights[j * m + i] for i, j in verts if math.hypot(i * g - x, j * g - z) <= r]
        if not inner:
            return isl.height_at(x, z, g)
        level = sum(inner) / len(inner)
        for i, j in verts:
            w = 1.0 - _smoothstep(r, r + fade, math.hypot(i * g - x, j * g - z))
            isl.heights[j * m + i] += w * (level - isl.heights[j * m + i])
        for o, h in zip(near, before):
            o.matrix[10] += isl.height_at(o.x, o.z, g) - h
        return level


def _smoothstep(e0: float, e1: float, v: float) -> float:
    t = min(max((v - e0) / (e1 - e0), 0.0), 1.0)
    return t * t * (3 - 2 * t)


def road_rect(o: WorldObject, cls: Classifier) -> Rect:
    base = cls.base(o.name)
    if base not in roads.ROAD_MODELS:
        return object_rect(o, 5.0, 12.5)
    conns = roads._world_conns(o, base)
    (ax, az, _, _), (bx, bz, _, _) = conns[:2]
    half = math.hypot(ax - bx, az - bz) / 2
    a = roads._heading(bx - ax, bz - az)
    return Rect((ax + bx) / 2, (az + bz) / 2, 5.0, half, math.cos(a), math.sin(a))


# ---------------------------------------------------------------- swaps, applied


def apply_swaps(world: World, table: dict[str, str], road_near) -> None:
    rep = world.report
    for o in world.island.objects:
        name = o.name.lower()
        if world.cls.kind(name) != "building":
            continue
        rep.buildings_before += 1
        old = world.catalogue.get(name)
        if old and old.enterable:
            rep.enterable_before += 1
        target = table.get(name) or table.get(world.cls.base(name))
        if not target:
            continue
        new = world.catalogue.get(target)
        if old is None or new is None or not new.enterable:
            rep.skipped[name] = f"replacement {target} is not an enterable model in the catalogue"
            continue
        straight, turned = fits(old, new)
        if not (straight or turned):
            rep.skipped[name] = f"{target} does not fit its footprint"
            continue
        turns = (0.0, math.pi) if straight else (math.pi / 2, -math.pi / 2)
        angle = roads._heading(o.matrix[6], o.matrix[8])
        best = angle + turns[0]
        tx, tz = road_near(o.x, o.z)
        if tx is not None and (new.door_x or new.door_z):
            def score(a: float) -> float:
                dx, dz = roads._rot(new.door_x, new.door_z, a)
                return dx * (tx - o.x) + dz * (tz - o.z)

            best = max((angle + t for t in turns), key=score)
        ca, sa = math.cos(best), math.sin(best)
        o.name = new.model
        o.matrix[0], o.matrix[2], o.matrix[6], o.matrix[8] = ca, -sa, sa, ca
        o.matrix[10] = world.island.height_at(o.x, o.z, world.g) + new.height + 5.0
        world.seat(o, new, object_rect(o, new.width / 2, new.depth / 2))
        got = rep.swapped.get(name, (new.model, 0))
        rep.swapped[name] = (new.model, got[1] + 1)


# ---------------------------------------------------------------- laying new roads


def _road_object(world: World, p: roads.Placed, rect: bool = True) -> WorldObject:
    name = f"data3d\\{p.base}.p3d"
    ca, sa = math.cos(p.angle), math.sin(p.angle)
    o = world.add(name, p.x, p.z, p.angle)
    if rect:
        r = road_rect(o, world.cls)
        world.road_rects[id(o)] = r
        world._add_solid(r)
        world.journal.append(("solid", r))
    return o


def _tee(world: World, piece: WorldObject, u: tuple[float, float], side: str):
    """Turn a 25 m straight into a junction and a 12.5 m straight. Returns the side
    arm as (x, z, heading), or None if this piece can't take one."""
    base = world.cls.base(piece.name)
    through = THROUGH_ROADS.get(base)
    kr = SIDE_ROAD.get((through, side)) if through else None
    if not kr:
        return None
    conn = roads._world_conns(piece, base)
    x, z = conn[0][0], conn[0][1]
    travel = roads._heading(-conn[0][2], -conn[0][3])
    for reverse in (False, True):
        p = roads._piece(kr, reverse)
        placed = roads._place(p, x, z, travel)
        ca, sa = math.cos(placed.angle), math.sin(placed.angle)
        probe = WorldObject(-1, f"data3d\\{kr}.p3d", [ca, 0, -sa, 0, 1, 0, sa, 0, ca, placed.x, 0, placed.z])
        arm = roads._world_conns(probe, kr)[2]
        if arm[2] * u[0] + arm[3] * u[1] > 0:
            break
    else:
        return None
    world.remove(piece)
    _road_object(world, placed, rect=False)
    ex, ez, ea = roads._exit(p, x, z, travel)
    straight = roads._piece(f"{through}12", False)
    _road_object(world, roads._place(straight, ex, ez, ea), rect=False)
    heading = roads._heading(arm[2], arm[3])
    sign(world, (arm[0], arm[1], heading), GIVE_WAY)
    return arm[0], arm[1], heading


GIVE_WAY = r"data3d\znacka_prednost.p3d"
HOSPITAL_SIGN = r"data3d\znacka_hospital.p3d"


def sign(world: World, arm, model: str, back: float = 6.0, side: float = 7.5) -> None:
    """A road sign on a side road, on the right as you drive towards the junction."""
    x, z, a = arm
    ux, uz = math.sin(a), math.cos(a)
    rx, rz = -math.cos(a), math.sin(a)  # right of a car driving in towards the junction
    sx, sz = x + ux * back + rx * side, z + uz * back + rz * side
    if not world.hits(Rect(sx, sz, 0.4, 0.4, 1.0, 0.0), 0.3):
        world.add(model, sx, sz, a, 5.0, Rect(sx, sz, 0.3, 0.3, 1.0, 0.0))
        world.report.signs += 1


def _street(world: World, start, length: float, kind: str, wiggle: float = 8.0):
    """Lay a road from a side arm, ending in a road end piece. Returns its path or None."""
    x, z, a = start
    ux, uz = math.sin(a), math.cos(a)
    vx, vz = uz, -ux
    n = max(2, int(length // 25))
    raw = [(x, z, kind), (x + 14 * ux, z + 14 * uz, kind)]
    amp = world.rng.uniform(-wiggle, wiggle)
    for i in range(1, n + 1):
        s = length * i / n
        off = amp * math.sin(math.pi * s / length)
        raw.append((x + s * ux + off * vx, z + s * uz + off * vz, kind))
    pts, kinds = roads._densify(raw)
    roads._smooth(pts, 3, 0)
    path = roads._Path(pts, kinds)
    for i in range(2, len(path.x) - 1, 2):  # clear ground all the way
        r = Rect(path.x[i], path.z[i], 6.0, 7.0, math.cos(path.ang[i]), math.sin(path.ang[i]))
        if not world.ground_ok(r, spread=3.5) or world.hits(r):
            return None
    found = roads._lay(path, x, z, a, None)
    if not found:
        return None
    laid, _ = found
    for p, px, pz, pa in laid:
        placed = roads._place(p, px, pz, pa)
        _road_object(world, placed)
    ex, ez, ea = roads._exit(*laid[-1])
    cap = roads._piece(f"{'asfaltka' if kind == 'asfaltka' else 'cesta'}6konec", False)
    _road_object(world, roads._place(cap, ex, ez, ea))
    return path


def _close_road(world: World, start, end, via: list[tuple[float, float]], kind: str):
    """A road from one side arm to another through the given points, its pieces fitted so
    it meets both arms. Returns its path, or None if the way is blocked."""
    x, z, a = start
    ex, ez, ea = end
    ux, uz = math.sin(a), math.cos(a)
    vx, vz = math.sin(ea), math.cos(ea)
    raw = [(x, z, kind), (x + 14 * ux, z + 14 * uz, kind)]
    raw += [(px, pz, kind) for px, pz in via]
    raw += [(ex + 14 * vx, ez + 14 * vz, kind), (ex, ez, kind)]
    pts, kinds = roads._densify(raw)
    roads._smooth(pts, 3, 3)
    path = roads._Path(pts, kinds)
    for i in range(2, len(path.x) - 3, 2):
        r = Rect(path.x[i], path.z[i], 6.0, 7.0, math.cos(path.ang[i]), math.sin(path.ang[i]))
        if not world.ground_ok(r, spread=3.5) or world.hits(r):
            return None
    found = roads._lay(path, x, z, a, (ex, ez, ea + math.pi))
    if not found:
        return None
    laid = roads._close(found[0], (ex, ez, ea + math.pi))
    for p, px, pz, pa in laid:
        _road_object(world, roads._place(p, px, pz, pa))
    return path


# ---------------------------------------------------------------- lots


def _facing(b: Building, fx: float, fz: float) -> tuple[float, float, float]:
    """Model angle that points the door along (fx, fz), and the building's half sizes
    along and across that direction."""
    if abs(b.door_x) > abs(b.door_z):
        axis = math.pi / 2 if b.door_x > 0 else -math.pi / 2
        along, across = b.width / 2, b.depth / 2
    else:
        axis = 0.0 if b.door_z >= 0 else math.pi
        along, across = b.depth / 2, b.width / 2
    return roads._heading(fx, fz) - axis, along, across


FENCE_OVERLAP = 0.04  # stock fences are laid a few cm shorter than a panel, so panels meet


def _fence(world: World, panel: Building, ax: float, az: float, bx: float, bz: float) -> None:
    length = math.hypot(bx - ax, bz - az)
    size = max(panel.width, panel.depth) - FENCE_OVERLAP
    if size < 0.5 or length < size - 0.01:
        return
    n = int(length / size + 0.01)
    ux, uz = (bx - ax) / length, (bz - az) / length
    heading = roads._heading(ux, uz) + (math.pi / 2 if panel.width > panel.depth else 0.0)
    ca, sa = math.cos(heading), math.sin(heading)
    long_x = panel.width > panel.depth
    for i in range(n):
        s = (i + 0.5) * size + (length - n * size) / 2
        x, z = ax + ux * s, az + uz * s
        r = Rect(x, z, panel.width / 2, panel.depth / 2, ca, sa)
        # checked a little short, so the panel it meets in the line doesn't count as in the way
        probe = Rect(x, z, panel.width / 2 - (0.4 if long_x else 0), panel.depth / 2 - (0 if long_x else 0.4), ca, sa)
        if not world.hits(probe, 0.1):
            world.add(panel.model, x, z, heading, panel.height + 5.0, r)


BUSHES = (r"data3d\krovi2.p3d", r"data3d\krovi3.p3d", r"data3d\ker listnac.p3d", r"data3d\ker buxus.p3d")
STREET_TREES = (r"data3d\str lipa.p3d", r"data3d\str javor.p3d", r"data3d\str kastan.p3d")
POLE = r"data3d\sloupyeli.p3d"
POLE_SPACING = 60.0  # stock Everon: 50 to 75 m apart
PAVING = "zbh"  # the paved ground of Morton's square


def _bushes(world: World, x: float, z: float, n: int, spread: float = 8.0) -> None:
    for _ in range(n):
        bx, bz = x + world.rng.uniform(-spread, spread), z + world.rng.uniform(-spread, spread)
        if world.island.height_at(bx, bz, world.g) > 2 and not world.hits(Rect(bx, bz, 1.2, 1.2, 1.0, 0.0), 0.5):
            world.add(world.rng.choice(BUSHES), bx, bz, world.rng.uniform(0, 2 * math.pi), 20.0, None)


def street_trees(world: World, path, offset: float = 8.5, every: float = 18.0) -> None:
    """A row of trees along a town street, on alternate sides, clear of houses and doors."""
    s, side = every / 2, 1
    while s < path.length - 6.0:
        i = min(int(s / roads.PATH_STEP), len(path.ang) - 1)
        ux, uz = math.sin(path.ang[i]), math.cos(path.ang[i])
        tx, tz = path.x[i] + side * uz * offset, path.z[i] - side * ux * offset
        if world.island.height_at(tx, tz, world.g) > 2 and not world.hits(Rect(tx, tz, 1.5, 1.5, 1.0, 0.0), 2.0):
            world.add(world.rng.choice(STREET_TREES), tx, tz, world.rng.uniform(0, 2 * math.pi), 40.0, Rect(tx, tz, 0.6, 0.6, 1.0, 0.0))
        s += every
        side = -side


def poles(world: World, path, offset: float = 9.0) -> None:
    """Power poles along a new road, as stock Everon has along its roads."""
    s = POLE_SPACING / 2
    while s < path.length - 5.0:
        i = min(int(s / roads.PATH_STEP), len(path.ang) - 1)
        ux, uz = math.sin(path.ang[i]), math.cos(path.ang[i])
        for side in (1, -1):
            px, pz = path.x[i] + side * uz * offset, path.z[i] - side * ux * offset
            if world.island.height_at(px, pz, world.g) > 1 and not world.hits(Rect(px, pz, 0.8, 0.8, 1.0, 0.0), 0.5):
                world.add(POLE, px, pz, path.ang[i], 15.0, Rect(px, pz, 0.4, 0.4, 1.0, 0.0))
                world.report.poles += 1
                break
        s += POLE_SPACING


LAMP = r"data3d\lampazel.p3d"  # StreetLampMetal: lights up at night


def lamps(world: World, path, offset: float = 6.5, every: float = 30.0) -> None:
    """Street lamps along a town street, on alternate sides."""
    s, side = every / 3, -1
    while s < path.length - 6.0:
        i = min(int(s / roads.PATH_STEP), len(path.ang) - 1)
        ux, uz = math.sin(path.ang[i]), math.cos(path.ang[i])
        lx, lz = path.x[i] + side * uz * offset, path.z[i] - side * ux * offset
        if world.island.height_at(lx, lz, world.g) > 1 and not world.hits(Rect(lx, lz, 0.6, 0.6, 1.0, 0.0), 0.5):
            world.add(LAMP, lx, lz, path.ang[i] + side * math.pi / 2, 8.0, Rect(lx, lz, 0.3, 0.3, 1.0, 0.0))
            world.report.lamps += 1
        s += every
        side = -side


def pave(world: World, x: float, z: float, hw: float, hd: float, ca: float = 1.0, sa: float = 0.0,
         texture: str = "") -> None:
    """Mark the ground cells under a rectangle for paving: Morton's square, or another
    texture by name."""
    r = Rect(x, z, hw, hd, ca, sa)
    g = world.g
    n = world.island.grid
    step = g / 2
    (ax, az), (dx, dz) = r.axes()
    points = [(x + i * step * ax + j * step * dx, z + i * step * az + j * step * dz)
              for i in range(-int(hw // step), int(hw // step) + 1) for j in range(-int(hd // step), int(hd // step) + 1)]
    for cx, cz in r.corners() + points:
        i, j = int(cx // g), int(cz // g)
        if 0 <= i < n and 0 <= j < n and world.island.height_at((i + 0.5) * g, (j + 0.5) * g, g) > 2:
            if texture or j * n + i not in world.paving:
                world.paving[j * n + i] = texture or PAVING


def _trees(world: World, x: float, z: float, n: int) -> None:
    for _ in range(n):
        tx, tz = x + world.rng.uniform(-9, 9), z + world.rng.uniform(-9, 9)
        if world.island.height_at(tx, tz, world.g) > 3 and not world.hits(Rect(tx, tz, 1.5, 1.5, 1.0, 0.0), 1.0):
            world.add(world.rng.choice(ORCHARD), tx, tz, world.rng.uniform(0, 2 * math.pi), 40.0, None)


def _lot(world: World, b: Building, x: float, z: float, nx: float, nz: float, fence: Building | None) -> float:
    """A building set back from a road point on side (nx, nz), door to the road, with a
    fence behind it and fruit trees. Returns the room it took along the road, 0 if none."""
    angle, along, across = _facing(b, -nx, -nz)
    setback = 5.0 + along + world.rng.uniform(4.0, 9.0)
    cx, cz = x + nx * setback, z + nz * setback
    if world.building(b, cx, cz, angle) is None:
        return 0.0
    # shrubs at the side of the house, where they don't block the door
    tx, tz = -nz, nx
    for side in (-1, 1):
        if world.rng.random() < 0.6:
            _bushes(world, cx + tx * side * (across + 3.0), cz + tz * side * (across + 3.0), world.rng.randint(1, 2), 2.0)
    if fence is not None and world.rng.random() < 0.7:
        # whole panels on every side, so the sides end exactly at the back corners
        size = max(fence.width, fence.depth) - FENCE_OVERLAP
        wide = math.ceil(2 * (across + 4.0) / size) * size / 2
        back = setback + along + 6.0
        front = back - math.ceil((along * 2 + 8.0) / size) * size
        bx, bz = x + nx * back, z + nz * back
        _fence(world, fence, bx - tx * wide, bz - tz * wide, bx + tx * wide, bz + tz * wide)
        for side in (-1, 1):
            fx, fz = x + nx * front + tx * side * wide, z + nz * front + tz * side * wide
            _fence(world, fence, fx, fz, bx + tx * side * wide, bz + tz * side * wide)
        _trees(world, bx - nx * 4, bz - nz * 4, world.rng.randint(0, 2))
    return 2 * across


def _mix(world: World, near: list[WorldObject]) -> list[Building]:
    """The town's own mix of enterable buildings."""
    out = []
    for o in near:
        b = world.catalogue.get(o.name.lower())
        if b and b.usable and b.role in HOUSE_ROLES and b.role != "barn":
            out.append(b)
    if not out:
        out = [b for b in world.catalogue.values() if b.usable and b.role == "small house"]
    return out


# ---------------------------------------------------------------- towns


def grow_towns(world: World, blocks) -> None:
    objects = world.island.objects
    rng = world.rng
    for block in blocks:
        ring = block.radius
        cx, cz = block.new_x, block.new_z
        inside = [o for o in objects if id(o) not in world.gone and math.hypot(o.x - cx, o.z - cz) <= ring]
        houses = [o for o in inside if world.cls.kind(o.name) == "building"
                  and (b := world.catalogue.get(o.name.lower())) and b.role in HOUSE_ROLES]
        if len(houses) < 4:
            continue
        growth = world.opt.town_growth.get(block.name.lower(), world.opt.growth)
        target = int(round(len(houses) * growth))
        street_limit = max(world.opt.streets_per_town, int(round(world.opt.streets_per_town * growth / max(world.opt.growth, 0.01))))
        fences = [world.catalogue.get(o.name.lower()) for o in inside if world.cls.kind(o.name) == "fence"]
        fences = [f for f in fences if f and f.role == "fence" and max(f.width, f.depth) >= 1.5]
        fence = max(fences, key=lambda f: fences.count(f)) if fences else None
        mix = _mix(world, houses)
        placed = 0

        def close(x: float, z: float) -> bool:
            return min(math.hypot(h.x - x, h.z - z) for h in houses) <= world.opt.near_town

        def build_along(path, sides=(-1, 1), start: float = 15.0, anywhere: bool = False) -> None:
            nonlocal placed
            for side in sides:
                s = start
                while s < path.length - 8.0 and placed < target:
                    i = min(int(s / roads.PATH_STEP), len(path.ang) - 1)
                    px, pz = path.x[i], path.z[i]
                    ux, uz = math.sin(path.ang[i]), math.cos(path.ang[i])
                    b = rng.choice(mix)
                    used = 0.0
                    if anywhere or close(px, pz):
                        used = _lot(world, b, px, pz, side * uz, -side * ux, fence)
                    placed += used > 0
                    s += used + rng.uniform(9.0, 16.0) if used else 8.0

        # a town that grew together from separate villages (Saint Phillippe) gets streets
        # with houses between its parts, so it reads as one town
        if block.name.lower() in world.opt.town_growth:
            planned = target
            target = 10**6  # the joining streets are lined all the way, on top of the town's growth
            _join_parts(world, houses, build_along)
            target = planned + placed
            if world.report.joined and world.report.joined[-1] == "?":
                world.report.joined[-1] = block.name

        # new streets off the town's straight roads, outermost first
        pieces = [o for o in inside if world.cls.base(o.name) in THROUGH_ROADS]
        rng.shuffle(pieces)
        pieces.sort(key=lambda o: -math.hypot(o.x - cx, o.z - cz))
        streets = 0
        taken: list[tuple[float, float]] = []
        for piece in pieces:
            if streets >= street_limit or placed >= target:
                break
            if id(piece) in world.gone or not close(piece.x, piece.z):
                continue
            if any(math.hypot(piece.x - x, piece.z - z) < 90.0 for x, z in taken):
                continue
            conn = roads._world_conns(piece, world.cls.base(piece.name))
            dx, dz = conn[1][0] - conn[0][0], conn[1][1] - conn[0][1]
            d = math.hypot(dx, dz) or 1.0
            for side in (1, -1):
                ux, uz = side * dz / d, -side * dx / d
                if ux * (piece.x - cx) + uz * (piece.z - cz) < 0:
                    continue
                mark = len(world.journal)
                arm = _tee(world, piece, (ux, uz), "asfaltka")
                if arm is None:
                    world.undo(mark)
                    continue
                path = _street(world, arm, rng.uniform(110.0, 220.0), "asfaltka")
                if path is None:
                    world.undo(mark)
                    continue
                streets += 1
                world.report.streets += 1
                world.report.junctions += 1
                taken.append((piece.x, piece.z))
                build_along(path)
                street_trees(world, path)
                poles(world, path)
                if len(houses) >= LARGE_TOWN // 2:
                    lamps(world, path)
                break

        # then houses along roads the town already has
        frontage = [o for o in objects if world.cls.kind(o.name) == "road" and id(o) not in world.gone
                    and math.hypot(o.x - cx, o.z - cz) <= ring + 400.0 and world.cls.base(o.name) in roads.ROAD_MODELS]
        rng.shuffle(frontage)
        for piece in frontage:
            if placed >= target:
                break
            if not close(piece.x, piece.z):
                continue
            conn = roads._world_conns(piece, world.cls.base(piece.name))
            mx, mz = (conn[0][0] + conn[1][0]) / 2, (conn[0][1] + conn[1][1]) / 2
            ux, uz = conn[1][0] - conn[0][0], conn[1][1] - conn[0][1]
            n = math.hypot(ux, uz) or 1.0
            for side in (1, -1):
                if placed < target and _lot(world, rng.choice(mix), mx, mz, side * uz / n, -side * ux / n, fence):
                    placed += 1
        world.report.towns.append((block.name, len(houses), placed))
        # bigger towns: paved ground round their houses, as in the middle of Morton, and a mast
        if len(houses) + placed >= LARGE_TOWN:
            radio_mast(world, cx, cz, ring)
            reach = ring + 450.0
            for o in ([h for h in houses] + world.new) if TOWN_PAVING else ():
                b = world.catalogue.get(o.name.lower())
                if (b and b.role in HOUSE_ROLES and b.role != "barn" and id(o) not in world.gone
                        and math.hypot(o.x - cx, o.z - cz) <= reach):
                    pave(world, o.x, o.z, b.width / 2 + 6.0, b.depth / 2 + 6.0, o.matrix[0], -o.matrix[2])


LARGE_TOWN = 30  # houses, counting the new ones
# Yev 2026-11-24: no generated paving round town houses: it showed as hard-edged 50 m
# squares; the cells keep their natural ground (stock Morton and hand-painted cells stay)
TOWN_PAVING = False
MAST = "vysilac_fm"


def radio_mast(world: World, cx: float, cz: float, ring: float) -> bool:
    """A radio mast on the highest open ground just outside a town, near a road."""
    b = next((v for v in world.catalogue.values() if v.base == MAST), None)
    if b is None:
        return False
    spots = []
    for k in range(24):
        a = k * math.pi / 12
        for r in (ring + 60.0, ring + 140.0, ring + 240.0):
            x, z = cx + r * math.sin(a), cz + r * math.cos(a)
            spots.append((world.island.height_at(x, z, world.g), x, z))
    for _, x, z in sorted(spots, reverse=True):
        rect = Rect(x, z, b.width / 2 + 3, b.depth / 2 + 3, 1.0, 0.0)
        if not world.ground_ok(rect, spread=3.0, sea=5.0) or world.hits(rect):
            continue
        if not any(math.hypot(r.x - x, r.z - z) < 250.0 for r in world.road_rects.values()):
            continue
        if world.building(b, x, z, world.rng.uniform(0, math.pi), margin=3.0):
            world.report.masts += 1
            return True
    return False


def _join_parts(world: World, houses: list, build_along) -> int:
    """Streets lined with houses between the separate parts of one town. Returns how many
    more houses the town should get for them."""
    groups: list[list] = []
    for h in houses:
        near = [g for g in groups if any(math.hypot(h.x - o.x, h.z - o.z) < 150.0 for o in g)]
        merged = [h]
        for g in near:
            merged += g
            groups.remove(g)
        groups.append(merged)
    groups = [g for g in groups if len(g) >= 5]
    if len(groups) < 2:
        return 0
    centre = lambda g: (sum(o.x for o in g) / len(g), sum(o.z for o in g) / len(g))
    pairs = []
    for i in range(len(groups)):
        for j in range(i + 1, len(groups)):
            d = min(math.hypot(a.x - b.x, a.z - b.z) for a in groups[i] for b in groups[j])
            if 150.0 < d < 1200.0:
                pairs.append((d, i, j))
    pairs.sort()
    extra = 0
    joined = 0
    for d, i, j in pairs[:4]:
        ends = []
        for a, b in ((groups[i], groups[j]), (groups[j], groups[i])):
            bx, bz = centre(b)
            pieces = [o for o in world.island.objects + world.new if id(o) not in world.gone
                      and world.cls.base(o.name) in THROUGH_ROADS and min(math.hypot(o.x - h.x, o.z - h.z) for h in a) < 120.0]
            pieces.sort(key=lambda o: math.hypot(o.x - bx, o.z - bz))
            ends.append((pieces[:3], bx, bz))
        done = False
        for pa in ends[0][0]:
            for pb in ends[1][0]:
                mark = len(world.journal)
                ua = (pb.x - pa.x, pb.z - pa.z)
                n = math.hypot(*ua) or 1.0
                arm_a = _tee(world, pa, (ua[0] / n, ua[1] / n), "asfaltka")
                arm_b = _tee(world, pb, (-ua[0] / n, -ua[1] / n), "asfaltka") if arm_a else None
                path = None
                if arm_a and arm_b:
                    path = _close_road(world, arm_a, arm_b, [((pa.x + pb.x) / 2, (pa.z + pb.z) / 2)], "asfaltka")
                if path is None:
                    world.undo(mark)
                    continue
                houses_now = int(path.length / 30.0)
                extra += houses_now
                build_along(path, anywhere=True)
                street_trees(world, path)
                poles(world, path)
                lamps(world, path)
                world.report.streets += 1
                world.report.junctions += 2
                joined += 1
                done = True
                break
            if done:
                break
    if joined:
        world.report.joined.append("?")
    return extra


def join_road_ends(world: World, reach: float = 45.0) -> None:
    """Where two dead ends are close, take out both end pieces and lay a road between."""
    cls = world.cls
    pieces = [o for o in world.island.objects + world.new if id(o) not in world.gone and cls.kind(o.name) == "road"
              and cls.base(o.name) in roads.ROAD_MODELS]
    grid: dict[tuple[int, int], list] = {}
    for o in pieces:
        for x, z, _, _ in roads._world_conns(o, cls.base(o.name)):
            grid.setdefault((int(x // 10), int(z // 10)), []).append((id(o), x, z))
    ends = []
    for o in pieces:
        base = cls.base(o.name)
        if "konec" not in base:
            continue
        for x, z, hx, hz in roads._world_conns(o, base):
            linked = any(i != id(o) and math.hypot(x - px, z - pz) < 1.5
                         for ax in range(int(x // 10) - 1, int(x // 10) + 2)
                         for az in range(int(z // 10) - 1, int(z // 10) + 2)
                         for i, px, pz in grid.get((ax, az), ()))
            if linked:  # the end the road comes in at: drive on from there, into the dead end
                ends.append((o, (x, z, roads._heading(-hx, -hz)), roads.road_type(base)))
                break
    pairs = sorted((math.hypot(a[1][0] - b[1][0], a[1][1] - b[1][1]), i, j)
                   for i, a in enumerate(ends) for j, b in enumerate(ends) if i < j)
    used: set[int] = set()
    for d, i, j in pairs:
        if d > reach or i in used or j in used:
            continue
        (a, arm_a, kind), (b, arm_b, _) = ends[i], ends[j]
        mark = len(world.journal)
        world.remove_road(a)
        world.remove_road(b)
        mid = ((arm_a[0] + arm_b[0]) / 2, (arm_a[1] + arm_b[1]) / 2)
        if _close_road(world, arm_a, arm_b, [mid], "cesta" if kind == "cesta" else "asfaltka") is None:
            world.undo(mark)
            continue
        used |= {i, j}
        world.report.road_ends_joined += 1
    # further apart, two dead ends that point at each other make a loop
    for d, i, j in pairs:
        if d <= reach or d > LOOP_REACH or i in used or j in used:
            continue
        (a, arm_a, kind), (b, arm_b, _) = ends[i], ends[j]
        if not (_facing_point(arm_a, arm_b[0], arm_b[1]) and _facing_point(arm_b, arm_a[0], arm_a[1])):
            continue
        mark = len(world.journal)
        world.remove_road(a)
        world.remove_road(b)
        mid = ((arm_a[0] + arm_b[0]) / 2, (arm_a[1] + arm_b[1]) / 2)
        if _close_road(world, arm_a, arm_b, [mid], "cesta" if kind == "cesta" else "asfaltka") is None:
            world.undo(mark)
            continue
        used |= {i, j}
        world.report.road_ends_looped += 1
    # the rest end at something: a house in town, a farm out in the country
    for k, (o, arm, kind) in enumerate(ends):
        if k in used or id(o) in world.gone:
            continue
        if _end_at_something(world, arm):
            world.report.road_ends_capped += 1


LOOP_REACH = 220.0  # metres between two dead ends that may be joined into a loop
END_REACH = 40.0  # a dead end with a building this close already ends at something


def _facing_point(arm, x: float, z: float, within: float = math.radians(60)) -> bool:
    ax, az, a = arm
    b = roads._heading(x - ax, z - az)
    return abs(roads._wrap(b - a)) <= within


def _end_at_something(world: World, arm) -> bool:
    """A house facing the end of a town street, or a farm at the end of a country road.
    False if there is already a building at the end, or no room."""
    x, z, a = arm
    ux, uz = math.sin(a), math.cos(a)
    ex, ez = x + ux * 6.25, z + uz * 6.25
    cat = world.catalogue
    near = 0
    for o in world.island.objects + world.new:
        if id(o) in world.gone or world.cls.kind(o.name) != "building":
            continue
        d = math.hypot(o.x - ex, o.z - ez)
        if d < END_REACH:
            return False
        if d < 150.0:
            near += 1
    mark = len(world.journal)
    if near >= 3:  # in town: a house at the end of the street, door to it
        houses = [b for b in cat.values() if b.usable and b.role in ("small house", "big house")]
        for b in world.rng.sample(houses, k=min(4, len(houses))):
            if _lot(world, b, ex, ez, ux, uz, None):
                return True
        world.undo(mark)
        return False
    if farmstead(world, ex + ux * 45.0, ez + uz * 45.0, ux, uz) >= 3:
        return True
    world.undo(mark)
    return False


# ---------------------------------------------------------------- hamlets


def fit_forest(o: WorldObject, island: Island, g: float) -> None:
    """Forest blocks are sheared to lie on the slope under them (the engine leaves their
    matrices alone): give each one the slope of its new ground."""
    a = math.hypot(o.matrix[0], o.matrix[2]) or 1.0
    d = math.hypot(o.matrix[6], o.matrix[8]) or 1.0
    ax, az, dx, dz = o.matrix[0] / a, o.matrix[2] / a, o.matrix[6] / d, o.matrix[8] / d
    h = lambda ux, uz: island.height_at(o.x + ux * FOREST_HALF, o.z + uz * FOREST_HALF, g)
    o.matrix[1] = (h(ax, az) - h(-ax, -az)) / (2 * FOREST_HALF) * a
    o.matrix[7] = (h(dx, dz) - h(-dx, -dz)) / (2 * FOREST_HALF) * d


def _forest_floor(world: World) -> int | None:
    """The base texture forests stand on: the one most of whose cells have a forest."""
    isl = world.island
    n = isl.grid
    forests = {(int(o.x // world.g), int(o.z // world.g)) for o in isl.objects if world.cls.kind(o.name) == "forest"}
    tiles = ground.Tiles(isl.textures)
    total: Counter = Counter()
    wooded: Counter = Counter()
    for z in range(n):
        for x in range(n):
            t = isl.t(x, z)
            c = tiles.corners(t)
            if c and len(set(c)) == 1 and isl.h(x, z) > 1:
                total[t] += 1
                wooded[t] += (x, z) in forests
    best = max(total, key=lambda t: wooded[t] / total[t], default=None)
    return best if best is not None and wooded[best] / total[best] >= 0.5 else None


def fill_forests(world: World) -> None:
    """A forest block on every cell of forest floor that has none. Land moved with a town
    leaves forest floor around the town where the forest itself went with the town."""
    floor = _forest_floor(world)
    if floor is None:
        return
    isl = world.island
    g = world.g
    n = isl.grid
    have = {(int(o.x // g), int(o.z // g)) for o in isl.objects if world.cls.kind(o.name) == "forest" and id(o) not in world.gone}
    rep = world.report
    for z in range(n):
        for x in range(n):
            if isl.t(x, z) != floor or (x, z) in have or isl.h(x, z) <= 1:
                continue
            wx, wz = (x + 0.5) * g, (z + 0.5) * g
            rect = Rect(wx, wz, FOREST_HALF, FOREST_HALF, 1.0, 0.0)
            # a block's edge only just touches its neighbours
            if world.hits(Rect(wx, wz, FOREST_HALF - 1.0, FOREST_HALF - 1.0, 1.0, 0.0)):
                rep.forest_blocked += 1
                continue
            o = world.add(world.rng.choice(FOREST_BLOCKS), wx, wz, 0.0, 40.0, rect)
            fit_forest(o, isl, g)
            rep.forest_added += 1


def _flat_clear(world: World, x: float, z: float, r: float) -> bool:
    if not world.ground_ok(Rect(x, z, r, r, 1.0, 0.0), spread=4.0, sea=4.0):
        return False
    return not world.hits(Rect(x, z, r, r, 1.0, 0.0))


def farmstead(world: World, hx: float, hz: float, ux: float, uz: float) -> int:
    """Farm buildings round a yard at (hx, hz), doors to the yard, a paddock fence and
    trees; (ux, uz) points from the road to the yard. Returns the buildings placed."""
    rng = world.rng
    cat = world.catalogue
    pick = lambda role: [b for b in cat.values() if b.usable and b.role == role and b.positions >= 2]
    houses, barns, sheds = pick("small house"), pick("barn"), pick("shed")
    if not houses:
        return 0
    plan = [rng.choice(houses)] + rng.sample(houses, k=min(len(houses), rng.randint(0, 2)))
    plan += [rng.choice(barns) for _ in range(rng.randint(1, 2))] if barns else []
    plan += [rng.choice(sheds) for _ in range(rng.randint(1, 3))] if sheds else []
    count = 0
    turn = rng.uniform(0, 2 * math.pi)
    for k, b in enumerate(plan):
        for attempt in range(6):
            a = turn + 2 * math.pi * (k + attempt / 6) / len(plan)
            r = rng.uniform(19.0, 30.0)
            bx, bz = hx + r * math.sin(a), hz + r * math.cos(a)
            angle, _, _ = _facing(b, hx - bx, hz - bz)
            if world.building(b, bx, bz, angle, margin=2.5):
                count += 1
                break
    if count < 3:
        return count
    fence = next((f for f in cat.values() if f.base == "ohrada_sama"), None)
    if fence is not None:  # a paddock round the yard; the lane leaves a gap in it
        size = max(fence.width, fence.depth) - FENCE_OVERLAP
        h = math.ceil(80.0 / size) * size / 2
        corners = [(hx - h, hz - h), (hx + h, hz - h), (hx + h, hz + h), (hx - h, hz + h)]
        for (ax, az), (bx, bz) in zip(corners, corners[1:] + corners[:1]):
            _fence(world, fence, ax, az, bx, bz)
    _trees(world, hx, hz, rng.randint(2, 4))
    _trees(world, hx + ux * 32, hz + uz * 32, rng.randint(1, 3))
    return count


def place_hamlets(world: World, blocks, road_objects: list[WorldObject], taken_names: set[str]) -> None:
    rng = world.rng
    names = [n for n in HAMLET_NAMES if n.lower() not in taken_names]
    low, high = world.opt.hamlet_spacing
    travelled, due = 0.0, rng.uniform(low, high)
    sites: list[tuple[float, float]] = []
    last = None
    for piece in road_objects:
        if id(piece) in world.gone:
            continue
        if last is not None:
            travelled += min(math.hypot(piece.x - last.x, piece.z - last.z), 60.0)
        last = piece
        if travelled < due or world.cls.base(piece.name) not in THROUGH_ROADS:
            continue
        if any(math.hypot(piece.x - b.new_x, piece.z - b.new_z) < b.radius + 250.0 for b in blocks):
            continue
        conn = roads._world_conns(piece, world.cls.base(piece.name))
        dx, dz = conn[1][0] - conn[0][0], conn[1][1] - conn[0][1]
        d = math.hypot(dx, dz) or 1.0
        for side in (1, -1):
            ux, uz = side * dz / d, -side * dx / d
            lane = rng.uniform(55.0, 85.0)
            hx, hz = piece.x + ux * (lane + 22.0), piece.z + uz * (lane + 22.0)
            if any(math.hypot(hx - x, hz - z) < 900.0 for x, z in sites) or not _flat_clear(world, hx, hz, 42.0):
                continue
            mark = len(world.journal)
            arm = _tee(world, piece, (ux, uz), "cesta")
            path = _street(world, arm, lane, "cesta", wiggle=3.0) if arm else None
            if path is None:
                world.undo(mark)
                continue
            count = farmstead(world, hx, hz, ux, uz)
            if count < 3:
                world.undo(mark)
                continue
            poles(world, path)
            sites.append((hx, hz))
            world.report.junctions += 1
            name = names.pop(0) if names else f"Farm {len(sites)}"
            world.report.hamlets.append(Hamlet(name, hx, hz, count))
            travelled, due = 0.0, rng.uniform(low, high)
            break


# ---------------------------------------------------------------- the whole pass


def settle(island: Island, blocks, catalogue, table, cls: Classifier, land_grid: float, opt: SettleOptions | None = None,
           relaid: list[WorldObject] | None = None, taken_names: set[str] | None = None) -> SettleReport:
    """Swap buildings, grow towns and add hamlets, in place on the new island."""
    opt = opt or SettleOptions()
    world = World(island, catalogue, cls, land_grid, opt)

    def road_near(x: float, z: float):
        cx, cz = int(x // World.CELL), int(z // World.CELL)
        best = (None, None, 45.0)
        for ax in range(cx - 1, cx + 2):
            for az in range(cz - 1, cz + 2):
                for r in world.solid.get((ax, az), ()):
                    if r.hw == 5.0:  # road rectangles
                        d = math.hypot(r.x - x, r.z - z)
                        if d < best[2]:
                            best = (r.x, r.z, d)
        return best[0], best[1]

    apply_swaps(world, table, road_near)
    world.journal.clear()
    grow_towns(world, blocks)
    world.journal.clear()
    place_hamlets(world, blocks, relaid or [], taken_names or set())
    world.journal.clear()
    from . import country  # city and farmland use the pieces above

    if opt.city:
        country.build_city(world, blocks, taken_names or set())
        world.journal.clear()
    if opt.farms:
        country.place_farms(world, blocks)
        world.journal.clear()
    join_road_ends(world)
    world.journal.clear()
    world.apply_paint()
    fill_forests(world)
    island.objects = [o for o in island.objects if id(o) not in world.gone] + [o for o in world.new if id(o) not in world.gone]
    rep = world.report
    for o in island.objects:
        if cls.kind(o.name) == "building":
            rep.buildings_after += 1
            b = catalogue.get(o.name.lower())
            if b and b.enterable:
                rep.enterable_after += 1
    return rep

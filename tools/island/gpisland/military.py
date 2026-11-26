"""Military buildings in military areas only (Yev 2026-11-25).

The town, farm and hamlet builders picked barracks (budova4_in), tank garages and guard
huts like any other house or shed, and towns near a base took its chain-link fence or
concrete wall for their yards. This pass, after the hand edits:

- finds the island's military bases: the stock bases carried over (their barracks,
  lookout towers, barriers, gates and flag poles);
- swaps every military building outside a base for a civilian one of the same size from
  the town round it, re-lays military fences outside the bases with civilian ones, and
  takes out farm gates left standing alone (their farm buildings were swapped);
- builds the bases out: a fenced vehicle yard of tank garages facing the base's road,
  with a barrier at its gate and watchtowers at its back corners, and in the bigger bases
  a small block of flats as officers' quarters.

New watchtowers are vez, never hlaska: the campaign reads two hlaska towers together as an
airfield. Objects the hand edits moved or added are never changed."""

from __future__ import annotations

import math
import random
from collections import Counter
from dataclasses import dataclass, field

from .catalogue import Building
from .classify import Classifier
from .settle import HOUSE_ROLES, Rect, SettleOptions, World, _fence, fits
from .wrp import Island, WorldObject

# military models: never in a civilian place
MILITARY = {r"data3d\budova1.p3d", r"data3d\budova2.p3d", r"data3d\budova3.p3d", r"data3d\budova4.p3d",
            r"data3d\budova4_in.p3d", r"data3d\budova5.p3d", r"data3d\garaz_s_tankem.p3d",
            r"data3d\garaz_bez_tanku.p3d", r"o\hous\hlidac_budka.p3d", r"data3d\vez.p3d", r"o\hous\kbud.p3d"}
# military fences, and the civilian ones that take their place outside a base
MILITARY_FENCES = {r"data3d\pletivo.p3d": r"data3d\plot_green_draty.p3d", r"data3d\zed2.p3d": r"data3d\zed_kamenna.p3d"}
# what marks a stock base (with the stock model it was before any swap)
BASE_MARKS = {"budova1", "budova2", "budova3", "budova4", "budova5", "hlaska", "vez", "zavora", "podprapornik", "vrata"}
STRONG_MARKS = {"budova1", "budova2", "budova4", "hlaska", "vez"}
LONE_GATES = {r"data3d\statek_brana.p3d"}
GATE_FENCE_REACH = 6.0  # metres: a farm gate with no fence piece this close stands alone

GARAGES = (r"data3d\garaz_s_tankem.p3d", r"data3d\garaz_bez_tanku.p3d")
TOWER = r"data3d\vez.p3d"
YARD_FENCE = r"data3d\pletivo.p3d"
BARRIER = r"data3d\zavora.p3d"
QUARTERS = r"o\hous\panelak.p3d"
BASE_JOIN = 200.0  # metres: base marks this close belong to one base
BASE_REACH = 30.0  # metres round a base's buildings and towers that still count as the base
YARD_GAP = 3.0  # metres between garages in a row
GATE_WIDTH = 10.0
ACCESS = 120.0  # metres: a vehicle yard's gate this close to a road at most
REPAIR = r"data3d\repair_center.p3d"
OWN_SITE = 320.0  # metres: the campaign joins a repair shop within 300 m to a town or other site
OTHER_POINTS = {"molo_beton", "helfenburk", "hospital"}  # the campaign's port, castle, hospital (and fuel stations)
# A repair shop outside the bases becomes this civilian workshop, a quarter turned to fit
# its footprint (Yev 2026-11-26: the one he put in Bellerive's industrial area; the
# campaign makes a military base of every repair_center)
CAMO_WALL = r"data3d\zed2.p3d"
CIVIL_SHOP =r"o\hous\hasic_zbroj.p3d"
SHOP_FLAT = 0.6  # metres: the most the ground may fall under a repair shop (it gets no foundation)
ROAD_HALF = 6.0  # metres: about half a road piece's width, where the way in meets it


@dataclass
class Base:
    x: float
    z: float
    x0: float
    x1: float
    z0: float
    z1: float
    barracks: int
    towers: int

    def holds(self, x: float, z: float, reach: float = BASE_REACH) -> bool:
        return self.x0 - reach <= x <= self.x1 + reach and self.z0 - reach <= z <= self.z1 + reach

    @property
    def grid(self) -> str:
        return grid(self.x, self.z)


@dataclass
class Militarised:
    bases: list[Base] = field(default_factory=list)
    swapped: Counter = field(default_factory=Counter)  # old model -> count
    swapped_where: list[str] = field(default_factory=list)
    removed: Counter = field(default_factory=Counter)
    fences_relaid: int = 0
    fence_panels: tuple[int, int] = (0, 0)  # military panels taken out, civilian ones laid
    gates_removed: list[str] = field(default_factory=list)
    walls_turned: int = 0
    built: list[str] = field(default_factory=list)
    civil_shops: list[str] = field(default_factory=list)

    def text(self) -> str:
        lines = [f"Military: {len(self.bases)} bases ({', '.join(b.grid for b in self.bases)}); "
                 f"{sum(self.swapped.values())} military buildings outside them made civilian "
                 f"({', '.join(f'{k.rsplit(chr(92), 1)[-1]} {v}' for k, v in self.swapped.most_common())})"
                 + (f", {sum(self.removed.values())} with nothing to fit their place taken out" if self.removed else "")
                 + f"; {self.fences_relaid} military fence runs re-laid as civilian ({self.fence_panels[0]} panels -> "
                 f"{self.fence_panels[1]}); {len(self.gates_removed)} lone farm gates taken out"]
        lines[0] += f"; {self.walls_turned} camouflaged wall panels turned to face out of their base"
        if self.civil_shops:
            lines[0] += f"; repair shops outside the bases made a civilian workshop: {', '.join(self.civil_shops)}"
        lines += [f"  base {line}" for line in self.built]
        return "\n".join(lines)


def grid(x: float, z: float) -> str:
    """The game map's 6-figure reference: 100 m squares from the south-west corner."""
    return f"{int(x // 100):03d}{int(z // 100):03d}"


def _base_name(name: str) -> str:
    return name.lower().rsplit("\\", 1)[-1].rsplit(".", 1)[0]


def stock_of(o: WorldObject, stock: dict[int, list[str]]) -> str | None:
    """The stock model an object was before any swap. Stock ids are not unique (a barracks
    and a forest block may share one): the one that isn't another model standing as itself."""
    names = stock.get(o.id, [])
    if o.name in names:
        return o.name
    others = [n for n in names if n.lower() != o.name.lower()]
    return others[0] if len(others) == 1 else next((n for n in others if _base_name(n) in BASE_MARKS), None)


def find_bases(island: Island, stock: dict[int, list[str]]) -> list[Base]:
    """The stock bases: two or more base marks (by their stock model) together."""
    marks = [o for o in island.objects if (s := stock_of(o, stock)) and _base_name(s) in BASE_MARKS]
    groups: list[list[WorldObject]] = []
    for o in marks:
        for grp in groups:
            if any(math.hypot(o.x - q.x, o.z - q.z) < BASE_JOIN for q in grp):
                grp.append(o)
                break
        else:
            groups.append([o])
    out = []
    for grp in groups:
        # a flag pole, a barrier or a hut alone is no base: a barracks or a tower makes one
        if len(grp) < 2 or not any(_base_name(stock_of(o, stock)) in STRONG_MARKS for o in grp):
            continue
        cx = sum(o.x for o in grp) / len(grp)
        cz = sum(o.z for o in grp) / len(grp)
        # its outline: the marks and the stock military fences round them
        parts = grp  # its buildings, towers and barriers (a stock fence may run far round empty ground)
        kinds = Counter(_base_name(stock_of(o, stock)) for o in grp)
        out.append(Base(cx, cz, min(o.x for o in parts), max(o.x for o in parts), min(o.z for o in parts),
                        max(o.z for o in parts), sum(kinds[k] for k in ("budova1", "budova2", "budova4")),
                        kinds["hlaska"] + kinds["vez"]))
    return out


def _civilian(old: Building, catalogue: dict[str, Building], near: list[WorldObject], seed: int):
    """A civilian building that fits in old's place: one of those used round it (picked by
    seed, weighted by how often), else the biggest that fits. Returns (building, turned) or None."""
    roles = ("small house", "big house") if old.role in ("small house", "big house") else HOUSE_ROLES
    options = [b for b in catalogue.values() if b.usable and b.role in roles and b.model.lower() not in MILITARY
               and b.area >= 0.4 * old.area]
    common = Counter(o.name.lower() for o in near)
    fitting = []
    for b in sorted(options, key=lambda b: b.model):
        straight, turned = fits(old, b)
        if straight or turned:
            fitting.append((b, not straight))
    if not fitting:
        return None
    local = [(b, t) for b, t in fitting if common[b.model.lower()]]
    if local:
        weights = [common[b.model.lower()] for b, _ in local]
        return random.Random(seed).choices(local, weights)[0]
    return max(fitting, key=lambda bt: (not bt[1], bt[0].area))


def _turn(m: list[float]) -> None:
    """A quarter turn about the vertical: the aside axis becomes the direction."""
    ax, az, dx, dz = m[0], m[2], m[6], m[8]
    m[0], m[2], m[6], m[8] = dx, dz, -ax, -az


def _runs(panels: list[WorldObject], size: float) -> list[list[WorldObject]]:
    """Fence panels in straight runs: same line, end to end."""
    left = list(panels)
    out = []
    while left:
        run = [left.pop()]
        grew = True
        while grew:
            grew = False
            for p in list(left):
                q = run[0]
                ux, uz = q.matrix[0], q.matrix[2]  # along the panel (its long side is x for these fences)
                if abs(abs(p.matrix[0] * ux + p.matrix[2] * uz) - 1.0) > 1e-3:
                    continue
                off = (p.x - q.x) * -uz + (p.z - q.z) * ux
                if abs(off) > 0.3:
                    continue
                along = [(o.x - q.x) * ux + (o.z - q.z) * uz for o in run]
                s = (p.x - q.x) * ux + (p.z - q.z) * uz
                if min(abs(s - a) for a in along) <= size + 0.3:
                    run.append(p)
                    left.remove(p)
                    grew = True
        out.append(run)
    return out


def demilitarise(island: Island, cls: Classifier, catalogue: dict[str, Building], bases: list[Base],
                 protect: set[int], out: Militarised) -> None:
    def in_base(o):
        return any(b.holds(o.x, o.z) for b in bases)

    cell = 150.0
    index: dict[tuple[int, int], list[WorldObject]] = {}
    for p in island.objects:
        index.setdefault((int(p.x // cell), int(p.z // cell)), []).append(p)

    def around(o, r):
        for i in range(int((o.x - r) // cell), int((o.x + r) // cell) + 1):
            for j in range(int((o.z - r) // cell), int((o.z + r) // cell) + 1):
                for p in index.get((i, j), ()):
                    if abs(p.x - o.x) < r and abs(p.z - o.z) < r:
                        yield p

    keep = []
    for o in island.objects:
        name = o.name.lower()
        if o.id in protect or in_base(o):
            keep.append(o)
            continue
        if name in LONE_GATES:
            fence = any(cls.kind(p.name) == "fence" and p is not o and math.hypot(p.x - o.x, p.z - o.z) < GATE_FENCE_REACH
                        for p in around(o, GATE_FENCE_REACH))
            if not fence:
                out.gates_removed.append(f"{grid(o.x, o.z)} ({o.x:.0f}, {o.z:.0f})")
                continue
        if name in MILITARY and name in catalogue:
            old = catalogue[name]
            near = [p for p in around(o, 150.0)
                    if p.name.lower() in catalogue and p.name.lower() not in MILITARY and cls.kind(p.name) == "building"]
            got = _civilian(old, catalogue, near, o.id)
            out.swapped_where.append(f"{o.name.rsplit(chr(92), 1)[-1]} {grid(o.x, o.z)}")
            if got is None:
                out.removed[name] += 1
                continue
            new, turned = got
            o.name = new.model
            if turned:
                _turn(o.matrix)
            out.swapped[name] += 1
        keep.append(o)
    island.objects[:] = keep


def relay_fences(island: Island, cls: Classifier, catalogue: dict[str, Building], bases: list[Base],
                 stock: dict[int, list[str]], protect: set[int], opt: SettleOptions, g: float, out: Militarised) -> None:
    """Military fence runs outside the bases, laid again with the civilian fence."""
    runs = []
    for model, civil in MILITARY_FENCES.items():
        panel, new = catalogue.get(model), catalogue.get(civil)
        if panel is None or new is None:
            continue
        # the builders' own runs only: stock fences (a base's perimeter) stay as they are
        mine = [o for o in island.objects if o.name.lower() == model and o.id not in protect
                and o.name not in stock.get(o.id, ()) and not any(b.holds(o.x, o.z) for b in bases)]
        size = max(panel.width, panel.depth)
        for run in _runs(mine, size):
            q = run[0]
            ux, uz = q.matrix[0], q.matrix[2]
            s = [(o.x - q.x) * ux + (o.z - q.z) * uz for o in run]
            a, b = min(s) - size / 2, max(s) + size / 2
            runs.append((new, (q.x + ux * a, q.z + uz * a, q.x + ux * b, q.z + uz * b), run))
    gone = {id(o) for _, _, run in runs for o in run}
    island.objects[:] = [o for o in island.objects if id(o) not in gone]
    world = World(island, catalogue, cls, g, opt)
    for new, (ax, az, bx, bz), run in runs:
        _fence(world, new, ax, az, bx, bz)
    out.fences_relaid = len(runs)
    out.fence_panels = (len(gone), len(world.new))
    island.objects += world.new


def _yard(world: World, base: Base, roads: list[tuple[float, float]], garages: list[Building], fence: Building | None,
          tower: Building | None) -> str | None:
    """A row of garages near the base, doors to the road, fenced round with a barrier at
    the gate and towers at the back corners. Returns where it went, or None."""
    gw, gd = max(g.width for g in garages), max(g.depth for g in garages)
    k = len(garages)
    half = k * (gw + YARD_GAP) / 2
    for d in (30.0, 45.0, 60.0, 75.0, 90.0, 110.0, 130.0):
        for step in range(24):
            a = step * math.pi / 12
            px, pz = base.x + d * math.sin(a), base.z + d * math.cos(a)
            rx, rz = min(roads, key=lambda r: math.hypot(r[0] - px, r[1] - pz))  # the road this yard opens to
            fx, fz = rx - px, rz - pz
            n = math.hypot(fx, fz)
            if n < gd or n > ACCESS:
                continue
            # the way from the gate to the road must be clear (no fence or wall across it)
            gate = gd / 2 + 10.0
            way = n - gate - ROAD_HALF
            if way > 1.0:
                mx, mz = px + fx / n * (gate + way / 2), pz + fz / n * (gate + way / 2)
                if world.hits(Rect(mx, mz, 2.5, way / 2, fz / n, fx / n)):
                    continue
            fx, fz = fx / n, fz / n
            tx, tz = fz, -fx  # along the row
            heading = math.atan2(-fx, -fz)  # the garage's +z away from the road: its doors (-z) to it
            mark = len(world.journal)
            placed = []
            for i, b in enumerate(garages):
                s = (i - (k - 1) / 2) * (gw + YARD_GAP)
                o = world.building(b, px + tx * s, pz + tz * s, heading, margin=1.5)
                if o is None:
                    break
                placed.append(o)
            if len(placed) < k:
                world.undo(mark)
                continue
            # the yard's fence: back and sides, and the front with a gate in the middle
            back, front = gd / 2 + 3.0, -(gd / 2 + 10.0)  # along +z (away from the road), and the apron
            w = half + 3.0
            bx, bz = -fx, -fz  # +z of the garages

            def at(u, v):
                return px + tx * u + bx * v, pz + tz * u + bz * v

            if fence is not None:
                _fence(world, fence, *at(-w, back), *at(w, back))
                _fence(world, fence, *at(-w, front), *at(-w, back))
                _fence(world, fence, *at(w, front), *at(w, back))
                _fence(world, fence, *at(-w, front), *at(-GATE_WIDTH / 2, front))
                _fence(world, fence, *at(GATE_WIDTH / 2, front), *at(w, front))
                gx, gz = at(0.0, front)
                world.add(BARRIER, gx, gz, math.atan2(tx, tz) - math.pi / 2, 5.0)
            if tower is not None:
                for u in (-w - 2.0, w + 2.0):
                    world.building(tower, *at(u, back + 2.0), heading, margin=0.3)
            return f"{k} tank garages at {grid(px, pz)} ({px:.0f}, {pz:.0f}), doors to the road, fenced, barrier at the gate"
    return None


def build_bases(island: Island, cls: Classifier, catalogue: dict[str, Building], bases: list[Base],
                opt: SettleOptions, g: float, out: Militarised, places=()) -> None:
    world = World(island, catalogue, cls, g, opt)
    repairs = [(o.x, o.z) for o in island.objects if o.name.lower() == REPAIR]
    # the campaign's other strategic points join a site within 300 m too: keep shops off them
    points = [(o.x, o.z) for o in island.objects if _base_name(o.name) in OTHER_POINTS
              or _base_name(o.name).startswith("fuelstation")]
    places = list(places)
    fence, tower, flats = catalogue.get(YARD_FENCE), catalogue.get(TOWER), catalogue.get(QUARTERS)
    with_tank, empty = (catalogue.get(m) for m in GARAGES)
    all_roads = [(o.x, o.z) for o in island.objects if cls.kind(o.name) == "road"]
    for base in bases:
        roads = [r for r in all_roads if math.hypot(r[0] - base.x, r[1] - base.z) < 400.0]
        if not roads or with_tank is None or empty is None:
            continue
        where = None
        for k in range(4 if base.barracks >= 4 else 3 if base.barracks >= 2 else 2, 1, -1):  # fewer if no room
            garages = [with_tank if i % 2 == 0 else empty for i in range(k)]
            where = _yard(world, base, roads, garages, fence, tower)
            if where:
                break
        line = f"{base.grid} ({base.barracks} barracks, {base.towers} towers): " + (where or "no flat room for a vehicle yard")
        if base.barracks >= 4 and flats is not None:
            done = None
            for d in (40.0, 60.0, 80.0, 100.0, 120.0):
                for step in range(24):
                    a = step * math.pi / 12
                    px, pz = base.x + d * math.sin(a), base.z + d * math.cos(a)
                    road = min(roads, key=lambda r: math.hypot(r[0] - px, r[1] - pz))
                    heading = math.atan2(road[0] - px, road[1] - pz)
                    done = world.building(flats, px, pz, heading, margin=4.0)
                    if done is not None:
                        break
                if done is not None:
                    break
            line += (f"; officers' quarters (panelak) at {grid(done.x, done.z)} ({done.x:.0f}, {done.z:.0f})"
                     if done is not None else "; no room for officers' quarters")
        shop = _repair_shop(world, base, roads, catalogue.get(REPAIR), places + points, repairs)
        if shop is None:  # no room apart from the port or hospital beside it: one site with both
            shop = _repair_shop(world, base, roads, catalogue.get(REPAIR), places, repairs)
            shop = (shop + ", within 300 m of a port, hospital or fuel station: the campaign makes them one site"
                    if shop else "no flat room for a repair shop")
        line += "; " + shop
        out.built.append(line)
    island.objects[:] = [o for o in island.objects if id(o) not in world.gone] + world.new


def _repair_shop(world: World, base: Base, roads, shop: Building | None, places, repairs: list) -> str | None:
    """The base's repair shop: the campaign makes a military base of each (Campaign.cpp
    AddStrategicPoints). On flat ground (it gets no foundation), with a clear way to the
    road, and far enough from every named place and other shop that the campaign keeps
    it a site of its own. `repairs` holds the island's shops and gets the new one."""
    have = next(((x, z) for x, z in repairs if base.holds(x, z, 60.0)), None)
    if have is not None:
        return f"repair shop (stock) at {grid(*have)}"
    if shop is None:
        return "no repair shop model"
    for d in (25.0, 40.0, 55.0, 70.0, 90.0, 110.0, 130.0, 150.0):
        for step in range(24):
            a = step * math.pi / 12
            px, pz = base.x + d * math.sin(a), base.z + d * math.cos(a)
            if any(math.hypot(px - x, pz - z) < OWN_SITE for x, z in list(places) + repairs):
                continue
            road = min(roads, key=lambda r: math.hypot(r[0] - px, r[1] - pz))
            fx, fz = road[0] - px, road[1] - pz
            n = math.hypot(fx, fz)
            if n > ACCESS or n < shop.depth:
                continue
            heading = math.atan2(fx, fz)
            ca, sa = math.cos(heading), math.sin(heading)
            r = Rect(px, pz, shop.width / 2, shop.depth / 2, ca, sa)
            hs = [world.island.surface_y(x, z, world.g) for x, z in r.corners() + [(px, pz)]]
            if max(hs) - min(hs) > SHOP_FLAT:
                continue
            way = n - shop.depth / 2 - ROAD_HALF
            if way > 1.0:
                mx, mz = px + fx / n * (shop.depth / 2 + way / 2), pz + fz / n * (shop.depth / 2 + way / 2)
                if world.hits(Rect(mx, mz, 2.5, way / 2, fz / n, fx / n)):
                    continue
            o = world.building(shop, px, pz, heading, margin=3.0)
            if o is not None:
                repairs.append((o.x, o.z))
                return f"repair shop (campaign military base) at {grid(o.x, o.z)} ({o.x:.0f}, {o.z:.0f})"
    return None


def militarise(island: Island, cls: Classifier, catalogue: dict[str, Building], stock: dict[int, list[str]],
               protect: set[int], opt: SettleOptions, g: float, places=()) -> Militarised:
    """places: the island's named places (x, z), which the campaign makes sites of."""
    out = Militarised()
    out.bases = find_bases(island, stock)
    for o in island.objects:
        if o.name.lower() == REPAIR and not any(b.holds(o.x, o.z, 60.0) for b in out.bases):
            o.name = CIVIL_SHOP  # hand-placed ones too: the edit's place and heading stay
            _turn(o.matrix)
            out.civil_shops.append(f"{grid(o.x, o.z)} ({o.x:.0f}, {o.z:.0f})")
    demilitarise(island, cls, catalogue, out.bases, protect, out)
    relay_fences(island, cls, catalogue, out.bases, stock, protect, opt, g, out)
    build_bases(island, cls, catalogue, out.bases, opt, g, out, places)
    out.walls_turned = face_out(island, out.bases)
    return out


def face_out(island: Island, bases: list[Base]) -> int:
    """Turn a base's camouflaged walls so the camouflage faces out (Yev 2026-11-26). zed2
    has it on its -z side (plot_beton_02_side; +z is plain concrete); the stock bases have
    them either way round. A panel turned half round stays in its place."""
    turned = 0
    for o in island.objects:
        if o.name.lower() != CAMO_WALL:
            continue
        base = next((b for b in bases if b.holds(o.x, o.z, 80.0)), None)
        if base is None:
            continue
        if o.matrix[6] * (o.x - base.x) + o.matrix[8] * (o.z - base.z) > 0:  # +z (plain) faces out
            for k in (0, 2, 6, 8):
                o.matrix[k] = -o.matrix[k]
            turned += 1
    return turned

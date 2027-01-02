"""Buildings that stand level on sloping ground, on a concrete foundation.

The game sets a building's own ground point on the ground under its centre, so on a
slope its uphill side sinks and its downhill side floats. Here each building's base goes
on the highest ground under its walls (nothing sinks), and a concrete block the size of
its ground floor fills the gap down to the lower ground. The engine keeps the height of
models named in the world's keepBuildingHeights[] (up to 2.5 m above their ground point),
so the island lists every building model and every foundation model there.

One foundation model per building model: the island format keeps only a uniform scale,
so a box can't be stretched to each footprint. The models are written as MLOD files into
the mod's islands folder and named in the island with that path."""

from __future__ import annotations

import math
from dataclasses import dataclass, field
from pathlib import Path

from . import mlod
from .catalogue import HEIGHT_FIX, Building
from .settle import Rect, object_rect, road_rect
from .wrp import Island, WorldObject

TEXTURE = r"data\beton_universal.pac"  # the stock hospital's concrete
DEPTH = 6.0  # metres from the top down: enough for the steepest footprints, the rest is buried
INSET = 0.12  # metres inside the ground floor outline, so the walls stand on it and its sides stay behind them
TOP_DROP = 0.03  # metres: a generated block's top under the floor, never in the same plane as it
MIN_GAP = 0.15  # a building whose ground falls less than this under it needs no foundation
KEEP_RISE = 2.4  # the engine keeps a height up to 2.5 m above the ground point: stay under it
DOOR_STEP = 0.6  # a door higher than this above the ground outside it is worth reporting
FOLDER = "zaklady"  # under the mod's islands folder
MOD_PATH = "ghostrecon\\islands\\" + FOLDER  # as island objects name the models


# Models left where the game sets them: no levelling, block or steps (Yev 2026-11-24:
# the wayside chapel is not a covered building)
NO_FOUNDATION = {r"data3d\kaple.p3d",
                 # Yev 2026-11-25: fuel stations stand on level ground, untouched; the rest need nothing
                 r"data3d\fuelstation.p3d", r"data3d\fuelstation_new.p3d", r"data3d\repair_center.p3d",
                 r"data3d\hlaska.p3d", r"data3d\majak.p3d", r"data3d\garaz.p3d", r"data3d\helfenburk.p3d",
                 r"data3d\helfenburk_brana.p3d", r"data3d\helfenburk_budova2.p3d"}
# Levelled and given a block where needed, but no generated steps (not enterable)
NO_STEPS = {r"data3d\garaz_s_tankem.p3d", r"data3d\garaz_bez_tanku.p3d"}
# Hand-made add-on parts only, never a generated block under them (Yev 2026-11-25: the
# town hall's own design is enough even where the ground falls below its underside)
NO_BLOCK = {r"o\hous\domek_radnice.p3d"}
# Generated steps moved for a model: (metres in towards the house, metres down), Yev
# 2026-11-25 after seeing domek_zluty's steps at La Garenne
STAIR_FIX = {r"o\hous\domek_zluty.p3d": (0.3, 0.5)}
# A model that stands higher in game than its own centre says, by this much: moved down,
# its hand-made foundation not (Yev 2026-11-26: dum_mesto_in floats a little above its
# foundation, and above the ground where it has none)
BUILDING_SHIFT = {r"data3d\dum_mesto_in.p3d": -0.15}
# A generated block under a model moved this far down the slope (domek_zluty at La Garenne)
BLOCK_DOWNSLOPE = {r"o\hous\domek_zluty.p3d": 0.2}

STEP_RISE = 0.2  # metres, a step's height at most (the model's steps share the rise evenly)
STEP_TREAD = 0.3  # metres deep
STAIR_WIDTH = 1.6
LANDING = 0.8  # metres of level concrete in front of the door
STAIR_BUCKET = 0.2  # one stair model per 0.2 m of rise


@dataclass
class Seated:
    buildings: int = 0
    with_foundation: int = 0
    capped: int = 0  # ground falls more than the engine keeps: part of it still sinks
    sinking_before: int = 0
    floating_before: int = 0
    sinking_after: int = 0
    floating_after: int = 0
    high_doors: list[str] = field(default_factory=list)
    stairs: int = 0
    hand_made: list[str] = field(default_factory=list)  # foundations taken from Yev's own models
    below_underside: list[str] = field(default_factory=list)  # copies whose ground falls below the model's underside
    no_room_for_steps: list[str] = field(default_factory=list)  # doors whose steps would run onto a road
    models: set[str] = field(default_factory=set)

    def text(self) -> str:
        return (f"Foundations: {self.buildings} buildings set level on the highest ground under them, "
                f"{self.with_foundation} on a concrete foundation ({len(self.models)} foundation models); "
                f"before: {self.sinking_before} sank and {self.floating_before} floated more than 0.2 m at a corner; "
                f"after: {self.sinking_after} sink, {self.floating_after} float; {self.capped} on ground too steep to "
                f"level fully; {len(self.high_doors)} with a door more than {DOOR_STEP} m above the ground"
                + (f", {self.stairs} given concrete steps down to it" if self.stairs else "")
                + (f", {len(self.no_room_for_steps)} left without: their steps would run onto a road" if self.no_room_for_steps else "")
                + (f"; hand-made foundations used for {len(self.hand_made)} models" if self.hand_made else "")
                + (f"; {len(self.below_underside)} copies with hand-made parts where the ground falls below the model's own underside (a block goes there): "
                   + ", ".join(self.below_underside[:10]) if self.below_underside else ""))


def model_path(model: str) -> str:
    stem = model.lower().replace("/", "\\").rsplit("\\", 1)[-1].rsplit(".", 1)[0]
    return f"{MOD_PATH}\\{stem.replace(' ', '_')}.p3d"


SKIRT = 0.3  # metres thick: concrete under a wall that starts above the ground point


def foundation_mlod(b: Building) -> bytes:
    """A concrete block under b's ground floor: its top at the model's ground point
    (the origin), DEPTH deep, in the building's own frame about its centre; where an
    outside wall starts higher, a strip under that wall up to it."""
    x0, x1, z0, z1 = b.foot_x0 + INSET, b.foot_x1 - INSET, b.foot_z0 + INSET, b.foot_z1 - INSET
    blocks = [((x0, -DEPTH, z0), (x1, 0.0, z1))]
    for gap, lo, hi in ((b.skirt_x0, (x0, 0.0, z0), (x0 + SKIRT, b.skirt_x0, z1)),
                        (b.skirt_x1, (x1 - SKIRT, 0.0, z0), (x1, b.skirt_x1, z1)),
                        (b.skirt_z0, (x0, 0.0, z0), (x1, b.skirt_z0, z0 + SKIRT)),
                        (b.skirt_z1, (x0, 0.0, z1 - SKIRT), (x1, b.skirt_z1, z1))):
        if gap > 0.05:
            blocks.append((lo, hi))
    sides = tuple(q for q in mlod.BOX_QUADS if q != (4, 5, 1, 0))  # no bottom: it is in the ground
    visual = mlod.Lod(1.0, properties=[("autocenter", "0")])
    geometry = mlod.Lod(mlod.LOD_GEOMETRY, properties=[("autocenter", "0")])
    view = mlod.Lod(mlod.LOD_VIEW_GEOMETRY)
    fire = mlod.Lod(mlod.LOD_FIRE_GEOMETRY)
    road = mlod.Lod(mlod.LOD_ROADWAY)  # the top can be walked on
    for i, (lo, hi) in enumerate(blocks, 1):
        comp = f"Component{i:02d}"
        mlod.box(visual, lo, hi, TEXTURE, sides=sides, uv_scale=3.0, visual=True)
        mlod.box(geometry, lo, hi, component=comp, mass=20000.0 if i == 1 else 500.0)
        mlod.box(view, lo, hi, component=comp)
        mlod.box(fire, lo, hi, component=comp)
        mlod.box(road, lo, hi, TEXTURE, sides=((3, 7, 6, 2),), visual=True)
    return mlod.write([visual, geometry, view, fire, road])


def stair_path(rise: float) -> str:
    return f"{MOD_PATH}\\schody_{int(round(rise * 10)):02d}.p3d"


def stair_mlod(rise: float) -> bytes:
    """Concrete steps from a door down a rise: a landing at the sill, then steps of
    equal height outward (model z) to the ground. The origin is the landing's back edge
    at the wall, at sill height; every block reaches 0.5 m into the ground."""
    n = max(1, math.ceil(rise / STEP_RISE - 1e-6))
    r = rise / n
    half = STAIR_WIDTH / 2
    bottom = -rise - 0.5
    blocks = [((-half, bottom, 0.0), (half, 0.0, LANDING))]
    for k in range(1, n):
        z0 = LANDING + (k - 1) * STEP_TREAD
        blocks.append(((-half, bottom, z0), (half, -k * r, z0 + STEP_TREAD)))
    visual = mlod.Lod(1.0, properties=[("autocenter", "0")])
    geometry = mlod.Lod(mlod.LOD_GEOMETRY, properties=[("autocenter", "0")])
    view = mlod.Lod(mlod.LOD_VIEW_GEOMETRY)
    fire = mlod.Lod(mlod.LOD_FIRE_GEOMETRY)
    road = mlod.Lod(mlod.LOD_ROADWAY)
    sides = tuple(q for q in mlod.BOX_QUADS if q != (4, 5, 1, 0))
    for i, (lo, hi) in enumerate(blocks, 1):
        comp = f"Component{i:02d}"
        mlod.box(visual, lo, hi, TEXTURE, sides=sides, uv_scale=1.5, visual=True)
        mlod.box(geometry, lo, hi, component=comp, mass=2000.0)
        mlod.box(view, lo, hi, component=comp)
        mlod.box(fire, lo, hi, component=comp)
        mlod.box(road, lo, hi, TEXTURE, sides=((3, 7, 6, 2),), visual=True)
    return mlod.write([visual, geometry, view, fire, road])


def stair_length(rise: float) -> float:
    n = max(1, math.ceil(rise / STEP_RISE - 1e-6))
    return LANDING + (n - 1) * STEP_TREAD


def _door_stair(o: WorldObject, b: Building, base: float, island: Island, g: float):
    """Where steps from b's door go: the door's point on the nearest wall of its ground
    floor, facing out. Returns (matrix, rise) or None if the door needs none."""
    dx, dz = b.door_x, b.door_z
    edges = [(abs(dx - b.foot_x0), (b.foot_x0, dz), (-1.0, 0.0)), (abs(dx - b.foot_x1), (b.foot_x1, dz), (1.0, 0.0)),
             (abs(dz - b.foot_z0), (dx, b.foot_z0), (0.0, -1.0)), (abs(dz - b.foot_z1), (dx, b.foot_z1), (0.0, 1.0))]
    _, (mx, mz), (ux, uz) = min(edges, key=lambda e: e[0])
    ax, az, fx, fz = o.matrix[0], o.matrix[2], o.matrix[6], o.matrix[8]
    wx, wz = o.x + mx * ax + mz * fx, o.z + mx * az + mz * fz
    ox, oz = ux * ax + uz * fx, ux * az + uz * fz
    norm = math.hypot(ox, oz) or 1.0
    ox, oz = ox / norm, oz / norm
    rise = base - island.surface_y(wx, wz, g)
    for _ in range(3):  # the foot of the steps is further out, where the ground may be lower
        far = stair_length(math.ceil(rise / STAIR_BUCKET) * STAIR_BUCKET)
        rise = max(rise, base - island.surface_y(wx + ox * far, wz + oz * far, g))
    if rise <= DOOR_STEP:
        return None
    rise = min(math.ceil(rise / STAIR_BUCKET - 1e-6) * STAIR_BUCKET, KEEP_RISE)
    # model z along (ox, oz): direction = (ox, 0, oz), aside = (oz, 0, -ox)
    return [oz, 0.0, -ox, 0.0, 1.0, 0.0, ox, 0.0, oz, wx, base, wz], round(rise, 1)


def _road_index(island: Island, cls) -> dict[tuple[int, int], list[Rect]]:
    cells: dict[tuple[int, int], list[Rect]] = {}
    for o in island.objects:
        if cls.kind(o.name) == "road":
            r = road_rect(o, cls)
            for i in range(int((r.x - r.radius) // 25), int((r.x + r.radius) // 25) + 1):
                for j in range(int((r.z - r.radius) // 25), int((r.z + r.radius) // 25) + 1):
                    cells.setdefault((i, j), []).append(r)
    return cells


def _on_road(stair, roads) -> bool:
    """Whether a flight of steps (its matrix and rise) would cover part of a road."""
    m, rise = stair
    length = stair_length(rise)
    ox, oz = m[6], m[8]
    cx, cz = m[9] + ox * length / 2, m[11] + oz * length / 2
    r = Rect(cx, cz, STAIR_WIDTH / 2, length / 2, oz, ox)  # local z along (ox, oz)
    return any(r.overlaps(q) for q in roads.get((int(cx // 25), int(cz // 25)), ()))


def _hand_is_add_on(p3d: Path) -> bool:
    """A hand-made foundation that has no block of its own (only steps and the like): its
    export notes so next to it (<model>.json, "block": false)."""
    import json

    info = p3d.with_suffix(".json")
    if not info.is_file():
        return False
    try:
        return not json.loads(info.read_text(encoding="utf-8")).get("block", True)
    except ValueError:
        return False


def _has_footprint(b: Building | None) -> bool:
    return b is not None and not any(math.isnan(v) for v in (b.centre_y, b.foot_x0, b.foot_x1, b.foot_z0, b.foot_z1))


def _world(o: WorldObject, mx: float, mz: float) -> tuple[float, float]:
    return o.x + mx * o.matrix[0] + mz * o.matrix[6], o.z + mx * o.matrix[2] + mz * o.matrix[8]


def _ground_points(o: WorldObject, b: Building, g: float):
    """Points across the ground floor, in the world: a 7 x 7 grid over it and every
    corner of the game's ground triangles inside it (the ground is flat between them,
    so its highest point under the floor is among these)."""
    pts = [_world(o, b.foot_x0 + (b.foot_x1 - b.foot_x0) * i / 6, b.foot_z0 + (b.foot_z1 - b.foot_z0) * j / 6)
           for i in range(7) for j in range(7)]
    xs, zs = [p[0] for p in pts], [p[1] for p in pts]
    for gx in range(math.ceil(min(xs) / g), math.floor(max(xs) / g) + 1):
        for gz in range(math.ceil(min(zs) / g), math.floor(max(zs) / g) + 1):
            ax, az, fx, fz = o.matrix[0], o.matrix[2], o.matrix[6], o.matrix[8]
            dx, dz = gx * g - o.x, gz * g - o.z
            mx, mz = dx * ax + dz * az, dx * fx + dz * fz  # into the model's frame (rotation only)
            if b.foot_x0 <= mx <= b.foot_x1 and b.foot_z0 <= mz <= b.foot_z1:
                pts.append((gx * g, gz * g))
    return pts


def _sample(o: WorldObject, b: Building) -> tuple[float, float]:
    """Where the game reads the ground under a building: its model's own origin."""
    cx = 0.0 if math.isnan(b.centre_x) else b.centre_x
    cz = 0.0 if math.isnan(b.centre_z) else b.centre_z
    return _world(o, -cx, -cz)


def _base(o: WorldObject, b: Building, island: Island, g: float, kept: bool) -> float:
    """Where the building's floor is now, after the game places it (Landscape::ObjectCreate)."""
    fix = HEIGHT_FIX.get(o.name.lower(), 0.0)
    sx, sz = _sample(o, b)
    above = o.y - b.centre_y - island.surface_y(sx, sz, g)
    y = o.y
    if above > 0 and not (kept and above <= 2.5):
        y -= above  # the game drops it onto its ground point
    return y - b.centre_y - fix


# Models that must stand on level ground (Yev 2026-11-25): the ground under them is levelled
LEVEL_GROUND = {r"data3d\fuelstation.p3d", r"data3d\fuelstation_new.p3d"}


def level_ground(island: Island, catalogue: dict[str, Building], g: float, models=LEVEL_GROUND) -> list[str]:
    """Level the land under these models: the grid points of every cell under a copy go
    to their mean, the ring of points round them halfway, and everything on the changed
    cells keeps its height above the ground. Returns a line per copy."""
    n = island.grid
    lines = []
    for o in [x for x in island.objects if x.name.lower() in models]:
        b = catalogue.get(o.name.lower())
        if not _has_footprint(b):
            continue
        pts = _ground_points(o, b, g)
        before_fall = max(island.surface_y(x, z, g) for x, z in pts) - min(island.surface_y(x, z, g) for x, z in pts)
        if before_fall < 0.1:
            lines.append(f"{o.name.rsplit(chr(92), 1)[-1]} at ({o.x:.0f}, {o.z:.0f}): already level ({before_fall:.2f} m), left alone")
            continue
        cells = {(int(x // g), int(z // g)) for x, z in pts}
        inner = {(cx + dx, cz + dz) for cx, cz in cells for dx in (0, 1) for dz in (0, 1)}
        ring = {(i + dx, j + dz) for i, j in inner for dx in (-1, 0, 1) for dz in (-1, 0, 1)} - inner
        target = sum(island.h(i, j) for i, j in inner) / len(inner)
        new = {p: target for p in inner}
        new.update({(i, j): (island.h(i, j) + target) / 2 for i, j in ring})
        new = {p: h for p, h in new.items() if 0 <= p[0] < n and 0 <= p[1] < n}
        # everything on a cell with a changed corner keeps its height above the ground
        touched = {(i - dx, j - dz) for i, j in new for dx in (0, 1) for dz in (0, 1)}
        near = [x for x in island.objects if (int(x.x // g), int(x.z // g)) in touched]
        was = [island.surface_y(x.x, x.z, g) for x in near]
        most = max(abs(h - island.h(*p)) for p, h in new.items())
        for (i, j), h in new.items():
            island.heights[j * n + i] = h
        for x, s in zip(near, was):
            x.matrix[10] += island.surface_y(x.x, x.z, g) - s
        after = max(island.surface_y(x, z, g) for x, z in pts) - min(island.surface_y(x, z, g) for x, z in pts)
        lines.append(f"{o.name.rsplit(chr(92), 1)[-1]} at ({o.x:.0f}, {o.z:.0f}): ground fell {before_fall:.2f} m under it, "
                     f"now {after:.2f} m; {len(new)} grid points moved (by up to {most:.2f} m), "
                     f"{len(near) - 1} other objects carried with the ground")
    return lines


def seat(island: Island, cls, catalogue: dict[str, Building], g: float, kept_before: set[str], mod_dir: Path | None,
         steps: bool = False, hand_dir: Path | None = None) -> Seated:
    """Set every catalogued building level on the highest ground under it and put a
    foundation under those whose ground falls away; write the foundation models into
    mod_dir/islands/FOLDER (unless None)."""
    out = Seated()
    added: list[WorldObject] = []
    next_id = island.max_object_id() + 1
    written: dict[str, Building] = {}
    stair_models: dict[str, float] = {}
    roads = None
    for o in island.objects:
        name = o.name.lower()
        b = catalogue.get(name)
        if cls.kind(o.name) != "building" or not _has_footprint(b) or name in NO_FOUNDATION:
            continue
        out.buildings += 1
        pts = _ground_points(o, b, g)
        ground = [island.surface_y(x, z, g) for x, z in pts]
        before = _base(o, b, island, g, name in kept_before)
        out.sinking_before += max(ground) - before > 0.2
        out.floating_before += before - min(ground) > 0.2
        fix = HEIGHT_FIX.get(name, 0.0)
        base = max(ground) + 0.02
        # the game keeps the height only up to 2.5 m above the ground at the building's own
        # sample point (and the foundation's, at its position)
        sx, sz = _sample(o, b)
        limit = min(island.surface_y(sx, sz, g) - fix, island.surface_y(o.x, o.z, g)) + KEEP_RISE
        if base > limit:
            base = limit
            out.capped += 1
        o.matrix[10] = base + fix + b.centre_y + BUILDING_SHIFT.get(name, 0.0)
        out.sinking_after += max(ground) - base > 0.2
        path = model_path(name)
        file = path.rsplit("\\", 1)[-1]
        hand = Path(hand_dir) / file if hand_dir else None
        has_hand = hand is not None and hand.is_file()
        add_on = has_hand and _hand_is_add_on(hand)
        hand_here = add_on  # a hand-made model stands at this copy (it brings its own steps)
        # hand-made parts are drawn about the model's own ground point, which a height
        # correction (HEIGHT_FIX) moves off the floor: they go where it is
        hand_y = base + fix
        if add_on:  # hand-made steps (or other parts) that go with every copy, on the model's own base
            m = list(o.matrix)
            m[10] = hand_y
            added.append(WorldObject(next_id, path, m))
            next_id += 1
            written[path] = b
            path = f"{MOD_PATH}\\{file.rsplit('.', 1)[0]}_blok.p3d"
            has_hand = False  # the block under it, where one is needed, is a generated one
        # the model's own walls reach its plinth depth below the floor: deeper ground needs a
        # block. With hand-made add-on parts the model's whole underside counts (Yev: the
        # apartment blocks have enough geometry underneath), and deeper ground is reported.
        reach = b.plinth
        if add_on and not math.isnan(b.bottom_y):
            reach = max(reach, -(b.bottom_y + b.centre_y))
            if base - min(ground) > reach:
                out.below_underside.append(f"{name.rsplit(chr(92), 1)[-1]} at ({o.x:.0f}, {o.z:.0f}): "
                                           f"{base - min(ground) - reach:.1f} m below its underside")
        if has_hand:
            reach = 0.0  # a full hand-made foundation goes wherever the ground falls at all: it is the design
        # a raised model (HEIGHT_FIX) stands that much higher off the ground: it needs its foundation
        # on flat ground too (Yev 2026-11-26: the church by Bellerive's square had none)
        if base - min(ground) + max(fix, 0.0) > max(MIN_GAP, reach) and not (add_on and name in NO_BLOCK):
            written.setdefault(path, b)
            m = list(o.matrix)
            m[10] = hand_y if has_hand else base - TOP_DROP  # the foundation's origin is its top
            shift = BLOCK_DOWNSLOPE.get(name, 0.0)
            if shift and not has_hand:
                (hx, hz), (lx, lz) = (pts[ground.index(max(ground))], pts[ground.index(min(ground))])
                d = math.hypot(lx - hx, lz - hz) or 1.0
                m[9] += (lx - hx) / d * shift
                m[11] += (lz - hz) / d * shift
            added.append(WorldObject(next_id, path, m))
            next_id += 1
            out.with_foundation += 1
            # a generated block under hand-made add-on steps buries them: generated steps then
            hand_here = has_hand
        if b.door_x or b.door_z:
            dx = o.x + b.door_x * o.matrix[0] + b.door_z * o.matrix[6]
            dz = o.z + b.door_x * o.matrix[2] + b.door_z * o.matrix[8]
            step = base - island.surface_y(dx, dz, g)
            if step > DOOR_STEP:
                out.high_doors.append(f"{name.rsplit(chr(92), 1)[-1]} at ({o.x:.0f}, {o.z:.0f}): {step:.1f} m")
            # a hand-made foundation has its own steps; some models get none
            stair = _door_stair(o, b, base, island, g) if steps and not hand_here and name not in NO_STEPS else None
            if stair is not None and roads is None:
                roads = _road_index(island, cls)
            if stair is not None and _on_road(stair, roads):
                out.no_room_for_steps.append(f"{name.rsplit(chr(92), 1)[-1]} at ({o.x:.0f}, {o.z:.0f})")
                stair = None
            if stair is not None:
                m, rise = stair
                inward, down = STAIR_FIX.get(name, (0.0, 0.0))
                m[9] -= m[6] * inward  # m[6], m[8]: the steps' outward direction
                m[11] -= m[8] * inward
                m[10] -= down
                path = stair_path(rise)
                stair_models[path] = rise
                added.append(WorldObject(next_id, path, m))
                next_id += 1
                out.stairs += 1
    island.objects += added
    out.models = set(written) | set(stair_models)
    if mod_dir is not None:
        folder = Path(mod_dir) / "islands" / FOLDER
        folder.mkdir(parents=True, exist_ok=True)
        for path, b in written.items():
            file = path.rsplit("\\", 1)[-1]
            hand = Path(hand_dir) / file if hand_dir else None
            if hand is not None and hand.is_file():  # Yev's own foundation for this building
                (folder / file).write_bytes(hand.read_bytes())
                out.hand_made.append(file)
            else:
                (folder / file).write_bytes(foundation_mlod(b))
        for path, rise in stair_models.items():
            (folder / path.rsplit("\\", 1)[-1]).write_bytes(stair_mlod(rise))
    return out


def keep_list(island: Island, cls, catalogue: dict[str, Building]) -> list[str]:
    """Every model whose height the game should keep: the island's buildings and their
    foundations."""
    names = {o.name.lower() for o in island.objects
             if (cls.kind(o.name) == "building" and _has_footprint(catalogue.get(o.name.lower()))
                 and o.name.lower() not in NO_FOUNDATION)
             or o.name.lower().startswith(MOD_PATH)}
    return sorted(names)

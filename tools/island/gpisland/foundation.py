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
from .settle import object_rect
from .wrp import Island, WorldObject

TEXTURE = r"data\beton_universal.pac"  # the stock hospital's concrete
DEPTH = 6.0  # metres from the top down: enough for the steepest footprints, the rest is buried
INSET = 0.05  # metres inside the ground floor outline, so the walls stand on its edge
MIN_GAP = 0.15  # a building whose ground falls less than this under it needs no foundation
KEEP_RISE = 2.4  # the engine keeps a height up to 2.5 m above the ground point: stay under it
DOOR_STEP = 0.6  # a door higher than this above the ground outside it is worth reporting
FOLDER = "zaklady"  # under the mod's islands folder
MOD_PATH = "ghostrecon\\islands\\" + FOLDER  # as island objects name the models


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
    models: set[str] = field(default_factory=set)

    def text(self) -> str:
        return (f"Foundations: {self.buildings} buildings set level on the highest ground under them, "
                f"{self.with_foundation} on a concrete foundation ({len(self.models)} foundation models); "
                f"before: {self.sinking_before} sank and {self.floating_before} floated more than 0.2 m at a corner; "
                f"after: {self.sinking_after} sink, {self.floating_after} float; {self.capped} on ground too steep to "
                f"level fully; {len(self.high_doors)} with a door more than {DOOR_STEP} m above the ground")


def model_path(model: str) -> str:
    stem = model.lower().replace("/", "\\").rsplit("\\", 1)[-1].rsplit(".", 1)[0]
    return f"{MOD_PATH}\\{stem.replace(' ', '_')}.p3d"


def foundation_mlod(b: Building) -> bytes:
    """A concrete block under b's ground floor: its top at the model's ground point
    (the origin), DEPTH deep, in the building's own frame about its centre."""
    lo = (b.foot_x0 + INSET, -DEPTH, b.foot_z0 + INSET)
    hi = (b.foot_x1 - INSET, 0.0, b.foot_z1 - INSET)
    sides = tuple(q for q in mlod.BOX_QUADS if q != (4, 5, 1, 0))  # no bottom: it is in the ground
    visual = mlod.Lod(1.0, properties=[("autocenter", "0")])
    mlod.box(visual, lo, hi, TEXTURE, sides=sides, uv_scale=3.0, visual=True)
    geometry = mlod.Lod(mlod.LOD_GEOMETRY, properties=[("autocenter", "0")])
    mlod.box(geometry, lo, hi, component="Component01", mass=20000.0)
    view = mlod.Lod(mlod.LOD_VIEW_GEOMETRY)
    mlod.box(view, lo, hi, component="Component01")
    fire = mlod.Lod(mlod.LOD_FIRE_GEOMETRY)
    mlod.box(fire, lo, hi, component="Component01")
    road = mlod.Lod(mlod.LOD_ROADWAY)  # the top can be walked on
    mlod.box(road, lo, hi, TEXTURE, sides=((3, 7, 6, 2),), visual=True)
    return mlod.write([visual, geometry, view, fire, road])


def _has_footprint(b: Building | None) -> bool:
    return b is not None and not any(math.isnan(v) for v in (b.centre_y, b.foot_x0, b.foot_x1, b.foot_z0, b.foot_z1))


def _ground_points(o: WorldObject, b: Building):
    """Where the ground floor's corners and middle stand, in the world."""
    ca, sa = o.matrix[0], o.matrix[2]  # the model's x axis in the world (x, z)
    da, db = o.matrix[6], o.matrix[8]  # its z axis
    pts = []
    for fx in (b.foot_x0, (b.foot_x0 + b.foot_x1) / 2, b.foot_x1):
        for fz in (b.foot_z0, (b.foot_z0 + b.foot_z1) / 2, b.foot_z1):
            pts.append((o.x + fx * ca + fz * da, o.z + fx * sa + fz * db))
    return pts


def _base(o: WorldObject, b: Building, island: Island, g: float, kept: bool) -> float:
    """Where the building's floor is now, after the game places it."""
    fix = HEIGHT_FIX.get(o.name.lower(), 0.0)
    centre = island.height_at(o.x, o.z, g)
    y = o.y
    if y - b.centre_y - centre > 0 and not (kept and y - b.centre_y - centre <= 2.5):
        y = centre + b.centre_y  # the game drops it onto its ground point
    return y - b.centre_y - fix


def seat(island: Island, cls, catalogue: dict[str, Building], g: float, kept_before: set[str], mod_dir: Path | None) -> Seated:
    """Set every catalogued building level on the highest ground under it and put a
    foundation under those whose ground falls away; write the foundation models into
    mod_dir/islands/FOLDER (unless None)."""
    out = Seated()
    added: list[WorldObject] = []
    next_id = island.max_object_id() + 1
    written: dict[str, Building] = {}
    for o in island.objects:
        name = o.name.lower()
        b = catalogue.get(name)
        if cls.kind(o.name) != "building" or not _has_footprint(b):
            continue
        out.buildings += 1
        pts = _ground_points(o, b)
        ground = [island.height_at(x, z, g) for x, z in pts]
        before = _base(o, b, island, g, name in kept_before)
        out.sinking_before += max(ground) - before > 0.2
        out.floating_before += before - min(ground) > 0.2
        centre = island.height_at(o.x, o.z, g)
        base = max(ground) + 0.02
        if base - centre > KEEP_RISE:
            base = centre + KEEP_RISE
            out.capped += 1
        fix = HEIGHT_FIX.get(name, 0.0)
        o.matrix[10] = base + fix + b.centre_y
        out.sinking_after += max(ground) - base > 0.2
        if base - min(ground) > MIN_GAP:
            path = model_path(name)
            written[path] = b
            m = list(o.matrix)
            m[10] = base  # the foundation's origin is its top
            added.append(WorldObject(next_id, path, m))
            next_id += 1
            out.with_foundation += 1
        if b.door_x or b.door_z:
            dx = o.x + b.door_x * o.matrix[0] + b.door_z * o.matrix[6]
            dz = o.z + b.door_x * o.matrix[2] + b.door_z * o.matrix[8]
            step = base - island.height_at(dx, dz, g)
            if step > DOOR_STEP:
                out.high_doors.append(f"{name.rsplit(chr(92), 1)[-1]} at ({o.x:.0f}, {o.z:.0f}): {step:.1f} m")
    island.objects += added
    out.models = set(written)
    if mod_dir is not None:
        folder = Path(mod_dir) / "islands" / FOLDER
        folder.mkdir(parents=True, exist_ok=True)
        for path, b in written.items():
            (folder / path.rsplit("\\", 1)[-1]).write_bytes(foundation_mlod(b))
    return out


def keep_list(island: Island, cls, catalogue: dict[str, Building]) -> list[str]:
    """Every model whose height the game should keep: the island's buildings and their
    foundations."""
    names = {o.name.lower() for o in island.objects
             if (cls.kind(o.name) == "building" and _has_footprint(catalogue.get(o.name.lower())))
             or o.name.lower().startswith(MOD_PATH)}
    return sorted(names)

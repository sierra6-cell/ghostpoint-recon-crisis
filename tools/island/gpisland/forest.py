"""Last pass over the forest blocks, after everything that moves the ground (Yev 2026-12-15:
trees floating and leaning in the forests near Regina).

A forest is laid in 50 m blocks, and how the engine draws one depends on its model
(ObjectClasses.cpp, ForestPlain):

- `..._t1` holds the trees on the cell's north-east ground triangle, `..._t2` those on the
  south-west one. Stock islands always have both in a cell, unturned, each with its model
  origin at the cell's centre and slanted to its own triangle's plane. The engine leaves
  that matrix alone.
- the corner block (`trojuhelnik`) is bent to the ground by the engine itself, point by
  point. It must be stored flat: a slant in its matrix is added to the bend, so its trees
  lean and hang above (or sink under) the ground.

Doubling the island slanted every block by the cell's mean slope (the corner ones too), set
pairs a metre or two off the centre, and filled gaps with one half of a pair."""

from __future__ import annotations

import math
from collections import defaultdict
from dataclasses import dataclass

from .classify import Classifier
from .settle import Rect, object_rect, road_rect
from .wrp import Island, WorldObject

T1 = r"data3d\les ctverec pruchozi_t1.p3d"
T2 = r"data3d\les ctverec pruchozi_t2.p3d"
CORNER = r"data3d\les trojuhelnik pruchozi.p3d"
# Each model's bounding centre about its own origin: an object's position is where that
# centre goes. These are Nogova's blocks, which `gr mod` puts in place of the stock ones.
CENTRES = {T1: (1.31, 12.23, 2.05), T2: (-0.63, 12.45, -1.78), CORNER: (-1.78, 12.45, 0.63)}
TREE_ROOM = 1.0  # metres: a half is laid only where its triangle is this clear of roads and walls


@dataclass
class Relaid:
    pairs: int = 0
    corners: int = 0
    halves_added: int = 0
    halves_blocked: int = 0
    turned_back: int = 0
    duplicates: int = 0

    def text(self) -> str:
        return (f"Forests: {self.pairs} blocks slanted to their own ground triangle, {self.corners} corner blocks laid "
                f"flat for the game to bend, {self.halves_added} missing halves added, {self.halves_blocked} left out "
                f"(a road or building there), {self.turned_back} turned blocks set straight, "
                f"{self.duplicates} doubled blocks removed")


def planes(island: Island, x: int, z: int) -> dict[str, tuple[float, float]]:
    """The slopes (along x, along z) of a cell's two ground triangles."""
    h = lambda i, j: island.heights[min(j, island.grid - 1) * island.grid + min(i, island.grid - 1)]
    y00, y01, y10, y11 = h(x, z), h(x + 1, z), h(x, z + 1), h(x + 1, z + 1)
    return {T1: (y11 - y10, y11 - y01), T2: (y01 - y00, y10 - y00)}


def lay(o: WorldObject, island: Island, x: int, z: int, g: float) -> None:
    """Set one block of a cell as stock islands have it."""
    model = o.name.lower()
    bx, by, bz = CENTRES[model]
    cx, cz = (x + 0.5) * g, (z + 0.5) * g
    sx = sz = 0.0
    if model == CORNER:
        ax, az, dx, dz = (float(round(o.matrix[k])) for k in (0, 2, 6, 8))  # its quarter turn stays
    else:
        ax, az, dx, dz = 1.0, 0.0, 0.0, 1.0
        sx, sz = (d / g for d in planes(island, x, z)[model])
    y = island.surface_y(cx, cz, g) + by + sx * bx + sz * bz
    o.matrix[:] = [ax, sx, az, 0.0, 1.0, 0.0, dx, sz, dz, cx + ax * bx + dx * bz, y, cz + az * bx + dz * bz]


def _triangle(model: str, x: int, z: int, g: float) -> list[Rect]:
    """Small squares covering a half's triangle."""
    n = 10
    s = g / n
    half = s / 2
    return [Rect((x + (i + 0.5) / n) * g, (z + (j + 0.5) / n) * g, half, half, 1.0, 0.0)
            for i in range(n) for j in range(n) if (i + j >= n if model == T1 else i + j <= n - 2)]


def relay(island: Island, cls: Classifier, catalogue: dict, g: float, bare: set[tuple[int, int]] = frozenset()) -> Relaid:
    """Set every forest block right for the ground as it now is, and complete the cells
    that have one half only, but for those in `bare` (a half taken out by hand)."""
    out = Relaid()
    cells: dict[tuple[int, int], dict[str, WorldObject]] = defaultdict(dict)
    solid: dict[tuple[int, int], list[Rect]] = defaultdict(list)
    gone: set[int] = set()
    for o in island.objects:
        model = o.name.lower()
        kind = cls.kind(o.name)
        if model in CENTRES:
            cell = (int(o.x // g), int(o.z // g))
            if model in cells[cell]:
                gone.add(id(o))
                out.duplicates += 1
            else:
                cells[cell][model] = o
        elif kind in ("road", "building", "fence", "bridge"):
            b = catalogue.get(model)
            r = road_rect(o, cls) if kind == "road" else object_rect(
                o, *((b.width / 2, b.depth / 2) if b else (2.0, 0.5) if kind == "fence" else (5.0, 5.0)))
            for i in range(int((r.x - r.radius) // g), int((r.x + r.radius) // g) + 1):
                for j in range(int((r.z - r.radius) // g), int((r.z + r.radius) // g) + 1):
                    solid[(i, j)].append(r)
    next_id = island.max_object_id() + 1
    new: list[WorldObject] = []
    for (x, z), blocks in cells.items():
        for model, o in blocks.items():
            if model == CORNER:
                out.corners += 1
            else:
                out.pairs += 1
                out.turned_back += o.matrix[0] < 0.9
            lay(o, island, x, z, g)
        if CORNER in blocks or (x, z) in bare or len(blocks) == 2:
            continue
        missing = T2 if T1 in blocks else T1
        if any(q.overlaps(r, TREE_ROOM) for q in _triangle(missing, x, z, g) for r in solid.get((x, z), ())):
            out.halves_blocked += 1
            continue
        o = WorldObject(next_id, missing, [0.0] * 12)
        next_id += 1
        lay(o, island, x, z, g)
        new.append(o)
        out.halves_added += 1
    island.objects[:] = [o for o in island.objects if id(o) not in gone] + new
    return out


def misfit(island: Island, g: float) -> float:
    """The most any forest block's slant is off what its model needs, in metres over a
    cell (0 when every block is right)."""
    worst = 0.0
    for o in island.objects:
        model = o.name.lower()
        if model not in CENTRES:
            continue
        want = (0.0, 0.0) if model == CORNER else planes(island, int(o.x // g), int(o.z // g))[model]
        worst = max(worst, math.hypot(o.matrix[1] * g - want[0], o.matrix[7] * g - want[1]))
    return worst

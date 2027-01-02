"""Optional last passes on the ground textures of a built island (Yev 2026-11-25: the
hard-edged 50 m squares are fields and town paving, which have no border tiles):

- paving_to_gravel: generated Morton paving becomes gravel (ss), which has border tiles
  to grass, so it blends in instead of showing as squares;
- tidy_fields: fields become fewer, larger blocks: nearby blocks merge into one rectangle
  where it is clear of buildings, roads and fences; small leftovers go back to grass, and
  no field cell lies under a road.

Cells painted by hand (the edits file's "ground") are never changed."""

from __future__ import annotations

from collections import defaultdict
from dataclasses import dataclass

from . import edits, ground
from .classify import Classifier
from .settle import Rect, object_rect, road_rect
from .wrp import Island

GRAVEL = "ss"
GRASS = "tn"
PAVING = "zbh"
FIELD = "pol"
MERGE = 300.0  # metres: field blocks this close belong to one farm
MIN_BLOCK = 6  # cells: a smaller field block on its own goes back to grass


@dataclass
class Tidied:
    paving_to_gravel: int = 0
    paving_kept: int = 0
    fields_before: int = 0
    fields_after: int = 0
    field_blocks_before: int = 0
    field_blocks_after: int = 0
    fields_under_roads: int = 0

    def text(self) -> str:
        return (f"Ground tidy: {self.paving_to_gravel} paving cells to gravel ({self.paving_kept} kept: hand-painted or "
                f"a stock town's own); fields {self.fields_before} cells in {self.field_blocks_before} blocks -> "
                f"{self.fields_after} cells in {self.field_blocks_after} blocks, {self.fields_under_roads} under roads cleared")


def _cells_of(island: Island, stem: str) -> set[int]:
    return {i for i, t in enumerate(island.tex) if ground.stem(island.textures[t]) == stem}


def _blocks(cells: set[int], n: int) -> list[set[int]]:
    left, out = set(cells), []
    while left:
        todo = [left.pop()]
        block = set(todo)
        while todo:
            i = todo.pop()
            z, x = divmod(i, n)
            for j in ((z * n + x + 1) if x + 1 < n else None, (z * n + x - 1) if x else None,
                      ((z + 1) * n + x) if z + 1 < n else None, ((z - 1) * n + x) if z else None):
                if j is not None and j in left:
                    left.remove(j)
                    block.add(j)
                    todo.append(j)
        out.append(block)
    return out


def paving_to_gravel(island: Island, painted: set[int], keep_near: list[tuple[float, float, float]], g: float,
                     out: Tidied) -> None:
    """Generated paving cells become gravel; hand-painted ones and those within a stock
    town that had its own paving (keep_near: x, z, radius) stay."""
    n = island.grid
    change = {}
    for i in _cells_of(island, PAVING):
        z, x = divmod(i, n)
        wx, wz = (x + 0.5) * g, (z + 0.5) * g
        if i in painted or any((wx - kx) ** 2 + (wz - kz) ** 2 <= r * r for kx, kz, r in keep_near):
            out.paving_kept += 1
            continue
        change[f"{x},{z}"] = GRAVEL
    out.paving_to_gravel = edits.apply_ground(island, change)


def tidy_fields(island: Island, cls: Classifier, catalogue: dict, painted: set[int], g: float, out: Tidied) -> None:
    n = island.grid
    fields = _cells_of(island, FIELD) - painted
    out.fields_before = len(fields)
    blocks = _blocks(fields, n)
    out.field_blocks_before = len(blocks)
    # what a field must not cover: roads, buildings, fences
    solid: dict[tuple[int, int], list[Rect]] = defaultdict(list)
    roads: dict[tuple[int, int], list[Rect]] = defaultdict(list)
    for o in island.objects:
        kind = cls.kind(o.name)
        if kind == "road":
            r = road_rect(o, cls)
            target = (solid, roads)
        elif kind in ("building", "fence"):
            b = catalogue.get(o.name.lower())
            r = object_rect(o, max(b.width / 2, 0.5), max(b.depth / 2, 0.5)) if b else Rect(o.x, o.z, 2.0, 2.0, 1.0, 0.0)
            target = (solid,)
        else:
            continue
        for i in range(int((r.x - r.radius) // g), int((r.x + r.radius) // g) + 1):
            for j in range(int((r.z - r.radius) // g), int((r.z + r.radius) // g) + 1):
                for t in target:
                    t[(i, j)].append(r)

    def cell_rect(i: int, j: int) -> Rect:
        return Rect((i + 0.5) * g, (j + 0.5) * g, g / 2 - 1.0, g / 2 - 1.0, 1.0, 0.0)

    def clear(i: int, j: int) -> bool:
        r = cell_rect(i, j)
        return not any(r.overlaps(s) for s in solid.get((i, j), ()))

    tiles = ground.Tiles(island.textures)

    def grassy(i: int, j: int) -> bool:
        """Grass or a field already: never forest floor, sand, rock or a texture of its own."""
        c = j * n + i
        if c in fields:
            return True
        k = tiles.corners(island.tex[c])
        return k is not None and set(k) == {GRASS}

    # farms: blocks whose centres are close
    def centre(b):
        xs = [c % n for c in b]
        zs = [c // n for c in b]
        return sum(xs) / len(xs) * g, sum(zs) / len(zs) * g

    groups: list[list[set[int]]] = []
    for b in sorted(blocks, key=len, reverse=True):
        cx, cz = centre(b)
        for grp in groups:
            gx, gz = centre(grp[0])
            if (cx - gx) ** 2 + (cz - gz) ** 2 <= MERGE ** 2:
                grp.append(b)
                break
        else:
            groups.append([b])
    keep: set[int] = set()
    for grp in groups:
        cells = set().union(*grp)
        xs = [c % n for c in cells]
        zs = [c // n for c in cells]
        box = {(i, j) for i in range(min(xs), max(xs) + 1) for j in range(min(zs), max(zs) + 1)}
        if all(clear(i, j) and island.height_at((i + 0.5) * g, (j + 0.5) * g, g) > 2 and grassy(i, j) for i, j in box):
            keep |= {j * n + i for i, j in box}  # one rectangle round the farm's fields
        else:
            biggest = grp[0]
            if len(biggest) >= MIN_BLOCK:
                keep |= biggest  # the largest block alone
    # nothing under a road
    under = {c for c in keep if any(cell_rect(c % n, c // n).overlaps(r) for r in roads.get((c % n, c // n), ()))}
    out.fields_under_roads = len(under)
    keep -= under
    keep -= painted
    field_index = next(t for i, t in enumerate(island.tex) if i in fields) if fields else None
    gone = fields - keep
    new = keep - fields
    if field_index is not None:
        for c in new:
            island.tex[c] = field_index
    edits.apply_ground(island, {f"{c % n},{c // n}": GRASS for c in gone})
    out.fields_after = len(_cells_of(island, FIELD) - painted)
    out.field_blocks_after = len(_blocks(_cells_of(island, FIELD) - painted, n))


def tidy(island: Island, cls: Classifier, catalogue: dict, g: float, painted: set[int], keep_paving_near,
         paving: bool, fields: bool) -> Tidied:
    out = Tidied()
    if paving:
        paving_to_gravel(island, painted, keep_paving_near, g, out)
    if fields:
        tidy_fields(island, cls, catalogue, painted, g, out)
    return out

"""Last touches on a built island, after the hand edits: road ends the right way round,
fewer street lamps, no trees standing in roads, trees round the main square, and the
heights of models whose stock height looks wrong in game."""

from __future__ import annotations

import math
from collections import defaultdict
from dataclasses import dataclass, field

from . import roads
from .classify import Classifier
from .settle import STREET_TREES, Rect, object_rect, road_rect
from .wrp import Island, WorldObject

LAMP = r"data3d\lampazel.p3d"
SLABS = r"o\beton.pac"
SQUARE_TREE_SPACING = 12.5  # four to a 50 m side
SQUARE_TREE_OUT = 4.5  # metres outside the slab edge, on the grass
ROAD_CLEARANCE = 0.5  # metres beyond a road's edge


@dataclass
class Finished:
    road_ends_turned: int = 0
    lamps_removed: int = 0
    lamps_kept: int = 0
    trees_off_roads: int = 0
    trees_round_squares: int = 0
    reseated: int = 0
    hand_placed_on_roads: list[str] = field(default_factory=list)

    def text(self) -> str:
        line = (f"Finishing: {self.road_ends_turned} road ends turned round, {self.lamps_removed} street lamps "
                f"taken out ({self.lamps_kept} kept), {self.trees_off_roads} trees and bushes cleared off roads, "
                f"{self.trees_round_squares} trees round squares, {self.reseated} buildings set to corrected heights")
        if self.hand_placed_on_roads:
            line += "; hand-placed plants on a road, left as they are: " + ", ".join(self.hand_placed_on_roads[:10])
        return line


def _road_pieces(island: Island, cls: Classifier) -> list[WorldObject]:
    return [o for o in island.objects if cls.kind(o.name) == "road" and cls.base(o.name) in roads.ROAD_MODELS]


def turn_road_ends(island: Island, cls: Classifier) -> int:
    """A road end piece joins its road with its second connection on the stock islands;
    one joined by its first is the wrong way round: turn it about its middle (both of its
    connection lines stay where they are)."""
    pieces = _road_pieces(island, cls)
    grid: dict[tuple[int, int], list] = defaultdict(list)
    for o in pieces:
        if "konec" in o.name.lower():
            continue
        for x, z, _, _ in roads._world_conns(o, cls.base(o.name)):
            grid[(int(x // 10), int(z // 10))].append((x, z))

    def joined(x: float, z: float) -> bool:
        return any(math.hypot(px - x, pz - z) < 1.5 for i in (-1, 0, 1) for j in (-1, 0, 1)
                   for px, pz in grid.get((int(x // 10) + i, int(z // 10) + j), ()))

    turned = 0
    for o in pieces:
        if "konec" not in o.name.lower():
            continue
        c = roads._world_conns(o, cls.base(o.name))
        if joined(c[0][0], c[0][1]) and not joined(c[1][0], c[1][1]):
            for k in (0, 1, 2, 6, 7, 8):  # aside and direction reversed: half a turn about the vertical
                o.matrix[k] = -o.matrix[k]
            turned += 1
    return turned


def thin_lamps(island: Island, cls: Classifier, keep_ids: set[int], squares: list[tuple[float, float]]) -> tuple[int, int]:
    """Every other street lamp along town streets goes; lamps on squares, by main roads
    (silnice) and any the hand edits touched stay. Returns (removed, kept)."""
    main = defaultdict(list)
    for o in _road_pieces(island, cls):
        if cls.base(o.name).startswith(("silnice", "kr_silnice")):
            main[(int(o.x // 50), int(o.z // 50))].append((o.x, o.z))

    def near_main(x: float, z: float) -> bool:
        return any(math.hypot(px - x, pz - z) < 20.0 for i in (-1, 0, 1) for j in (-1, 0, 1)
                   for px, pz in main.get((int(x // 50) + i, int(z // 50) + j), ()))

    street = []
    kept = 0
    for o in island.objects:
        if o.name.lower() != LAMP:
            continue
        if o.id in keep_ids or near_main(o.x, o.z) or any(math.hypot(o.x - sx, o.z - sz) < 90.0 for sx, sz in squares):
            kept += 1
        else:
            street.append(o)
    street.sort(key=lambda o: o.id)  # laid one after another along each street
    gone = {id(o) for o in street[1::2]}
    island.objects = [o for o in island.objects if id(o) not in gone]
    return len(gone), kept + len(street) - len(gone)


def clear_roads(island: Island, cls: Classifier, protect: set[int], out: Finished) -> int:
    """Trees and bushes standing on a road or just beside it go. Hand-placed ones are
    only reported."""
    cells: dict[tuple[int, int], list[Rect]] = defaultdict(list)
    for o in _road_pieces(island, cls):
        r = road_rect(o, cls)
        lx, _, px, _ = roads.ROAD_MODELS[cls.base(o.name)][0]
        r = Rect(r.x, r.z, abs(px - lx) / 2, r.hd, r.ca, r.sa)  # the road's own width, not the 5 m used for spacing
        reach = r.radius + ROAD_CLEARANCE
        for i in range(int((r.x - reach) // 25), int((r.x + reach) // 25) + 1):
            for j in range(int((r.z - reach) // 25), int((r.z + reach) // 25) + 1):
                cells[(i, j)].append(r)
    gone = set()
    for o in island.objects:
        if cls.kind(o.name) not in ("tree", "bush"):
            continue
        p = Rect(o.x, o.z, 0.5, 0.5, 1.0, 0.0)
        if any(p.overlaps(r, ROAD_CLEARANCE) for r in cells.get((int(o.x // 25), int(o.z // 25)), ())):
            if o.id in protect:
                out.hand_placed_on_roads.append(f"{o.name} at ({o.x:.0f}, {o.z:.0f})")
            else:
                gone.add(id(o))
    island.objects = [o for o in island.objects if id(o) not in gone]
    return len(gone)


def slab_squares(island: Island) -> list[list[tuple[int, int]]]:
    """Groups of touching concrete-slab ground cells (the squares)."""
    n = island.grid
    slab = {i for i, t in enumerate(island.textures) if t and t.lower() == SLABS}
    cells = {(k % n, k // n) for k in range(n * n) if island.tex[k] in slab}
    groups = []
    while cells:
        stack = [cells.pop()]
        group = []
        while stack:
            c = stack.pop()
            group.append(c)
            for d in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                nb = (c[0] + d[0], c[1] + d[1])
                if nb in cells:
                    cells.remove(nb)
                    stack.append(nb)
        groups.append(sorted(group))
    return groups


def square_trees(island: Island, cls: Classifier, catalogue: dict, g: float, rng) -> int:
    """A row of trees on the grass just outside each square's slabs, clear of houses,
    walls, roads and other trees."""
    solid: dict[tuple[int, int], list[Rect]] = defaultdict(list)

    def index(r: Rect) -> None:
        reach = r.radius
        for i in range(int((r.x - reach) // 25), int((r.x + reach) // 25) + 1):
            for j in range(int((r.z - reach) // 25), int((r.z + reach) // 25) + 1):
                solid[(i, j)].append(r)

    for o in island.objects:
        kind = cls.kind(o.name)
        if kind == "road":
            index(road_rect(o, cls))
        elif kind in ("building", "fence", "other", "tree"):
            b = catalogue.get(o.name.lower())
            index(object_rect(o, max(b.width / 2, 0.5), max(b.depth / 2, 0.5)) if b else Rect(o.x, o.z, 1.5, 1.5, 1.0, 0.0))
    n = island.grid
    slab = {i for i, t in enumerate(island.textures) if t and t.lower() == SLABS}
    placed = 0
    next_id = island.max_object_id() + 1
    for group in slab_squares(island):
        if len(group) < 2:
            continue
        cells = set(group)
        for x, z in group:
            for dx, dz in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                nx, nz = x + dx, z + dz
                if (nx, nz) in cells or not (0 <= nx < n and 0 <= nz < n) or island.tex[nz * n + nx] in slab:
                    continue
                for k in range(4):
                    along = (k + 0.5) * SQUARE_TREE_SPACING
                    if dx:
                        tx = (x + (1 if dx > 0 else 0)) * g + dx * SQUARE_TREE_OUT
                        tz = z * g + along
                    else:
                        tx = x * g + along
                        tz = (z + (1 if dz > 0 else 0)) * g + dz * SQUARE_TREE_OUT
                    r = Rect(tx, tz, 1.5, 1.5, 1.0, 0.0)
                    near = solid.get((int(tx // 25), int(tz // 25)), ())
                    if island.height_at(tx, tz, g) < 2 or any(r.overlaps(s, 1.5) for s in near):
                        continue
                    a = rng.uniform(0, 2 * math.pi)
                    ca, sa = math.cos(a), math.sin(a)
                    island.objects.append(WorldObject(next_id, rng.choice(STREET_TREES),
                                                      [ca, 0.0, -sa, 0.0, 1.0, 0.0, sa, 0.0, ca, tx, island.height_at(tx, tz, g) + 40.0, tz]))
                    next_id += 1
                    index(Rect(tx, tz, 0.6, 0.6, 1.0, 0.0))
                    placed += 1
    return placed


def reseat_corrected(island: Island, catalogue: dict, g: float) -> int:
    """Every copy of a model with a height correction (catalogue.HEIGHT_FIX), stock ones
    carried with their towns included, stands on the lowest ground under it at the
    corrected height."""
    from .catalogue import HEIGHT_FIX

    n = 0
    for o in island.objects:
        name = o.name.lower()
        b = catalogue.get(name)
        if name not in HEIGHT_FIX or b is None or math.isnan(b.seat_offset):
            continue
        r = object_rect(o, b.width / 2, b.depth / 2)
        o.matrix[10] = min(island.height_at(x, z, g) for x, z in r.corners() + [(o.x, o.z)]) + b.seat_offset
        n += 1
    return n


def finish(island: Island, cls: Classifier, catalogue: dict, g: float, rng, edited_ids: set[int], added_ids: set[int]) -> Finished:
    out = Finished()
    out.road_ends_turned = turn_road_ends(island, cls)
    squares = [((sum(x for x, _ in grp) / len(grp) + 0.5) * g, (sum(z for _, z in grp) / len(grp) + 0.5) * g)
               for grp in slab_squares(island) if len(grp) >= 2]
    squares += [(o.x, o.z) for o in island.objects if "kasna" in o.name.lower()]
    out.lamps_removed, out.lamps_kept = thin_lamps(island, cls, edited_ids | added_ids, squares)
    out.trees_off_roads = clear_roads(island, cls, added_ids, out)
    out.trees_round_squares = square_trees(island, cls, catalogue, g, rng)
    out.reseated = reseat_corrected(island, catalogue, g)
    return out

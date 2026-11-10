"""Double an island's width (256 -> 512 cells at the same cell size: 4x the area).

What happens to each part:

- Towns (and any extra anchors, such as the airfield) are moved whole. Every object
  within a town's radius keeps its exact spacing and stands on the stretched land, and
  the ground texture under the town is copied cell for cell. The town's centre moves
  to twice its old position, rounded to a whole cell. Only a runway keeps its ground
  heights at the old size.
- The land between towns is stretched to twice its size: heights are upsampled with a
  Catmull-Rom spline (hills become twice as wide; `height_scale` makes them taller
  too), with optional small-scale noise so the stretched slopes are not glassy, and
  each ground texture cell becomes 2x2 cells, so fields and woods keep their shapes.
- Woods, trees and bushes outside towns are copied 4 times on the 2x2 cells, so
  forests stay as dense as before. Forest blocks keep their orientation; single trees
  and bushes get a little jitter and a random turn.
- Roads outside towns are re-laid as continuous chains of stock pieces (roads.py).
  Crossings are moved like other objects. A straight piece that cannot be re-laid
  becomes two pieces end to end, and a curve is only moved.
- Everything else outside towns (lone buildings, fences, signs, poles, bridges) is
  moved to twice its position.
- Every object keeps its height above the ground it stood on.

Grids must stay powers of two, so 2x is the only enlargement this does.
"""

from __future__ import annotations

import math
import random
from array import array
from collections import Counter
from dataclasses import dataclass, field

from .classify import Classifier, road_length
from .ground import Tiles, relax, stem, stretched_vertices, vertex_types
from .roads import Stats as RoadStats
from .roads import centreline
from .roads import relay as relay_roads
from .settle import SettleOptions, SettleReport, fit_forest, settle
from .wrp import Island, WorldObject

SCALE = 2


@dataclass
class Anchor:
    """A place moved whole: a town from CfgWorlds Names, or an extra area."""

    name: str
    x: float
    z: float
    radius: float | None = None  # None: worked out from the buildings around it
    kind: str = ""  # Names type, for the report
    shift: tuple[float, float] = (0.0, 0.0)
    buildings: int = 0
    merged: list[str] = field(default_factory=list)
    ground: tuple[float, float, float] | None = None  # x, z, radius of ground to keep at its old size (a runway)

    @property
    def new_x(self) -> float:
        return self.x + self.shift[0]

    @property
    def new_z(self) -> float:
        return self.z + self.shift[1]


@dataclass
class Options:
    land_grid: float = 50.0
    height_scale: float = 1.0  # multiplies land above sea level
    detail: float = 1.5  # metres of noise added to stretched land
    seed: int = 1
    blend: float = 150.0  # metres over which a town's ground texture gives way to the stretched land's
    runway_blend: float = 600.0  # metres over which the runway's kept ground blends into the stretched land
    merge_margin: float = 150.0  # towns closer than this after moving become one block
    level_spread: float = 1.0  # buildings on ground that varies more than this get it levelled
    min_buildings: int = 4  # fewer buildings than this near a name: not moved whole
    search_radius: float = 700.0  # how far from a town centre to look for its buildings
    min_radius: float = 120.0
    max_radius: float = 650.0
    relay_roads: bool = True  # lay continuous chains of road pieces outside towns
    road_clearance: float = 5.0  # metres kept free of trees and bushes either side of a new road
    catalogue: dict | None = None  # building catalogue: with one, buildings are swapped and towns grown
    swaps: dict | None = None  # old model -> enterable replacement
    settle: SettleOptions | None = None


@dataclass
class Report:
    blocks: list[Anchor] = field(default_factory=list)
    skipped_names: list[str] = field(default_factory=list)
    actions: dict[str, int] = field(default_factory=dict)
    kinds: dict[str, int] = field(default_factory=dict)
    objects_in: int = 0
    objects_out: int = 0
    roads: RoadStats | None = None
    settle: SettleReport | None = None
    level: str = ""

    def count(self, key: str, n: int = 1) -> None:
        self.actions[key] = self.actions.get(key, 0) + n

    def text(self) -> str:
        lines = [f"Objects: {self.objects_in} in, {self.objects_out} out"]
        lines.append("Kinds: " + ", ".join(f"{k} {v}" for k, v in sorted(self.kinds.items())))
        lines.append("Actions: " + ", ".join(f"{k} {v}" for k, v in sorted(self.actions.items())))
        if self.level:
            lines.append(self.level)
        if self.roads is not None:
            lines.append(self.roads.text())
        if self.settle is not None:
            lines.append(self.settle.text())
        lines.append(f"Towns moved whole ({len(self.blocks)}):")
        for b in self.blocks:
            extra = f" (with {', '.join(b.merged)})" if b.merged else ""
            lines.append(
                f"  {b.name}{extra}: {b.buildings} buildings, radius {b.radius:.0f} m, "
                f"({b.x:.0f}, {b.z:.0f}) -> ({b.new_x:.0f}, {b.new_z:.0f})"
            )
        if self.skipped_names:
            lines.append("Names not moved whole (too few buildings): " + ", ".join(self.skipped_names))
        return "\n".join(lines)


# ---------------------------------------------------------------- towns


def _size_blocks(island: Island, anchors: list[Anchor], cls: Classifier, opt: Options, report: Report) -> list[Anchor]:
    buildings = [(o.x, o.z) for o in island.objects if cls.kind(o.name) == "building"]
    blocks = []
    for a in anchors:
        near = sorted(math.hypot(x - a.x, z - a.z) for x, z in buildings)
        near = [d for d in near if d <= opt.search_radius]
        a.buildings = len(near)
        if a.radius is None:
            if len(near) < opt.min_buildings:
                report.skipped_names.append(a.name)
                continue
            p90 = near[min(len(near) - 1, int(len(near) * 0.9))]
            a.radius = min(max(p90 + 60.0, opt.min_radius), opt.max_radius)
        blocks.append(a)

    # Towns that would still overlap after moving apart become one block, so their
    # copied ground never conflicts.
    merged = True
    while merged:
        merged = False
        for i in range(len(blocks)):
            for j in range(i + 1, len(blocks)):
                a, b = blocks[i], blocks[j]
                d = math.hypot(a.x - b.x, a.z - b.z)
                if SCALE * d < a.radius + b.radius + 2 * opt.merge_margin:
                    wa, wb = max(a.buildings, 1), max(b.buildings, 1)
                    cx = (a.x * wa + b.x * wb) / (wa + wb)
                    cz = (a.z * wa + b.z * wb) / (wa + wb)
                    r = max(math.hypot(a.x - cx, a.z - cz) + a.radius, math.hypot(b.x - cx, b.z - cz) + b.radius)
                    keep, gone = (a, b) if a.buildings >= b.buildings else (b, a)
                    keep.merged += [gone.name] + gone.merged
                    keep.ground = keep.ground or gone.ground
                    keep.x, keep.z, keep.radius = cx, cz, r
                    keep.buildings = a.buildings + b.buildings
                    blocks.remove(gone)
                    merged = True
                    break
            if merged:
                break

    g = opt.land_grid
    for a in blocks:
        # move by whole cells so the copied ground lines up with the grid exactly
        a.shift = (round((SCALE - 1) * a.x / g) * g, round((SCALE - 1) * a.z / g) * g)
    return blocks


def _block_of(blocks: list[Anchor], x: float, z: float) -> Anchor | None:
    best, best_d = None, None
    for b in blocks:
        d = math.hypot(x - b.x, z - b.z)
        if d <= b.radius and (best_d is None or d / b.radius < best_d):
            best, best_d = b, d / b.radius
    return best


def transform_point(blocks: list[Anchor], x: float, z: float) -> tuple[float, float]:
    """Where a point of the old island ends up: moved with its town, or doubled."""
    b = _block_of(blocks, x, z)
    if b:
        return x + b.shift[0], z + b.shift[1]
    return SCALE * x, SCALE * z


# ---------------------------------------------------------------- terrain


def _upsample(values: array, n: int) -> array:
    """Catmull-Rom upsampling of an n x n vertex grid to 2n x 2n (separable)."""

    def line(src: list[float]) -> list[float]:
        out = []
        last = len(src) - 1
        for i in range(len(src)):
            p0 = src[max(i - 1, 0)]
            p1 = src[i]
            p2 = src[min(i + 1, last)]
            p3 = src[min(i + 2, last)]
            out.append(p1)
            out.append((-p0 + 9 * p1 + 9 * p2 - p3) / 16.0)
        return out

    rows = [line(list(values[z * n : (z + 1) * n])) for z in range(n)]
    m = 2 * n
    out = array("f", [0.0]) * (m * m)
    for x in range(m):
        col = line([rows[z][x] for z in range(n)])
        for z in range(m):
            out[z * m + x] = col[z]
    return out


def _noise(seed: int):
    """Smooth value noise, returns f(x, z) in -1..1."""

    def hash2(ix: int, iz: int) -> float:
        h = (ix * 374761393 + iz * 668265263 + seed * 2147483647) & 0xFFFFFFFF
        h = ((h ^ (h >> 13)) * 1274126177) & 0xFFFFFFFF
        return ((h ^ (h >> 16)) & 0xFFFF) / 32767.5 - 1.0

    def value(x: float, z: float) -> float:
        ix, iz = math.floor(x), math.floor(z)
        tx, tz = x - ix, z - iz
        tx = tx * tx * (3 - 2 * tx)
        tz = tz * tz * (3 - 2 * tz)
        a = hash2(ix, iz) * (1 - tx) + hash2(ix + 1, iz) * tx
        b = hash2(ix, iz + 1) * (1 - tx) + hash2(ix + 1, iz + 1) * tx
        return a * (1 - tz) + b * tz

    def fbm(x: float, z: float) -> float:
        return 0.55 * value(x / 400.0, z / 400.0) + 0.3 * value(x / 150.0, z / 150.0) + 0.15 * value(x / 60.0, z / 60.0)

    return fbm


def _smoothstep(e0: float, e1: float, x: float) -> float:
    t = min(max((x - e0) / (e1 - e0), 0.0), 1.0)
    return t * t * (3 - 2 * t)


def _block_weights(blocks: list[Anchor], m: int, g: float, blend: float, centre: float):
    """Per vertex (centre=0) or cell (centre=0.5): the block whose copied ground is
    used there, and how much (1 inside the town, fading to 0 over `blend`)."""
    weight = array("f", [0.0]) * (m * m)
    owner = array("i", [-1]) * (m * m)
    for k, b in enumerate(blocks):
        inner = b.radius + g
        outer = inner + blend
        x0 = max(int((b.new_x - outer) / g) - 1, 0)
        x1 = min(int((b.new_x + outer) / g) + 2, m)
        z0 = max(int((b.new_z - outer) / g) - 1, 0)
        z1 = min(int((b.new_z + outer) / g) + 2, m)
        for z in range(z0, z1):
            for x in range(x0, x1):
                d = math.hypot((x + centre) * g - b.new_x, (z + centre) * g - b.new_z)
                w = 1.0 - _smoothstep(inner, outer, d)
                i = z * m + x
                if w > weight[i]:
                    weight[i] = w
                    owner[i] = k
    return weight, owner


def _terrain(island: Island, blocks: list[Anchor], opt: Options) -> tuple[array, array]:
    n = island.grid
    m = SCALE * n
    g = opt.land_grid
    hs = opt.height_scale

    def lift(h: float) -> float:
        return h * hs if h > 0 else h

    stretched = _upsample(island.heights, n)
    # towns stand on the stretched land; only a runway keeps its ground at the old size
    kept = [Anchor("ground", b.ground[0], b.ground[1], b.ground[2], shift=b.shift) for b in blocks if b.ground]
    weight, owner = _block_weights(kept, m, g, opt.runway_blend, 0.0)
    town, _ = _block_weights(blocks, m, g, opt.blend, 0.0)
    noise = _noise(opt.seed) if opt.detail > 0 else None
    heights = array("f", [0.0]) * (m * m)
    for z in range(m):
        for x in range(m):
            i = z * m + x
            h = lift(stretched[i])
            if noise is not None and h > 0:
                land = min(h / 5.0, 1.0)  # no noise at the waterline: no new puddles
                h += opt.detail * land * (1.0 - town[i]) * noise(x * g, z * g)
            w = weight[i]
            if w > 0:
                b = kept[owner[i]]
                hb = lift(island.h(x - int(round(b.shift[0] / g)), z - int(round(b.shift[1] / g))))
                h = w * hb + (1 - w) * h
            heights[i] = h

    return heights, _ground_textures(island, blocks, m, opt)


def _ground_textures(island: Island, blocks: list[Anchor], m: int, opt: Options) -> array:
    """The new texture map: towns' cells copied one for one, the land stretched. Border
    tiles are rebuilt from their corners, so a stretched border is drawn once."""
    n = island.grid
    g = opt.land_grid
    cw, co = _block_weights(blocks, m, g, opt.blend, 0.5)

    def source(x: int, z: int) -> tuple[int, int, Anchor | None]:
        i = z * m + x
        if cw[i] >= 0.5:
            b = blocks[co[i]]
            return x - int(round(b.shift[0] / g)), z - int(round(b.shift[1] / g)), b
        return x // SCALE, z // SCALE, None

    tiles = Tiles(island.textures)
    tex = array("h", [0]) * (m * m)
    if not tiles.has_transitions:
        for z in range(m):
            for x in range(m):
                sx, sz, _ = source(x, z)
                tex[z * m + x] = island.t(sx, sz)
        return tex

    old = vertex_types(tiles, island.tex, n)
    vertices = stretched_vertices(old, n)
    side = m + 1
    # inside towns the corners come straight from the town's old cells
    for z in range(m):
        for x in range(m):
            sx, sz, b = source(x, z)
            if b is None or not (0 <= sx < n and 0 <= sz < n):
                continue
            for dx, dz in ((0, 0), (1, 0), (0, 1), (1, 1)):
                vertices[(z + dz) * side + x + dx] = old[(sz + dz) * (n + 1) + sx + dx]

    def kept(sx: int, sz: int, b) -> bool:
        # runway pieces exist only where the runway was kept: a stretched copy would be a second airfield
        original = island.t(sx, sz)
        if tiles.corners(original) is not None:
            return False
        name = island.textures[original] if 0 <= original < len(island.textures) else ""
        return b is not None or not stem(name).startswith("rw")

    skip = {z * m + x for z in range(m) for x in range(m) if kept(*source(x, z))}
    relax(vertices, m, tiles, skip, Counter(old))
    for z in range(m):
        for x in range(m):
            sx, sz, b = source(x, z)
            original = island.t(sx, sz)
            if z * m + x in skip:
                tex[z * m + x] = original
                continue
            at = lambda dx, dz: vertices[(z + dz) * side + x + dx]
            corners = (at(0, 0), at(1, 0), at(0, 1), at(1, 1))
            found = tiles.tile(corners)
            tex[z * m + x] = original if found is None else found
    return tex


TRIANGLE = "les trojuhelnik"
SQUARE_BLOCK = r"data3d\les ctverec pruchozi_t1.p3d"


def _local_side(o: WorldObject, dx: float, dz: float) -> tuple[int, int]:
    """Which quarter (sign along aside, sign along dir) a world offset is in, for a block."""
    a = math.hypot(o.matrix[0], o.matrix[2]) or 1.0
    d = math.hypot(o.matrix[6], o.matrix[8]) or 1.0
    lx = (dx * o.matrix[0] + dz * o.matrix[2]) / a
    lz = (dx * o.matrix[6] + dz * o.matrix[8]) / d
    return (1 if lx > 0 else -1, 1 if lz > 0 else -1)


def _triangle_full_side(island: Island, cls: Classifier) -> tuple[int, int] | None:
    """Which corner of the corner-forest model is forest, learnt from the stock island:
    the side where its neighbouring cells hold whole forest blocks."""
    # stock blocks sit a little off the cell centres, two layers each: match by cell
    cell = lambda x, z: (int(x // 50.0), int(z // 50.0))
    squares = {cell(o.x, o.z) for o in island.objects if cls.kind(o.name) == "forest" and TRIANGLE not in o.name.lower()}
    votes = Counter()
    for o in island.objects:
        if TRIANGLE not in o.name.lower():
            continue
        a = math.hypot(o.matrix[0], o.matrix[2]) or 1.0
        d = math.hypot(o.matrix[6], o.matrix[8]) or 1.0
        for axis, (ux, uz) in enumerate(((o.matrix[0] / a, o.matrix[2] / a), (o.matrix[6] / d, o.matrix[8] / d))):
            for sign in (-1, 1):
                if cell(o.x + sign * 50 * ux, o.z + sign * 50 * uz) in squares:
                    votes[(axis, sign)] += 1
    if not votes:
        return None
    sx = 1 if votes[(0, 1)] >= votes[(0, -1)] else -1
    sz = 1 if votes[(1, 1)] >= votes[(1, -1)] else -1
    return (sx, sz)


def _level_buildings(island: Island, big: Island, blocks: list[Anchor], cls: Classifier, opt: Options) -> str:
    """Even out the ground under buildings that landed on a slope. The grid is 50 m, so
    this moves the corners of the cells a building stands in: a low, wide pad."""
    g = opt.land_grid
    m = big.grid
    before = list(big.heights)
    kept = [(b.ground[0] + b.shift[0], b.ground[1] + b.shift[1], b.ground[2] + g + opt.runway_blend) for b in blocks if b.ground]
    catalogue = opt.catalogue or {}
    pads = []
    for o in island.objects:
        if cls.kind(o.name) != "building":
            continue
        b = _block_of(blocks, o.x, o.z)
        x, z = (o.x + b.shift[0], o.z + b.shift[1]) if b else (SCALE * o.x, SCALE * o.z)
        info = catalogue.get(o.name.lower())
        hw, hd = (info.width / 2, info.depth / 2) if info else (6.0, 6.0)
        ax, az, dx, dz = o.matrix[0], o.matrix[2], o.matrix[6], o.matrix[8]
        corners = [(x + i * hw * ax + j * hd * dx, z + i * hw * az + j * hd * dz) for i, j in ((-1, -1), (1, -1), (1, 1), (-1, 1))]
        if not any(math.hypot(x - kx, z - kz) < kr for kx, kz, kr in kept):
            pads.append(corners)

    def spread(corners) -> float:
        hs = [big.height_at(cx, cz, g) for cx, cz in corners]
        return max(hs) - min(hs)

    start = max(map(spread, pads), default=0.0)
    levelled = 0
    for _ in range(3):
        for corners in pads:
            if spread(corners) <= opt.level_spread:
                continue
            levelled += 1
            xs = [c[0] for c in corners]
            zs = [c[1] for c in corners]
            verts = [(vz * m + vx) for vz in range(int(min(zs) // g), int(max(zs) // g) + 2)
                     for vx in range(int(min(xs) // g), int(max(xs) // g) + 2) if 0 <= vx < m and 0 <= vz < m]
            verts = [v for v in verts if big.heights[v] > 2.0]
            if not verts:
                continue
            mean = sum(big.heights[v] for v in verts) / len(verts)
            for v in verts:
                big.heights[v] += 0.7 * (mean - big.heights[v])
    moved = max((abs(a - b) for a, b in zip(before, big.heights)), default=0.0)
    return (f"Levelling: worst ground difference under a building {start:.1f} m before, "
            f"{max(map(spread, pads), default=0.0):.1f} m after; ground moved at most {moved:.1f} m")


# ---------------------------------------------------------------- objects


def enlarge(
    island: Island,
    anchors: list[Anchor],
    opt: Options | None = None,
    cls: Classifier | None = None,
) -> tuple[Island, list[Anchor], Report]:
    opt = opt or Options()
    cls = cls or Classifier()
    report = Report(objects_in=len(island.objects))
    g = opt.land_grid
    blocks = _size_blocks(island, [Anchor(**vars(a)) for a in anchors], cls, opt, report)
    report.blocks = blocks

    heights, tex = _terrain(island, blocks, opt)
    big = Island(SCALE * island.grid, heights, tex, list(island.textures), source_format="RVW v4")
    report.level = _level_buildings(island, big, blocks, cls, opt)
    rng = random.Random(opt.seed)
    next_id = island.max_object_id() + 1
    out: list[WorldObject] = []
    land = SCALE * island.grid * g

    def place(o: WorldObject, x: float, z: float, new: bool) -> WorldObject | None:
        nonlocal next_id
        if not (0 <= x < land and 0 <= z < land):
            return None
        y = o.y - island.height_at(o.x, o.z, g) + big.height_at(x, z, g)
        oid = None
        if new:
            oid, next_id = next_id, next_id + 1
        moved = o.moved(x, y, z, oid)
        if cls.kind(o.name) == "forest":
            fit_forest(moved, big, g)
        return moved

    def in_new_town(x: float, z: float) -> bool:
        return any(math.hypot(x - b.new_x, z - b.new_z) <= b.radius for b in blocks)

    replaced: set[int] = set()
    road_names: dict[str, str] = {}
    road_points: dict[tuple[int, int], list[tuple[float, float]]] = {}
    relaid: list[WorldObject] = []
    cell = 10.0
    if opt.relay_roads:
        replaced, new_roads, report.roads = relay_roads(
            island, lambda x, z: _block_of(blocks, x, z), cls, SCALE, land
        )
        road_names = {cls.base(o.name): o.name for o in island.objects if cls.kind(o.name) == "road"}
        for p in new_roads:
            ca, sa = math.cos(p.angle), math.sin(p.angle)
            name = road_names.get(p.base, f"data3d\\{p.base}.p3d")
            matrix = [ca, 0.0, -sa, 0.0, 1.0, 0.0, sa, 0.0, ca, p.x, big.height_at(p.x, p.z, g), p.z]
            relaid.append(WorldObject(next_id, name, matrix))
            out.append(relaid[-1])
            next_id += 1
            for x, z in centreline(p):
                road_points.setdefault((int(x // cell), int(z // cell)), []).append((x, z))
        report.count("road pieces laid", len(new_roads))

    def on_road(x: float, z: float) -> bool:
        cx, cz = int(x // cell), int(z // cell)
        for ax in range(cx - 1, cx + 2):
            for az in range(cz - 1, cz + 2):
                for px, pz in road_points.get((ax, az), ()):
                    if math.hypot(px - x, pz - z) < opt.road_clearance:
                        return True
        return False

    half = g / 2
    full_side = _triangle_full_side(island, cls)
    for o in island.objects:
        kind = cls.kind(o.name)
        report.kinds[kind] = report.kinds.get(kind, 0) + 1
        if id(o) in replaced:
            continue
        b = _block_of(blocks, o.x, o.z)
        if b:
            out.append(place(o, o.x + b.shift[0], o.z + b.shift[1], False))
            report.count("moved with town")
            continue
        cx, cz = SCALE * o.x, SCALE * o.z
        if kind in ("forest", "tree", "bush"):
            first = True
            triangle = TRIANGLE in o.name.lower()
            for dx, dz in ((-half, -half), (half, -half), (-half, half), (half, half)):
                src = o
                x, z = cx + dx, cz + dz
                if triangle and full_side:
                    # the four copies of a corner block: the one on its full side is a whole
                    # block, the one on its empty side is left out, the two on the diagonal
                    # stay corners, so the forest edge stays one straight diagonal
                    side = _local_side(o, dx, dz)
                    if side == full_side:
                        src = o.renamed(SQUARE_BLOCK)
                    elif side == (-full_side[0], -full_side[1]):
                        report.count("forest corner copies left out")
                        continue
                if kind != "forest":
                    x += rng.uniform(-g / 4, g / 4)
                    z += rng.uniform(-g / 4, g / 4)
                    src = o.rotated_y(rng.uniform(0, 2 * math.pi))
                if in_new_town(x, z):
                    report.count("vegetation dropped in town")
                    continue
                if big.height_at(x, z, g) < 0.3 <= island.height_at(o.x, o.z, g):
                    report.count("vegetation dropped in water")
                    continue
                if kind != "forest" and on_road(x, z):
                    report.count("vegetation dropped on road")
                    continue
                p = place(src, x, z, not first)
                if p:
                    out.append(p)
                    first = False
            report.count(f"{kind} x4")
        elif kind == "road":
            length = road_length(o.name)
            if length:
                dx, dz = o.heading_dir
                for k, sign in enumerate((-0.5, 0.5)):
                    p = place(o, cx + sign * length * dx, cz + sign * length * dz, k == 1)
                    if p:
                        out.append(p)
                report.count("straight road doubled")
            else:
                p = place(o, cx, cz, False)
                if p:
                    out.append(p)
                report.count("road curve/end moved")
        else:
            p = place(o, cx, cz, False)
            if p:
                out.append(p)
            report.count(f"{kind} moved")
    big.objects = [o for o in out if o is not None]
    if opt.catalogue is not None:
        names = {a.name.lower() for a in anchors}
        report.settle = settle(big, blocks, opt.catalogue, opt.swaps or {}, cls, g, opt.settle, relaid, names)
    report.objects_out = len(big.objects)
    return big, blocks, report

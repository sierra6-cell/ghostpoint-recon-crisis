"""Re-lay country roads as continuous chains on an enlarged island.

The engine builds its road network from the memory points of the road models: each
connection is the midpoint of a pair (LB/PB, LE/PE, and LD/LH, PD/PH on crossings).
Connections less than 1 m apart are joined (Roads.cpp, RoadNet::Connect). ROAD_MODELS
holds those points, read from the stock models.

Doubling an island's width moves road pieces apart, and a town moved whole leaves a gap
between its streets and the country road outside. So:

1. Pieces are linked through their connections into a graph. Pieces in moved towns and
   crossings stay where `enlarge` puts them ("fixed"); runs of ordinary pieces between
   them are chains.
2. A chain's centreline is doubled, joined to its fixed ends and smoothed.
3. A beam search lays stock pieces along it: which straight or 10 degree curve follows
   the line best, in the road type of the original piece at that point.
4. What is left of the gap at the far end is spread over all the joints of the chain.
"""

from __future__ import annotations

import math
from dataclasses import dataclass, field

from .classify import Classifier
from .wrp import Island

# model -> connections, each (left x, left z, right x, right z) in model space
ROAD_MODELS: dict[str, tuple] = {
    "asfaltka10 50": ((-3.853, -4.645, 3.147, -4.645), (-3.04, 4.645, 3.853, 3.43)),
    "asfaltka10 75": ((-4.043, -6.816, 2.957, -6.816), (-2.851, 6.816, 4.043, 5.6)),
    "asfaltka12": ((-3.5, -6.25, 3.5, -6.25), (-3.5, 6.25, 3.5, 6.25)),
    "asfaltka25": ((-3.5, -12.5, 3.5, -12.5), (-3.5, 12.5, 3.5, 12.5)),
    "asfaltka6": ((-3.5, -3.125, 3.5, -3.125), (-3.5, 3.125, 3.5, 3.125)),
    "asfaltka6konec": ((-3.5, -3.125, 3.5, -3.125), (-3.5, 3.125, 3.5, 3.125)),
    "asfatlka10 100": ((-4.233, -8.986, 2.767, -8.986), (-2.661, 8.986, 4.233, 7.771)),
    "asfatlka10 25": ((-3.663, -2.474, 3.337, -2.474), (-3.23, 2.474, 3.663, 1.259)),
    "cesta10 100": ((-2.496, -8.834, 1.004, -8.834), (-0.951, 8.834, 2.496, 8.227)),
    "cesta10 25": ((-1.927, -2.323, 1.573, -2.323), (-1.52, 2.323, 1.927, 1.715)),
    "cesta10 50": ((-2.117, -4.493, 1.383, -4.493), (-1.33, 4.493, 2.117, 3.885)),
    "cesta10 75": ((-2.306, -6.664, 1.194, -6.664), (-1.14, 6.664, 2.306, 6.056)),
    "cesta12": ((-1.75, -6.25, 1.75, -6.25), (-1.75, 6.25, 1.75, 6.25)),
    "cesta25": ((-1.75, -12.5, 1.75, -12.5), (-1.75, 12.5, 1.75, 12.5)),
    "cesta6": ((-1.75, -3.125, 1.75, -3.125), (-1.75, 3.125, 1.75, 3.125)),
    "cesta6konec": ((-1.75, -3.125, 1.75, -3.125), (-1.75, 3.125, 1.75, 3.125)),
    "kr_asfaltka_asfaltka_t": ((-2.125, -6.25, 4.875, -6.25), (-2.125, 6.25, 4.875, 6.25), (-4.875, -3.5, -4.875, 3.5)),
    "kr_asfaltka_cesta_t": ((-2.125, -6.25, 4.875, -6.25), (-2.125, 6.25, 4.875, 6.25), (-4.875, -1.75, -4.875, 1.75)),
    "kr_asfaltka_sil_t": ((-2.125, -6.25, 4.875, -6.25), (-2.125, 6.25, 4.875, 6.25), (-4.875, -4.55, -4.875, 4.55)),
    "kr_silnice_asfaltka_t": ((-3.7, -6.25, 5.4, -6.25), (-3.7, 6.25, 5.4, 6.25), (-5.4, -3.5, -5.4, 3.5)),
    "kr_silnice_cesta_t": ((-3.7, -6.25, 5.4, -6.25), (-3.7, 6.25, 5.4, 6.25), (-5.4, -1.75, -5.4, 1.75)),
    "kr_silnice_silnice_t": ((-3.7, -6.25, 5.4, -6.25), (-3.7, 6.25, 5.4, 6.25), (-5.4, -4.55, -5.4, 4.55)),
    "kr_silnicexsilnice": (
        (-4.55, -6.25, 4.55, -6.25),
        (-4.55, 6.25, 4.55, 6.25),
        (-6.25, -4.55, -6.25, 4.55),
        (6.25, -4.55, 6.25, 4.55),
    ),
    "silnice10 100": ((-5.275, -9.077, 3.825, -9.077), (-3.687, 9.077, 5.275, 7.497)),
    "silnice10 25": ((-4.705, -2.566, 4.395, -2.566), (-4.256, 2.566, 4.705, 0.985)),
    "silnice10 50": ((-4.895, -4.736, 4.205, -4.736), (-4.066, 4.736, 4.895, 3.156)),
    "silnice10 75": ((-5.085, -6.907, 4.015, -6.907), (-3.877, 6.907, 5.085, 5.327)),
    "silnice12": ((-4.55, -6.25, 4.55, -6.25), (-4.55, 6.25, 4.55, 6.25)),
    "silnice25": ((-4.55, -12.5, 4.55, -12.5), (-4.55, 12.5, 4.55, 12.5)),
    "silnice6": ((-4.55, -3.125, 4.55, -3.125), (-4.55, 3.125, 4.55, 3.125)),
    "silnice6konec": ((-4.55, -3.125, 4.55, -3.125), (-4.55, 3.125, 4.55, 3.125)),
}

TYPES = ("asfaltka", "silnice", "cesta")
LINK_TOLERANCE = 2.0  # metres: stock pieces closer than this are the same road
ENGINE_LINK = 1.0  # RoadNet::Connect, first pass
PATH_STEP = 6.0  # metres between centreline points
SMOOTHING = 25  # passes; about 20 m of rounding
BIN = 4.0  # metres of progress along the line per search bucket
BEAM = 5  # states kept per bucket
TOWN_EDGE = 150.0  # a spur this close to its town stays in the town's frame
RUN_IN = 12.0  # metres of straight road kept where a chain leaves or meets a fixed piece


def _rot(x: float, z: float, a: float) -> tuple[float, float]:
    """Turn a ground-plane vector by heading angle `a`: 0 is +z, positive towards +x."""
    c, s = math.cos(a), math.sin(a)
    return x * c + z * s, -x * s + z * c


def _heading(x: float, z: float) -> float:
    return math.atan2(x, z)


def _wrap(a: float) -> float:
    return (a + math.pi) % (2 * math.pi) - math.pi


def road_type(base: str, conn: int = 0) -> str:
    """Road surface of a model. Crossings name the through road, then the side road."""
    if base.startswith("kr_"):
        parts = base[3:].replace("x", "_").split("_")
        word = parts[1] if conn >= 2 and len(parts) > 1 else parts[0]
    else:
        word = base
    return "asfaltka" if word.startswith("asf") else "silnice" if word.startswith("sil") else "cesta"


def connections(base: str) -> list[tuple[float, float, float, float]]:
    """Each connection of a model: x, z and the outward heading vector."""
    out = []
    for lx, lz, px, pz in ROAD_MODELS[base]:
        cx, cz = (lx + px) / 2, (lz + pz) / 2
        ex, ez = px - lx, pz - lz
        n = math.hypot(ex, ez)
        hx, hz = -ez / n, ex / n
        if hx * cx + hz * cz < 0:
            hx, hz = -hx, -hz
        out.append((cx, cz, hx, hz))
    return out


@dataclass(frozen=True)
class Piece:
    """A way of driving through a model: in at one connection, out at the other."""

    base: str
    reverse: bool
    model_angle: float  # the model's heading, relative to the direction of travel
    in_x: float  # the entry connection, in model space
    in_z: float
    out_x: float  # the exit, relative to the entry, in the direction of travel
    out_z: float
    turn: float
    length: float


def _piece(base: str, reverse: bool) -> Piece:
    conn = connections(base)
    a, b = conn[1], conn[0]
    if not reverse:
        a, b = conn[0], conn[1]
    travel = _heading(-a[2], -a[3])
    rx, rz = _rot(b[0] - a[0], b[1] - a[1], -travel)
    return Piece(base, reverse, -travel, a[0], a[1], rx, rz, _wrap(_heading(b[2], b[3]) - travel), math.hypot(rx, rz))


def _is_curve(base: str) -> bool:
    return " " in base


def _catalogue() -> dict[str, list[Piece]]:
    pieces: dict[str, list[Piece]] = {t: [] for t in TYPES}
    for base in ROAD_MODELS:
        if base.startswith("kr_") or "konec" in base:
            continue
        pieces[road_type(base)].append(_piece(base, False))
        if _is_curve(base):  # a straight is the same either way round
            pieces[road_type(base)].append(_piece(base, True))
    return pieces


PIECES = _catalogue()


@dataclass
class Placed:
    base: str
    x: float
    z: float
    angle: float  # the model's heading


@dataclass
class Stats:
    pieces_in: int = 0  # stock pieces handled here
    pieces_out: int = 0
    chains: int = 0
    kept_with_town: int = 0  # pieces of spurs at a town's edge, moved with it
    failed: int = 0  # chains left to the old rule
    worst_joint: float = 0.0
    worst_off_line: float = 0.0  # furthest a piece end strayed from the centreline
    joints_over_link: int = 0  # chains whose joints are too wide for the engine's first pass
    failures: list[str] = field(default_factory=list)

    def text(self) -> str:
        line = (
            f"Roads: {self.chains} chains re-laid, {self.pieces_in} pieces in, {self.pieces_out} out, "
            f"{self.kept_with_town} kept with a town, {self.failed} chains not re-laid, "
            f"worst joint {self.worst_joint:.2f} m, furthest off the line {self.worst_off_line:.1f} m, "
            f"chains with joints over {ENGINE_LINK:g} m: {self.joints_over_link}"
        )
        return "\n".join([line] + [f"  not re-laid: {f}" for f in self.failures])


# ---------------------------------------------------------------- the road graph


@dataclass
class _Node:
    obj: object
    base: str
    conns: list  # world: x, z, outward x, outward z
    links: list  # per connection: (node index, its connection) or None
    fixed: bool
    block: object = None


def _world_conns(obj, base):
    ax, az, dx, dz = obj.matrix[0], obj.matrix[2], obj.matrix[6], obj.matrix[8]
    out = []
    for cx, cz, hx, hz in connections(base):
        out.append((obj.x + cx * ax + cz * dx, obj.z + cx * az + cz * dz, hx * ax + hz * dx, hx * az + hz * dz))
    return out


def _graph(island: Island, block_of, cls: Classifier) -> list[_Node]:
    nodes = []
    for o in island.objects:
        if cls.kind(o.name) != "road":
            continue
        base = cls.base(o.name)
        if base not in ROAD_MODELS:
            continue
        block = block_of(o.x, o.z)
        nodes.append(_Node(o, base, _world_conns(o, base), [], block is not None or base.startswith("kr_"), block))
    grid: dict[tuple[int, int], list] = {}
    for i, n in enumerate(nodes):
        n.links = [None] * len(n.conns)
        for c, (x, z, _, _) in enumerate(n.conns):
            grid.setdefault((int(x // 10), int(z // 10)), []).append((i, c, x, z))
    pairs = []
    for (gx, gz), items in grid.items():
        for i, c, x, z in items:
            for ax in range(gx - 1, gx + 2):
                for az in range(gz - 1, gz + 2):
                    for j, d, x2, z2 in grid.get((ax, az), ()):
                        if j > i:
                            dist = math.hypot(x - x2, z - z2)
                            if dist < LINK_TOLERANCE:
                                pairs.append((dist, i, c, j, d))
    for _, i, c, j, d in sorted(pairs):
        if nodes[i].links[c] is None and nodes[j].links[d] is None:
            nodes[i].links[c] = (j, d)
            nodes[j].links[d] = (i, c)
    return nodes


@dataclass
class _Chain:
    start: tuple | None  # fixed (node, connection) at the start, None for a free end
    end: tuple | None
    steps: list  # (node index, entry connection, exit connection) along the chain


def _chains(nodes: list[_Node]) -> list[_Chain]:
    seen: set[int] = set()
    chains = []

    def walk(start, i, enter) -> _Chain:
        steps, end = [], None
        while True:
            seen.add(i)
            out = 1 - enter
            steps.append((i, enter, out))
            link = nodes[i].links[out]
            if link is None:
                break
            j, d = link
            if nodes[j].fixed:
                end = (j, d)
                break
            if j in seen:
                break  # closed a loop
            i, enter = j, d
        return _Chain(start, end, steps)

    # chains that start at a fixed piece
    for i, n in enumerate(nodes):
        if not n.fixed:
            continue
        for c, link in enumerate(n.links):
            if link is None:
                continue
            j, d = link
            if nodes[j].fixed:
                if j > i:  # two fixed pieces joined directly: they may have moved apart
                    chains.append(_Chain((i, c), (j, d), []))
            elif j not in seen:
                chains.append(walk((i, c), j, d))
    # then those with a free end, then closed loops
    for i, n in enumerate(nodes):
        if n.fixed or i in seen or len(n.conns) != 2:
            continue
        for c in (0, 1):
            if n.links[c] is None:
                chains.append(walk(None, i, c))
                break
    for i, n in enumerate(nodes):
        if not n.fixed and i not in seen and len(n.conns) == 2:
            chains.append(walk(None, i, 0))
    return chains


# ---------------------------------------------------------------- the centreline


def _smooth(pts: list[list[float]], pin_start: int, pin_end: int) -> None:
    n = len(pts)
    for _ in range(SMOOTHING):
        last = list(pts[0])
        for i in range(1, n - 1):
            cur = list(pts[i])
            if pin_start <= i < n - pin_end:
                pts[i][0] = 0.25 * last[0] + 0.5 * cur[0] + 0.25 * pts[i + 1][0]
                pts[i][1] = 0.25 * last[1] + 0.5 * cur[1] + 0.25 * pts[i + 1][1]
            last = cur


def _densify(raw: list[tuple[float, float, str]]) -> tuple[list[list[float]], list[str]]:
    pts, kinds = [[raw[0][0], raw[0][1]]], [raw[0][2]]
    for a, b in zip(raw, raw[1:]):
        d = math.hypot(b[0] - a[0], b[1] - a[1])
        n = max(1, int(round(d / PATH_STEP)))
        for k in range(1, n + 1):
            t = k / n
            pts.append([a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t])
            kinds.append(b[2])
    return pts, kinds


class _Path:
    def __init__(self, pts: list[list[float]], kinds: list[str]):
        self.x = [p[0] for p in pts]
        self.z = [p[1] for p in pts]
        self.kinds = kinds
        self.s = [0.0]
        self.ang = []
        for i in range(len(pts) - 1):
            dx, dz = self.x[i + 1] - self.x[i], self.z[i + 1] - self.z[i]
            self.s.append(self.s[-1] + math.hypot(dx, dz))
            self.ang.append(_heading(dx, dz))
        self.length = self.s[-1]

    def project(self, x: float, z: float, idx: int, reach: float):
        """Nearest point on the line, searching from segment idx: (segment, s, distance)."""
        best = None
        last = len(self.x) - 2
        end = min(idx + int(reach / PATH_STEP) + 3, last)
        for i in range(max(idx - 2, 0), end + 1):
            ax, az = self.x[i], self.z[i]
            sx, sz = self.x[i + 1] - ax, self.z[i + 1] - az
            seg2 = sx * sx + sz * sz
            t = max(0.0, min(1.0, ((x - ax) * sx + (z - az) * sz) / seg2)) if seg2 > 0 else 0.0
            dx, dz = x - (ax + t * sx), z - (az + t * sz)
            d2 = dx * dx + dz * dz
            if best is None or d2 < best[0]:
                best = (d2, i, self.s[i] + t * (self.s[i + 1] - self.s[i]))
        return best[1], best[2], math.sqrt(best[0])


# ---------------------------------------------------------------- laying pieces


def _lay(path: _Path, x: float, z: float, a: float, target):
    """Beam search for the pieces that follow the line. Returns ([(piece, entry x, entry z,
    heading on entry)...], furthest off the line), or None. `target` is (x, z, heading)
    for a fixed far end."""
    nodes = [(-1, None, x, z, a, 0.0)]
    buckets: dict[int, list] = {0: [(0.0, 0, 0, 0.0)]}  # (cost, node, segment, s)
    best = None
    look = int(12.0 / PATH_STEP)
    for b in range(int(path.length / BIN) + 3):
        states = sorted(buckets.pop(b, ()))[:BEAM]
        for cost, n, seg, s in states:
            _, _, x0, z0, a0, _ = nodes[n]
            kind = path.kinds[min(seg + 1, len(path.kinds) - 1)]
            ca, sa = math.cos(a0), math.sin(a0)
            for p in PIECES[kind]:
                x1 = x0 + p.out_x * ca + p.out_z * sa
                z1 = z0 - p.out_x * sa + p.out_z * ca
                a1 = a0 + p.turn
                seg1, s1, d = path.project(x1, z1, seg, p.length)
                if s1 < s + 1.0 or d > 40.0:
                    continue
                want = path.ang[min(seg1 + look, len(path.ang) - 1)]
                err = _wrap(a1 - want)
                step = cost + p.length * (0.05 * d * d + 6.0 * err * err) + 3.0 + (0.5 if p.length < 6.0 else 0.0)
                node = len(nodes)
                nodes.append((n, p, x1, z1, a1, d))
                rem = path.length - s1
                if target is None:
                    if rem <= 10.0:
                        score = step + 0.5 * rem
                        if best is None or score < best[0]:
                            best = (score, node)
                else:
                    gap = math.hypot(x1 - target[0], z1 - target[1])
                    if gap <= 8.0:
                        score = step + 500.0 * gap * gap + 400.0 * _wrap(a1 - target[2]) ** 2
                        if best is None or score < best[0]:
                            best = (score, node)
                bk = int(s1 / BIN)
                if bk != b:
                    buckets.setdefault(bk, []).append((step, node, seg1, s1))
    if best is None:
        return None
    laid = []
    off = 0.0
    n = best[1]
    while nodes[n][0] >= 0:
        parent = nodes[n][0]
        px, pz, pa = nodes[parent][2:5]
        laid.append((nodes[n][1], px, pz, pa))
        off = max(off, nodes[n][5])
        n = parent
    laid.reverse()
    return laid, off


def _exit(p: Piece, x: float, z: float, a: float) -> tuple[float, float, float]:
    ox, oz = _rot(p.out_x, p.out_z, a)
    return x + ox, z + oz, a + p.turn


def _close(laid: list, target) -> list[tuple[Piece, float, float, float]]:
    """Spread the gap left at the far end over every joint of the chain."""
    n = len(laid)
    ex, ez, _ = _exit(*laid[-1])
    rx, rz = target[0] - ex, target[1] - ez
    out = []
    for i, (p, x, z, a) in enumerate(laid):
        x1, z1, _ = _exit(p, x, z, a)
        u0, u1 = i / n, (i + 1) / n
        bx, bz = x + rx * u0, z + rz * u0
        ex2, ez2 = x1 + rx * u1, z1 + rz * u1
        a2 = a + _wrap(_heading(ex2 - bx, ez2 - bz) - _heading(x1 - x, z1 - z))
        ox, oz = _rot(p.out_x, p.out_z, a2)
        out.append((p, (bx + ex2) / 2 - ox / 2, (bz + ez2) / 2 - oz / 2, a2))
    return out


def _place(p: Piece, x: float, z: float, a: float) -> Placed:
    angle = a + p.model_angle
    ox, oz = _rot(p.in_x, p.in_z, angle)
    return Placed(p.base, x - ox, z - oz, angle)


def centreline(p: Placed, step: float = 5.0) -> list[tuple[float, float]]:
    """Points along a placed piece, for keeping things off the road."""
    (ax, az, _, _), (bx, bz, _, _) = connections(p.base)[:2]
    n = max(1, int(math.hypot(bx - ax, bz - az) / step))
    out = []
    for i in range(n + 1):
        t = i / n
        rx, rz = _rot(ax + (bx - ax) * t, az + (bz - az) * t, p.angle)
        out.append((p.x + rx, p.z + rz))
    return out


# ---------------------------------------------------------------- whole network


def _node_frame(n: _Node, scale: int):
    """Where a fixed piece's frame goes: returns (dx, dz) to add, after scaling or not."""
    if n.block is not None:
        return n.block.shift[0], n.block.shift[1], 1.0
    return n.obj.x * (scale - 1), n.obj.z * (scale - 1), 1.0


def _fixed_conn(n: _Node, c: int, scale: int) -> tuple[float, float, float, float]:
    dx, dz, _ = _node_frame(n, scale)
    x, z, hx, hz = n.conns[c]
    return x + dx, z + dz, hx, hz


def relay(island: Island, block_of, cls: Classifier, scale: int = 2, land_size: float | None = None):
    """Work out the new road pieces. Returns (ids of the stock objects replaced, placed
    pieces, Stats). Everything not replaced stays with `enlarge`'s simple rules."""
    nodes = _graph(island, block_of, cls)
    stats = Stats()
    replaced: set[int] = set()
    placed: list[Placed] = []
    for chain in _chains(nodes):
        steps = chain.steps
        names = [nodes[i].base for i, _, _ in steps]
        if chain.start is None and chain.end is None and not steps:
            continue
        # a spur at a town's edge stays with the town rather than reaching out to the doubled land
        anchors = [nodes[a[0]] for a in (chain.start, chain.end) if a is not None]
        blocks = {id(n.block) for n in anchors}
        if anchors and None not in [n.block for n in anchors] and len(blocks) == 1 and steps:
            b = anchors[0].block
            if all(math.hypot(nodes[i].obj.x - b.x, nodes[i].obj.z - b.z) <= b.radius + TOWN_EDGE for i, _, _ in steps):
                for i, _, _ in steps:
                    o = nodes[i].obj
                    placed.append(Placed(nodes[i].base, o.x + b.shift[0], o.z + b.shift[1], _heading(o.matrix[6], o.matrix[8])))
                    replaced.add(id(o))
                stats.kept_with_town += len(steps)
                continue

        def fail(why: str) -> None:
            stats.failed += 1
            stats.failures.append(f"{len(steps)} pieces at ({nodes[steps[0][0]].obj.x:.0f}, {nodes[steps[0][0]].obj.z:.0f}): {why}" if steps else why)

        # end caps are kept as they are, on the ends of the new chain
        cap_start = cap_end = None
        if steps and chain.start is None and "konec" in names[0]:
            cap_start, steps = steps[0], steps[1:]
        if steps and chain.end is None and "konec" in nodes[steps[-1][0]].base:
            cap_end, steps = steps[-1], steps[:-1]

        raw: list[tuple[float, float, str]] = []
        pin_start = pin_end = 0
        start_pose = None
        target = None
        first_type = None
        lead = RUN_IN
        if not steps and chain.start is not None and chain.end is not None:
            ax, az, _, _ = _fixed_conn(nodes[chain.start[0]], chain.start[1], scale)
            bx, bz, _, _ = _fixed_conn(nodes[chain.end[0]], chain.end[1], scale)
            if math.hypot(ax - bx, az - bz) < 3 * RUN_IN:
                lead = 0.0  # a short gap between two fixed pieces: straight across it
        if chain.start is not None:
            n = nodes[chain.start[0]]
            x, z, hx, hz = _fixed_conn(n, chain.start[1], scale)
            first_type = road_type(n.base, chain.start[1])
            raw.append((x, z, first_type))
            start_pose = (x, z, _heading(hx, hz))
            if lead:
                raw.append((x + hx * lead, z + hz * lead, first_type))
                pin_start = 3
        elif cap_start is not None or steps:
            i, enter, out = cap_start if cap_start is not None else steps[0]
            cx, cz, hx, hz = nodes[i].conns[enter]
            start_pose = (cx * scale, cz * scale, _heading(-hx, -hz))
        for i, enter, out in ([cap_start] if cap_start else []) + steps:
            t = road_type(nodes[i].base)
            if first_type is None:
                first_type = t
            for c in (enter, out):
                x, z, _, _ = nodes[i].conns[c]
                raw.append((x * scale, z * scale, t))
        if chain.end is not None:
            n = nodes[chain.end[0]]
            x, z, hx, hz = _fixed_conn(n, chain.end[1], scale)
            t = road_type(n.base, chain.end[1])
            if lead:
                raw.append((x + hx * lead, z + hz * lead, t))
                pin_end = 3
            raw.append((x, z, t))
            target = (x, z, _heading(-hx, -hz))
        if start_pose is None or len(raw) < 2:
            continue
        if not steps and cap_start is None and target is not None:
            # two fixed pieces: only worth a road if they really moved apart
            if math.hypot(start_pose[0] - target[0], start_pose[1] - target[1]) < ENGINE_LINK:
                continue

        pts, kinds = _densify(raw)
        if len(pts) >= 3:
            _smooth(pts, pin_start, pin_end)
        path = _Path(pts, kinds)
        if path.length < 4.0:
            fail("too short")
            continue
        x, z, a = start_pose
        out_pieces: list[tuple[Piece, float, float, float]] = []
        if cap_start is not None:
            p = _piece(nodes[cap_start[0]].base, cap_start[1] == 1)
            out_pieces.append((p, x, z, a))
            x, z, a = _exit(p, x, z, a)
        found = _lay(path, x, z, a, target)
        if not found:
            fail("no pieces fit the line")
            continue
        laid, off = found
        stats.worst_off_line = max(stats.worst_off_line, off)
        if target is not None:
            ex, ez, _ = _exit(*laid[-1])
            gap = math.hypot(ex - target[0], ez - target[1])
            if gap / len(laid) > ENGINE_LINK:
                stats.joints_over_link += 1
                stats.failures.append(
                    f"wide joints: {len(chain.steps)} stock pieces, {len(laid)} laid, {gap:.1f} m left over, "
                    f"path {path.length:.0f} m, near ({start_pose[0]:.0f}, {start_pose[1]:.0f})"
                )
            stats.worst_joint = max(stats.worst_joint, gap / len(laid))
            laid = _close(laid, target)
        out_pieces += laid
        if cap_end is not None:
            p = _piece(nodes[cap_end[0]].base, cap_end[1] == 1)
            x, z, a = _exit(*laid[-1])
            out_pieces.append((p, x, z, a))
        placed += [_place(*q) for q in out_pieces]
        stats.chains += 1
        stats.pieces_in += len(chain.steps)
        stats.pieces_out += len(out_pieces)
        for i, _, _ in chain.steps:
            replaced.add(id(nodes[i].obj))
    if land_size is not None:
        placed = [p for p in placed if 0 <= p.x < land_size and 0 <= p.z < land_size]
    return replaced, placed, stats

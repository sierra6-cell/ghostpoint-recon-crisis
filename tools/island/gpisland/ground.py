"""Ground textures at twice the width.

A stock island tiles its ground from base textures (ps, tn, sz...) and transition tiles
whose eight-letter names give the type at the cell's four corners: SW, SE, NW, NE, so
pltnpltn is pl along the west edge and tn along the east. Copying each old cell to 2x2
would repeat the transition, and draw every border twice. So the map is rebuilt from the
corners: each old vertex gets its ground type, the new vertices between them take one
of those types, and every new cell gets the tile for its corners.

Other textures (runway pieces, fields, helipads) are not corner tiles and are handled
by the caller.
"""

from __future__ import annotations

from collections import Counter
from pathlib import Path


def stem(name: str) -> str:
    return Path(name.replace("\\", "/")).name.lower().split(".")[0]


def corners_of(name: str) -> tuple[str, str, str, str] | None:
    """The corner types of a corner tile, None for any other texture."""
    s = stem(name)
    if len(s) == 8 and s.isalpha():
        return (s[:2], s[2:4], s[4:6], s[6:8])
    if len(s) == 2 and s.isalpha():
        return (s, s, s, s)
    return None


class Tiles:
    def __init__(self, textures: list[str]):
        self.textures = textures
        self.by_corners: dict[tuple, int] = {}
        for i, name in enumerate(textures):
            c = corners_of(name) if name else None
            if c and c not in self.by_corners:
                self.by_corners[c] = i
        self.has_transitions = any(len(set(c)) > 1 for c in self.by_corners)
        self._memo: dict[tuple, int | None] = {}

    def corners(self, tile: int) -> tuple | None:
        name = self.textures[tile] if 0 <= tile < len(self.textures) else ""
        return corners_of(name) if name else None

    def tile(self, corners: tuple) -> int | None:
        """The tile for these corners, or the nearest one the island has."""
        if corners in self._memo:
            return self._memo[corners]
        found = self.by_corners.get(corners)
        if found is None:
            best = None
            for c, i in self.by_corners.items():
                if not set(c) <= set(corners):
                    continue
                d = sum(a != b for a, b in zip(c, corners))
                if best is None or d < best[0]:
                    best = (d, i)
            found = best[1] if best else None
        self._memo[corners] = found
        return found


def vertex_types(tiles: Tiles, tex, n: int) -> list[str]:
    """The ground type at each of the (n+1)^2 vertices of an n x n texture map."""
    votes: list[Counter | None] = [None] * ((n + 1) * (n + 1))
    for z in range(n):
        for x in range(n):
            c = tiles.corners(tex[z * n + x])
            if c is None:
                continue
            for k, (dx, dz) in enumerate(((0, 0), (1, 0), (0, 1), (1, 1))):
                i = (z + dz) * (n + 1) + x + dx
                if votes[i] is None:
                    votes[i] = Counter()
                votes[i][c[k]] += 1
    out = [v.most_common(1)[0][0] if v else "" for v in votes]
    # vertices that only special cells touch (the middle of a runway) take a neighbour's type
    for _ in range(n):
        missing = [i for i, t in enumerate(out) if not t]
        if not missing:
            break
        for i in missing:
            z, x = divmod(i, n + 1)
            for nz, nx in ((z - 1, x), (z + 1, x), (z, x - 1), (z, x + 1)):
                if 0 <= nz <= n and 0 <= nx <= n and out[nz * (n + 1) + nx]:
                    out[i] = out[nz * (n + 1) + nx]
                    break
    return out


def bridge_type(tiles: Tiles) -> str:
    """The ground type with border tiles to the most other types (grass, on Everon)."""
    partners: Counter = Counter()
    for c in tiles.by_corners:
        kinds = set(c)
        if len(kinds) == 2:
            for k in kinds:
                partners[k] += 1
    return partners.most_common(1)[0][0]


def relax(vertices: list[str], m: int, tiles: Tiles, skip: set[int], common: dict[str, int]) -> int:
    """Make every cell's corners a combination the island has a tile for, by turning the
    odd corners into the bridge type (sand and forest floor have almost no border tiles
    of their own, so they meet through a strip of grass). Returns the corners changed."""
    side = m + 1
    bridge = bridge_type(tiles)
    corner = ((0, 0), (1, 0), (0, 1), (1, 1))

    def corners(x: int, z: int) -> tuple:
        return tuple(vertices[(z + dz) * side + x + dx] for dx, dz in corner)

    work = [(x, z) for z in range(m) for x in range(m)]
    changed = 0
    while work:
        x, z = work.pop()
        if z * m + x in skip:
            continue
        c = corners(x, z)
        if c in tiles.by_corners:
            continue
        count = Counter(c)
        options = [k for k in range(4) if c[k] != bridge]
        k = min(options, key=lambda i: (count[c[i]], common.get(c[i], 0)))
        dx, dz = corner[k]
        vertices[(z + dz) * side + x + dx] = bridge
        changed += 1
        vx, vz = x + dx, z + dz
        for cz in (vz - 1, vz):
            for cx in (vx - 1, vx):
                if 0 <= cx < m and 0 <= cz < m:
                    work.append((cx, cz))
    return changed


def pick(types: list[str], common: dict[str, int]) -> str:
    """One type for a new vertex between old ones: the majority, else the commonest,
    so a straight border stays one straight border."""
    count = Counter(types)
    return max(count, key=lambda t: (count[t], common.get(t, 0), t))


def stretched_vertices(old: list[str], n: int) -> list[str]:
    """The vertex types of the 2n x 2n map, stretched from the n x n one."""
    common = Counter(old)
    m = 2 * n
    new = [""] * ((m + 1) * (m + 1))

    def at(x: int, z: int) -> str:
        return old[min(z, n) * (n + 1) + min(x, n)]

    for j in range(m + 1):
        for i in range(m + 1):
            x, z = i // 2, j // 2
            if i % 2 == 0 and j % 2 == 0:
                t = at(x, z)
            elif j % 2 == 0:
                t = pick([at(x, z), at(x + 1, z)], common)
            elif i % 2 == 0:
                t = pick([at(x, z), at(x, z + 1)], common)
            else:
                t = pick([at(x, z), at(x + 1, z), at(x, z + 1), at(x + 1, z + 1)], common)
            new[j * (m + 1) + i] = t
    return new


SEABED = "ps"  # Everon's sea floor (eden\ps.paa)
SEABED_BELOW = -1.5  # metres: ground corners deeper than this are sea floor


def sea_floor(island, depth: float = SEABED_BELOW) -> list[int]:
    """Every ground corner more than `depth` under the sea becomes sea floor, and the
    tiles round it are worked out again, so no land, beach sand or field shows through
    the water away from the shore. A cell with a texture of its own (a field, paving)
    goes too if all of it is that deep. Returns the cells changed."""
    tiles = Tiles(island.textures)
    floor = tiles.by_corners.get((SEABED,) * 4)
    if floor is None:
        return []
    n = island.grid
    side = n + 1
    vertices = vertex_types(tiles, island.tex, n)
    before = list(vertices)
    for v in range(side * side):
        z, x = divmod(v, side)
        if island.h(x, z) < depth:
            vertices[v] = SEABED
    changed = []
    keep = set()
    for i in range(n * n):
        if tiles.corners(island.tex[i]) is not None:
            continue
        z, x = divmod(i, n)
        if max(island.h(x + dx, z + dz) for dx in (0, 1) for dz in (0, 1)) < depth and island.tex[i] != floor:
            island.tex[i] = floor
            changed.append(i)
        elif island.tex[i] != floor:
            keep.add(i)
    relax(vertices, n, tiles, keep, Counter(vertices))
    redo = set()
    for v in range(side * side):
        if vertices[v] != before[v]:
            vz, vx = divmod(v, side)
            for cz in (vz - 1, vz):
                for cx in (vx - 1, vx):
                    if 0 <= cx < n and 0 <= cz < n:
                        redo.add(cz * n + cx)
    for i in sorted(redo - keep):
        z, x = divmod(i, n)
        c = tuple(vertices[(z + dz) * side + x + dx] for dx, dz in ((0, 0), (1, 0), (0, 1), (1, 1)))
        t = tiles.tile(c)
        if t is not None and t != island.tex[i]:
            island.tex[i] = t
            changed.append(i)
    return sorted(set(changed))

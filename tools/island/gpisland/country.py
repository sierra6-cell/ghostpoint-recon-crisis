"""New settlements on the empty land of an enlarged island: a city, and farms with fields.

The city goes on the biggest flat stretch of land far from everything. A main road runs
through it, joining the road network at both ends where it can, with side streets off
it on real junction pieces and houses along all of them. Its Names entry makes it a
campaign site, sized by its buildings (it may then be the biggest town, the capital,
unless another name is kept as the capital).

Farms go on flat empty land, each a farmstead on a dirt lane from the nearest road,
with a few fields (the stock field texture) round it.
"""

from __future__ import annotations

import math

from . import ground, roads
from .settle import (
    HOUSE_ROLES,
    THROUGH_ROADS,
    Hamlet,
    Rect,
    World,
    _close_road,
    _facing,
    _lot,
    _street,
    _tee,
    farmstead,
    pave,
    poles,
    street_trees,
)

CITY_NAMES = ("Bellerive", "Port Lucas", "Montclair", "Valbonne")
CITY_RADIUS = 1000.0  # metres: the land looked at for a city
EMPTY = 600.0  # metres from any building or road for land to count as empty


def empty_distance(world: World) -> list[int]:
    """Per cell, how many cells away the nearest building or road is (city-block distance)."""
    isl = world.island
    n = isl.grid
    g = world.g
    inf = 10**6
    d = [inf] * (n * n)
    for o in isl.objects + world.new:
        if id(o) in world.gone or world.cls.kind(o.name) not in ("building", "road"):
            continue
        x, z = int(o.x // g), int(o.z // g)
        if 0 <= x < n and 0 <= z < n:
            d[z * n + x] = 0
    for z in range(n):
        for x in range(n):
            i = z * n + x
            if x:
                d[i] = min(d[i], d[i - 1] + 1)
            if z:
                d[i] = min(d[i], d[i - n] + 1)
    for z in range(n - 1, -1, -1):
        for x in range(n - 1, -1, -1):
            i = z * n + x
            if x < n - 1:
                d[i] = min(d[i], d[i + 1] + 1)
            if z < n - 1:
                d[i] = min(d[i], d[i + n] + 1)
    return d


def _slope(world: World, x: int, z: int) -> float:
    isl = world.island
    return max(abs(isl.h(x + 1, z) - isl.h(x, z)), abs(isl.h(x, z + 1) - isl.h(x, z))) / world.g


def city_site(world: World, blocks) -> tuple[float, float] | None:
    """The flattest dry 2 km square with nothing in it, away from towns."""
    isl = world.island
    n = isl.grid
    g = world.g
    span = int(2 * CITY_RADIUS / g)
    d = empty_distance(world)
    forests = {(int(o.x // g), int(o.z // g)) for o in isl.objects if id(o) in world.forest_rects and id(o) not in world.gone}
    best = None
    for z in range(4, n - span - 4, 4):
        for x in range(4, n - span - 4, 4):
            cells = [(x + i, z + j) for j in range(0, span, 2) for i in range(0, span, 2)]
            if any(isl.h(i, j) < 3 for i, j in cells):
                continue
            if d[(z + span // 2) * n + x + span // 2] * g < EMPTY:
                continue
            cx, cz = (x + span / 2) * g, (z + span / 2) * g
            if any(math.hypot(cx - b.new_x, cz - b.new_z) < b.radius + 1500 for b in blocks):
                continue
            busy = sum(d[j * n + i] == 0 for i, j in cells)
            if busy > 4:
                continue
            slope = sum(_slope(world, i, j) for i, j in cells) / len(cells)
            wooded = sum((i, j) in forests for i, j in cells) / len(cells)
            # flat first; then away from the map's edge
            edge = min(cx, cz, n * g - cx, n * g - cz)
            score = slope + 0.05 * wooded - 0.00001 * min(edge, 4000.0)
            if best is None or score < best[0]:
                best = (score, cx, cz)
    return (best[1], best[2]) if best else None


def _through_pieces(world: World, x: float, z: float, r: float) -> list:
    out = []
    for o in world.island.objects + world.new:
        if id(o) in world.gone or world.cls.base(o.name) not in THROUGH_ROADS:
            continue
        d = math.hypot(o.x - x, o.z - z)
        if d <= r:
            out.append((d, o))
    out.sort(key=lambda t: t[0])
    return [o for _, o in out]


def _city_mix(world: World) -> tuple[list, list]:
    usable = [b for b in world.catalogue.values() if b.usable and b.role in HOUSE_ROLES[:2]]
    big = [b for b in usable if b.role == "big house" and b.area < 450]
    small = [b for b in usable if b.role == "small house"]
    return big or usable, small or usable


def build_city(world: World, blocks, taken: set[str]) -> None:
    rep = world.report
    site = city_site(world, blocks)
    if site is None:
        return
    cx, cz = site
    rng = world.rng
    rep.city_forest_cleared = world.clear_forest(cx, cz, 650.0)
    pieces = [p for p in _through_pieces(world, cx, cz, 3500.0) if math.hypot(p.x - cx, p.z - cz) > 700.0]
    if not pieces:
        return
    first = pieces[0]
    ux, uz = cx - first.x, cz - first.z
    d = math.hypot(ux, uz)
    ux, uz = ux / d, uz / d
    arm = _tee(world, first, (ux, uz), "silnice")
    if arm is None:
        return
    # the main road: on through the city to a road on the far side if there is one
    far = next((p for p in pieces[1:] if (p.x - cx) * ux + (p.z - cz) * uz > 600.0), None)
    main = None
    if far is not None:
        mark = len(world.journal)
        fx, fz = cx - far.x, cz - far.z
        fd = math.hypot(fx, fz)
        end = _tee(world, far, (fx / fd, fz / fd), "silnice")
        main = _close_road(world, arm, end, [(cx, cz)], "silnice") if end else None
        if main is None:
            world.undo(mark)
    if main is None:
        main = _street(world, arm, math.hypot(cx - arm[0], cz - arm[1]) + 600.0, "silnice", wiggle=0.0)
    if main is None:
        return
    rep.city_streets = 1
    big, small = _city_mix(world)
    cat = world.catalogue.values()
    flats = [b for b in cat if b.usable and b.base.startswith("panelak")] or big
    farm = [b for b in cat if b.usable and b.role in ("barn", "small house") and b.base in FARMHOUSES] or small
    fence = next((f for f in cat if f.base == "zed_kamenna"), None)
    placed = 0
    sx, sz = _square(world, main, cx, cz)
    cx, cz = sx, sz  # the city is built round its square

    def houses_along(path, mode: str = "") -> None:
        """Houses by distance from the square: town houses in the middle, smaller ones
        further out, farms on the edge; an apartment street gets only blocks of flats."""
        nonlocal placed
        for side in (-1, 1):
            s = 12.0
            while s < path.length - 8.0 and placed < world.opt.city_buildings:
                i = min(int(s / roads.PATH_STEP), len(path.ang) - 1)
                px, pz = path.x[i], path.z[i]
                d = math.hypot(px - cx, pz - cz)
                if d > CITY_RADIUS * 0.75 or d < SQUARE + 10.0:
                    s += 10.0
                    continue
                tx, tz = math.sin(path.ang[i]), math.cos(path.ang[i])
                if mode == "flats":
                    b = rng.choice(flats)
                elif d < 300.0:
                    b = rng.choice(big)
                elif d < 550.0:
                    b = rng.choice(small if rng.random() < 0.8 else big)
                else:
                    b = rng.choice(farm)
                used = _lot(world, b, px, pz, side * tz, -side * tx, fence if rng.random() < 0.3 else None)
                if used and d < 400.0:
                    pave(world, *_last_house(world, b))
                placed += used > 0
                s += used + rng.uniform(4.0, 9.0) if used else 7.0

    # side streets off the main road's straight pieces in the city, both ways
    spine = [o for o in world.new if id(o) not in world.gone and world.cls.base(o.name) in THROUGH_ROADS
             and math.hypot(o.x - cx, o.z - cz) < CITY_RADIUS * 0.7]
    spine.sort(key=lambda o: math.hypot(o.x - cx, o.z - cz))
    # houses along the main road through the middle first
    limit = CITY_RADIUS * 0.75
    full = world.opt.city_buildings
    world.opt.city_buildings = full // 4
    houses_along(main)
    world.opt.city_buildings = full
    flat_streets = 0
    # then streets off the main road on both sides, every 60 m or so, from the middle
    # outwards, each one only while the city still wants houses
    taken_at: dict[int, list[tuple[float, float]]] = {1: [], -1: []}
    for k, piece in enumerate(spine):
        if placed >= full:
            break
        side = 1 if k % 2 == 0 else -1
        for side in (side, -side):
            if id(piece) in world.gone:
                break
            if any(math.hypot(piece.x - x, piece.z - z) < 60.0 for x, z in taken_at[side]):
                continue
            conn = roads._world_conns(piece, world.cls.base(piece.name))
            dx, dz = conn[1][0] - conn[0][0], conn[1][1] - conn[0][1]
            dd = math.hypot(dx, dz) or 1.0
            mark = len(world.journal)
            arm2 = _tee(world, piece, (side * dz / dd, -side * dx / dd), "asfaltka")
            path = _street(world, arm2, rng.uniform(150.0, 260.0), "asfaltka", wiggle=4.0) if arm2 else None
            if path is None:
                world.undo(mark)
                continue
            before = placed
            # two streets a little way out are the blocks of flats' own neighbourhood
            out = math.hypot(piece.x - cx, piece.z - cz)
            mode = "flats" if flat_streets < 2 and 250.0 < out < 500.0 else ""
            houses_along(path, mode)
            if placed == before:
                world.undo(mark)  # nobody would live on it
                continue
            flat_streets += mode == "flats"
            street_trees(world, path)
            poles(world, path)
            rep.city_streets += 1
            rep.junctions += 1
            taken_at[side].append((piece.x, piece.z))
            break
    houses_along(main)
    street_trees(world, main, offset=10.0)
    poles(world, main, offset=11.0)
    del limit
    placed += _fuel_station(world, main, cx, cz)
    if placed < 20:
        return
    name = next((n for n in CITY_NAMES if n.lower() not in taken), "City")
    kind = "NameCity" if world.opt.keep_capital else ""
    rep.city = Hamlet(name, cx, cz, placed, kind)


SQUARE = 45.0  # half the size of the city's main square, metres
FARMHOUSES = ("domek_zluty", "zluty_statek_in", "stodola2", "domek_sedy", "chata6")
FOUNTAIN = r"data3d\kasna.p3d"
# round the square, in this order: town hall, church, pub, fire station
SQUARE_BUILDINGS = ("domek_radnice", "kostelin", "hospoda_mesto", "hasic_zbroj")


def _last_house(world: World, b) -> tuple:
    o = world.new[-1]
    for k in range(len(world.new) - 1, -1, -1):  # the house, not the bushes after it
        if world.new[k].name.lower() == b.model:
            o = world.new[k]
            break
    return o.x, o.z, b.width / 2 + 6.0, b.depth / 2 + 6.0, o.matrix[0], -o.matrix[2]


def _square(world: World, main, cx: float, cz: float) -> tuple[float, float]:
    """The main square beside the main road nearest the middle: paved, a fountain in the
    middle, the town hall, church, pub and fire station round it facing in."""
    centre = min(range(len(main.ang)), key=lambda k: math.hypot(main.x[k] - cx, main.z[k] - cz))
    square = None
    # beside the main road, as near the middle as the ground allows
    for i in sorted(range(len(main.ang)), key=lambda k: abs(k - centre))[:60]:
        ux, uz = math.sin(main.ang[i]), math.cos(main.ang[i])
        for side in (1, -1):
            px, pz = main.x[i] + side * uz * (SQUARE + 12.0), main.z[i] - side * ux * (SQUARE + 12.0)
            r = Rect(px, pz, SQUARE, SQUARE, math.cos(main.ang[i]), math.sin(main.ang[i]))
            if world.ground_ok(r, spread=6.0) and not world.hits(r):
                square = (px, pz, main.ang[i])
                break
        if square:
            break
    if square is None:
        return cx, cz
    px, pz, angle = square
    world.clear_plants(Rect(px, pz, SQUARE, SQUARE, math.cos(angle), math.sin(angle)), 0.0)
    pave(world, px, pz, SQUARE + 8.0, SQUARE + 8.0, math.cos(angle), math.sin(angle))
    world.add(FOUNTAIN, px, pz, angle, 10.0, Rect(px, pz, 3.0, 3.0, 1.0, 0.0))
    world._add_solid(Rect(px, pz, SQUARE - 14.0, SQUARE - 14.0, math.cos(angle), math.sin(angle)))  # keep the square open
    for k, base in enumerate(SQUARE_BUILDINGS):
        b = next((v for v in world.catalogue.values() if v.base == base and v.enterable), None)
        if b is None:
            continue
        for step in range(16):
            a = angle + math.pi / 2 * k + step * math.pi / 8
            r = SQUARE - 2.0 + max(b.width, b.depth) / 2
            bx, bz = px + r * math.sin(a), pz + r * math.cos(a)
            facing, _, _ = _facing(b, px - bx, pz - bz)
            if world.building(b, bx, bz, facing, margin=3.0):
                world.report.square.append(b.base)
                break
    return px, pz


def _fuel_station(world: World, main, cx: float, cz: float) -> int:
    """A fuel station on the main road on the way into town."""
    b = next((v for v in world.catalogue.values() if v.base == "fuelstation_new"), None)
    if b is None:
        return 0
    for i in range(0, len(main.ang), 2):
        d = math.hypot(main.x[i] - cx, main.z[i] - cz)
        if not 450.0 < d < 750.0:
            continue
        ux, uz = math.sin(main.ang[i]), math.cos(main.ang[i])
        for side in (1, -1):
            if _lot(world, b, main.x[i], main.z[i], side * uz, -side * ux, None):
                world.report.square.append("fuelstation_new")
                return 1
    return 0


def place_farms(world: World, blocks) -> None:
    """Farmsteads with fields on flat empty land, each on a dirt lane from a road."""
    isl = world.island
    n = isl.grid
    g = world.g
    rng = world.rng
    d = empty_distance(world)
    field = next((i for i, t in enumerate(isl.textures) if t and ground.stem(t) == "pol"), None)
    candidates = []
    for z in range(2, n - 2, 6):
        for x in range(2, n - 2, 6):
            if d[z * n + x] * g < 450.0 or isl.h(x, z) < 4:
                continue
            slope = max(_slope(world, x + i, z + j) for i in (-1, 0, 1) for j in (-1, 0, 1))
            if slope < 0.06:
                candidates.append((slope + rng.uniform(0, 0.01), (x + 0.5) * g, (z + 0.5) * g))
    candidates.sort()
    sites: list[tuple[float, float]] = []
    for _, hx, hz in candidates:
        if len(sites) >= world.opt.farms:
            break
        if any(math.hypot(hx - x, hz - z) < 900.0 for x, z in sites):
            continue
        if any(math.hypot(hx - b.new_x, hz - b.new_z) < b.radius + 400.0 for b in blocks):
            continue
        if not world.ground_ok(Rect(hx, hz, 42, 42, 1.0, 0.0), spread=4.0, sea=4.0) or world.hits(Rect(hx, hz, 42, 42, 1.0, 0.0)):
            continue
        for piece in _through_pieces(world, hx, hz, 1600.0)[:6]:
            ux, uz = hx - piece.x, hz - piece.z
            length = math.hypot(ux, uz)
            ux, uz = ux / length, uz / length
            mark = len(world.journal)
            arm = _tee(world, piece, (ux, uz), "cesta")
            lane = _street(world, arm, length - 45.0, "cesta", wiggle=10.0) if arm else None
            if lane is None:
                world.undo(mark)
                continue
            end_x, end_z = lane.x[-1], lane.z[-1]
            count = farmstead(world, end_x + ux * 45.0, end_z + uz * 45.0, ux, uz)
            if count < 3:
                world.undo(mark)
                continue
            poles(world, lane)
            sites.append((hx, hz))
            world.report.junctions += 1
            world.report.farms.append(Hamlet("farm", end_x + ux * 45.0, end_z + uz * 45.0, count))
            if field is not None:
                _fields(world, end_x + ux * 45.0, end_z + uz * 45.0, field)
            break


def _fields(world: World, x: float, z: float, texture: int) -> None:
    """A few blocks of field cells round a farm, on open flat ground."""
    isl = world.island
    n = isl.grid
    g = world.g
    rng = world.rng
    cx, cz = int(x // g), int(z // g)
    for _ in range(rng.randint(2, 4)):
        w, h = rng.randint(2, 4), rng.randint(2, 3)
        ox, oz = cx + rng.randint(-6, 4), cz + rng.randint(-6, 4)
        cells = [(ox + i, oz + j) for i in range(w) for j in range(h)]
        if any(not (0 <= i < n and 0 <= j < n) for i, j in cells):
            continue
        rect = Rect((ox + w / 2) * g, (oz + h / 2) * g, w * g / 2 - 1, h * g / 2 - 1, 1.0, 0.0)
        if world.hits(rect) or not world.ground_ok(rect, spread=6.0, sea=4.0):
            continue
        for i, j in cells:
            if ground.corners_of(isl.textures[isl.tex[j * n + i]]) is None:
                continue
            isl.tex[j * n + i] = texture
            world.report.fields += 1
        world._add_solid(rect)

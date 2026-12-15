"""Check (and fix) how forest blocks and trees sit on the ground.

The game puts every forest block's origin on the ground as it draws it (two flat
triangles per cell, Landscape::ObjectCreate) and leaves the rest of the block's matrix
alone: the block's trees stand on the plane its matrix shears it to. Where that plane
and the ground part, trees float (plane above) or sink (plane below). Trees and bushes
keep the "up" their matrix gives them, so a tilted one leans.

`check` measures both on an island; `refit_forests` gives every block the slope that
fits the ground under it best, with the origin where the game puts it.
"""

from __future__ import annotations

import math
from dataclasses import dataclass, field

from .classify import Classifier
from .wrp import Island, WorldObject

HALF = 25.0  # a forest block is one 50 m cell, its origin in the middle
TRIANGLE = "trojuhelnik"
SAMPLES = 9  # per side of a block


def grid_ref(x: float, z: float) -> str:
    return f"{int(x // 100):03d}{int(z // 100):03d}"


def _samples(o: WorldObject):
    """Model-space points (px, pz) over a block, and where they land on the map."""
    m = o.matrix
    for i in range(SAMPLES):
        for j in range(SAMPLES):
            px = -HALF + 2 * HALF * i / (SAMPLES - 1)
            pz = -HALF + 2 * HALF * j / (SAMPLES - 1)
            yield px, pz, m[0] * px + m[6] * pz + m[9], m[2] * px + m[8] * pz + m[11]


def block_gap(o: WorldObject, isl: Island, g: float, slopes: tuple[float, float] | None = None):
    """(most float, most sink) in metres of a block's plane against the ground, with its
    origin on the ground as the game puts it. `slopes` = (m1, m7) to try other ones."""
    m = o.matrix
    s1, s7 = slopes if slopes else (m[1], m[7])
    y0 = isl.surface_y(m[9], m[11], g)
    hi = lo = 0.0
    for px, pz, wx, wz in _samples(o):
        d = y0 + s1 * px + s7 * pz - isl.surface_y(wx, wz, g)
        hi, lo = max(hi, d), min(lo, d)
    return hi, -lo


def best_slopes(o: WorldObject, isl: Island, g: float) -> tuple[float, float]:
    """The (m1, m7) that fit the ground under a block best (least squares), its origin
    held on the ground."""
    m = o.matrix
    y0 = isl.surface_y(m[9], m[11], g)
    sxx = szz = sxz = bx = bz = 0.0
    for px, pz, wx, wz in _samples(o):
        r = isl.surface_y(wx, wz, g) - y0
        sxx += px * px
        szz += pz * pz
        sxz += px * pz
        bx += px * r
        bz += pz * r
    det = sxx * szz - sxz * sxz
    if abs(det) < 1e-9:
        return m[1], m[7]
    return (bx * szz - bz * sxz) / det, (bz * sxx - bx * sxz) / det


def tilt_deg(o: WorldObject) -> float:
    ux, uy, uz = o.matrix[3:6]
    n = math.sqrt(ux * ux + uy * uy + uz * uz) or 1.0
    return math.degrees(math.acos(max(-1.0, min(1.0, uy / n))))


@dataclass
class Spot:
    x: float
    z: float
    name: str
    floats: float
    sinks: float
    after_float: float = 0.0
    after_sink: float = 0.0
    tilt: float = 0.0


@dataclass
class Check:
    blocks: int = 0
    trees: int = 0
    forest: list[Spot] = field(default_factory=list)  # every block
    tilted: list[Spot] = field(default_factory=list)  # trees/bushes leaning over the limit

    def text(self, places=(), limit: float = 0.5, tilt_limit: float = 3.0, top: int = 40) -> str:
        def near(s: Spot) -> str:
            if not places:
                return ""
            n, d = min(((p[0], math.hypot(p[1] - s.x, p[2] - s.z)) for p in places), key=lambda t: t[1])
            return f", {d / 1000:.1f} km from {n}"

        out = [f"Forest blocks: {self.blocks}"]
        for label, key in (("now", lambda s: s.floats), ("after refit", lambda s: s.after_float)):
            vals = [key(s) for s in self.forest]
            out.append(f"  trees floating {label}: >{limit} m {sum(v > limit for v in vals)}, >1 m {sum(v > 1 for v in vals)}, "
                       f">2 m {sum(v > 2 for v in vals)}, most {max(vals, default=0):.1f} m")
        for label, key in (("now", lambda s: s.sinks), ("after refit", lambda s: s.after_sink)):
            vals = [key(s) for s in self.forest]
            out.append(f"  trees sunk {label}: >1 m {sum(v > 1 for v in vals)}, >2 m {sum(v > 2 for v in vals)}, "
                       f"most {max(vals, default=0):.1f} m")
        out.append(f"Trees and bushes: {self.trees}, leaning more than {tilt_limit} deg: {len(self.tilted)}")
        out.append(f"Worst floating blocks now (grid ref, model, float/sink now -> after refit):")
        for s in sorted(self.forest, key=lambda s: -s.floats)[:top]:
            out.append(f"  {grid_ref(s.x, s.z)} ({s.x:.0f}, {s.z:.0f}) {s.name}: {s.floats:.1f}/{s.sinks:.1f} m -> "
                       f"{s.after_float:.1f}/{s.after_sink:.1f} m{near(s)}")
        out.append("Most leaning trees/bushes:")
        for s in sorted(self.tilted, key=lambda s: -s.tilt)[:top]:
            out.append(f"  {grid_ref(s.x, s.z)} ({s.x:.0f}, {s.z:.0f}) {s.name}: {s.tilt:.1f} deg{near(s)}")
        # where the problems are: 1 km squares
        sq: dict[tuple[int, int], int] = {}
        for s in self.forest:
            if s.floats > limit:
                k = (int(s.x // 1000), int(s.z // 1000))
                sq[k] = sq.get(k, 0) + 1
        out.append("1 km squares with most floating blocks now (grid ref of SW corner: count):")
        out.append("  " + ", ".join(f"{k[0] * 10:03d}{k[1] * 10:03d}: {n}" for k, n in sorted(sq.items(), key=lambda t: -t[1])[:30]))
        return "\n".join(out)


def check(isl: Island, cls: Classifier, g: float, tilt_limit: float = 3.0) -> Check:
    c = Check()
    for o in isl.objects:
        kind = cls.kind(o.name)
        short = o.name.rsplit("\\", 1)[-1]
        if kind == "forest":
            c.blocks += 1
            f, s = block_gap(o, isl, g)
            af, as_ = block_gap(o, isl, g, best_slopes(o, isl, g))
            c.forest.append(Spot(o.x, o.z, short, f, s, af, as_))
        elif kind in ("tree", "bush"):
            c.trees += 1
            t = tilt_deg(o)
            if t > tilt_limit:
                c.tilted.append(Spot(o.x, o.z, short, 0, 0, tilt=t))
    return c


def refit_forests(isl: Island, cls: Classifier, g: float) -> int:
    """Give every forest block the slope of the ground under it as it is now (after all
    height changes) and its origin on the ground. Returns how many changed noticeably."""
    changed = 0
    for o in isl.objects:
        if cls.kind(o.name) != "forest":
            continue
        s1, s7 = best_slopes(o, isl, g)
        if abs(s1 - o.matrix[1]) > 0.005 or abs(s7 - o.matrix[7]) > 0.005:
            changed += 1
        o.matrix[1], o.matrix[7] = s1, s7
    return changed


def upright(isl: Island, cls: Classifier, limit: float = 0.5) -> int:
    """Stand trees and bushes leaning more than `limit` degrees straight up."""
    n = 0
    for o in isl.objects:
        if cls.kind(o.name) not in ("tree", "bush") or tilt_deg(o) <= limit:
            continue
        m = o.matrix
        scale = math.sqrt(m[0] ** 2 + m[1] ** 2 + m[2] ** 2) or 1.0
        ax, az = m[0], m[2]
        a = math.hypot(ax, az) or 1.0
        dx, dz = -az / a, ax / a  # dir at right angles to aside, on the ground
        m[0], m[1], m[2] = ax / a * scale, 0.0, az / a * scale
        m[3], m[4], m[5] = 0.0, scale, 0.0
        if dx * m[6] + dz * m[8] < 0:
            dx, dz = -dx, -dz
        m[6], m[7], m[8] = dx * scale, 0.0, dz * scale
        n += 1
    return n

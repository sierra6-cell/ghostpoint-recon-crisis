"""Check how forest blocks and trees sit on the ground.

How the engine draws a forest block depends on its model (ObjectClasses.cpp, ForestPlain):
a `_t1` or `_t2` block holds the trees of one of the cell's two ground triangles and
stands on the plane its matrix slants it to, its origin put on the ground. Any other
block is bent to the ground tree by tree, and a slant in its matrix comes on top of that.
Where the result and the ground part, trees float or sink. Trees and bushes keep the "up"
their matrix gives them, so a tilted one leans; stock islands tilt about a quarter of them.

It only measures: forest.py sets the blocks right.
"""

from __future__ import annotations

import math
from dataclasses import dataclass, field

from .classify import Classifier
from .forest import CENTRES
from .wrp import Island, WorldObject

HALF = 25.0  # a forest block is one 50 m cell, its origin in the middle
SAMPLES = 11  # per side of a block


def grid_ref(x: float, z: float) -> str:
    return f"{int(x // 100):03d}{int(z // 100):03d}"


def block_gap(o: WorldObject, isl: Island, g: float) -> tuple[float, float]:
    """(most float, most sink) in metres of a block's trees against the ground."""
    m = o.matrix
    model = o.name.lower()
    bx, _, bz = CENTRES.get(model, (0.0, 0.0, 0.0))
    half = 1 if "_t1" in model else -1 if "_t2" in model else 0
    # the block's origin, from its bounding centre (where the object stands)
    ox, oz = m[9] - m[0] * bx - m[6] * bz, m[11] - m[2] * bx - m[8] * bz
    y0 = isl.surface_y(ox, oz, g)
    hi = lo = 0.0
    for i in range(SAMPLES):
        for j in range(SAMPLES):
            px = -HALF + 2 * HALF * i / (SAMPLES - 1)
            pz = -HALF + 2 * HALF * j / (SAMPLES - 1)
            if half * (px + pz) < 0:
                continue  # the other triangle's trees
            if half:
                wx, wz = ox + m[0] * px + m[6] * pz, oz + m[2] * px + m[8] * pz
                d = y0 + m[1] * px + m[7] * pz - isl.surface_y(wx, wz, g)
            else:
                d = m[1] * (px - bx) + m[7] * (pz - bz)
            hi, lo = max(hi, d), min(lo, d)
    return hi, -lo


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
        for label, vals in (("floating", [s.floats for s in self.forest]), ("sunk", [s.sinks for s in self.forest])):
            out.append(f"  trees {label}: >{limit} m {sum(v > limit for v in vals)}, >1 m {sum(v > 1 for v in vals)}, "
                       f">2 m {sum(v > 2 for v in vals)}, most {max(vals, default=0):.1f} m")
        out.append(f"Trees and bushes: {self.trees}, leaning more than {tilt_limit} deg: {len(self.tilted)}")
        out.append("Worst floating blocks (grid ref, model, float/sink):")
        for s in sorted(self.forest, key=lambda s: -s.floats)[:top]:
            out.append(f"  {grid_ref(s.x, s.z)} ({s.x:.0f}, {s.z:.0f}) {s.name}: {s.floats:.1f}/{s.sinks:.1f} m{near(s)}")
        out.append("Most leaning trees/bushes:")
        for s in sorted(self.tilted, key=lambda s: -s.tilt)[:top]:
            out.append(f"  {grid_ref(s.x, s.z)} ({s.x:.0f}, {s.z:.0f}) {s.name}: {s.tilt:.1f} deg{near(s)}")
        # where the problems are: 1 km squares
        sq: dict[tuple[int, int], int] = {}
        for s in self.forest:
            if s.floats > limit:
                k = (int(s.x // 1000), int(s.z // 1000))
                sq[k] = sq.get(k, 0) + 1
        out.append("1 km squares with most floating blocks (grid ref of SW corner: count):")
        out.append("  " + ", ".join(f"{k[0] * 10:03d}{k[1] * 10:03d}: {n}" for k, n in sorted(sq.items(), key=lambda t: -t[1])[:30]))
        return "\n".join(out)


def check(isl: Island, cls: Classifier, g: float, tilt_limit: float = 3.0) -> Check:
    c = Check()
    for o in isl.objects:
        kind = cls.kind(o.name)
        short = o.name.rsplit("\\", 1)[-1]
        if kind == "forest":
            c.blocks += 1
            c.forest.append(Spot(o.x, o.z, short, *block_gap(o, isl, g)))
        elif kind in ("tree", "bush"):
            c.trees += 1
            t = tilt_deg(o)
            if t > tilt_limit:
                c.tilted.append(Spot(o.x, o.z, short, 0, 0, tilt=t))
    return c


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

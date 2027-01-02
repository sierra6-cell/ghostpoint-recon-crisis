"""Top-down picture of an island: shaded relief, sea, objects, town rings."""

from __future__ import annotations

import math

from . import png
from .classify import Classifier
from .wrp import Island

COLOURS = {
    "forest": (34, 92, 40),
    "tree": (52, 120, 50),
    "bush": (90, 140, 70),
    "road": (40, 40, 40),
    "bridge": (200, 120, 40),
    "building": (200, 40, 40),
    "fence": (120, 90, 70),
    "other": (150, 60, 160),
}


def render(island: Island, path, land_grid: float, px: int = 1024, rings=(), cls: Classifier | None = None) -> None:
    cls = cls or Classifier()
    n = island.grid
    size = n * land_grid
    pix = bytearray(px * px * 3)
    step = size / px
    for row in range(px):
        wz = size - (row + 0.5) * step  # north up
        for col in range(px):
            wx = (col + 0.5) * step
            h = island.height_at(wx, wz, land_grid)
            if h <= 0:
                d = min(-h / 60.0, 1.0)
                c = (int(90 - 60 * d), int(150 - 80 * d), int(200 - 60 * d))
            else:
                dzx = island.height_at(wx + land_grid, wz, land_grid) - h
                dzz = island.height_at(wx, wz + land_grid, land_grid) - h
                shade = max(0.45, min(1.25, 1.0 - (dzx - dzz) / land_grid * 1.5))
                t = min(h / 300.0, 1.0)
                base = (int(150 + 80 * t), int(170 + 40 * t), int(110 + 90 * t))
                c = tuple(min(255, int(v * shade)) for v in base)
            o = (row * px + col) * 3
            pix[o : o + 3] = bytes(c)

    def dot(wx, wz, colour, r=0):
        col = int(wx / step)
        row = int((size - wz) / step)
        for dy in range(-r, r + 1):
            for dx in range(-r, r + 1):
                x, y = col + dx, row + dy
                if 0 <= x < px and 0 <= y < px:
                    o = (y * px + x) * 3
                    pix[o : o + 3] = bytes(colour)

    order = ("forest", "tree", "bush", "fence", "other", "road", "bridge", "building")
    by_kind: dict[str, list] = {k: [] for k in order}
    for ob in island.objects:
        by_kind[cls.kind(ob.name)].append(ob)
    for k in order:
        for ob in by_kind[k]:
            dot(ob.x, ob.z, COLOURS[k], 1 if k == "building" else 0)
    for wx, wz, r in rings:
        steps = max(64, int(2 * math.pi * r / step))
        for i in range(steps):
            a = 2 * math.pi * i / steps
            dot(wx + r * math.cos(a), wz + r * math.sin(a), (250, 210, 40))
    png.write_rgb8(path, px, px, pix)

"""Heightmap round trip through a 16-bit grayscale PNG (Blender, GIMP, Krita...).

The PNG has one pixel per grid vertex, north at the top. Its tEXt chunks record the
height range (gpisland.min / gpisland.max, metres); the import reads them back, or
takes --min/--max if an editor dropped them. After import, every object keeps its
height above the ground it stands on.
"""

from __future__ import annotations

from array import array

from . import png
from .wrp import Island


def export_png(island: Island, path, lo: float | None = None, hi: float | None = None) -> tuple[float, float]:
    lo = min(island.heights) if lo is None else lo
    hi = max(island.heights) if hi is None else hi
    span = (hi - lo) or 1.0
    n = island.grid

    def values():
        for row in range(n):
            z = n - 1 - row
            for x in range(n):
                v = (island.heights[z * n + x] - lo) / span
                yield min(max(int(round(v * 65535)), 0), 65535)

    png.write_gray16(path, n, n, values(), {"gpisland.min": f"{lo:.4f}", "gpisland.max": f"{hi:.4f}"})
    return lo, hi


def import_png(island: Island, path, land_grid: float, lo: float | None = None, hi: float | None = None) -> None:
    w, h, top, values, text = png.read_gray(path)
    n = island.grid
    if (w, h) != (n, n):
        raise ValueError(f"heightmap is {w}x{h}, the island needs {n}x{n}")
    if lo is None:
        lo = float(text.get("gpisland.min", "nan"))
    if hi is None:
        hi = float(text.get("gpisland.max", "nan"))
    if lo != lo or hi != hi:  # NaN: the editor dropped the range
        raise ValueError("the PNG has no height range; pass --min and --max (metres)")
    old = Island(n, array("f", island.heights), island.tex, island.textures)
    for row in range(n):
        z = n - 1 - row
        for x in range(n):
            island.heights[z * n + x] = lo + (hi - lo) * values[row * n + x] / top
    island.objects = [
        o.moved(o.x, o.y - old.height_at(o.x, o.z, land_grid) + island.height_at(o.x, o.z, land_grid), o.z)
        for o in island.objects
    ]

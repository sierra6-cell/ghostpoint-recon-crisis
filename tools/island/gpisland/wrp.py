"""Read and write the engine's island files (.wrp).

Reads every format the engine reads (engine/Poseidon/World/Terrain/WrpReader.cpp):
RVW v2/v3/v4 and the serialized OPRW v2/v3. Writes RVW4, the format the engine's own
Landscape::SaveData writes and LoadData reads back (LandSave.cpp). The engine rebuilds
the derived maps (geography, sound map, clutter seeds) from the heights and objects
when it loads an RVW file, so nothing is lost by dropping them.

Heights sit on grid vertices: height (x, z) is at world (x * grid, z * grid) metres.
Texture (x, z) covers the cell from that vertex to the next one.
"""

from __future__ import annotations

import math
import struct
from array import array
from dataclasses import dataclass, field
from pathlib import Path

from . import lzss

LANDDATA_SCALE = 0.03 * 1.5  # Landscape.hpp: heights are shorts in 4.5 cm steps
LAND_TEXTURES_MAX = 512  # LandSave.cpp
NAME_LEN_V2 = 64 - 16
NAME_LEN_V3 = 96 - 16
NAME_LEN_V4 = 96 - 20
MAX_GRID = 2048  # WrpReader's sanity cap

MAGIC_V2 = b"2WVR"
MAGIC_V3 = b"3WVR"
MAGIC_V4 = b"4WVR"
MAGIC_OPRW = b"OPRW"


class WrpError(ValueError):
    pass


@dataclass
class WorldObject:
    """One placed object. `matrix` is the engine's Matrix4P as stored on disk:
    aside (3), up (3), dir (3), position (3). Position Y is absolute (metres above
    sea level), as Landscape::SaveData writes it."""

    id: int
    name: str
    matrix: list[float]

    @property
    def x(self) -> float:
        return self.matrix[9]

    @property
    def y(self) -> float:
        return self.matrix[10]

    @property
    def z(self) -> float:
        return self.matrix[11]

    def moved(self, x: float, y: float, z: float, new_id: int | None = None) -> "WorldObject":
        m = list(self.matrix)
        m[9], m[10], m[11] = x, y, z
        return WorldObject(self.id if new_id is None else new_id, self.name, m)

    def renamed(self, name: str) -> "WorldObject":
        return WorldObject(self.id, name, list(self.matrix))

    def rotated_y(self, angle: float) -> "WorldObject":
        """Turn the object about the vertical axis by `angle` radians."""
        c, s = math.cos(angle), math.sin(angle)
        m = list(self.matrix)
        for base in (0, 3, 6):  # aside, up, dir vectors: rotate their x/z parts
            vx, vz = m[base], m[base + 2]
            m[base] = c * vx + s * vz
            m[base + 2] = -s * vx + c * vz
        return WorldObject(self.id, self.name, m)

    @property
    def heading_dir(self) -> tuple[float, float]:
        """The model's forward (dir) axis on the ground plane, normalised."""
        dx, dz = self.matrix[6], self.matrix[8]
        n = math.hypot(dx, dz) or 1.0
        return dx / n, dz / n


@dataclass
class Island:
    grid: int  # cells per side (power of two)
    heights: array  # float, grid*grid, row z then x
    tex: array  # int, grid*grid
    textures: list[str]  # texture table, index -> name ("" for unused)
    objects: list[WorldObject] = field(default_factory=list)
    source_format: str = "new"

    @staticmethod
    def flat(grid: int, height: float = 0.0) -> "Island":
        n = grid * grid
        return Island(grid, array("f", [height]) * n, array("h", [0]) * n, [r"landtext\mo.pac"])

    def h(self, x: int, z: int) -> float:
        g = self.grid
        x = min(max(x, 0), g - 1)
        z = min(max(z, 0), g - 1)
        return self.heights[z * g + x]

    def t(self, x: int, z: int) -> int:
        g = self.grid
        x = min(max(x, 0), g - 1)
        z = min(max(z, 0), g - 1)
        return self.tex[z * g + x]

    def height_at(self, wx: float, wz: float, land_grid: float) -> float:
        """Ground height at a world point (bilinear over the vertex grid)."""
        fx, fz = wx / land_grid, wz / land_grid
        x0, z0 = math.floor(fx), math.floor(fz)
        tx, tz = fx - x0, fz - z0
        a = self.h(x0, z0) * (1 - tx) + self.h(x0 + 1, z0) * tx
        b = self.h(x0, z0 + 1) * (1 - tx) + self.h(x0 + 1, z0 + 1) * tx
        return a * (1 - tz) + b * tz

    def surface_y(self, wx: float, wz: float, land_grid: float) -> float:
        """Ground height as the game draws it: each cell is two flat triangles split
        from its (x+1, z) corner to its (x, z+1) corner (Landscape::SurfaceY)."""
        fx, fz = wx / land_grid, wz / land_grid
        x0, z0 = math.floor(fx), math.floor(fz)
        tx, tz = fx - x0, fz - z0
        y00, y01 = self.h(x0, z0), self.h(x0 + 1, z0)
        y10, y11 = self.h(x0, z0 + 1), self.h(x0 + 1, z0 + 1)
        if tx <= 1 - tz:
            return y00 + (y10 - y00) * tz + (y01 - y00) * tx
        return y10 + (y01 - y11) - (y10 - y11) * tx - (y01 - y11) * tz

    def max_object_id(self) -> int:
        return max((o.id for o in self.objects), default=-1)

    def unique_ids(self) -> int:
        """Give every object an id of its own. Stock Everon has some 2,270 ids used twice
        (the game reports "Duplicite object id" and only one of each pair can be looked up
        by id). The first object with an id keeps it, the others get new ones in file
        order, so the result is the same on every build. Returns how many were changed."""
        seen: set[int] = set()
        next_id = self.max_object_id() + 1
        changed = 0
        for o in self.objects:
            if o.id in seen:
                o.id = next_id
                next_id += 1
                changed += 1
            seen.add(o.id)
        return changed


# ---------------------------------------------------------------- reading


def _cstr(raw: bytes) -> str:
    return raw.split(b"\0", 1)[0].decode("latin-1")


def _check_grid(gx: int, gz: int) -> None:
    if gx <= 0 or gz <= 0 or gx > MAX_GRID or gz > MAX_GRID:
        raise WrpError(f"bad grid dimensions {gx}x{gz}")
    if gx != gz:
        raise WrpError(f"island must be square, got {gx}x{gz}")
    if gx & (gx - 1):
        raise WrpError(f"grid {gx} is not a power of two")


def read(path: str | Path, land_grid: float = 50.0) -> Island:
    return parse(Path(path).read_bytes(), land_grid)


def parse(data: bytes, land_grid: float = 50.0) -> Island:
    magic = data[:4]
    if magic in (MAGIC_V2, MAGIC_V3, MAGIC_V4):
        return _parse_rvw(data, int(magic[:1]), land_grid)
    if magic == MAGIC_OPRW:
        return _parse_oprw(data)
    raise WrpError(f"unknown island format {magic!r}")


def _parse_rvw(data: bytes, version: int, land_grid: float) -> Island:
    gx, gz = struct.unpack_from("<ii", data, 4)
    _check_grid(gx, gz)
    n = gx * gz
    pos = 12
    raw_h = array("h")
    raw_h.frombytes(data[pos : pos + 2 * n])
    pos += 2 * n
    tex = array("h")
    tex.frombytes(data[pos : pos + 2 * n])
    pos += 2 * n
    if len(raw_h) != n or len(tex) != n:
        raise WrpError("file ends inside the height or texture grid")
    heights = array("f", (v * LANDDATA_SCALE for v in raw_h))
    textures = []
    for _ in range(LAND_TEXTURES_MAX):
        textures.append(_cstr(data[pos : pos + 32]))
        pos += 32
    while textures and not textures[-1]:
        textures.pop()
    island = Island(gx, heights, tex, textures, source_format=f"RVW v{version}")

    if version == 2:
        size = 16 + NAME_LEN_V2
        next_id = 0
        while pos + size <= len(data):
            x, y, z, heading = struct.unpack_from("<4f", data, pos)
            name = _cstr(data[pos + 16 : pos + size])
            pos += size
            if not name:
                break
            wx, wz = x * land_grid, z * land_grid
            wy = island.height_at(wx, wz, land_grid) + y
            # v2 stores a heading; the engine builds the matrix from it (radians assumed)
            c, s = math.cos(heading), math.sin(heading)
            m = [c, 0, -s, 0, 1, 0, s, 0, c, wx, wy, wz]
            island.objects.append(WorldObject(next_id, name, m))
            next_id += 1
    elif version == 3:
        size = 48 + NAME_LEN_V3
        next_id = 0
        while pos + size <= len(data):
            m = list(struct.unpack_from("<12f", data, pos))
            name = _cstr(data[pos + 48 : pos + size])
            pos += size
            if not name:
                break
            island.objects.append(WorldObject(next_id, name, m))
            next_id += 1
    else:
        size = 48 + 4 + NAME_LEN_V4
        while pos + size <= len(data):
            m = list(struct.unpack_from("<12f", data, pos))
            (oid,) = struct.unpack_from("<i", data, pos + 48)
            name = _cstr(data[pos + 52 : pos + size])
            pos += size
            if not name:
                break
            island.objects.append(WorldObject(oid, name, m))
    return island


def _read_cstring(data: bytes, pos: int) -> tuple[str, int]:
    end = data.index(b"\0", pos)
    return data[pos:end].decode("latin-1"), end + 1


def _parse_oprw(data: bytes) -> Island:
    (version,) = struct.unpack_from("<i", data, 4)
    pos = 8
    if version not in (2, 3):
        raise WrpError(f"unsupported OPRW version {version}")
    if version >= 3:
        lx, lz, rx, rz = struct.unpack_from("<4i", data, pos)
        pos += 16
        _check_grid(lx, lz)
        if (rx, rz) != (lx, lz):
            # Landscape::Dim asserts the terrain grid equals the land grid
            raise WrpError(f"terrain grid {rx}x{rz} differs from land grid {lx}x{lz}")
    else:
        lx = lz = 256
    n = lx * lz
    _, pos = lzss.load_block(data, pos, n * 4)  # geography (rebuilt by the engine)
    _, pos = lzss.load_block(data, pos, n)  # sound map (rebuilt)
    (mountains,) = struct.unpack_from("<i", data, pos)
    pos += 4 + 12 * mountains
    raw_tex, pos = lzss.load_block(data, pos, n * 2)
    _, pos = lzss.load_block(data, pos, n * 4)  # clutter random seeds
    raw_h, pos = lzss.load_block(data, pos, n * 4)
    tex = array("h")
    tex.frombytes(raw_tex)
    heights = array("f")
    heights.frombytes(raw_h)
    (count,) = struct.unpack_from("<i", data, pos)
    pos += 4
    textures = []
    for _ in range(count):
        name, pos = _read_cstring(data, pos)
        pos += 1  # enableUV bool
        textures.append(name)
    (name_count,) = struct.unpack_from("<i", data, pos)
    pos += 4
    names = []
    for _ in range(name_count):
        name, pos = _read_cstring(data, pos)
        names.append(name)
    island = Island(lx, heights, tex, textures, source_format=f"OPRW v{version}")
    while pos + 4 <= len(data):
        (oid,) = struct.unpack_from("<i", data, pos)
        pos += 4
        if oid < 0:
            break
        (idx,) = struct.unpack_from("<i", data, pos)
        m = list(struct.unpack_from("<12f", data, pos + 4))
        pos += 4 + 48
        name = names[idx] if 0 <= idx < len(names) else ""
        if name:
            island.objects.append(WorldObject(oid, name, m))
    return island


# ---------------------------------------------------------------- writing


def _fixed(name: str, size: int) -> bytes:
    raw = name.encode("latin-1")
    if len(raw) >= size:
        raise WrpError(f"name {name!r} is longer than {size - 1} characters")
    return raw + bytes(size - len(raw))


def serialize(island: Island) -> bytes:
    """RVW4, laid out as Landscape::SaveData writes it. Heights are rounded to the
    nearest 4.5 cm step (the engine floors, which can lose a step on a re-save)."""
    _check_grid(island.grid, island.grid)
    n = island.grid * island.grid
    if len(island.heights) != n or len(island.tex) != n:
        raise WrpError("height/texture grid does not match the island size")
    if len(island.textures) > LAND_TEXTURES_MAX:
        raise WrpError(f"{len(island.textures)} textures; the engine reads at most {LAND_TEXTURES_MAX}")
    out = bytearray(MAGIC_V4)
    out += struct.pack("<ii", island.grid, island.grid)
    lo, hi = -32768, 32767
    raw_h = array("h", (min(max(round(h / LANDDATA_SCALE), lo), hi) for h in island.heights))
    out += raw_h.tobytes()
    for t in island.tex:
        if t < 0 or t > LAND_TEXTURES_MAX:
            raise WrpError(f"texture index {t} out of range")
    out += array("h", island.tex).tobytes()
    for i in range(LAND_TEXTURES_MAX):
        name = island.textures[i] if i < len(island.textures) else ""
        if i == 0 and not name:
            name = r"LandText\mo.pac"
        out += _fixed(name, 32)
    for o in island.objects:
        out += struct.pack("<12f", *o.matrix)
        out += struct.pack("<i", o.id)
        out += _fixed(o.name, NAME_LEN_V4)
    out += bytes(48 + 4 + NAME_LEN_V4)  # terminator: empty name
    return bytes(out)


def write(island: Island, path: str | Path) -> None:
    Path(path).write_bytes(serialize(island))

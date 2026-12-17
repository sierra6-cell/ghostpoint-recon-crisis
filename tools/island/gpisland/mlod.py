"""Write MLOD (SP3X) model files, as the engine's MLODWriter does
(engine/Poseidon/Asset/Formats/P3D/MLODWriter.cpp)."""

from __future__ import annotations

import struct
from dataclasses import dataclass, field

LOD_GEOMETRY = 1e13
LOD_ROADWAY = 3e15
LOD_VIEW_GEOMETRY = 6e15
LOD_FIRE_GEOMETRY = 7e15


@dataclass
class Lod:
    resolution: float
    points: list[tuple[float, float, float]] = field(default_factory=list)
    normals: list[tuple[float, float, float]] = field(default_factory=list)
    # (texture, [(point, normal, u, v), ...]) with 3 or 4 vertices
    faces: list[tuple[str, list[tuple[int, int, float, float]]]] = field(default_factory=list)
    selections: dict[str, tuple[set[int], set[int]]] = field(default_factory=dict)  # name -> (points, faces)
    properties: list[tuple[str, str]] = field(default_factory=list)
    mass: list[float] = field(default_factory=list)


def _fixed(text: str, size: int) -> bytes:
    raw = text.encode("latin-1")
    if len(raw) >= size:
        raise ValueError(f"name too long for {size}-byte field: {text}")
    return raw + b"\0" * (size - len(raw))


def _tag(name: str, size: int) -> bytes:
    return _fixed(name, 64) + struct.pack("<i", size)


def _lod(lod: Lod) -> bytes:
    normals = lod.normals or [(0.0, 1.0, 0.0)]
    n_points, n_faces = len(lod.points), len(lod.faces)
    out = [b"SP3X", struct.pack("<6i", 28, 0x100, n_points, len(normals), n_faces, 0)]
    for x, y, z in lod.points:
        out.append(struct.pack("<3fi", x, y, z, 0))
    for x, y, z in normals:
        out.append(struct.pack("<3f", x, y, z))
    for texture, verts in lod.faces:
        if not 3 <= len(verts) <= 4:
            raise ValueError("faces need 3 or 4 vertices")
        out.append(_fixed(texture, 32) + struct.pack("<i", len(verts)))
        for i in range(4):
            p, nrm, u, v = verts[i] if i < len(verts) else (0, 0, 0.0, 0.0)
            out.append(struct.pack("<2i2f", p, nrm, u, v))
        out.append(struct.pack("<i", 0))
    out.append(b"TAGG")
    for name, (pts, fcs) in lod.selections.items():
        out.append(_tag(name, n_points + n_faces))
        out.append(bytes(0xFF if i in pts else 0 for i in range(n_points)))  # weight 1 is stored as -1
        out.append(bytes(1 if i in fcs else 0 for i in range(n_faces)))
    for name, value in lod.properties:
        out.append(_tag("#Property#", 128) + _fixed(name, 64) + _fixed(value, 64))
    if lod.mass:
        if len(lod.mass) != n_points:
            raise ValueError("mass does not match the LOD size")
        out.append(_tag("#Mass#", n_points * 4) + struct.pack(f"<{n_points}f", *lod.mass))
    out.append(_tag("#EndOfFile#", 0))
    out.append(struct.pack("<f", lod.resolution))
    return b"".join(out)


def write(lods: list[Lod]) -> bytes:
    if not lods:
        raise ValueError("a model needs at least one LOD")
    return b"MLOD" + struct.pack("<HHI", 0x0101, 0, len(lods)) + b"".join(_lod(l) for l in lods)


# a box's six sides as corner indices (bit 0: x, bit 1: y, bit 2: z), wound so the
# engine's planes face outward (GhostReconConvert AddBox)
BOX_QUADS = ((1, 3, 2, 0), (6, 7, 5, 4), (4, 5, 1, 0), (3, 7, 6, 2), (2, 6, 4, 0), (5, 7, 3, 1))


def box(lod: Lod, lo, hi, texture: str = "", component: str | None = None, mass: float = 0.0,
        sides=BOX_QUADS, uv_scale: float = 0.0, visual: bool = False) -> None:
    """An axis-aligned box: 8 points, its quads, optionally one convex component. Visual
    faces are stored as on stock models: wound like the geometry planes, with their
    normal along the winding's cross product, which points into the box (a stock roof's
    top face has its stored normal pointing down). `visual` is kept for the callers."""
    base = len(lod.points)
    for i in range(8):
        lod.points.append((hi[0] if i & 1 else lo[0], hi[1] if i & 2 else lo[1], hi[2] if i & 4 else lo[2]))
    if mass:
        lod.mass += [mass / 8] * 8
    first_face = len(lod.faces)
    for q in sides:
        pts = [lod.points[base + c] for c in q]
        nrm = _normal(pts)
        lod.normals.append(nrm)
        ni = len(lod.normals) - 1
        verts = []
        for c, p in zip(q, pts):
            u, v = _uv(p, nrm, uv_scale) if uv_scale else (0.0, 0.0)
            verts.append((base + c, ni, u, v))
        lod.faces.append((texture, verts))
    if component:
        pts, fcs = lod.selections.setdefault(component, (set(), set()))
        pts.update(range(base, base + 8))
        fcs.update(range(first_face, len(lod.faces)))


def _normal(pts) -> tuple[float, float, float]:
    (ax, ay, az), (bx, by, bz), (cx, cy, cz) = pts[:3]
    ux, uy, uz = bx - ax, by - ay, bz - az
    vx, vy, vz = cx - ax, cy - ay, cz - az
    nx, ny, nz = uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx
    length = (nx * nx + ny * ny + nz * nz) ** 0.5 or 1.0
    return (nx / length, ny / length, nz / length)


def _uv(p, n, scale: float) -> tuple[float, float]:
    x, y, z = p
    if abs(n[1]) > 0.5:
        return x / scale, z / scale
    if abs(n[0]) > 0.5:
        return z / scale, -y / scale
    return x / scale, -y / scale

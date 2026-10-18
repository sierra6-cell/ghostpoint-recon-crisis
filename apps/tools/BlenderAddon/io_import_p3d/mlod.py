"""Writes editable MLOD P3D models (one SP3X block per LOD), and reads back
the one thing PoseidonFormats' C API leaves out of them: point masses.

Byte for byte the layout of engine/Poseidon/Asset/Formats/P3D/MLODWriter.cpp,
which the game loads directly (LODShape::Load) and `PoseidonTools model convert`
turns into ODOL. No Blender imports here, so it can be tested on its own.
"""

import struct
from dataclasses import dataclass, field

# Special LOD resolutions (Graphics/Rendering/Draw/SpecLods.hpp).
LOD_VIEW_GUNNER = 1000.0
LOD_VIEW_PILOT = 1100.0
LOD_VIEW_CARGO = 1200.0
LOD_GEOMETRY = 1e13
LOD_MEMORY = 1e15
LOD_LAND_CONTACT = 2e15
LOD_ROADWAY = 3e15
LOD_PATHS = 4e15
LOD_HIT_POINTS = 5e15
LOD_VIEW_GEOMETRY = 6e15
LOD_FIRE_GEOMETRY = 7e15

TEXTURE_FIELD = 32  # 31 characters + terminator
NAME_FIELD = 64


@dataclass
class FaceVertex:
    point: int
    normal: int = 0
    u: float = 0.0
    v: float = 0.0


@dataclass
class Face:
    vertices: list  # 3 or 4 FaceVertex
    texture: str = ""
    flags: int = 0


@dataclass
class Selection:
    name: str
    point_weights: list  # per point, 0 = not selected, (0, 1]
    faces: list  # per face, bool


@dataclass
class Lod:
    resolution: float = 1.0
    points: list = field(default_factory=list)  # (x, y, z, flags)
    normals: list = field(default_factory=list)  # (x, y, z)
    faces: list = field(default_factory=list)
    selections: list = field(default_factory=list)
    properties: list = field(default_factory=list)  # (name, value)
    mass: list = field(default_factory=list)  # per point, geometry LOD only


def encode_selection_weight(weight):
    """Selection byte for a weight in (0, 1]: the engine reads weight = (-byte) / 255."""
    value = max(1, round(min(max(weight, 0.0), 1.0) * 255))
    return (-value) & 0xFF


def _fixed(text, size):
    data = text.encode("ascii")
    if len(data) >= size:
        raise ValueError(f"name too long for {size}-byte field: {text}")
    return data + b"\0" * (size - len(data))


def _tag(name, size):
    return _fixed(name, NAME_FIELD) + struct.pack("<i", size)


def _write_lod(out, lod):
    n_points = len(lod.points)
    n_faces = len(lod.faces)
    normals = lod.normals or [(0.0, 1.0, 0.0)]
    n_normals = len(normals)

    out += b"SP3X" + struct.pack("<6i", 28, 0x100, n_points, n_normals, n_faces, 0)
    for x, y, z, flags in lod.points:
        out += struct.pack("<3fi", x, y, z, flags)
    for n in normals:
        out += struct.pack("<3f", *n)
    for face in lod.faces:
        if not 3 <= len(face.vertices) <= 4:
            raise ValueError("faces need 3 or 4 vertices")
        out += _fixed(face.texture, TEXTURE_FIELD)
        out += struct.pack("<i", len(face.vertices))
        for i in range(4):
            if i < len(face.vertices):
                fv = face.vertices[i]
                if not (0 <= fv.point < n_points and 0 <= fv.normal < n_normals):
                    raise ValueError("face vertex index out of range")
                out += struct.pack("<2i2f", fv.point, fv.normal, fv.u, fv.v)
            else:
                out += struct.pack("<2i2f", 0, 0, 0.0, 0.0)
        out += struct.pack("<i", face.flags)

    out += b"TAGG"
    for sel in lod.selections:
        if len(sel.point_weights) != n_points or len(sel.faces) != n_faces:
            raise ValueError(f"selection '{sel.name}' does not match the LOD size")
        out += _tag(sel.name, n_points + n_faces)
        out += bytes(encode_selection_weight(w) if w > 0 else 0 for w in sel.point_weights)
        out += bytes(1 if f else 0 for f in sel.faces)
    for name, value in lod.properties:
        out += _tag("#Property#", 128)
        out += _fixed(name, NAME_FIELD) + _fixed(value, NAME_FIELD)
    if lod.mass:
        if len(lod.mass) != n_points:
            raise ValueError("mass does not match the LOD size")
        out += _tag("#Mass#", n_points * 4)
        out += struct.pack(f"<{n_points}f", *lod.mass)
    out += _tag("#EndOfFile#", 0)
    out += struct.pack("<f", lod.resolution)


def write_mlod(lods):
    """Serialise the LODs; raises ValueError on invalid input."""
    if not lods:
        raise ValueError("a model needs at least one LOD")
    out = bytearray(b"MLOD")
    out += struct.pack("<HHI", 0x0101, 0, len(lods))
    for lod in lods:
        _write_lod(out, lod)
    return bytes(out)


def read_lod_masses(data):
    """Total #Mass# of each LOD of an MLOD file (0 where a LOD has none); [] if not MLOD."""
    if data[:4] != b"MLOD":
        return []
    masses = []
    offset = 12
    for _ in range(struct.unpack_from("<I", data, 8)[0]):
        head, n_points, n_normals, n_faces = struct.unpack_from("<i4xiii", data, offset + 4)
        offset += head + n_points * 16 + n_normals * 12 + n_faces * 104 + 4  # + "TAGG"
        total = 0.0
        while True:
            name = data[offset : offset + NAME_FIELD].split(b"\0")[0]
            (size,) = struct.unpack_from("<i", data, offset + NAME_FIELD)
            offset += NAME_FIELD + 4
            if name == b"#Mass#":
                total = sum(struct.unpack_from(f"<{size // 4}f", data, offset))
            offset += size
            if name == b"#EndOfFile#":
                break
        offset += 4  # resolution
        masses.append(total)
    return masses

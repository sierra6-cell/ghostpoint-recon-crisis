"""mlod.py must write exactly what the engine's MLODWriter.cpp writes."""

import hashlib
import struct

import pytest

import mlod
from mlod import Face, FaceVertex, Lod, Selection


def _sample():
    visual = Lod(
        1.0,
        [(0, 0, 0, 0), (1, 0, 0, 0x10), (0, 1.5, 0, 0), (1, 1, 0.25, 0)],
        [(0, 0, 1), (0, 1, 0)],
        [
            Face([FaceVertex(0, 0, 0, 0), FaceVertex(1, 0, 1, 0), FaceVertex(2, 1, 0, 1)], "gr\\x.paa", 0x200000),
            Face([FaceVertex(0, 0, 0, 0), FaceVertex(1, 1, 0.5, 0.5), FaceVertex(3, 0, 1, 1), FaceVertex(2, 1, 0, 1)]),
        ],
        [Selection("pruka", [1, 0.5, 0, 0.01], [True, False])],
        [("class", "house")],
    )
    geometry = Lod(
        mlod.LOD_GEOMETRY,
        [(0, 0, 0, 0), (1, 1, 1, 0), (2, 0, 0, 0)],
        [],
        [Face([FaceVertex(0), FaceVertex(1), FaceVertex(2)])],
        mass=[1, 2, 3],
    )
    return [visual, geometry]


def test_matches_engine_writer():
    # SHA-256 of the same two LODs written by MLODWriter::WriteMlod (C++).
    data = mlod.write_mlod(_sample())
    assert len(data) == 1030
    assert hashlib.sha256(data).hexdigest() == "4449b4759c30d25f45dde19b72808737577a89d449b9267c34be20a9366abc64"


def test_selection_weights():
    assert mlod.encode_selection_weight(1.0) == 1  # fully selected
    assert mlod.encode_selection_weight(0.5) == 128
    assert mlod.encode_selection_weight(0.001) == 255  # smallest non-zero weight


def test_read_lod_masses():
    data = mlod.write_mlod(_sample())
    assert mlod.read_lod_masses(data) == [0.0, 6.0]
    assert mlod.read_lod_masses(b"ODOL" + bytes(8)) == []


def test_rejects_long_texture_names():
    lod = Lod(1.0, [(0, 0, 0, 0)] * 3, [], [Face([FaceVertex(0), FaceVertex(1), FaceVertex(2)], "x" * 32)])
    with pytest.raises(ValueError, match="too long"):
        mlod.write_mlod([lod])


def test_header():
    data = mlod.write_mlod(_sample())
    assert data[:4] == b"MLOD"
    assert struct.unpack_from("<HHI", data, 4) == (0x0101, 0, 2)
    assert data[12:16] == b"SP3X"

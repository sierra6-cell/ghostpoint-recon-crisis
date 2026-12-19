"""Minimal PNG reading/writing (stdlib only) for heightmaps and previews."""

from __future__ import annotations

import struct
import zlib
from pathlib import Path


def _chunk(kind: bytes, data: bytes) -> bytes:
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)


def write_gray16(path: str | Path, width: int, height: int, values, text: dict[str, str] | None = None) -> None:
    """`values`: row-major ints 0..65535, first row at the top of the image."""
    rows = bytearray()
    it = iter(values)
    for _ in range(height):
        rows.append(0)
        for _ in range(width):
            rows += struct.pack(">H", next(it))
    _write(path, width, height, 16, 0, bytes(rows), text)


def write_rgb8(path: str | Path, width: int, height: int, pixels: bytearray) -> None:
    """`pixels`: width*height*3 bytes, first row at the top."""
    rows = bytearray()
    stride = width * 3
    for y in range(height):
        rows.append(0)
        rows += pixels[y * stride : (y + 1) * stride]
    _write(path, width, height, 8, 2, bytes(rows), None)


def _write(path, width, height, depth, color, raw, text):
    out = bytearray(b"\x89PNG\r\n\x1a\n")
    out += _chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, depth, color, 0, 0, 0))
    for k, v in (text or {}).items():
        out += _chunk(b"tEXt", k.encode("latin-1") + b"\0" + v.encode("latin-1"))
    out += _chunk(b"IDAT", zlib.compress(raw, 6))
    out += _chunk(b"IEND", b"")
    Path(path).write_bytes(bytes(out))


def _paeth(a, b, c):
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    return b if pb <= pc else c


def read_gray(path: str | Path) -> tuple[int, int, int, list[int], dict[str, str]]:
    """Read a non-interlaced PNG as one channel (gray, or red of RGB).
    Returns (width, height, max value, row-major values, text chunks)."""
    data = Path(path).read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"{path}: not a PNG")
    pos = 8
    idat = bytearray()
    text: dict[str, str] = {}
    width = height = depth = color = 0
    while pos < len(data):
        (length,) = struct.unpack_from(">I", data, pos)
        kind = data[pos + 4 : pos + 8]
        body = data[pos + 8 : pos + 8 + length]
        pos += 12 + length
        if kind == b"IHDR":
            width, height, depth, color, _, _, interlace = struct.unpack(">IIBBBBB", body)
            if interlace:
                raise ValueError(f"{path}: interlaced PNGs are not supported; save without interlacing")
            if depth not in (8, 16) or color not in (0, 2, 4, 6):
                raise ValueError(f"{path}: use an 8- or 16-bit grayscale or RGB PNG")
        elif kind == b"IDAT":
            idat += body
        elif kind == b"tEXt":
            k, _, v = body.partition(b"\0")
            text[k.decode("latin-1")] = v.decode("latin-1")
        elif kind == b"IEND":
            break
    channels = {0: 1, 2: 3, 4: 2, 6: 4}[color]
    bpp = channels * depth // 8
    stride = width * bpp
    raw = zlib.decompress(bytes(idat))
    prev = bytearray(stride)
    values: list[int] = []
    p = 0
    for _ in range(height):
        ftype = raw[p]
        line = bytearray(raw[p + 1 : p + 1 + stride])
        p += 1 + stride
        for i in range(stride):
            a = line[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            if ftype == 1:
                line[i] = (line[i] + a) & 0xFF
            elif ftype == 2:
                line[i] = (line[i] + b) & 0xFF
            elif ftype == 3:
                line[i] = (line[i] + ((a + b) >> 1)) & 0xFF
            elif ftype == 4:
                line[i] = (line[i] + _paeth(a, b, c)) & 0xFF
        prev = line
        for x in range(width):
            o = x * bpp
            values.append((line[o] << 8 | line[o + 1]) if depth == 16 else line[o])
    return width, height, (65535 if depth == 16 else 255), values, text

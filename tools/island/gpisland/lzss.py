"""The engine's LZSS block codec (SSCompress in engine/Poseidon/IO/Streams/SsCompress.cpp).

OPRW islands store their big arrays with it. Blocks under 1024 bytes are stored raw
(SerializeBinStream::LoadCompressed). Each compressed block ends with a 32-bit sum of
the decoded bytes.
"""

from __future__ import annotations

import struct

N = 4096
F = 18
THRESHOLD = 2
MIN_COMPRESS_SIZE = 1024


class LzssError(ValueError):
    pass


def decode(data: bytes | memoryview, offset: int, size: int) -> tuple[bytes, int]:
    """Decode `size` bytes starting at data[offset]. Returns (bytes, new offset)."""
    if size <= 0:
        return b"", offset
    out = bytearray()
    text = bytearray(b" " * (N - F)) + bytearray(2 * F - 1)  # N + F - 1 bytes
    r = N - F
    flags = 0
    pos = offset
    end = len(data)
    csum = 0
    remaining = size
    while remaining > 0:
        flags >>= 1
        if (flags & 256) == 0:
            if pos >= end:
                raise LzssError("compressed block truncated")
            flags = data[pos] | 0xFF00
            pos += 1
        if flags & 1:
            if pos >= end:
                raise LzssError("compressed block truncated")
            c = data[pos]
            pos += 1
            out.append(c)
            csum += c
            remaining -= 1
            text[r] = c
            r = (r + 1) & (N - 1)
        else:
            if pos + 1 >= end:
                raise LzssError("compressed block truncated")
            i = data[pos]
            j = data[pos + 1]
            pos += 2
            i |= (j & 0xF0) << 4
            j = (j & 0x0F) + THRESHOLD
            k = r - i
            last = k + j
            while k <= last and remaining > 0:
                c = text[k & (N - 1)]
                out.append(c)
                csum += c
                remaining -= 1
                text[r] = c
                r = (r + 1) & (N - 1)
                k += 1
    if pos + 4 > end:
        raise LzssError("checksum missing")
    (stored,) = struct.unpack_from("<i", data, pos)
    pos += 4
    if (csum & 0xFFFFFFFF) != (stored & 0xFFFFFFFF):
        raise LzssError("checksum mismatch")
    return bytes(out), pos


def encode(raw: bytes) -> bytes:
    """Encode with literals only: valid for the engine's decoder, used by tests to build
    OPRW samples. (The tool writes RVW4, which is uncompressed, so size never matters.)"""
    out = bytearray()
    for start in range(0, len(raw), 8):
        chunk = raw[start : start + 8]
        out.append(0xFF)
        out += chunk
    out += struct.pack("<I", sum(raw) & 0xFFFFFFFF)
    return bytes(out)


def load_block(data, offset: int, size: int) -> tuple[bytes, int]:
    """SerializeBinStream::LoadCompressed: raw below 1024 bytes, LZSS from 1024 up."""
    if size >= MIN_COMPRESS_SIZE:
        return decode(data, offset, size)
    if offset + size > len(data):
        raise LzssError("block truncated")
    return bytes(data[offset : offset + size]), offset + size

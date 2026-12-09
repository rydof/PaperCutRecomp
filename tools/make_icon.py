#!/usr/bin/env python3
"""Generate an original 256x256 paper-craft PNG icon for Paper Cut Recomp."""
import os
import struct
import sys
import zlib


def make_png(path, size=256):
    rows = []
    for y in range(size):
        row = bytearray([0])  # filter type 0
        for x in range(size):
            # Rounded square background (#1A1D28) with paper-craft coral (#F54B64) & cyan (#34B4E4) halves
            dx = min(x, size - 1 - x)
            dy = min(y, size - 1 - y)
            r, g, b, a = 0x1A, 0x1D, 0x28, 0xFF
            if dx < 28 and dy < 28:
                if (28 - dx) ** 2 + (28 - dy) ** 2 > 28 ** 2:
                    a = 0
            if a > 0 and 40 <= x < 124 and 56 <= y < 200:
                r, g, b = 0xF5, 0x4B, 0x64
            elif a > 0 and 132 <= x < 216 and 56 <= y < 200:
                r, g, b = 0x34, 0xB4, 0xE4
            row.extend((r, g, b, a))
        rows.append(bytes(row))
    raw = b"".join(rows)

    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    ihdr = struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
    os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
    with open(path, "wb") as f:
        f.write(png)


if __name__ == "__main__":
    out = sys.argv[1] if len(sys.argv) > 1 else "build/papercut.png"
    make_png(out)

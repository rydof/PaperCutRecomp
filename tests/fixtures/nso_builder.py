"""Build small synthetic NSOs for tests; never uses game-derived bytes."""

import struct
from pathlib import Path


DEFAULT_BUILD_ID = bytes.fromhex("0123456789abcdef") + bytes(24)
SEGMENT_OFFSETS = (0, 0x1000, 0x2000)
SEGMENT_SIZES = (0x1000, 0x1000, 0x3000)


def make_nso_bytes(
    *,
    build_id=DEFAULT_BUILD_ID,
    bad_mod0=False,
    no_dynamic_terminator=False,
    bad_symtab=False,
    bad_strtab=False,
    bad_rela=False,
    compressed_text=False,
    bss_size=0x100,
):
    """Return a complete synthetic image with one export, one import and one relocation."""
    image = bytearray(0x6000)
    struct.pack_into("<I", image, 4, 0x100 if not bad_mod0 else 0xFFFFFF00)
    struct.pack_into("<4s6i", image, 0x100, b"MOD0", 0x2000, 0x4F00, 0x4F00 + bss_size, 0, 0, 0)

    strings = b"\0guest_export\0host_import\0"
    image[0x2200:0x2200 + len(strings)] = strings
    symtab = 0xFFFFFFF0 if bad_symtab else 0x2300
    strtab = 0xFFFFFFF0 if bad_strtab else 0x2200
    dyn = [
        (5, strtab),
        (10, len(strings)),
        (6, symtab),
        (4, 0x2400),
        (7, 0xFFFFFFF0 if bad_rela else 0x2500),
        (8, 24),
    ]
    if not no_dynamic_terminator:
        dyn.append((0, 0))
    for i, (tag, value) in enumerate(dyn):
        struct.pack_into("<QQ", image, 0x2100 + i * 16, tag, value)
    if not bad_symtab:
        struct.pack_into("<IBBHQQ", image, 0x2300, 0, 0, 0, 0, 0, 0)
        struct.pack_into("<IBBHQQ", image, 0x2318, 1, 0x12, 0, 1, 0x100, 8)
        struct.pack_into("<IBBHQQ", image, 0x2330, 14, 0x12, 0, 0, 0, 0)
    struct.pack_into("<II", image, 0x2400, 1, 3)  # SysV hash nbucket, nchain
    struct.pack_into("<QQq", image, 0x2500, 0x3000, (2 << 32) | 1025, 7)
    if no_dynamic_terminator:
        for off in range(0x2100 + len(dyn) * 16, 0x5000, 16):
            struct.pack_into("<QQ", image, off, 0x7FFFFFFD, 0)

    segments = [bytes(image[off:off + size]) for off, size in zip(SEGMENT_OFFSETS, SEGMENT_SIZES)]
    header = bytearray(0x100)
    header[:4] = b"NSO0"
    flags = 1 if compressed_text else 0
    struct.pack_into("<I", header, 0xC, flags)
    file_offset = 0x100
    payloads = []
    for index, (mem_off, segment) in enumerate(zip(SEGMENT_OFFSETS, segments)):
        payload = segment
        struct.pack_into("<IIII", header, 0x10 + index * 0x10, file_offset, mem_off, len(segment), 0)
        struct.pack_into("<I", header, 0x60 + index * 4, len(payload))
        payloads.append(payload)
        file_offset += len(payload)
    struct.pack_into("<I", header, 0x3C, bss_size)
    header[0x40:0x60] = build_id
    return bytes(header) + b"".join(payloads)


def write_nso(path, **kwargs):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(make_nso_bytes(**kwargs))
    return path


def make_header_bytes(*, build_id=DEFAULT_BUILD_ID, sizes=SEGMENT_SIZES, bss=0x100):
    """Header-only fixture for layout tests, which intentionally never decompress segments."""
    header = bytearray(0x100)
    header[:4] = b"NSO0"
    for i, (mem_off, size) in enumerate(zip(SEGMENT_OFFSETS, sizes)):
        struct.pack_into("<IIII", header, 0x10 + i * 0x10, 0x100, mem_off, size, 0)
    struct.pack_into("<I", header, 0x3C, bss)
    header[0x40:0x60] = build_id
    return bytes(header)


def write_header(path, **kwargs):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(make_header_bytes(**kwargs))
    return path
